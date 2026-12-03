/*
 * ST7121 1280x720 boot status screen.
 */
#pragma once

#include <stdbool.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Bring up the MIPI-DSI ST7121 panel: DSI PHY LDO, DSI bus, DBI command IO,
 * vendor init, DPI video stream, backlight on G22.
 * Expects the panel to have been reset via board_lcd_reset() already.
 */
esp_err_t ui_display_init(void);

/** Render the full status screen from the POST registry. */
void ui_status_render(void);
/** Switch between landscape and portrait (landscape rotated 90 deg CW); re-renders on change. */
void ui_status_set_portrait(bool portrait);
/** Feed a touch sample (native panel coordinates). Tap a tile to open it, BACK to return. */
void ui_status_touch(bool pressed, int native_x, int native_y);
/** Registry index of the item shown on screen, or -1 (used for live refresh). */
int ui_status_current_item(void);
/** Refresh the footer (uptime + tallies). Call ~1 Hz. */
void ui_status_tick(void);

#ifdef __cplusplus
}
#endif
