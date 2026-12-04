/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Live values: refreshed (~2 Hz) only while their item is open on screen.
 * Live hooks only update INFO facts (post_fact_live); checks and summaries stay
 * as POST recorded them, so a live value can never hide a boot-time result.
 */
#include <math.h>
#include <stdio.h>
#include "probes.h"
#include "post_report.h"
#include "board.h"
#include "imu.h"
#include "touch.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "driver/temperature_sensor.h"

static const char *TAG = "probe.live";

static temperature_sensor_handle_t s_tsens;

static void live_soc(int it)
{
    float c;
    if (s_tsens && temperature_sensor_get_celsius(s_tsens, &c) == ESP_OK) {
        post_fact_live(it, "Chip temp", "%.1f C", c);
    }
    post_fact_live(it, "Internal RAM", "%u KB free", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >> 10));
    uint32_t sec = (uint32_t)(esp_timer_get_time() / 1000000);
    post_fact_live(it, "Uptime", "%02lu:%02lu:%02lu", (unsigned long)(sec / 3600), (unsigned long)(sec / 60 % 60),
                   (unsigned long)(sec % 60));
}

static void live_psram(int it)
{
    post_fact_live(it, "Heap free", "%u KB", (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >> 10));
    post_fact_live(it, "Largest block", "%u KB", (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >> 10));
    post_fact_live(it, "Min ever free", "%u KB", (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM) >> 10));
}

static void live_rtc(int it)
{
    board_rtc_status_t st;
    if (board_rtc_status(&st) == ESP_OK) {
        const uint8_t *t = st.raw;
        post_fact_live(it, "Raw time", "20%02X-%02X-%02X %02X:%02X:%02X", t[6], t[5] & 0x1F, t[4] & 0x3F,
                       t[2] & 0x3F, t[1] & 0x7F, t[0] & 0x7F);
    }
}

static void live_imu(int it)
{
    int16_t mg[3];
    if (imu_read_mg(mg) != ESP_OK) {
        return;
    }
    int mag = (int)sqrtf((float)mg[0] * mg[0] + (float)mg[1] * mg[1] + (float)mg[2] * mg[2]);
    post_fact_live(it, "Accel X/Y/Z", "%d / %d / %d mg", mg[0], mg[1], mg[2]);
    post_fact_live(it, "Live |g|", "%d mg", mag);
    imu_orient_t o = imu_orientation_current();
    post_fact_live(it, "Orientation", "%s", o == IMU_ORIENT_PORTRAIT_CW ? "portrait (90 CW)" : "landscape");
}

static void live_battery(int it)
{
    board_power_reading_t pr;
    if (board_ina226_read(&pr) == ESP_OK) {
        post_fact_live(it, "Voltage", "%d.%03d V (INA226)", pr.bus_mv / 1000, pr.bus_mv % 1000);
        if (pr.bus_mv >= CONFIG_POST_BATT_PRESENT_MV) {
            int pct = (pr.bus_mv - 6000) * 100 / (8400 - 6000);
            pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
            post_fact_live(it, "Charge (est.)", "~%d %% (voltage only, under load)", pct);
        }
        post_fact_live(it, "Shunt", "%ld uV", (long)pr.shunt_uv);
        post_fact_live(it, "Current", "%ld mA (sign unverified)", (long)pr.current_ma);
        post_fact_live(it, "Power", "%ld mW (V x I)", (long)pr.power_mw);
    }
    board_iox_regs_t x2;
    if (board_iox_snapshot(2, &x2) == ESP_OK) {
        post_fact_live(it, "CHG_STAT (E2.P6)", "%s (meaning unmapped)", (x2.in >> IOX2_P_CHG_STAT) & 1 ? "HIGH" : "LOW");
    }
}

static void live_keyboard(int it)
{
    post_fact_live(it, "INT (G50)", "%s", gpio_get_level(TAB5_KBD_INT) ? "HIGH (no keyboard)" : "LOW (keyboard holds it)");
}

