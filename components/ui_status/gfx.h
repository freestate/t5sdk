/*
 * Tiny landscape (1280x720) framebuffer renderer on top of the portrait
 * (720x1280) DPI framebuffer. Private to ui_status.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

#define GFX_W  1280
#define GFX_H  720

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* Set by display.c once the DPI framebuffer exists. */
void gfx_bind(uint16_t *fb, int phys_w, int phys_h);
bool gfx_ready(void);
void gfx_fill_rect(int x, int y, int w, int h, uint16_t c);
/* Draw text with the 5x7 font scaled by `s` (advance 6*s px). Returns end x. */
int gfx_text(int x, int y, int s, uint16_t fg, const char *str);
/* Like gfx_text but clipped to max_chars (adds '~' when truncated). */
int gfx_text_n(int x, int y, int s, uint16_t fg, const char *str, int max_chars);
int gfx_text_width(int s, const char *str);
/* Write back the CPU cache so the DPI DMA sees the new pixels. */
void gfx_flush(void);
