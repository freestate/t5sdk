/*
 * ST7121 1280x720 boot status screen.
 */
#pragma once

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
/** Refresh the footer (uptime + tallies). Call ~1 Hz. */
void ui_status_tick(void);

#ifdef __cplusplus
}
#endif
