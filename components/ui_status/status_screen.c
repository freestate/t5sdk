/*
 * Touch-friendly POST inspector, three levels:
 *
 *   Overview : one tile per group (Core, Board, Display, IMU, Audio, Camera,
 *              ESP32-C6, Removable) with worst status and item count
 *   Group    : one large tile per item (e.g. Core > SoC / Flash / PSRAM)
 *   Item     : header "Group > Item" + status, summary line, fact table
 *              (label above value; checked facts carry their own badge)
 *
 * BACK goes up one level; 60 s without touch returns to the overview.
 * Landscape 1280x720 and portrait 720x1280 share the same code.
 */
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "ui_status.h"
#include "gfx.h"
#include "post_report.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "ui.status";

#define C_BG       RGB565(0x10, 0x14, 0x1C)
#define C_HDR      RGB565(0x1C, 0x2A, 0x44)
#define C_TILE     RGB565(0x22, 0x2A, 0x38)
#define C_TILE_ON  RGB565(0x3A, 0x48, 0x62)
#define C_ROW      RGB565(0x1A, 0x20, 0x2C)
#define C_TEXT     RGB565(0xF0, 0xF0, 0xF0)
#define C_DIM      RGB565(0x9A, 0xA4, 0xB4)
#define C_OK       RGB565(0x2E, 0xB8, 0x5C)
#define C_WARN     RGB565(0xF2, 0xB1, 0x1F)
#define C_FAIL     RGB565(0xE5, 0x3E, 0x3E)
#define C_NF       RGB565(0x5A, 0x64, 0x74)
#define C_BLACK    RGB565(0, 0, 0)

#define MAX_GROUPS        10
#define MAX_TILES         POST_MAX_ITEMS
#define IDLE_TIMEOUT_US   (60LL * 1000 * 1000)
#define TARGET_NONE       (-1)
#define TARGET_BACK       (-2)

/* Fixed tile order; unknown groups are appended in order of appearance. */
static const char *const k_group_order[] = {
    "Core", "Board", "Display", "IMU", "Audio", "Camera", "ESP32-C6", "Removable",
};

/* ---- grouping ------------------------------------------------------------ */

typedef struct {
    char name[12];
    int items[POST_MAX_ITEMS];   /* registry indices */
    int n, n_ok;
    post_status_t worst;
} group_t;

static group_t s_groups[MAX_GROUPS];
static int s_ngroups;
static post_item_t s_item;       /* scratch snapshot (1.4 KB, keep off the stack) */

static void build_groups(void)
{
    s_ngroups = 0;
    for (size_t k = 0; k < sizeof(k_group_order) / sizeof(k_group_order[0]); k++) {
        memset(&s_groups[s_ngroups], 0, sizeof(group_t));
        strlcpy(s_groups[s_ngroups].name, k_group_order[k], sizeof(s_groups[0].name));
        s_ngroups++;
    }
    for (int i = 0; post_get(i, &s_item) == 0; i++) {
        int g = 0;
        while (g < s_ngroups && strcmp(s_groups[g].name, s_item.group)) {
            g++;
        }
        if (g == s_ngroups) {
            if (s_ngroups == MAX_GROUPS) {
                continue;
            }
            memset(&s_groups[g], 0, sizeof(group_t));
            strlcpy(s_groups[g].name, s_item.group, sizeof(s_groups[0].name));
            s_ngroups++;
        }
        group_t *gr = &s_groups[g];
        gr->items[gr->n++] = i;
        if (post_status_rank(s_item.status) == 0) {
            gr->n_ok++;
        }
        if (post_status_rank(s_item.status) > post_status_rank(gr->worst) || gr->n == 1) {
            gr->worst = s_item.status;
        }
    }
    /* drop empty groups (e.g. Camera missing entirely) */
    int w = 0;
    for (int g = 0; g < s_ngroups; g++) {
        if (s_groups[g].n) {
            if (w != g) {
                s_groups[w] = s_groups[g];
            }
            w++;
        }
    }
    s_ngroups = w;
}

/* ---- view state ---------------------------------------------------------- */

typedef enum { VIEW_OVERVIEW, VIEW_GROUP, VIEW_ITEM } view_t;
typedef struct { int x, y, w, h; } rect_t;

