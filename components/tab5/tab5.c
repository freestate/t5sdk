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
#include "esp_timer.h"

static const char *TAG = "tab5";

/*
 * Stage logging: one line per bring-up step, numbered as in
 * documentation/ARCHITECTURE.md section 2, so a boot log shows how far the
 * board got and how long each step took:
 *   I tab5: [3] IO expanders + safe state: ok (14 ms)
 *   E tab5: [5] display: FAILED ESP_ERR_TIMEOUT (1003 ms)
 *   W tab5: [6] IMU: ESP_ERR_NOT_FOUND (2 ms), continuing
 * Fatal steps abort tab5_init(); optional steps only warn.
 */
static int ms_since(int64_t t0)
{
    return (int)((esp_timer_get_time() - t0 + 500) / 1000);
}

static esp_err_t stage_end(int n, const char *name, int64_t t0, esp_err_t e, bool fatal)
{
    int ms = ms_since(t0);
    if (e == ESP_OK) {
        ESP_LOGI(TAG, "[%d] %s: ok (%d ms)", n, name, ms);
    } else if (fatal) {
        ESP_LOGE(TAG, "[%d] %s: FAILED %s (%d ms)", n, name, esp_err_to_name(e), ms);
    } else {
        ESP_LOGW(TAG, "[%d] %s: %s (%d ms), continuing", n, name, esp_err_to_name(e), ms);
    }
    return e;
}

/* run expr as stage n; a fatal stage returns its error from tab5_init() */
#define STAGE(n, name, fatal, expr) do { \
        int64_t t0_ = esp_timer_get_time(); \
        esp_err_t e_ = stage_end((n), (name), t0_, (expr), (fatal)); \
        if ((fatal) && e_ != ESP_OK) { \
            return e_; \
        } \
    } while (0)

static esp_err_t c6_early_pins(void)
{
    board_c6_early_pins();
    return ESP_OK;
}

static esp_err_t bring_up(const tab5_config_t *cfg)
{
    const tab5_config_t def = TAB5_CONFIG_DEFAULT();
    if (!cfg) {
        cfg = &def;
    }
    const int64_t t_start = esp_timer_get_time();

    STAGE(1, "C6 early pins", true, c6_early_pins());
    STAGE(2, "I2C bus", true, board_i2c_init());
    STAGE(3, "IO expanders + safe state", true, board_power_init());
    if (cfg->display || cfg->touch) {
        STAGE(4, "panel reset", true, board_lcd_reset());
    }
    if (cfg->display) {
        STAGE(5, "display", true, display_init());
    }
    if (cfg->touch) {
        STAGE(6, "touch", false, touch_init());
    }
    if (cfg->imu) {
        STAGE(6, "IMU", false, imu_init());
    }
    if (cfg->keyboard) {
        STAGE(6, "keyboard bus", false, kbd_init());
    }
    if (cfg->systime) {
        /* systime logs its own details; an invalid RTC time is not an error */
        STAGE(6, "clock", false, systime_init());
    }
    ESP_LOGI(TAG, "board up in %d ms: display %d, touch %d, imu %d, keyboard %d", ms_since(t_start),
             cfg->display, touch_ready(), imu_ready(), kbd_ready());
    return ESP_OK;
}

/*
 * Once-guard: a second bring-up would re-run board_power_init(), whose safe pin state ignores
 * the rail owners (it cuts the C6 under a running esp_hosted, the speaker and the camera),
 * and display_init() again. Later calls return the first call's result and touch nothing,
 * also after a failure: a retry would re-apply the safe state over whatever the failed
 * attempt left powered. Retry a failed part through its own init (e.g. display_init()).
 */
static bool s_init_done;
static esp_err_t s_init_result;

esp_err_t tab5_init(const tab5_config_t *cfg)
{
    if (s_init_done) {
        ESP_LOGW(TAG, "tab5_init() already ran (%s), not running it again", esp_err_to_name(s_init_result));
        return s_init_result;
    }
    s_init_done = true;
    s_init_result = bring_up(cfg);
    return s_init_result;
}
