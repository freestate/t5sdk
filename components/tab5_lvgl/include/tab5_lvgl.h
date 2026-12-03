/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * LVGL 9 port for the M5Stack Tab5.
 *
 *   display   rendered in the logical frame (landscape 1280x720 or portrait
 *             720x1280), partial buffers in PSRAM, rotated into the panel's
 *             frame buffer by the PPA (same verified mapping as display.h)
 *   touch     ST7121 as LV_INDEV_TYPE_POINTER, mapped to the current orientation
 *   keyboard  Tab5 Keyboard accessory as LV_INDEV_TYPE_KEYPAD, bound to the default
 *             group (text areas receive typed characters, Backspace, Enter)
 *   rotation  optional IMU autorotate (LV_EVENT_RESOLUTION_CHANGED fires on the display)
 *
 * Call tab5_init() first (display, touch, keyboard, imu as needed).
 * LVGL is not thread-safe: from any task other than the LVGL task, wrap LVGL
 * calls in tab5_lvgl_lock() / tab5_lvgl_unlock(). Event callbacks and LVGL timers
 * run in the LVGL task with the lock held: they need no lock (it is recursive,
 * so taking it there is harmless).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "lvgl.h"
#include "display.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    display_orient_t orientation;   /* initial orientation */
    bool autorotate;                /* follow the IMU (needs imu_init()) */
    bool touch;                     /* register the touch screen */
    bool keyboard;                  /* register the Tab5 Keyboard (needs kbd_init()) */
} tab5_lvgl_config_t;

#define TAB5_LVGL_CONFIG_DEFAULT() \
    { .orientation = DISPLAY_LANDSCAPE, .autorotate = true, .touch = true, .keyboard = true }

/** lv_init, display, input devices, tick and the LVGL task. */
esp_err_t tab5_lvgl_start(const tab5_lvgl_config_t *cfg);

/** Take the LVGL lock (recursive). timeout_ms < 0 waits forever. */
bool tab5_lvgl_lock(int timeout_ms);
void tab5_lvgl_unlock(void);

lv_display_t *tab5_lvgl_display(void);
lv_indev_t *tab5_lvgl_touch_indev(void);
lv_indev_t *tab5_lvgl_keyboard_indev(void);

/** Switch orientation (thread-safe). Autorotate may switch it back on the next turn. */
void tab5_lvgl_set_orientation(display_orient_t o);
display_orient_t tab5_lvgl_get_orientation(void);

/**
 * Feed a synthetic touch at logical coordinates (tests / automation): the
 * pointer reports it pressed for `hold_ms`, then released. Thread-safe.
 */
void tab5_lvgl_simulate_tap(int x, int y, int hold_ms);

typedef struct {
    uint32_t flushes;               /* areas pushed to the panel */
    uint32_t flush_us_max;          /* slowest single flush */
    uint64_t flushed_px;            /* pixels pushed */
} tab5_lvgl_stats_t;

void tab5_lvgl_get_stats(tab5_lvgl_stats_t *s);

#ifdef __cplusplus
}
#endif