static struct {
    view_t view;
    char group[12];           /* VIEW_GROUP / VIEW_ITEM */
    int item;                 /* VIEW_ITEM: registry index */
    int pressed;              /* highlighted target while the finger is down */
    int64_t last_touch_us;
    rect_t tiles[MAX_TILES];
    int tile_ref[MAX_TILES];  /* group index (overview) or registry index (group view) */
    int ntiles;
    rect_t back;
} s_ui = { .view = VIEW_OVERVIEW, .pressed = TARGET_NONE };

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

static bool portrait(void) { return gfx_rotation() == GFX_ROT_PORTRAIT_CW; }
static int hdr_h(void)
{
    if (s_ui.view == VIEW_OVERVIEW) {
        return 84;                           /* one title line, no info line */
    }
    return portrait() ? 140 : 110;           /* room for a fingertip-sized BACK button */
}

/* status badge exactly as tall as a title line of scale ts (+ padding) */
static void title_badge(int right_x, int hh, int ts, post_status_t st, const char *txt)
{
    int bh = 7 * ts + 16;
    int bw = gfx_text_width(ts, txt) + 32;
    badge(right_x - bw, (hh - bh) / 2, bw, bh, ts, status_color(st), C_BLACK, txt);
}
static int foot_y(void)    { return gfx_h() - (portrait() ? 100 : 56); }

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

/* header for group / item views: BACK button, title, status badge */
static void draw_sub_header(const char *title, post_status_t st)
{
    const int W = gfx_w(), hh = hdr_h();
    gfx_fill_rect(0, 0, W, hh, C_HDR);
    int bw = portrait() ? 200 : 240;
    s_ui.back = (rect_t){ 0, 0, bw, hh };
    gfx_fill_rect(0, 0, bw, hh, s_ui.pressed == TARGET_BACK ? C_TILE_ON : C_TILE);
    gfx_text(28, (hh - 28) / 2, 4, C_TEXT, "< BACK");
    int ts = portrait() ? 3 : 4;
    gfx_text_n(bw + 24, (hh - 7 * ts) / 2, ts, C_TEXT, title, (W - bw - 24 - 150) / (6 * ts));
    title_badge(W - 20, hh, ts, st, status_short(st));
}

/* generic large tile: status stripe, title + status word, two text lines */
static void draw_tile(int slot, int ref, int x, int y, int w, int h, const char *title,
                      post_status_t st, const char *line1, const char *line2)
{
    s_ui.tiles[slot] = (rect_t){ x, y, w, h };
    s_ui.tile_ref[slot] = ref;
    bool on = s_ui.pressed == slot;
    uint16_t sc = status_color(st);
    gfx_fill_rect(x, y, w, h, on ? C_TILE_ON : C_TILE);
    gfx_fill_rect(x, y, 14, h, sc);
    if (on) {
        frame(x, y, w, h, 4, C_TEXT);
    }
    const int ts = (portrait() && w < 400) ? 3 : 4;
    const char *sw = status_short(st);
    gfx_text_n(x + 34, y + 20, ts, C_TEXT, title, (w - 34 - 30 - gfx_text_width(ts, sw)) / (6 * ts));
    gfx_text(x + w - 20 - gfx_text_width(ts, sw), y + 20, ts, sc, sw);
    int ly = y + 20 + 7 * ts + 20;
    if (line1 && ly + 21 < y + h) {
        gfx_text_n(x + 34, ly, 3, C_DIM, line1, (w - 50) / 18);
    }
    if (line2 && h > 140) {
        gfx_text_n(x + 34, y + h - 40, 2, C_DIM, line2, (w - 50) / 12);
    }
}

/* grid geometry for n tiles in the content area */
static void tile_grid(int n, int *cols, int *rows)
{
    if (portrait()) {
        *cols = n <= 4 ? 1 : 2;
    } else {
        *cols = n <= 3 ? n : n == 4 ? 2 : 3;
    }
    if (*cols < 1) {
        *cols = 1;
    }
    *rows = (n + *cols - 1) / *cols;
}

/* ---- level 1: overview --------------------------------------------------- */

