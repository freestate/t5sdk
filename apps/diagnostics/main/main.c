/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * t5sdk — M5Stack Tab5 power-on self-test (POST)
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
#include "display.h"
#include "imu.h"
#include "touch.h"
#include "tests.h"
#include "debug_console.h"
#include "storage_check.h"
#include "systime.h"
#include "storage.h"
#include "nvs_flash.h"
#include "sdkconfig.h"
#include "esp_log.h"
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "t5sdk";

#define T5SDK_UI_PRIORITY 5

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
        int bus = post_item("Board", "I2C bus");
        post_check(bus, POST_FAIL, "Master init", "%s", esp_err_to_name(e));
        post_add("Board", "I2C bus", POST_FAIL, ms_since(t0), "I2C master init failed");
        return;
    }

    t0 = esp_timer_get_time();
    e = board_power_init();
    int iox = post_item("Board", "IO expanders");
    post_check(iox, board_iox_present(1) ? POST_OK : POST_FAIL, "0x43 init", "%s",
               board_iox_present(1) ? "present" : "MISSING");
    post_check(iox, board_iox_present(2) ? POST_OK : POST_FAIL, "0x44 init", "%s",
               board_iox_present(2) ? "present" : "MISSING");
    post_check(iox, e == ESP_OK ? POST_OK : POST_WARN, "Safe state", "%s",
               e == ESP_OK ? "owned outputs set" : esp_err_to_name(e));
    post_duration(iox, ms_since(t0));

    /* ESP32-C6 power-up early: it needs time to boot before net_init() starts
     * esp_hosted (and the SDIO lines must not drive an unpowered C6 for long) */
    board_c6_power_on();

    /* the panel reset belongs to the display, even though it runs over the expander */
    t0 = esp_timer_get_time();
    e = board_lcd_reset();
    int panel = post_item("Display", "Panel");
    post_check(panel, e == ESP_OK ? POST_OK : POST_FAIL, "LCD_RST (E1.P4)", "%s",
               e == ESP_OK ? "low pulse, released to in+PU" : esp_err_to_name(e));
    post_duration(panel, ms_since(t0));
}

/* ---- Display > Panel: backlight slider 1..100 %, stored in NVS ---- */
#define BL_MIN  1
#define BL_BOOT_MIN 10
static volatile bool s_bl_save_queued;

static void save_backlight(void *arg)
{
    (void)arg;
    s_bl_save_queued = false;
    const display_info_t *d = display_info();
    nvs_handle_t h;
    if (d && nvs_open("display", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "bl", (uint8_t)d->backlight_pct);
        nvs_commit(h);
        nvs_close(h);
    }
}

static int bl_get(void)
{
    const display_info_t *d = display_info();
    return d ? d->backlight_pct : 0;
}

/* UI task, for every new slider value: PWM at once, NVS write deferred (one per drag burst) */
static void bl_set(int pct)
{
    display_backlight(pct);
    if (!s_bl_save_queued) {
        s_bl_save_queued = post_defer(save_backlight, NULL);
    }
}

static void restore_backlight(void)
{
    nvs_handle_t h;
    uint8_t v;
    if (nvs_open("display", NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_u8(h, "bl", &v) == ESP_OK && v >= BL_MIN && v <= 100) {
            display_backlight(v < BL_BOOT_MIN ? BL_BOOT_MIN : v);   /* never boot into a near-black screen */
        }
        nvs_close(h);
    }
}

static void display_bringup(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    int panel = post_item("Display", "Panel");
    esp_err_t e = ui_display_init();
    post_check(panel, e == ESP_OK ? POST_OK : POST_FAIL, "DSI bring-up", "%s",
               e == ESP_OK ? "video stream running" : esp_err_to_name(e));
    const display_info_t *d = display_info();
    if (d) {
        post_fact(panel, "Resolution", "%dx%d native, UI rotates", d->width, d->height);
        post_fact(panel, "MIPI-DSI", "%d lanes @ %d Mbps", d->lanes, d->lane_mbps);
        post_fact(panel, "Pixel clock", "%d MHz, RGB565", d->dpi_mhz);
        post_fact(panel, "D-PHY supply", "LDO_VO3 2.5 V");
        restore_backlight();
        post_fact(panel, "Backlight", "G22 LEDC PWM, slider below");
        post_slider_set(panel, "Backlight", BL_MIN, 100, bl_get, bl_set);
        post_fact(panel, "Init sequence", "BSP v1.3.4 ST7121 table");
        post_fact(panel, "Framebuffer", "%d x %u KB in PSRAM", d->num_fbs, (unsigned)(d->fb_bytes >> 10));
    }
    if (e != ESP_OK) {
        post_add("Display", "Panel", POST_FAIL, ms_since(t0), "display bring-up failed");
        return;
    }
    post_add("Display", "Panel", POST_OK, ms_since(t0), "ST7121 %dx%d, DSI %d Mbps", d->width, d->height,
             d->lane_mbps);

    t0 = esp_timer_get_time();
    int tp = post_item("Display", "Touch");
    e = touch_init();
    if (e == ESP_OK) {
        post_fact(panel, "Controller", "ST7121 (touch FW %d)", touch_fw_version());
        if (touch_fw_version() != 1) {
            post_check(panel, POST_WARN, "Panel variant", "touch FW %d: not an ST7121?", touch_fw_version());
        }
        uint16_t mx, my;
        touch_get_resolution(&mx, &my);
        post_check(tp, POST_OK, "Touch input", "%ux%u, native frame", mx, my);
        post_fact(tp, "Read mode", "polled 50 Hz, full report");
        post_fact(tp, "Bus speed", "100 kHz");
        post_add("Display", "Touch", POST_OK, ms_since(t0), "ST712x @0x55, %ux%u, tap tiles", mx, my);
    } else {
        post_check(tp, POST_FAIL, "Touch input", "%s", esp_err_to_name(e));
        post_add("Display", "Touch", POST_FAIL, ms_since(t0), "touch init failed");
    }
}

