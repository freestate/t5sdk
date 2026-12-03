/*
 * Boot Status Screen, touch-friendly.
 *
 * Overview: one large tile per POST group (Core, Board, I2C, IMU, ESP32-C6,
 * Optional, Display) showing the worst status and pass count. Tapping a tile
 * opens a detail view listing every result of that group in large rows; a
 * BACK button (or 60 s without touch) returns to the overview.
 *
 * Landscape 1280x720: 3x3 tiles. Portrait 720x1280: 2x4 tiles.
 * Touch targets are >= ~150 px (about 13 mm on the 5" panel).
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "ui_status.h"
#include "gfx.h"
#include "post_report.h"
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "ui.status";

#define C_BG       RGB565(0x10, 0x14, 0x1C)
#define C_HDR      RGB565(0x1C, 0x2A, 0x44)
#define C_TILE     RGB565(0x22, 0x2A, 0x38)
#define C_TILE_ON  RGB565(0x3A, 0x48, 0x62)
#define C_TEXT     RGB565(0xF0, 0xF0, 0xF0)
#define C_DIM      RGB565(0x9A, 0xA4, 0xB4)
#define C_OK       RGB565(0x2E, 0xB8, 0x5C)
#define C_WARN     RGB565(0xF2, 0xB1, 0x1F)
#define C_FAIL     RGB565(0xE5, 0x3E, 0x3E)
#define C_NF       RGB565(0x5A, 0x64, 0x74)
#define C_BLACK    RGB565(0, 0, 0)

#define MAX_GROUPS        10
#define MAX_PER_GROUP     POST_MAX_RESULTS
#define DETAIL_TIMEOUT_US (60LL * 1000 * 1000)
#define TARGET_NONE       (-1)
#define TARGET_BACK       (-2)

/* ---- grouping ------------------------------------------------------------ */

typedef struct {
    char name[12];
    int idx[MAX_PER_GROUP];
    int n, n_ok;
    post_status_t worst;   /* FAIL > WARN > OK; NOT_FITTED/SKIPPED count as OK */
} group_t;

static int rank(post_status_t s)
{
    return s == POST_FAIL ? 2 : s == POST_WARN ? 1 : 0;
}

static int build_groups(group_t *g)
{
    int ng = 0;
    post_result_t r;
    for (int i = 0; post_get(i, &r) == 0; i++) {
        int k = 0;
        while (k < ng && strcmp(g[k].name, r.group) != 0) {
            k++;
        }
        if (k == ng) {
            if (ng == MAX_GROUPS) {
                continue;
            }
            memset(&g[k], 0, sizeof(g[k]));
            strlcpy(g[k].name, r.group, sizeof(g[k].name));
            g[k].worst = POST_OK;
            ng++;
        }
        g[k].idx[g[k].n++] = i;
        if (rank(r.status) == 0) {
            g[k].n_ok++;
        }
        if (rank(r.status) > rank(g[k].worst)) {
            g[k].worst = r.status;
        }
    }
    return ng;
}

/* ---- view state ---------------------------------------------------------- */

typedef struct { int x, y, w, h; } rect_t;

static struct {
    int detail;               /* -1 = overview, else group index */
    int pressed;              /* highlighted target while the finger is down */
    int64_t last_touch_us;
    rect_t tiles[MAX_GROUPS];
    int ntiles;
    rect_t back;
} s_ui = { .detail = -1, .pressed = TARGET_NONE };

/* ---- drawing helpers ----------------------------------------------------- */

static uint16_t status_color(post_status_t s)
{
    switch (s) {
    case POST_OK:   return C_OK;
    case POST_WARN: return C_WARN;
    case POST_FAIL: return C_FAIL;
    default:        return C_NF;
    }
}

static const char *status_short(post_status_t s)
{
    switch (s) {
    case POST_OK:         return "OK";
    case POST_WARN:       return "WARN";
    case POST_FAIL:       return "FAIL";
    case POST_NOT_FITTED: return "N/F";
    case POST_SKIPPED:    return "SKIP";
    }
    return "?";
}

static void badge(int x, int y, int w, int h, int s, uint16_t bg, uint16_t fg, const char *txt)
{
    gfx_fill_rect(x, y, w, h, bg);
    int tw = gfx_text_width(s, txt);
    gfx_text(x + (w - tw) / 2, y + (h - 7 * s) / 2, s, fg, txt);
}

static void frame(int x, int y, int w, int h, int t, uint16_t c)
{
    gfx_fill_rect(x, y, w, t, c);
    gfx_fill_rect(x, y + h - t, w, t, c);
    gfx_fill_rect(x, y, t, h, c);
    gfx_fill_rect(x + w - t, y, t, h, c);
}

static bool portrait(void)
{
    return gfx_rotation() == GFX_ROT_PORTRAIT_CW;
}

static int hdr_h(void)  { return portrait() ? 140 : 110; }
static int foot_y(void) { return gfx_h() - (portrait() ? 100 : 56); }

