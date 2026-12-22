/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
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

/* the SDMMC controller is shared with the microSD slot: one lock for every slot
 * init/release in the firmware (board_sdmmc_lock, also used by net and storage) */
bool probe_sdmmc_lock(uint32_t timeout_ms)
{
    return board_sdmmc_lock(timeout_ms);
}

void probe_sdmmc_unlock(void)
{
    board_sdmmc_unlock();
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

    /* The controller is shared with the microSD slot (and esp_hosted's link): release only what
     * this probe set up. sdmmc_host_init() returns ESP_OK and skips when the host already runs
     * (sdmmc_host.c), so ask first whether the host is up; sdmmc_host_deinit() would tear down
     * every initialised slot, so it is only the fallback for a host this probe started. */
    sdmmc_host_state_t st = {0};
    const bool host_was_up = sdmmc_host_get_state(&st) == ESP_OK && st.host_initialized;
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
        /* releases slot 1 only; IDF also stops the host when this was its last initialised slot */
        sdmmc_host_deinit_slot(SDMMC_HOST_SLOT_1);
    } else {
        post_check(it, POST_FAIL, "SDIO", "slot init: %s", esp_err_to_name(e));
    }
    /* a host this probe started, left with no slot (slot init failed): stop it again. A host that
     * was already up stays up, with its slots untouched. */
    if (!host_was_up && sdmmc_host_get_state(&st) == ESP_OK && st.host_initialized && st.num_of_init_slots == 0) {
        sdmmc_host_deinit();
    }
    probe_sdmmc_unlock();
}

void probe_c6(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    int it = post_item(ITEM_GROUP, ITEM_NAME);

    /* power-up sequence (RESET low -> WLAN_PWR_EN -> settle -> pull-ups) lives in
     * board_c6_power_on(), called early in board bring-up; this only reports it */
    esp_err_t e = board_c6_power_on();
    if (e != ESP_OK) {
        post_check(it, POST_FAIL, "Power", "WLAN_PWR_EN (E2.P0): %s", esp_err_to_name(e));
        post_check(it, POST_SKIPPED, "SDIO", "no power");
        post_add(ITEM_GROUP, ITEM_NAME, POST_FAIL, ms_since(t0), "cannot power the C6");
        return;
    }
    board_iox_regs_t x2;
    bool lvl = board_iox_snapshot(2, &x2) == ESP_OK && board_iox_level(&x2, IOX2_P_WLAN_PWR_EN);
    post_check(it, lvl ? POST_OK : POST_FAIL, "Power", "WLAN_PWR_EN (E2.P0) latch %s", lvl ? "HIGH" : "LOW");
    post_fact(it, "Sequence", "RST low, rail, %d ms, pull-ups", CONFIG_TAB5_C6_RAIL_SETTLE_MS);

#if CONFIG_ESP_HOSTED_ENABLED
    /* esp_hosted owns RESET (G15) and the SDIO link (slot 1); the Wi-Fi item reports it */
    post_fact(it, "RESET / SDIO", "owned by esp_hosted (Wi-Fi item)");
    post_summary(it, "powered, link -> ESP32-C6 > Wi-Fi");
    post_duration(it, ms_since(t0));
    return;
#endif
    /* release reset and let the C6 boot */
    board_c6_release_reset();
    ESP_LOGI(TAG, "waiting %d ms for C6 boot", CONFIG_POST_C6_BOOT_WAIT_MS);
    vTaskDelay(pdMS_TO_TICKS(CONFIG_POST_C6_BOOT_WAIT_MS));

    int rst_lvl = gpio_get_level(TAB5_C6_RESET);
    post_check(it, rst_lvl ? POST_OK : POST_FAIL, "RESET (G15)", "%s, held low during power-up",
               rst_lvl ? "released HIGH" : "stuck LOW");
    post_fact(it, "IO2 (G14)", "%s after boot (role unknown)", gpio_get_level(TAB5_C6_IO2) ? "HIGH" : "LOW");
    post_fact(it, "Boot wait", "%d ms", CONFIG_POST_C6_BOOT_WAIT_MS);

    sdio_probe(it);
    post_duration(it, ms_since(t0));
}
