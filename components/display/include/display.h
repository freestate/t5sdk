/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * ST7121 MIPI-DSI panel of the Tab5 (720x1280 portrait, RGB565, DPI video mode),
 * double-buffered, backlight on G22. Hardware only: drawing lives in the UI
 * (the LVGL port tab5_lvgl, or the app's own renderer).
 * Expects the panel to have been reset via board_lcd_reset() already.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint16_t *fb[2];        /* DPI frame buffers (PSRAM), fb[1] NULL if single-buffered */
    int num_fbs;
    int width, height;      /* native, portrait */
    size_t fb_bytes;
    int lanes, lane_mbps, dpi_mhz, backlight_pct;
} display_info_t;

/** DSI PHY LDO, DSI bus, DBI command IO, vendor init, DPI video stream, backlight.
 *  Once it succeeded, later calls return ESP_OK and touch nothing. After a failure everything
 *  built so far is released, so the call can be retried. Not thread-safe. */
esp_err_t display_init(void);
/** NULL before display_init() succeeded. */
const display_info_t *display_info(void);
/** Show `buf` (one of the frame buffers), return once the previous one is no longer scanned out.
 *  Does nothing before display_init() succeeded. */
void display_flip(uint16_t *buf);
/** Backlight 1..100 % across the range the panel can show: the Tab5's backlight driver does not
 *  get darker below ~20 % PWM duty, so 1 % = that minimum (still clearly lit), 100 % = full, on a
 *  linear in between (13-bit PWM, 5 kHz). 0 switches the backlight off. */
void display_backlight(int percent);

/* ---- orientation ----------------------------------------------------------
 * The panel is portrait (720x1280). Apps draw in a logical frame:
 *   DISPLAY_LANDSCAPE 1280x720 (USB-C side down, verified upright on hardware)
 *   DISPLAY_PORTRAIT  720x1280 (Tab5 turned 90 deg counter-clockwise)
 * CONFIG_DISPLAY_LANDSCAPE_ROT180 = y matches the Tab5 (verified 2026-12-03).
 * All mapping between logical and panel coordinates lives here, so every UI
 * (diagnostics renderer, LVGL port) agrees on which way is up. */
typedef enum {
    DISPLAY_LANDSCAPE = 0,
    DISPLAY_PORTRAIT,
} display_orient_t;

int display_logical_width(display_orient_t o);
int display_logical_height(display_orient_t o);
/** Logical (x right, y down) -> native panel pixel. */
void display_to_native(display_orient_t o, int x, int y, int *px, int *py);
/** Native panel pixel (e.g. a touch point) -> logical. */
void display_from_native(display_orient_t o, int px, int py, int *x, int *y);

/**
 * Hardware blit (PPA scale-rotate): RGB565 image `src` (sw x sh, row-major),
 * scaled by `scale` (multiple of 1/16), top-left at logical (x, y), into frame
 * buffer `fb`. The PPA writes memory directly (no CPU cache involved for the
 * target). `src` must be in memory the DMA sees: write back CPU-written data
 * first (esp_cache_msync C2M). Blocking. Thread-safe.
 * ESP_ERR_INVALID_STATE before display_init() succeeded.
 */
esp_err_t display_blit(uint16_t *fb, display_orient_t o, const uint16_t *src, int sw, int sh, int x, int y,
                       float scale);

#ifdef __cplusplus
}
#endif
