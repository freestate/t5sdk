/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * ST712x TDDI touch controller (Tab5 ST7121 panel), I2C 0x55, 16-bit registers.
 * Register map from espressif/esp_lcd_touch_st7123 (Apache-2.0).
 * Coordinates are in the native panel frame (720 x 1280 portrait), identical to the
 * display framebuffer frame (verified on hardware 2026-12-03, no mirroring).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool pressed;
    uint16_t x, y;     /* native panel coordinates, valid when pressed */
} touch_point_t;

/** Read FW version and resolution. The panel must be out of reset. */
esp_err_t touch_init(void);
bool touch_ready(void);
/** Firmware version register (1 = ST7121, 3 = ST7123), -1 before touch_init(). */
int touch_fw_version(void);
/** Level of TP_INT (G23); its behaviour while touched is not verified yet. */
int touch_int_level(void);
void touch_get_resolution(uint16_t *max_x, uint16_t *max_y);
/** Poll the first touch point (non-blocking): 3 bytes when idle, + the full report (7 B per slot) while touched. */
esp_err_t touch_read(touch_point_t *p);

/** Last point seen by touch_read() (pressed=false if released). */
touch_point_t touch_last(void);

#ifdef __cplusplus
}
#endif
