/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of esp_lcd_types.h - opaque handle types only (signatures as in ESP-IDF v5.5).
 */
#pragma once

typedef struct esp_lcd_panel_io_t *esp_lcd_panel_io_handle_t;
typedef struct esp_lcd_panel_t *esp_lcd_panel_handle_t;

/* hal/lcd_types.h: the one colour format display.c uses */
typedef enum {
    LCD_COLOR_FMT_RGB565 = 1,
} lcd_color_format_t;
