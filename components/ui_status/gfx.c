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

/*
 * Logical landscape (x right, y down) -> physical portrait pixel.
 * 90 deg: px = (PW-1) - y, py = x.   270 deg: px = y, py = (PH-1) - x.
 */
static inline uint16_t *pix_row(int x)
{
#if CONFIG_UI_ROTATE_180
    return s_fb + (size_t)(s_ph - 1 - x) * s_pw;
#else
    return s_fb + (size_t)x * s_pw;
#endif
}

static inline int pix_col(int y)
{
#if CONFIG_UI_ROTATE_180
    return y;
#else
    return s_pw - 1 - y;
#endif
}

void gfx_fill_rect(int x, int y, int w, int h, uint16_t c)
{
    if (!s_fb) {
        return;
    }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > GFX_W) { w = GFX_W - x; }
    if (y + h > GFX_H) { h = GFX_H - y; }
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int lx = x; lx < x + w; lx++) {
        uint16_t *row = pix_row(lx);
        int a = pix_col(y), b = pix_col(y + h - 1);
        int lo = a < b ? a : b, hi = a < b ? b : a;
        for (int p = lo; p <= hi; p++) {
            row[p] = c;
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
