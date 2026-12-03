/*
 * tm5os — M5Stack Tab5 power-on self-test (POST)
 *
 * Boot order:
 *   1. Core      : ESP32-P4 identity, 16 MB flash, 32 MB PSRAM alloc + pattern test
 *   2. Board     : I2C bus (G31/G32) with recovery, PI4IOE5V6408 x2,
 *                  ST7121 reset via 0x43 P4 (LCD_RST) -> input+pull-up
 *   3. I2C       : 0x43 0x44 0x41 0x68 0x32 0x10 0x40 0x55 census + ID checks
 *   3b. IMU      : BMI270 accelerometer, gravity magnitude (also drives autorotate)
 *   4. ESP32-C6  : WLAN_PWR_EN (0x44 P0), RESET G15, IO2 G14, SDIO G8..G13
 *   5. Optional  : microSD, Tab5 Keyboard, battery/charger (PRESENT / NOT_FITTED)
 *   6. Display   : ST7121 MIPI-DSI + backlight G22 -> Boot Status Screen
 *
 * Every probe runs under a hard deadline (post_run); nothing can stall boot.
 */
#include "board.h"
#include "probes.h"
#include "post_report.h"
#include "ui_status.h"
#include "imu.h"
#include "touch.h"
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "tm5os";

static uint32_t ms_since(int64_t t0)
{
    return (uint32_t)((esp_timer_get_time() - t0) / 1000);
}

static void board_bringup(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    esp_err_t e = board_i2c_init();
    if (e != ESP_OK) {
        post_add("Board", "I2C master", POST_FAIL, ms_since(t0), "%s", esp_err_to_name(e));
        return;
    }

    t0 = esp_timer_get_time();
    e = board_power_init();
    post_add("Board", "IO expanders", e == ESP_OK ? POST_OK : POST_FAIL, ms_since(t0),
             "0x43 %s, 0x44 %s", board_iox1()->present ? "up" : "MISSING",
             board_iox2()->present ? "up" : "MISSING");

    t0 = esp_timer_get_time();
    e = board_lcd_reset();
    post_add("Board", "LCD_RST 0x43.P4", e == ESP_OK ? POST_OK : POST_FAIL, ms_since(t0),
             "%s", e == ESP_OK ? "pulsed low, released to input+PU" : esp_err_to_name(e));
}

static void display_bringup(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    esp_err_t e = ui_display_init();
    if (e != ESP_OK) {
        post_add("Display", "ST7121 DSI", POST_FAIL, ms_since(t0), "%s", esp_err_to_name(e));
        return;
    }
    if (g_probe_touch_fw >= 0 && g_probe_touch_fw != 1) {
        post_add("Display", "ST7121 DSI", POST_WARN, ms_since(t0),
                 "up, but touch FW %d suggests non-ST7121 panel", g_probe_touch_fw);
    } else {
        post_add("Display", "ST7121 DSI", POST_OK, ms_since(t0), "720x1280 2-lane %d Mbps, BL G22",
                 CONFIG_UI_LANE_BITRATE_MBPS);
    }

    t0 = esp_timer_get_time();
    e = touch_init();
    if (e == ESP_OK) {
        uint16_t mx, my;
        touch_get_resolution(&mx, &my);
        post_add("Display", "Touch input", POST_OK, ms_since(t0), "ST712x @0x55, %ux%u", mx, my);
    } else {
        post_add("Display", "Touch input", POST_FAIL, ms_since(t0), "%s", esp_err_to_name(e));
    }
}

void app_main(void)
{
    const esp_app_desc_t *app = esp_app_get_description();
    ESP_LOGI(TAG, "=====================================================");
    ESP_LOGI(TAG, " %s %s  (ESP-IDF %s)", app->project_name, app->version, esp_get_idf_version());
    ESP_LOGI(TAG, " M5Stack Tab5 power-on self-test, built %s %s", app->date, app->time);
    ESP_LOGI(TAG, "=====================================================");

    const uint32_t T = CONFIG_POST_PROBE_TIMEOUT_MS;

    /* 1. core */
    post_run("Core", "core", probe_core, NULL, T + 5000, POST_FAIL);

    /* 2. board: I2C + expanders + LCD reset (touch needs the panel out of reset) */
    post_run("Board", "board", board_bringup, NULL, T, POST_FAIL);

    /* 3. I2C census */
    post_run("I2C", "i2c", probe_i2c, NULL, T, POST_FAIL);

    /* 3b. IMU */
    post_run("IMU", "imu", probe_imu, NULL, T, POST_FAIL);

    /* 4. ESP32-C6 */
    post_run("ESP32-C6", "c6", probe_c6, NULL, T + CONFIG_POST_C6_BOOT_WAIT_MS, POST_WARN);

    /* 5. optional hardware: a timeout here means "not fitted", never a failure */
    post_run("Optional", "microSD", probe_sdcard, NULL, T, POST_NOT_FITTED);
    post_run("Optional", "Keyboard", probe_keyboard, NULL, T, POST_NOT_FITTED);
    post_run("Optional", "Battery", probe_battery, NULL, T, POST_NOT_FITTED);

    /* 6. display + status screen */
    post_run("Display", "display", display_bringup, NULL, T + 2000, POST_FAIL);

    post_log_summary();
    ESP_LOGI(TAG, "POST complete in %lu ms -> %s", (unsigned long)(esp_timer_get_time() / 1000),
             post_status_str(post_overall()));

    ui_status_render();

    /* main loop: 50 Hz touch, 10 Hz orientation, 1 Hz keyboard hot-plug + footer */
    uint32_t gen = post_generation();
    bool was_pressed = false;
    for (int tick = 1;; tick++) {
        vTaskDelay(pdMS_TO_TICKS(20));

        touch_point_t tp;
        if (touch_ready() && touch_read(&tp) == ESP_OK) {
            if (tp.pressed || was_pressed) {
                ui_status_touch(tp.pressed, tp.x, tp.y);
            }
            was_pressed = tp.pressed;
        }
#if CONFIG_IMU_AUTOROTATE
        if (tick % 5 == 0 && imu_ready()) {
            bool changed;
            imu_orient_t o = imu_orientation_update(&changed);
            if (changed) {
                ui_status_set_portrait(o == IMU_ORIENT_PORTRAIT_CW);
            }
        }
#endif
        if (tick % 50) {
            continue;
        }
        probe_keyboard_poll();                 /* hot-plug: keyboard */
        if (post_generation() != gen) {        /* hot-plug or late (timed-out) probe result */
            gen = post_generation();
            ESP_LOGI(TAG, "results changed, re-rendering");
            ui_status_render();
        } else {
            ui_status_tick();
        }
    }
}
