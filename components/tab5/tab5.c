/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "tab5.h"
#include "board.h"
#include "display.h"
#include "touch.h"
#include "imu.h"
#include "kbd.h"
#include "systime.h"
#include "esp_log.h"
#include "esp_check.h"

static const char *TAG = "tab5";

esp_err_t tab5_init(const tab5_config_t *cfg)
{
    const tab5_config_t def = TAB5_CONFIG_DEFAULT();
    if (!cfg) {
        cfg = &def;
    }
    board_c6_early_pins();
    ESP_RETURN_ON_ERROR(board_i2c_init(), TAG, "I2C bus");
    ESP_RETURN_ON_ERROR(board_power_init(), TAG, "IO expanders");
    if (cfg->display || cfg->touch) {
        ESP_RETURN_ON_ERROR(board_lcd_reset(), TAG, "panel reset");
    }
    if (cfg->display) {
        ESP_RETURN_ON_ERROR(display_init(), TAG, "display");
    }
    if (cfg->touch) {
        esp_err_t e = touch_init();
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "touch: %s", esp_err_to_name(e));
        }
    }
    if (cfg->imu) {
        esp_err_t e = imu_init();
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "IMU: %s", esp_err_to_name(e));
        }
    }
    if (cfg->keyboard) {
        esp_err_t e = kbd_init();
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "keyboard bus: %s", esp_err_to_name(e));
        }
    }
    if (cfg->systime) {
        systime_init();                     /* logs itself; invalid RTC time is not an error */
    }
    ESP_LOGI(TAG, "board up: display %d, touch %d, imu %d, keyboard %d", cfg->display, touch_ready(), imu_ready(),
             kbd_ready());
    return ESP_OK;
}