static void draw_footer(void)
{
    const int W = gfx_w(), H = gfx_h(), fy = foot_y();
    gfx_fill_rect(0, fy, W, H - fy, C_HDR);
    uint32_t sec = (uint32_t)(esp_timer_get_time() / 1000000);
    char buf[96];
    snprintf(buf, sizeof(buf), "Uptime %02lu:%02lu:%02lu", (unsigned long)(sec / 3600),
             (unsigned long)(sec / 60 % 60), (unsigned long)(sec % 60));
    gfx_text(24, fy + 16, 3, C_TEXT, buf);

    int ok, warn, fail, nf;
    post_tally(&ok, &warn, &fail, &nf);
    int x = portrait() ? 24 : 620;
    int y = portrait() ? fy + 58 : fy + 16;
    snprintf(buf, sizeof(buf), "OK %d", ok);
    x = gfx_text(x, y, 3, C_OK, buf) + 36;
    snprintf(buf, sizeof(buf), "WARN %d", warn);
    x = gfx_text(x, y, 3, C_WARN, buf) + 36;
    snprintf(buf, sizeof(buf), "FAIL %d", fail);
    x = gfx_text(x, y, 3, C_FAIL, buf) + 36;
    snprintf(buf, sizeof(buf), "N/F %d", nf);
    gfx_text(x, y, 3, C_DIM, buf);
}

static void draw_overall_badge(void)
{
    const int W = gfx_w();
    int bw = portrait() ? 196 : 250, bh = portrait() ? 66 : 76, bs = portrait() ? 5 : 6;
    post_status_t o = post_overall();
    badge(W - 24 - bw, (hdr_h() - bh) / 2 - (portrait() ? 18 : 0), bw, bh, bs, status_color(o), C_BLACK,
          o == POST_OK ? "PASS" : o == POST_WARN ? "WARN" : "FAIL");
}

/* ---- overview ------------------------------------------------------------ */

static void draw_overview(const group_t *g, int ng)
{
    const int W = gfx_w();
    const bool P = portrait();

    gfx_fill_rect(0, 0, W, hdr_h(), C_HDR);
    gfx_text(24, 18, P ? 3 : 4, C_TEXT, "TM5OS POWER-ON SELF-TEST");
    const esp_app_desc_t *app = esp_app_get_description();
    char info[96];
    snprintf(info, sizeof(info), "IDF %s | %s %s", esp_get_idf_version(), app->project_name, app->version);
    gfx_text_n(24, P ? 96 : 70, 2, C_DIM, info, (W - 48 - (P ? 0 : 280)) / 12);
    draw_overall_badge();

    const int cols = P ? 2 : 3, gap = 16;
    const int rows = (ng + cols - 1) / cols < (P ? 4 : 3) ? (P ? 4 : 3) : (ng + cols - 1) / cols;
    const int top = hdr_h() + gap, bottom = foot_y() - gap;
    const int tw = (W - gap * (cols + 1)) / cols;
    const int th = (bottom - top - gap * (rows - 1)) / rows;
    const int title_s = P ? 3 : 4;

    s_ui.ntiles = ng;
    for (int k = 0; k < ng; k++) {
        int x = gap + (k % cols) * (tw + gap), y = top + (k / cols) * (th + gap);
        s_ui.tiles[k] = (rect_t){ x, y, tw, th };
        bool on = s_ui.pressed == k;
        uint16_t sc = status_color(g[k].worst);
        gfx_fill_rect(x, y, tw, th, on ? C_TILE_ON : C_TILE);
        gfx_fill_rect(x, y, 14, th, sc);                 /* status stripe */
        if (on) {
            frame(x, y, tw, th, 4, C_TEXT);
        }

        /* title + status word */
        gfx_text_n(x + 34, y + 20, title_s, C_TEXT, g[k].name, (tw - 34 - 110) / (6 * title_s));
        const char *st = status_short(g[k].worst);
        gfx_text(x + tw - 20 - gfx_text_width(title_s, st), y + 20, title_s, sc, st);

        /* pass count */
        char line[64];
        snprintf(line, sizeof(line), "%d/%d OK", g[k].n_ok, g[k].n);
        gfx_text(x + 34, y + 20 + 7 * title_s + 22, 3, C_DIM, line);

        /* notable items: first non-OK result, or "all passed" */
        const char *note = "all passed";
        char nb[48];
        post_result_t r;
        for (int i = 0; i < g[k].n; i++) {
            if (post_get(g[k].idx[i], &r) == 0 && r.status != POST_OK) {
                snprintf(nb, sizeof(nb), "%s: %s", r.name, status_short(r.status));
                note = nb;
                break;
            }
        }
        if (th > 130) {
            gfx_text_n(x + 34, y + th - 40, 2, C_DIM, note, (tw - 50) / 12);
        }
    }
}

/* ---- detail -------------------------------------------------------------- */