static void live_touch(int it)
{
    touch_point_t p = touch_last();
    if (p.pressed) {
        post_fact_live(it, "Finger", "x=%u y=%u (native)", p.x, p.y);
    } else {
        post_fact_live(it, "Finger", "none (touch the screen)");
    }
    post_fact_live(it, "TP_INT (G23)", "%s", touch_int_level() ? "HIGH" : "LOW");
}

static void live_c6(int it)
{
    post_fact_live(it, "IO2 (G14)", "%s (live)", gpio_get_level(TAB5_C6_IO2) ? "HIGH" : "LOW");
}

/* I2C health: runtime recoveries and per-address failure counts */
static const uint8_t k_i2c_addrs[] = { TAB5_ADDR_IOX1, TAB5_ADDR_IOX2, TAB5_ADDR_INA226, TAB5_ADDR_BMI270,
                                       TAB5_ADDR_RX8130, TAB5_ADDR_ES8388, TAB5_ADDR_ES7210, TAB5_ADDR_TOUCH,
                                       TAB5_ADDR_CAMERA };

static void live_i2c(int it)
{
    post_fact_live(it, "Recoveries", "%lu at runtime", (unsigned long)board_i2c_recoveries());
    char line[44];
    int len = 0;
    line[0] = 0;
    for (size_t i = 0; i < sizeof(k_i2c_addrs); i++) {
        uint32_t n = board_i2c_errors(k_i2c_addrs[i]);
        if (n && len < (int)sizeof(line) - 12) {
            len += snprintf(line + len, sizeof(line) - len, "%s%02X:%lu", len ? " " : "", k_i2c_addrs[i],
                            (unsigned long)n);
        }
    }
    post_fact_live(it, "Errors", "%s", len ? line : "none");
}

/* [Recover bus]: force a recovery, then every expected device must answer again */
static void act_i2c_recover(int it)
{
    esp_err_t e = board_i2c_recover_now();
    int ok = 0, n = 0;
    for (size_t i = 0; i < sizeof(k_i2c_addrs); i++) {
        if (k_i2c_addrs[i] == TAB5_ADDR_CAMERA && board_reset_asserted(BOARD_RST_CAM)) {
            continue;
        }
        n++;
        ok += board_i2c_probe(k_i2c_addrs[i]) == ESP_OK;
    }
    post_fact_live(it, "Recovery test", "%s, %d/%d answer after", esp_err_to_name(e), ok, n);
    ESP_LOGI(TAG, "I2C recovery test: %s, %d/%d devices answer", esp_err_to_name(e), ok, n);
}

static void live_iox(int it)   { probe_board_live_pins(it); }
static void live_power(int it) { probe_board_live_power(it); }

void probe_live_register(void)
{
    temperature_sensor_config_t tc = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    if (temperature_sensor_install(&tc, &s_tsens) != ESP_OK || temperature_sensor_enable(s_tsens) != ESP_OK) {
        ESP_LOGW(TAG, "chip temperature sensor unavailable");
        s_tsens = NULL;
    }

    static const struct {
        const char *group, *name;
        post_live_fn fn;
    } k[] = {
        { "Core",      "SoC",          live_soc },
        { "Board",     "I2C bus",      live_i2c },
        { "Core",      "PSRAM",        live_psram },
        { "Board",     "IO expanders", live_iox },
        { "Board",     "Power rails",  live_power },
        { "Board",     "RTC",          live_rtc },
        { "IMU",       "BMI270",       live_imu },
        { "Removable", "Battery",      live_battery },
        { "Removable", "Keyboard",     live_keyboard },
        { "Display",   "Touch",        live_touch },
        { "ESP32-C6",  "ESP32-C6",     live_c6 },
    };
    for (size_t i = 0; i < sizeof(k) / sizeof(k[0]); i++) {
        int it = post_find(k[i].group, k[i].name);
        if (it >= 0) {
            post_set_live(it, k[i].fn);
            k[i].fn(it);   /* create the live rows now, so opening the item needs no relayout */
        }
    }
    int bus = post_find("Board", "I2C bus");
    if (bus >= 0) {
        post_fact(bus, "Recovery test", "-");
        post_action_add(bus, "Recover bus", act_i2c_recover);
    }
    ESP_LOGI(TAG, "live values registered");
}
