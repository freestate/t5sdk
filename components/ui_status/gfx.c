#include <stdint.h>
#include <string.h>
#include "gfx.h"
#include "font5x7.h"
#include "esp_cache.h"
#include "esp_log.h"
#include "driver/ppa.h"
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
    static ppa_client_handle_t client;
    if (!s_fb) {
        return false;
    }
    if (!client) {
        ppa_client_config_t cc = { .oper_type = PPA_OPERATION_SRM };
        if (ppa_register_client(&cc, &client) != ESP_OK) {
            ESP_LOGE("gfx", "PPA SRM client unavailable");
            return false;
        }
    }
    const int dw = (int)(sw * scale), dh = (int)(sh * scale);
    /* physical top-left of the target block + rotation (PPA rotates counter-clockwise) */
    int ox, oy;
    ppa_srm_rotation_angle_t rot;
#if CONFIG_UI_ROTATE_180
    if (s_rot == GFX_ROT_LANDSCAPE) { rot = PPA_SRM_ROTATION_ANGLE_90;  ox = dy;               oy = s_ph - dx - dw; }
    else                            { rot = PPA_SRM_ROTATION_ANGLE_180; ox = s_pw - dx - dw;   oy = s_ph - dy - dh; }
#else
    if (s_rot == GFX_ROT_LANDSCAPE) { rot = PPA_SRM_ROTATION_ANGLE_270; ox = s_pw - dy - dh;   oy = dx; }
    else                            { rot = PPA_SRM_ROTATION_ANGLE_0;   ox = dx;               oy = dy; }
#endif
    ppa_srm_oper_config_t op = {
        .in = { .buffer = src, .pic_w = sw, .pic_h = sh, .block_w = sw, .block_h = sh,
                .srm_cm = PPA_SRM_COLOR_MODE_RGB565 },
        .out = { .buffer = s_fb, .buffer_size = (uint32_t)s_pw * s_ph * 2, .pic_w = s_pw, .pic_h = s_ph,
                 .block_offset_x = ox, .block_offset_y = oy, .srm_cm = PPA_SRM_COLOR_MODE_RGB565 },
        .rotation_angle = rot,
        .scale_x = scale,
        .scale_y = scale,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    esp_err_t e = ppa_do_scale_rotate_mirror(client, &op);
    if (e != ESP_OK) {
        ESP_LOGE("gfx", "PPA SRM failed: %s", esp_err_to_name(e));
        return false;
    }
    return true;
}

static void glyph(int x, int y, int s, uint16_t fg, char ch)
{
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
