/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include <stdint.h>
#include <string.h>
#include "gfx.h"
#include "font5x7.h"
#include "font_nordwand.h"
#include "esp_cache.h"
#include "esp_log.h"
#include "display.h"
#include "sdkconfig.h"

static uint16_t *s_fb;            /* current drawing target (visible, or hidden inside a frame) */
static uint16_t *s_bufs[2];
static int s_front;               /* index of the visible buffer */
static bool s_in_frame;
static gfx_flip_fn s_flip;
static int s_pw, s_ph;

/* physical rows written since the last gfx_flush() (inclusive). fill_rect and
 * blit_scaled are the only CPU writers of the framebuffer (the PPA bypasses the cache). */
static int s_dirty_y0 = INT32_MAX, s_dirty_y1 = -1;

static inline void dirty_rows(int y0, int y1)
{
    if (y0 < s_dirty_y0) { s_dirty_y0 = y0; }
    if (y1 > s_dirty_y1) { s_dirty_y1 = y1; }
}

static inline void dirty_clear(void)
{
    s_dirty_y0 = INT32_MAX;
    s_dirty_y1 = -1;
}

void gfx_bind(uint16_t *fb0, uint16_t *fb1, int phys_w, int phys_h, gfx_flip_fn flip)
{
    s_bufs[0] = fb0;
    s_bufs[1] = fb1;
    s_front = 0;
    s_fb = fb0;
    s_flip = flip;
    s_pw = phys_w;
    s_ph = phys_h;
}

void gfx_begin_frame(void)
{
    if (s_bufs[1] && s_flip && !s_in_frame) {
        s_in_frame = true;
        s_fb = s_bufs[!s_front];          /* draw where the panel is not looking */
    }
}

void gfx_end_frame(void)
{
    if (!s_in_frame) {
        gfx_flush();                      /* single-buffer fallback */
        return;
    }
    s_in_frame = false;
    s_flip(s_fb);                         /* cache write-back + switch at next vsync */
    dirty_clear();                        /* the whole buffer went out with the flip */
    s_front = !s_front;                   /* s_fb is the visible buffer now */
}

bool gfx_ready(void)
{
    return s_fb != NULL;
}

static gfx_rot_t s_rot = GFX_ROT_LANDSCAPE;
static uint16_t *s_tgt;          /* off-screen target, NULL = framebuffer */
static int s_tw, s_th;

void gfx_target(uint16_t *buf, int w, int h)
{
    s_tgt = buf;
    s_tw = w;
    s_th = h;
}

_Static_assert((int)GFX_ROT_LANDSCAPE == (int)DISPLAY_LANDSCAPE && (int)GFX_ROT_PORTRAIT_CW == (int)DISPLAY_PORTRAIT,
               "gfx rotation values must match display_orient_t");

void gfx_set_rotation(gfx_rot_t r) { s_rot = r; }
gfx_rot_t gfx_rotation(void) { return s_rot; }
int gfx_w(void) { return s_rot == GFX_ROT_LANDSCAPE ? s_ph : s_pw; }
int gfx_h(void) { return s_rot == GFX_ROT_LANDSCAPE ? s_pw : s_ph; }

/* orientation mapping lives in the display component (one truth for every UI) */
static inline void map(int x, int y, int *px, int *py)
{
    display_to_native((display_orient_t)s_rot, x, y, px, py);
}

void gfx_from_native(int px, int py, int *x, int *y)
{
    display_from_native((display_orient_t)s_rot, px, py, x, y);
}