static void draw_overview(void)
{
    const int W = gfx_w();
    const bool P = portrait();
    const int hh = hdr_h(), ts = P ? 3 : 4;
    gfx_fill_rect(0, 0, W, hh, C_HDR);
    gfx_text(24, (hh - 7 * ts) / 2, ts, C_TEXT, "TM5OS POWER-ON SELF-TEST");
    post_status_t o = post_overall();
    title_badge(W - 24, hh, ts, o, o == POST_OK ? "PASS" : o == POST_WARN ? "WARN" : "FAIL");

    const int cols = P ? 2 : 3, gap = 16;
    int rows = (s_ngroups + cols - 1) / cols;
    if (rows < (P ? 4 : 3)) {
        rows = P ? 4 : 3;
    }
    const int top = hdr_h() + gap, bottom = foot_y() - gap;
    const int tw = (W - gap * (cols + 1)) / cols, th = (bottom - top - gap * (rows - 1)) / rows;

    s_ui.ntiles = s_ngroups;
    for (int k = 0; k < s_ngroups; k++) {
        const group_t *g = &s_groups[k];
        char l1[32], l2[48] = "all passed";
        snprintf(l1, sizeof(l1), "%d/%d OK", g->n_ok, g->n);
        for (int i = 0; i < g->n; i++) {
            if (post_get(g->items[i], &s_item) == 0 && s_item.status != POST_OK) {
                snprintf(l2, sizeof(l2), "%s: %s", s_item.name, status_short(s_item.status));
                break;
            }
        }
        draw_tile(k, k, gap + (k % cols) * (tw + gap), top + (k / cols) * (th + gap), tw, th,
                  g->name, g->worst, l1, l2);
    }
}

/* ---- level 2: group ------------------------------------------------------ */

static void draw_group(const group_t *g)
{
    const int W = gfx_w();
    draw_sub_header(g->name, g->worst);

    int cols, rows;
    tile_grid(g->n, &cols, &rows);
    const int gap = 16, top = hdr_h() + gap, bottom = foot_y() - gap;
    const int tw = (W - gap * (cols + 1)) / cols;
    int th = (bottom - top - gap * (rows - 1)) / rows;
    if (th > 300) {
        th = 300;
    }

    s_ui.ntiles = g->n;
    for (int k = 0; k < g->n; k++) {
        if (post_get(g->items[k], &s_item) != 0) {
            continue;
        }
        int nchk = 0, nchk_ok = 0;
        for (int f = 0; f < s_item.nfacts; f++) {
            if (s_item.facts[f].status != POST_NO_STATUS) {
                nchk++;
                nchk_ok += post_status_rank((post_status_t)s_item.facts[f].status) == 0;
            }
        }
        char l2[48];
        snprintf(l2, sizeof(l2), "%d checks, %d OK  |  %d facts  >", nchk, nchk_ok, s_item.nfacts);
        draw_tile(k, g->items[k], gap + (k % cols) * (tw + gap), top + (k / cols) * (th + gap), tw, th,
                  s_item.name, s_item.status, s_item.summary[0] ? s_item.summary : NULL, l2);
    }
}

/* ---- level 3: item ------------------------------------------------------- */

static void draw_item(void)
{
    const int W = gfx_w();
    if (post_get(s_ui.item, &s_item) != 0) {
        s_ui.view = VIEW_OVERVIEW;
        return;
    }
    char title[48];
    snprintf(title, sizeof(title), "%s > %s", s_item.group, s_item.name);
    draw_sub_header(title, s_item.status);
    s_ui.ntiles = 0;

    /* summary line */
    const int gap = 12;
    int y0 = hdr_h() + gap;
    if (s_item.summary[0]) {
        gfx_text_n(24, y0 + 4, 3, C_TEXT, s_item.summary, (W - 48) / 18);
        y0 += 21 + 20;
    }

    /* fact table: label (small, dim) above value (large) */
    const int n = s_item.nfacts;
    if (n == 0) {
        gfx_text(24, y0 + 20, 3, C_DIM, "no details recorded");
        return;
    }
    const int avail = foot_y() - gap - y0;
    int rows_fit = avail / 56;                 /* comfortable row height */
    int cols = (n + rows_fit - 1) / rows_fit;
    int max_cols = portrait() ? 2 : 3;
    if (cols > max_cols) {
        cols = max_cols;
    }
    if (cols < 1) {
        cols = 1;
    }
    const int per_col = (n + cols - 1) / cols;
    int row_h = avail / per_col;
    if (row_h > 76) {
        row_h = 76;
    }
    const int cw = (W - gap * (cols + 1)) / cols;
    const int badge_w = 84;

    for (int f = 0; f < n; f++) {
        const post_fact_t *fa = &s_item.facts[f];
        int x = gap + (f / per_col) * (cw + gap), y = y0 + (f % per_col) * row_h;
        gfx_fill_rect(x, y, cw, row_h - 6, C_ROW);
        bool chk = fa->status != POST_NO_STATUS;
        int text_w = cw - 24 - (chk ? badge_w + 12 : 0);
        if (chk) {
            badge(x + cw - badge_w - 6, y + 6, badge_w, row_h - 18, 2,
                  status_color((post_status_t)fa->status), C_BLACK, status_short((post_status_t)fa->status));
        }
        /* label + value stacked if there is room, otherwise on one line */
        if (row_h >= 50) {
            gfx_text_n(x + 12, y + 6, 2, C_DIM, fa->label, text_w / 12);
            int vs = (row_h >= 64 && (int)strlen(fa->value) * 18 <= text_w) ? 3 : 2;
            gfx_text_n(x + 12, y + 6 + 14 + 8, vs, C_TEXT, fa->value, text_w / (6 * vs));
        } else {
            int lw = text_w * 2 / 5;
            gfx_text_n(x + 12, y + (row_h - 6 - 14) / 2, 2, C_DIM, fa->label, lw / 12);
            gfx_text_n(x + 12 + lw, y + (row_h - 6 - 14) / 2, 2, C_TEXT, fa->value, (text_w - lw) / 12);
        }
    }
}