void app_main(void)
{
    /* before anything else: SDIO D3 must not drive the still unpowered C6
     * (safety net, see board_c6.c) */
    board_c6_early_pins();

    const esp_app_desc_t *app = esp_app_get_description();
    ESP_LOGI(TAG, "=====================================================");
    ESP_LOGI(TAG, " %s %s  (ESP-IDF %s)", app->project_name, app->version, esp_get_idf_version());
    ESP_LOGI(TAG, " M5Stack Tab5 power-on self-test, built %s %s", app->date, app->time);
    ESP_LOGI(TAG, " PolyForm Noncommercial 1.0.0 - licences: github.com/freestate/t5sdk");
    ESP_LOGI(TAG, "=====================================================");

    /* NVS: persistent settings (e.g. camera white balance), never erased without the user
     * (an unreadable store is offered for erase on Core > Storage); LittleFS on the internal flash */
    storage_check_boot();
    if (storage_flash_mount(NULL) == ESP_OK) {
        size_t total, used;
        storage_flash_info(&total, &used);
        post_fact(post_item("Core", "Flash"), "Filesystem", "LittleFS " CONFIG_STORAGE_FLASH_BASE_PATH ", %u of %u KB used",
                  (unsigned)(used >> 10), (unsigned)(total >> 10));
    }

    const uint32_t T = CONFIG_POST_PROBE_TIMEOUT_MS;

    /* 1. core */
    post_run("Core", "SoC", probe_core, NULL, T + 5000, POST_FAIL);
    storage_check_report();

    /* 2. board: I2C + expanders + LCD reset (touch needs the panel out of reset) */
    post_run("Board", "I2C bus", board_bringup, NULL, T, POST_FAIL);

    /* 3. I2C census: every chip, results go to its functional item */
    post_run("Board", "I2C bus", probe_i2c, NULL, T, POST_FAIL);

    /* 3a. system clock from the RTC (UTC); time zone from Kconfig */
    systime_init();

    /* 3b. IMU */
    post_run("IMU", "BMI270", probe_imu, NULL, T, POST_FAIL);

    /* 3c. audio path (silent: init only, the test runs from its buttons) */
    post_run("Audio", "Record & play", test_audio_init, NULL, T, POST_WARN);

    /* 3d. camera pipeline (no streaming at boot; live view from its button) */
    post_run("Camera", "SC2356", test_camera_init, NULL, T + 2000, POST_WARN);

    /* 4. ESP32-C6 */
    post_run("ESP32-C6", "ESP32-C6", probe_c6, NULL, T + CONFIG_POST_C6_BOOT_WAIT_MS, POST_WARN);

    /* 5. removable hardware: a timeout here means "not fitted", never a failure */
    post_run("Removable", "microSD", probe_sdcard, NULL, T, POST_NOT_FITTED);
    post_run("Removable", "Keyboard", probe_keyboard, NULL, T, POST_NOT_FITTED);
    post_run("Removable", "Battery", probe_battery, NULL, T, POST_NOT_FITTED);

    /* 6. display + touch */
    post_run("Display", "Panel", display_bringup, NULL, T + 2000, POST_FAIL);

    test_keys_init(NULL);

    /* 6b. Wi-Fi over the C6 (after the SD probe: shared SDMMC host). Returns at
     * once: link, auto-connect and NTP run in the net service. */
    post_run("ESP32-C6", "Wi-Fi", test_wifi_init, NULL, T, POST_WARN);

    /* 7. final pin/rail snapshot (after the C6 switched WLAN power on) */
    post_run("Board", "IO expanders", probe_board_state, NULL, T, POST_WARN);

    probe_live_register();
    post_log_summary();
    ESP_LOGI(TAG, "POST complete in %lu ms -> %s", (unsigned long)(esp_timer_get_time() / 1000),
             post_status_str(post_overall()));

    ui_status_render();
    storage_check_ask();                   /* unreadable settings: the dialog shows on the first screen */

    /* the UI loop runs above action / service tasks (POST_ACTION_PRIORITY 3,
     * kbd 3, net_svc 3): a busy action can never starve touch or drawing */
    vTaskPrioritySet(NULL, T5SDK_UI_PRIORITY);

    /* main loop: 50 Hz touch, 10 Hz orientation, 1 Hz keyboard hot-plug + footer */
    uint32_t gen = post_generation();
    bool was_pressed = false;
    for (int tick = 1;; tick++) {
        vTaskDelay(pdMS_TO_TICKS(20));

        ui_status_dialog_tick();               /* hardware keyboard -> open text field */
        debug_console_poll();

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
        /* live values of the open item: 2 Hz, 5 Hz while a test action runs */
        if (tick % (post_action_busy(NULL, NULL) ? 10 : 25) == 0) {
            int it = ui_status_current_item();
            if (it >= 0) {
                post_live_run(it);
                ui_status_live_refresh();
            }
        }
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
