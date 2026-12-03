/*
 * ST7121 MIPI-DSI panel of the Tab5 (720x1280 portrait, RGB565, DPI video mode),
 * double-buffered, backlight on G22. Hardware only: drawing lives in ui_status.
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

/** DSI PHY LDO, DSI bus, DBI command IO, vendor init, DPI video stream, backlight. */
esp_err_t display_init(void);
/** NULL before display_init() succeeded. */
const display_info_t *display_info(void);
/** Show `buf` (one of the frame buffers), return once the previous one is no longer scanned out. */
void display_flip(uint16_t *buf);
void display_backlight(int percent);

#ifdef __cplusplus
}
#endif
