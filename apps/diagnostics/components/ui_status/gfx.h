/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Tiny rotatable framebuffer renderer on top of the native portrait
 * (720x1280) DPI framebuffer. Private to ui_status.
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef enum {
    GFX_ROT_LANDSCAPE = 0,   /* 1280x720, verified upright on the Tab5 */
    GFX_ROT_PORTRAIT_CW,     /* 720x1280, landscape content rotated 90 deg clockwise */
} gfx_rot_t;

#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

/* Set by display.c once the DPI framebuffer(s) exist. fb1 may be NULL (single buffer).
 * flip(buf) must put `buf` on screen and return once the previous buffer is no
 * longer scanned out (after the next vsync). */
typedef void (*gfx_flip_fn)(uint16_t *buf);
void gfx_bind(uint16_t *fb0, uint16_t *fb1, int phys_w, int phys_h, gfx_flip_fn flip);

/*
 * Double buffering for full redraws: gfx_begin_frame() redirects drawing to the
 * hidden buffer, gfx_end_frame() shows it at the next vsync. Outside a frame,
 * drawing goes to the visible buffer (small partial updates + gfx_flush()).
 */
void gfx_begin_frame(void);
void gfx_end_frame(void);
bool gfx_ready(void);
void gfx_set_rotation(gfx_rot_t r);
gfx_rot_t gfx_rotation(void);
/* Logical size for the current rotation. */
int gfx_w(void);
int gfx_h(void);

/* Native panel coordinate (e.g. from touch) -> logical coordinate for the current rotation. */
void gfx_from_native(int px, int py, int *x, int *y);

void gfx_fill_rect(int x, int y, int w, int h, uint16_t c);
/* Draw text at scale `s` (advance 6*s px, capitals 7*s px tall, baseline at y + 7*s).
 * s = 2..5: Nordwand Mono Medium, anti-aliased (descenders reach below the baseline);
 * other scales: the 5x7 bitmap font. Returns end x. */
int gfx_text(int x, int y, int s, uint16_t fg, const char *str);
/* Like gfx_text but clipped to max_chars (adds '~' when truncated). */
int gfx_text_n(int x, int y, int s, uint16_t fg, const char *str, int max_chars);
int gfx_text_width(int s, const char *str);
/* Draw an RGB565 image scaled (nearest neighbour) into the logical rect dx,dy,dw,dh. */
void gfx_blit_scaled(const uint16_t *src, int sw, int sh, int dx, int dy, int dw, int dh);
/*
 * Hardware path (PPA scale-rotate-mirror): draw an RGB565 image scaled by
 * `scale` (multiple of 1/16) with its top-left at logical dx,dy. The PPA
 * writes straight into the framebuffer (no CPU copy, no cache flush needed
 * for that area). Returns false if the PPA is unavailable/failed.
 */
bool gfx_blit_ppa(const uint16_t *src, int sw, int sh, int dx, int dy, float scale);
/* Redirect drawing into an off-screen RGB565 buffer (row-major, no rotation);
 * NULL restores the framebuffer. Used to prepare overlays for the PPA. */
void gfx_target(uint16_t *buf, int w, int h);
/* Write back the CPU cache so the DPI DMA sees the new pixels. */
void gfx_flush(void);
