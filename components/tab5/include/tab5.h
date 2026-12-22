/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * One-call bring-up of the M5Stack Tab5 in the verified order:
 *
 *   1. SDIO D3 released (safety net: esp_hosted 2.x's constructor drove it into the unpowered C6)
 *   2. internal I2C bus (stuck-bus recovery), IO expanders + safe pin state
 *   3. panel / touch reset (LCD_RST low -> input + pull-up)
 *   4. display (MIPI-DSI, frame buffers cleared, backlight)
 *   5. touch, IMU, Tab5 Keyboard task, system clock from the RTC
 *
 * Wi-Fi is not started here: call net_service_start() (it powers the C6 itself).
 * Audio and camera: audio_init(), camera_init() when needed.
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool display;    /* panel + backlight (also resets the panel) */
    bool touch;      /* ST7121 touch (needs the panel reset) */
    bool keyboard;   /* Tab5 Keyboard accessory: hot-plug + typing via kbd_read() */
    bool imu;        /* BMI270 accelerometer (orientation) */
    bool systime;    /* time zone + system clock from the RTC */
} tab5_config_t;

#define TAB5_CONFIG_DEFAULT() { .display = true, .touch = true, .keyboard = true, .imu = true, .systime = true }

/**
 * Bring the board up. Fatal errors (I2C bus, expanders, display) are returned;
 * optional parts (keyboard bus, IMU, RTC time) only log a warning.
 * Call early in app_main. Not thread-safe.
 *
 * Runs once: later calls touch no driver and return the first call's result,
 * also if that was an error (a second run would re-apply the safe pin state and
 * cut the C6, speaker and camera rails), and ignore their `cfg`. To retry or add
 * a part afterwards, call its own init (display_init(), touch_init(), ...).
 */
esp_err_t tab5_init(const tab5_config_t *cfg);

#ifdef __cplusplus
}
#endif
