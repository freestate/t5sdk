/*
 * ESP32-C6 co-processor probe.
 *
 *   1. hold C6 RESET (G15) low, enable WLAN_PWR_EN (0x44 E2.P0)
 *   2. release RESET, wait for the C6 ROM/firmware to boot
 *   3. sample IO2 (G14)
 *   4. SDIO enumeration on SDMMC slot 1 (CLK G12, CMD G13, D0-D3 G11..G8)
 *
 * SDIO only answers if the C6 runs an SDIO-slave firmware (e.g. esp-hosted),
 * so "no SDIO response" is a WARN, not a FAIL.
 */
#include "probes.h"
#include "post_report.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

static const char *TAG = "probe.c6";

static SemaphoreHandle_t s_sdmmc_lock;
static portMUX_TYPE s_init_mux = portMUX_INITIALIZER_UNLOCKED;

bool probe_sdmmc_lock(uint32_t timeout_ms)
{
    if (!s_sdmmc_lock) {
        SemaphoreHandle_t m = xSemaphoreCreateMutex();
        taskENTER_CRITICAL(&s_init_mux);
        if (!s_sdmmc_lock) {
            s_sdmmc_lock = m;
            m = NULL;
        }
        taskEXIT_CRITICAL(&s_init_mux);
        if (m) {
            vSemaphoreDelete(m);
        }
    }
    return s_sdmmc_lock && xSemaphoreTake(s_sdmmc_lock, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void probe_sdmmc_unlock(void)
{
    xSemaphoreGive(s_sdmmc_lock);
}

static uint32_t ms_since(int64_t t0)
{
    return (uint32_t)((esp_timer_get_time() - t0) / 1000);
}

#define ITEM_GROUP "ESP32-C6"
#define ITEM_NAME  "ESP32-C6"

static void sdio_probe(int it)
{
    if (!probe_sdmmc_lock(1000)) {
        post_check(it, POST_SKIPPED, "SDIO", "SDMMC host busy");
        return;
    }

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_1;
    host.max_freq_khz = CONFIG_POST_C6_SDIO_FREQ_KHZ;
    host.flags = SDMMC_HOST_FLAG_4BIT;   /* SDIO slave: no DDR, no 8-bit */

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = TAB5_C6_SDIO_CLK;
    slot.cmd = TAB5_C6_SDIO_CMD;
    slot.d0 = TAB5_C6_SDIO_D0;
    slot.d1 = TAB5_C6_SDIO_D1;
    slot.d2 = TAB5_C6_SDIO_D2;
    slot.d3 = TAB5_C6_SDIO_D3;
    slot.d4 = slot.d5 = slot.d6 = slot.d7 = GPIO_NUM_NC;
    slot.width = 4;
    slot.flags = SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    post_fact(it, "SDIO pins", "CLK12 CMD13 D0-3 = 11,10,9,8");

    esp_err_t e = sdmmc_host_init();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        post_check(it, POST_FAIL, "SDIO", "host init: %s", esp_err_to_name(e));
        probe_sdmmc_unlock();
        return;
    }
    e = sdmmc_host_init_slot(SDMMC_HOST_SLOT_1, &slot);
    if (e == ESP_OK) {
        sdmmc_card_t card = {0};
        e = sdmmc_card_init(&host, &card);
        if (e == ESP_OK && card.is_sdio) {
            post_check(it, POST_OK, "SDIO", "slave enumerated (4-bit)");
            post_fact(it, "SDIO OCR", "0x%08lX", (unsigned long)card.ocr);
            post_fact(it, "IO functions", "%d", card.num_io_functions);
            post_fact(it, "SDIO clock", "%d kHz", (int)card.max_freq_khz);
            post_summary(it, "SDIO slave, %d func @ %d MHz", card.num_io_functions, (int)card.max_freq_khz / 1000);
        } else if (e == ESP_OK) {
            post_check(it, POST_WARN, "SDIO", "responded, but not an SDIO device");
        } else {
            post_check(it, POST_WARN, "SDIO", "no response (%s)", esp_err_to_name(e));
            post_fact(it, "Hint", "C6 firmware without SDIO slave?");
            post_summary(it, "no SDIO response");
        }
        sdmmc_host_deinit_slot(SDMMC_HOST_SLOT_1);
    } else {
        post_check(it, POST_FAIL, "SDIO", "slot init: %s", esp_err_to_name(e));
    }
    sdmmc_host_deinit();
    probe_sdmmc_unlock();
}

void probe_c6(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    int it = post_item(ITEM_GROUP, ITEM_NAME);

    /* RESET (G15) held low while the rail comes up */
    gpio_config_t rst = {
        .pin_bit_mask = BIT64(TAB5_C6_RESET),
        .mode = GPIO_MODE_INPUT_OUTPUT,   /* input enabled for readback */
    };
    gpio_config(&rst);
    gpio_set_level(TAB5_C6_RESET, 0);

    esp_err_t e = board_wlan_power(true);
    if (e != ESP_OK) {
        post_check(it, POST_FAIL, "Power", "WLAN_PWR_EN (E2.P0): %s", esp_err_to_name(e));
        post_check(it, POST_SKIPPED, "SDIO", "no power");
        post_add(ITEM_GROUP, ITEM_NAME, POST_FAIL, ms_since(t0), "cannot power the C6");
        return;
    }
    uint8_t out = 0;
    pi4ioe_read(board_iox2(), PI4IOE_REG_OUT, &out);
    bool lvl = (out >> IOX2_P_WLAN_PWR_EN) & 1;
    vTaskDelay(pdMS_TO_TICKS(50));
    post_check(it, lvl ? POST_OK : POST_FAIL, "Power", "WLAN_PWR_EN (E2.P0) latch %s", lvl ? "HIGH" : "LOW");

#if CONFIG_ESP_HOSTED_ENABLED
    /* esp_hosted owns RESET (G15) and the SDIO link (slot 1); the Wi-Fi item reports it */
    post_fact(it, "RESET / SDIO", "owned by esp_hosted (Wi-Fi item)");
    post_summary(it, "powered, link -> ESP32-C6 > Wi-Fi");
    post_duration(it, ms_since(t0));
    return;
#endif
    /* release reset and let the C6 boot */
    gpio_set_level(TAB5_C6_RESET, 1);
    ESP_LOGI(TAG, "RESET (G%d) released, waiting %d ms for C6 boot", TAB5_C6_RESET, CONFIG_POST_C6_BOOT_WAIT_MS);
    vTaskDelay(pdMS_TO_TICKS(CONFIG_POST_C6_BOOT_WAIT_MS));

    gpio_config_t io2 = {
        .pin_bit_mask = BIT64(TAB5_C6_IO2),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
    };
    gpio_config(&io2);
    int rst_lvl = gpio_get_level(TAB5_C6_RESET);
    post_check(it, rst_lvl ? POST_OK : POST_FAIL, "RESET (G15)", "%s, held low during power-up",
               rst_lvl ? "released HIGH" : "stuck LOW");
    post_fact(it, "IO2 (G14)", "%s after boot (role unknown)", gpio_get_level(TAB5_C6_IO2) ? "HIGH" : "LOW");
    post_fact(it, "Boot wait", "%d ms", CONFIG_POST_C6_BOOT_WAIT_MS);

    sdio_probe(it);
    post_duration(it, ms_since(t0));
}