/* ---- public API ---------------------------------------------------------- */

static int group_index(const char *name)
{
    for (int g = 0; g < s_ngroups; g++) {
        if (!strcmp(s_groups[g].name, name)) {
            return g;
        }
    }
    return -1;
}

void ui_status_render(void)
{
    if (!gfx_ready()) {
        return;
    }
    build_groups();
    gfx_fill_rect(0, 0, gfx_w(), gfx_h(), C_BG);
    s_ui.ntiles = 0;
    s_ui.back = (rect_t){ 0 };

    int g = s_ui.view == VIEW_OVERVIEW ? -1 : group_index(s_ui.group);
    if (s_ui.view != VIEW_OVERVIEW && g < 0) {
        s_ui.view = VIEW_OVERVIEW;
    }
    switch (s_ui.view) {
    case VIEW_OVERVIEW: draw_overview(); break;
    case VIEW_GROUP:    draw_group(&s_groups[g]); break;
    case VIEW_ITEM:     draw_item(); break;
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
    if (s_ui.view != VIEW_OVERVIEW && in(&s_ui.back, x, y)) {
        return TARGET_BACK;
    }
    for (int k = 0; k < s_ui.ntiles; k++) {
        if (in(&s_ui.tiles[k], x, y)) {
            return k;
        }
    }
    return TARGET_NONE;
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
    int t = s_ui.pressed;                 /* release: act on the highlighted target */
    if (t == TARGET_NONE) {
        return;
    }
    s_ui.pressed = TARGET_NONE;
    if (t == TARGET_BACK) {
        s_ui.view = s_ui.view == VIEW_ITEM ? VIEW_GROUP : VIEW_OVERVIEW;
    } else if (s_ui.view == VIEW_OVERVIEW) {
        strlcpy(s_ui.group, s_groups[s_ui.tile_ref[t]].name, sizeof(s_ui.group));
        s_ui.view = VIEW_GROUP;
    } else if (s_ui.view == VIEW_GROUP) {
        s_ui.item = s_ui.tile_ref[t];
        s_ui.view = VIEW_ITEM;
    }
    ESP_LOGI(TAG, "view: %s (item %d)", s_ui.view == VIEW_OVERVIEW ? "overview" : s_ui.group,
             s_ui.view == VIEW_ITEM ? s_ui.item : -1);
    ui_status_render();
}

void ui_status_tick(void)
{
    if (!gfx_ready()) {
        return;
    }
    if (s_ui.view != VIEW_OVERVIEW && s_ui.pressed == TARGET_NONE &&
        esp_timer_get_time() - s_ui.last_touch_us > IDLE_TIMEOUT_US) {
        s_ui.view = VIEW_OVERVIEW;        /* idle: back to the overview */
        ui_status_render();
        return;
    }
    draw_footer();
    gfx_flush();
}

int ui_status_current_item(void)
{
    return s_ui.view == VIEW_ITEM ? s_ui.item : -1;
}