void gfx_fill_rect(int x, int y, int w, int h, uint16_t c)
{
    if (s_tgt) {                  /* off-screen: plain row-major, no rotation */
        if (x < 0) { w += x; x = 0; }
        if (y < 0) { h += y; y = 0; }
        if (x + w > s_tw) { w = s_tw - x; }
        if (y + h > s_th) { h = s_th - y; }
        for (int r = y; r < y + h; r++) {
            uint16_t *row = s_tgt + (size_t)r * s_tw;
            for (int q = x; q < x + w; q++) {
                row[q] = c;
            }
        }
        return;
    }
    if (!s_fb) {
        return;
    }
    const int W = gfx_w(), H = gfx_h();
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > W) { w = W - x; }
    if (y + h > H) { h = H - y; }
    if (w <= 0 || h <= 0) {
        return;
    }
    /* a rotation by multiples of 90 deg maps rectangles to rectangles */
    int ax, ay, bx, by;
    map(x, y, &ax, &ay);
    map(x + w - 1, y + h - 1, &bx, &by);
    int x0 = ax < bx ? ax : bx, x1 = ax < bx ? bx : ax;
    int y0 = ay < by ? ay : by, y1 = ay < by ? by : ay;
    dirty_rows(y0, y1);
    for (int py = y0; py <= y1; py++) {
        uint16_t *row = s_fb + (size_t)py * s_pw;
        for (int px = x0; px <= x1; px++) {
            row[px] = c;
        }
    }
}

void gfx_blit_scaled(const uint16_t *src, int sw, int sh, int dx, int dy, int dw, int dh)
{
    if (!s_fb || dw <= 0 || dh <= 0) {
        return;
    }
    int ax, ay, bx, by;
    map(dx, dy, &ax, &ay);
    map(dx + dw - 1, dy + dh - 1, &bx, &by);
    int x0 = ax < bx ? ax : bx, x1 = ax < bx ? bx : ax;
    int y0 = ay < by ? ay : by, y1 = ay < by ? by : ay;
    const uint32_t fx = ((uint32_t)sw << 16) / dw, fy = ((uint32_t)sh << 16) / dh;
    dirty_rows(y0, y1);
    /* walk the framebuffer row by row (sequential writes), fetch via inverse mapping */
    for (int py = y0; py <= y1; py++) {
        uint16_t *row = s_fb + (size_t)py * s_pw;
        for (int px = x0; px <= x1; px++) {
            int x, y;
            gfx_from_native(px, py, &x, &y);
            uint32_t sx = ((uint32_t)(x - dx) * fx) >> 16, sy = ((uint32_t)(y - dy) * fy) >> 16;
            row[px] = src[sy * sw + sx];
        }
    }
}

bool gfx_blit_ppa(const uint16_t *src, int sw, int sh, int dx, int dy, float scale)
{
    if (!s_fb) {
        return false;
    }
    esp_err_t e = display_blit(s_fb, (display_orient_t)s_rot, src, sw, sh, dx, dy, scale);
    if (e != ESP_OK) {
        ESP_LOGE("gfx", "PPA blit failed: %s", esp_err_to_name(e));
        return false;
    }
    return true;
}

/* bg + (fg - bg) * a4 / 15 per channel, all three channels in one 32-bit multiply */
static inline uint16_t blend565(uint16_t bg, uint16_t fg, unsigned a4)
{
    const uint32_t a = (a4 * 32 + 7) / 15;                  /* 0..32 */
    const uint32_t b = (bg | ((uint32_t)bg << 16)) & 0x07E0F81Fu;
    const uint32_t f = (fg | ((uint32_t)fg << 16)) & 0x07E0F81Fu;
    const uint32_t r = ((((f - b) * a) >> 5) + b) & 0x07E0F81Fu;
    return (uint16_t)(r | (r >> 16));
}

/* Anti-aliased glyph (Nordwand Mono, s = FONT_NW_SMIN..SMAX), blended over what is
 * already drawn. Pen at x, top of the 7*s cap box at y (same grid as the 5x7 font). */
