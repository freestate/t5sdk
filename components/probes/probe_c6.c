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

static const char *TAG = "probe.c6";
static const char *G = "ESP32-C6";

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

static void sdio_probe(void)
{
    int64_t t0 = esp_timer_get_time();
    if (!probe_sdmmc_lock(1000)) {
        post_add(G, "C6 SDIO", POST_SKIPPED, ms_since(t0), "SDMMC host busy");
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

    esp_err_t e = sdmmc_host_init();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        post_add(G, "C6 SDIO", POST_FAIL, ms_since(t0), "host init: %s", esp_err_to_name(e));
        probe_sdmmc_unlock();
        return;
    }
    e = sdmmc_host_init_slot(SDMMC_HOST_SLOT_1, &slot);
    if (e == ESP_OK) {
        sdmmc_card_t card = {0};
        e = sdmmc_card_init(&host, &card);
        if (e == ESP_OK && card.is_sdio) {
            ESP_LOGI(TAG, "SDIO card: OCR 0x%08lx, %d IO function(s), %d kHz",
                     (unsigned long)card.ocr, card.num_io_functions, (int)card.max_freq_khz);
            post_add(G, "C6 SDIO", POST_OK, ms_since(t0), "SDIO slave, %d func, %d kHz",
                     card.num_io_functions, (int)card.max_freq_khz);
        } else if (e == ESP_OK) {
            post_add(G, "C6 SDIO", POST_WARN, ms_since(t0), "responded but not an SDIO device");
        } else {
            post_add(G, "C6 SDIO", POST_WARN, ms_since(t0), "no SDIO response (%s); C6 fw w/o SDIO slave?",
                     esp_err_to_name(e));
        }
        sdmmc_host_deinit_slot(SDMMC_HOST_SLOT_1);
    } else {
        post_add(G, "C6 SDIO", POST_FAIL, ms_since(t0), "slot init: %s", esp_err_to_name(e));
    }
    sdmmc_host_deinit();
    probe_sdmmc_unlock();
}

void probe_c6(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();

    /* RESET (G15) held low while the rail comes up */
    gpio_config_t rst = {
        .pin_bit_mask = BIT64(TAB5_C6_RESET),
        .mode = GPIO_MODE_INPUT_OUTPUT,   /* input enabled for readback */
    };
    gpio_config(&rst);
    gpio_set_level(TAB5_C6_RESET, 0);

    esp_err_t e = board_wlan_power(true);
    if (e != ESP_OK) {
        post_add(G, "C6 power", POST_FAIL, ms_since(t0), "WLAN_PWR_EN (0x44 P0): %s", esp_err_to_name(e));
        post_add(G, "C6 SDIO", POST_SKIPPED, 0, "no power");
        return;
    }
    bool lvl;
    pi4ioe_t *x2 = board_iox2();
    uint8_t out = 0;
    pi4ioe_read(x2, PI4IOE_REG_OUT, &out);
    lvl = (out >> IOX2_P_WLAN_PWR_EN) & 1;
    vTaskDelay(pdMS_TO_TICKS(50));
    post_add(G, "C6 power", lvl ? POST_OK : POST_FAIL, ms_since(t0), "WLAN_PWR_EN latch=%d", lvl);

    /* release reset and let the C6 boot */
    t0 = esp_timer_get_time();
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
    int io2_lvl = gpio_get_level(TAB5_C6_IO2);
    int rst_lvl = gpio_get_level(TAB5_C6_RESET);
    ESP_LOGI(TAG, "RESET=%d IO2(G%d)=%d", rst_lvl, TAB5_C6_IO2, io2_lvl);
    post_add(G, "C6 RESET/IO2", POST_OK, ms_since(t0), "RESET G15=%d, IO2 G14=%d", rst_lvl, io2_lvl);

    sdio_probe();
}
