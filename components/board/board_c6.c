/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * ESP32-C6 power-up: the only place that sequences the co-processor.
 *
 *   1. RESET (G15) driven low          C6 held in reset while its rail comes up
 *   2. WLAN_PWR_EN (0x44 P0) on        rail owner "c6"
 *   3. settle CONFIG_TAB5_C6_RAIL_SETTLE_MS
 *   4. SDIO pull-ups (CMD, D0..D3)     only now: pull-ups to the P4's 3V3 on an
 *                                      unpowered C6 would back-power it
 *   5. IO2 (G14) as plain input        read-only status line
 * RESET stays low; esp_hosted's reset sequence (or board_c6_release_reset())
 * takes G15 over from here.
 *
 * Note: esp_hosted 2.x initialised the SDIO host + slot in a constructor,
 * before app_main. The SDMMC driver then drove D3 (G8) actively HIGH ("force
 * SD mode") until 4-bit mode was set - into an unpowered C6. esp_hosted 3.x
 * can skip that start (CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n,
 * required by net); board_c6_early_pins() stays as a safety net: it turns G8
 * into a plain input; its pull-up comes on with the other SDIO pull-ups after
 * the rail is up. The driver takes G8 back when it switches to 4-bit mode.
 */
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board.c6";

static bool s_powered;

void board_c6_early_pins(void)
{
    if (s_powered) {
        return;
    }
    gpio_set_direction(TAB5_C6_SDIO_D3, GPIO_MODE_INPUT);   /* stop driving an unpowered C6 */
    gpio_pullup_dis(TAB5_C6_SDIO_D3);
    gpio_pulldown_dis(TAB5_C6_SDIO_D3);
}

esp_err_t board_c6_power_on(void)
{
    if (s_powered) {
        return ESP_OK;
    }
    gpio_config_t rst = {
        .pin_bit_mask = BIT64(TAB5_C6_RESET),
        .mode = GPIO_MODE_INPUT_OUTPUT,          /* input enabled for readback */
    };
    gpio_set_level(TAB5_C6_RESET, 0);            /* latch low before the driver is enabled */
    ESP_RETURN_ON_ERROR(gpio_config(&rst), TAG, "RESET G%d", TAB5_C6_RESET);
    gpio_set_level(TAB5_C6_RESET, 0);

    ESP_RETURN_ON_ERROR(board_rail_set(BOARD_RAIL_WLAN, "c6", true), TAG, "WLAN_PWR_EN");
    vTaskDelay(pdMS_TO_TICKS(CONFIG_TAB5_C6_RAIL_SETTLE_MS));

    static const gpio_num_t sdio_pull[] = { TAB5_C6_SDIO_CMD, TAB5_C6_SDIO_D0, TAB5_C6_SDIO_D1,
                                            TAB5_C6_SDIO_D2, TAB5_C6_SDIO_D3 };
    for (size_t i = 0; i < sizeof(sdio_pull) / sizeof(sdio_pull[0]); i++) {
        gpio_pullup_en(sdio_pull[i]);
    }
    gpio_config_t io2 = { .pin_bit_mask = BIT64(TAB5_C6_IO2), .mode = GPIO_MODE_INPUT };
    gpio_config(&io2);

    s_powered = true;
    ESP_LOGI(TAG, "C6 powered: RESET G%d low, WLAN_PWR_EN on, %d ms settle, SDIO pull-ups on",
             TAB5_C6_RESET, CONFIG_TAB5_C6_RAIL_SETTLE_MS);
    return ESP_OK;
}

bool board_c6_powered(void)
{
    return s_powered;
}

esp_err_t board_c6_release_reset(void)
{
    ESP_RETURN_ON_FALSE(s_powered, ESP_ERR_INVALID_STATE, TAG, "C6 not powered");
    gpio_set_level(TAB5_C6_RESET, 1);
    ESP_LOGI(TAG, "RESET G%d released", TAB5_C6_RESET);
    return ESP_OK;
}