static void glyph_aa(int x, int y, int s, uint16_t fg, char ch)
{
    if (ch < FONT_NW_FIRST || ch > FONT_NW_LAST) {
        ch = '?';
    }
    const nw_font_t *f = &nw_fonts[s - FONT_NW_SMIN];
    const nw_glyph_t *g = &f->glyphs[ch - FONT_NW_FIRST];
    if (!g->w) {
        return;
    }
    uint16_t *base;
    int W, H, stride;
    if (s_tgt) {
        base = s_tgt, W = s_tw, H = s_th, stride = s_tw;
    } else if (s_fb) {
        base = s_fb, W = gfx_w(), H = gfx_h(), stride = s_pw;
    } else {
        return;
    }
    const int gx = x + g->xoff, gy = y + g->yoff;
    const int cx0 = gx < 0 ? 0 : gx, cy0 = gy < 0 ? 0 : gy;
    const int cx1 = gx + g->w > W ? W : gx + g->w, cy1 = gy + g->h > H ? H : gy + g->h;
    if (cx0 >= cx1 || cy0 >= cy1) {
        return;
    }
    /* logical -> buffer coordinates: affine for 90-degree rotations, so origin + two steps */
    int ox = 0, oy = 0, sxx = 1, sxy = 0, syx = 0, syy = 1;
    if (!s_tgt) {
        int ax, ay, bx, by;
        map(0, 0, &ox, &oy);
        map(1, 0, &ax, &ay);
        map(0, 1, &bx, &by);
        sxx = ax - ox, sxy = ay - oy, syx = bx - ox, syy = by - oy;
        map(cx0, cy0, &ax, &ay);
        map(cx1 - 1, cy1 - 1, &bx, &by);
        dirty_rows(ay < by ? ay : by, ay < by ? by : ay);
    }
    const uint8_t *bits = f->bitmap + g->offset;
    for (int r = cy0; r < cy1; r++) {
        int i = (r - gy) * g->w + (cx0 - gx);
        for (int c = cx0; c < cx1; c++, i++) {
            const unsigned a = (i & 1) ? bits[i >> 1] & 0x0F : bits[i >> 1] >> 4;
            if (!a) {
                continue;
            }
            uint16_t *p = base + (size_t)(oy + c * sxy + r * syy) * stride + (ox + c * sxx + r * syx);
            *p = a == 15 ? fg : blend565(*p, fg, a);
        }
    }
}

/* 5x7 bitmap font, scaled: fallback for scales outside the anti-aliased set */
static void glyph(int x, int y, int s, uint16_t fg, char ch)
{
    if (s >= FONT_NW_SMIN && s <= FONT_NW_SMAX) {
        glyph_aa(x, y, s, fg, ch);
        return;
    }
    if (ch < FONT5X7_FIRST || ch > FONT5X7_LAST) {
        ch = '?';
    }
    const uint8_t *g = font5x7[ch - FONT5X7_FIRST];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = g[col];
        for (int row = 0; row < 8;) {     /* one rectangle per vertical run of set pixels */
            if (!(bits & (1u << row))) {
                row++;
                continue;
            }
            int end = row;
            while (end < 8 && (bits & (1u << end))) {
                end++;
            }
            gfx_fill_rect(x + col * s, y + row * s, s, (end - row) * s, fg);
            row = end;
        }
    }
}

int gfx_text_n(int x, int y, int s, uint16_t fg, const char *str, int max_chars)
{
    int n = (int)strlen(str);
    bool trunc = max_chars > 0 && n > max_chars;
    int lim = trunc ? max_chars - 1 : n;
    for (int i = 0; i < lim; i++) {
        glyph(x, y, s, fg, str[i]);
        x += 6 * s;
    }
    if (trunc) {
        glyph(x, y, s, fg, '~');
        x += 6 * s;
    }
    return x;
}

int gfx_text(int x, int y, int s, uint16_t fg, const char *str)
{
    return gfx_text_n(x, y, s, fg, str, 0);
}

int gfx_text_width(int s, const char *str)
{
    int n = (int)strlen(str);
    return n ? n * 6 * s - s : 0;
}

void gfx_flush(void)
{
    if (!s_fb || s_dirty_y1 < s_dirty_y0) {
        dirty_clear();
        return;
    }
    /* One contiguous range of whole rows. Landscape UI rows map to portrait
     * columns, so the gain is in portrait (footer 4.2 -> 2.2 ms). Per-row
     * segments for narrow areas were measured slower (8.8 ms: msync overhead). */
    const size_t row = (size_t)s_pw * 2;
    esp_cache_msync((uint8_t *)s_fb + (size_t)s_dirty_y0 * row, (size_t)(s_dirty_y1 - s_dirty_y0 + 1) * row,
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    dirty_clear();
}
