#include <string.h>
#include "gfx.h"
#include "font5x7.h"
#include "esp_cache.h"
#include "sdkconfig.h"

static uint16_t *s_fb;
static int s_pw, s_ph;

void gfx_bind(uint16_t *fb, int phys_w, int phys_h)
{
    s_fb = fb;
    s_pw = phys_w;
    s_ph = phys_h;
}

bool gfx_ready(void)
{
    return s_fb != NULL;
}

static gfx_rot_t s_rot = GFX_ROT_LANDSCAPE;

void gfx_set_rotation(gfx_rot_t r) { s_rot = r; }
gfx_rot_t gfx_rotation(void) { return s_rot; }
int gfx_w(void) { return s_rot == GFX_ROT_LANDSCAPE ? s_ph : s_pw; }
int gfx_h(void) { return s_rot == GFX_ROT_LANDSCAPE ? s_pw : s_ph; }

/*
 * Logical (x right, y down) -> physical portrait pixel (px, py).
 * Verified on hardware 2026-12-03 (UI_ROTATE_180=y):
 *   landscape  px = y,        py = PH-1-x
 *   portrait   px = PW-1-x,   py = PH-1-y   (Tab5 turned 90 deg CCW, content 90 deg CW)
 * UI_ROTATE_180=n flips both by 180 deg.
 */
static inline void map(int x, int y, int *px, int *py)
{
#if CONFIG_UI_ROTATE_180
    if (s_rot == GFX_ROT_LANDSCAPE) { *px = y; *py = s_ph - 1 - x; }
    else                            { *px = s_pw - 1 - x; *py = s_ph - 1 - y; }
#else
    if (s_rot == GFX_ROT_LANDSCAPE) { *px = s_pw - 1 - y; *py = x; }
    else                            { *px = x; *py = y; }
#endif
}

void gfx_from_native(int px, int py, int *x, int *y)
{
#if CONFIG_UI_ROTATE_180
    if (s_rot == GFX_ROT_LANDSCAPE) { *y = px; *x = s_ph - 1 - py; }
    else                            { *x = s_pw - 1 - px; *y = s_ph - 1 - py; }
#else
    if (s_rot == GFX_ROT_LANDSCAPE) { *y = s_pw - 1 - px; *x = py; }
    else                            { *x = px; *y = py; }
#endif
}

void gfx_fill_rect(int x, int y, int w, int h, uint16_t c)
{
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
    for (int py = y0; py <= y1; py++) {
        uint16_t *row = s_fb + (size_t)py * s_pw;
        for (int px = x0; px <= x1; px++) {
            row[px] = c;
        }
    }
}

static void glyph(int x, int y, int s, uint16_t fg, char ch)
{
    if (ch < FONT5X7_FIRST || ch > FONT5X7_LAST) {
        ch = '?';
    }
    const uint8_t *g = font5x7[ch - FONT5X7_FIRST];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = g[col];
        for (int row = 0; row < 8; row++) {
            if (bits & (1u << row)) {
                gfx_fill_rect(x + col * s, y + row * s, s, s, fg);
            }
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
    if (s_fb) {
        esp_cache_msync(s_fb, (size_t)s_pw * s_ph * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    }
}