static void draw_detail(const group_t *g)
{
    const int W = gfx_w();
    const bool P = portrait();
    const int hh = hdr_h();

    gfx_fill_rect(0, 0, W, hh, C_HDR);
    /* BACK button: full header height, wide */
    int bw = P ? 200 : 240;
    s_ui.back = (rect_t){ 0, 0, bw, hh };
    gfx_fill_rect(0, 0, bw, hh, s_ui.pressed == TARGET_BACK ? C_TILE_ON : C_TILE);
    gfx_text(28, (hh - 28) / 2, 4, C_TEXT, "< BACK");

    gfx_text_n(bw + 28, (hh - 28) / 2, 4, C_TEXT, g->name, (W - bw - 300) / 24);
    const char *st = status_short(g->worst);
    badge(W - 24 - 170, (hh - 70) / 2, 170, 70, 5, status_color(g->worst), C_BLACK, st);

    /* rows */
    const int gap = 12, top = hh + gap, bottom = foot_y() - gap;
    const int cols = (!P && g->n > 5) ? 2 : 1;
    const int per_col = (g->n + cols - 1) / cols;
    int row_h = per_col ? (bottom - top) / per_col : 110;
    if (row_h > 120) {
        row_h = 120;
    }
    const int cw = (W - gap * (cols + 1)) / cols;
    const bool big = row_h >= 80;
    post_result_t r;
    for (int i = 0; i < g->n; i++) {
        if (post_get(g->idx[i], &r) != 0) {
            continue;
        }
        int x = gap + (i / per_col) * (cw + gap), y = top + (i % per_col) * row_h;
        gfx_fill_rect(x, y, cw, row_h - 8, C_TILE);
        badge(x, y, 120, row_h - 8, big ? 3 : 2, status_color(r.status), C_BLACK, status_short(r.status));
        int tx = x + 136, chars3 = (cw - 150) / 18, chars2 = (cw - 150) / 12;
        if (big) {
            gfx_text_n(tx, y + 12, 3, C_TEXT, r.name, chars3);
            gfx_text_n(tx, y + 12 + 21 + 12, 2, C_DIM, r.detail, chars2);
        } else {
            gfx_text_n(tx, y + 6, 2, C_TEXT, r.name, chars2);
            gfx_text_n(tx, y + 6 + 22, 2, C_DIM, r.detail, chars2);
        }
    }
}

/* ---- public API ---------------------------------------------------------- */

void ui_status_render(void)
{
    if (!gfx_ready()) {
        return;
    }
    static group_t g[MAX_GROUPS];   /* large: keep off the stack */
    int ng = build_groups(g);
    if (s_ui.detail >= ng) {
        s_ui.detail = -1;
    }
    gfx_fill_rect(0, 0, gfx_w(), gfx_h(), C_BG);
    s_ui.ntiles = 0;
    s_ui.back = (rect_t){ 0 };
    if (s_ui.detail < 0) {
        draw_overview(g, ng);
    } else {
        draw_detail(&g[s_ui.detail]);
    }
    draw_footer();
    gfx_flush();
}

void ui_status_set_portrait(bool p)
{
    gfx_rot_t r = p ? GFX_ROT_PORTRAIT_CW : GFX_ROT_LANDSCAPE;
    if (r != gfx_rotation()) {
        gfx_set_rotation(r);
        s_ui.pressed = TARGET_NONE;
        ui_status_render();
    }
}

static bool in(const rect_t *r, int x, int y)
{
    return r->w > 0 && x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static int hit(int x, int y)
{
    if (s_ui.detail < 0) {
        for (int k = 0; k < s_ui.ntiles; k++) {
            if (in(&s_ui.tiles[k], x, y)) {
                return k;
            }
        }
        return TARGET_NONE;
    }
    return in(&s_ui.back, x, y) ? TARGET_BACK : TARGET_NONE;
}

void ui_status_touch(bool pressed, int nx, int ny)
{
    if (!gfx_ready()) {
        return;
    }
    if (pressed) {
        s_ui.last_touch_us = esp_timer_get_time();
        int x, y;
        gfx_from_native(nx, ny, &x, &y);
        int t = hit(x, y);
        if (t != s_ui.pressed) {          /* press feedback / slid off the target */
            s_ui.pressed = t;
            ui_status_render();
        }
        return;
    }
    /* release: act on the target that was highlighted */
    int t = s_ui.pressed;
    if (t == TARGET_NONE) {
        return;
    }
    s_ui.pressed = TARGET_NONE;
    if (t == TARGET_BACK) {
        ESP_LOGI(TAG, "back to overview");
        s_ui.detail = -1;
    } else if (t >= 0) {
        ESP_LOGI(TAG, "open group #%d", t);
        s_ui.detail = t;
    }
    ui_status_render();
}

void ui_status_tick(void)
{
    if (!gfx_ready()) {
        return;
    }
    if (s_ui.detail >= 0 && s_ui.pressed == TARGET_NONE &&
        esp_timer_get_time() - s_ui.last_touch_us > DETAIL_TIMEOUT_US) {
        s_ui.detail = -1;          /* idle: back to the overview */
        ui_status_render();
        return;
    }
    draw_footer();
    gfx_flush();
}
