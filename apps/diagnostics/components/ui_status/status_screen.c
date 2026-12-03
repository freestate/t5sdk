/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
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
#include "display.h"
#include "esp_check.h"
#include "gfx.h"
#include "ui_internal.h"
#include "post_report.h"
#include "post_ui.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_cache.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "ui.status";

/* colours: see ui_internal.h */

#define MAX_GROUPS        10
#define MAX_TILES         POST_MAX_ITEMS
#define IDLE_TIMEOUT_US   (60LL * 1000 * 1000)
#define TARGET_NONE       (-1)
#define TARGET_BACK       (-2)
#define TARGET_SLIDER     (-3)
#define TARGET_ACTION(k)  (-10 - (k))
#define IS_ACTION(t)      ((t) <= -10 && (t) > -10 - POST_MAX_ACTIONS)

/* Fixed tile order; unknown groups are appended in order of appearance. */
static const char *const k_group_order[] = {
    "Core", "Board", "Display", "IMU", "Audio", "Camera", "ESP32-C6", "Removable",
};

static volatile bool s_excl;
static void live_touch(bool pressed, int nx, int ny);

/* All drawing entry points hold this lock: the UI is drawn from the main loop
 * AND from action tasks (e.g. camera live view ending), and with double
 * buffering a concurrent partial update could otherwise hit the hidden buffer. */
static SemaphoreHandle_t s_draw_mtx;
void ui_draw_lock(void)
{
    if (s_draw_mtx) {                 /* NULL only before ui_display_init(): nothing can draw yet */
        xSemaphoreTakeRecursive(s_draw_mtx, portMAX_DELAY);
    }
}
void ui_draw_unlock(void)
{
    if (s_draw_mtx) {
        xSemaphoreGiveRecursive(s_draw_mtx);
    }
}

esp_err_t ui_display_init(void)
{
    if (!s_draw_mtx) {                /* created once, before any drawing entry point can run */
        s_draw_mtx = xSemaphoreCreateRecursiveMutex();
        ESP_RETURN_ON_FALSE(s_draw_mtx, ESP_ERR_NO_MEM, TAG, "draw lock");
    }
    ESP_RETURN_ON_ERROR(display_init(), TAG, "display");
    const display_info_t *d = display_info();
    gfx_bind(d->fb[0], d->fb[1], d->width, d->height, display_flip);

    /* tests reach the screen only through post_ui.h */
    static const post_ui_t k_ui = {
        .choose = ui_status_choose,
        .input = ui_status_input,
        .exclusive = ui_status_exclusive,
        .show_frame = ui_status_show_frame,
        .buttons = ui_status_live_buttons,
        .button_poll = ui_status_live_button_poll,
        .key_scale = ui_status_key_scale,
        .set_key_scale = ui_status_set_key_scale,
    };
    post_ui_register(&k_ui);
    return ESP_OK;
}     /* a test owns the screen (e.g. camera live view) */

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
static post_header_t s_hdr;      /* light snapshot for overview / group tiles */

static void build_groups(void)
{
    s_ngroups = 0;
    for (size_t k = 0; k < sizeof(k_group_order) / sizeof(k_group_order[0]); k++) {
        memset(&s_groups[s_ngroups], 0, sizeof(group_t));
        strlcpy(s_groups[s_ngroups].name, k_group_order[k], sizeof(s_groups[0].name));
        s_ngroups++;
    }
    for (int i = 0; post_get_header(i, &s_hdr) == 0; i++) {
        int g = 0;
        while (g < s_ngroups && strcmp(s_groups[g].name, s_hdr.group)) {
            g++;
        }
        if (g == s_ngroups) {
            if (s_ngroups == MAX_GROUPS) {
                continue;
            }
            memset(&s_groups[g], 0, sizeof(group_t));
            strlcpy(s_groups[g].name, s_hdr.group, sizeof(s_groups[0].name));
            s_ngroups++;
        }
        group_t *gr = &s_groups[g];
        gr->items[gr->n++] = i;
        if (post_status_rank(s_hdr.status) == 0) {
            gr->n_ok++;
        }
        if (post_status_rank(s_hdr.status) > post_status_rank(gr->worst) || gr->n == 1) {
            gr->worst = s_hdr.status;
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
    rect_t actions[POST_MAX_ACTIONS];
    int nactions;
    rect_t slider;            /* whole slider row (touch area); w = 0: none */
    int track_x, track_w;     /* the bar inside it */
    int drawn_busy_item, drawn_busy_k;   /* action state when the item was drawn */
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

void ui_badge(int x, int y, int w, int h, int s, uint16_t bg, uint16_t fg, const char *txt)
{
    gfx_fill_rect(x, y, w, h, bg);
    int tw = gfx_text_width(s, txt);
    gfx_text(x + (w - tw) / 2, y + (h - 7 * s) / 2, s, fg, txt);
}

void ui_frame(int x, int y, int w, int h, int t, uint16_t c)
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
    ui_badge(right_x - bw, (hh - bh) / 2, bw, bh, ts, status_color(st), C_BLACK, txt);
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
        ui_frame(x, y, w, h, 4, C_TEXT);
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
    gfx_text(24, (hh - 7 * ts) / 2, ts, C_TEXT, "T5SDK POWER-ON SELF-TEST");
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
            if (post_get_header(g->items[i], &s_hdr) == 0 && s_hdr.status != POST_OK) {
                snprintf(l2, sizeof(l2), "%s: %s", s_hdr.name, status_short(s_hdr.status));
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
        if (post_get_header(g->items[k], &s_hdr) != 0) {
            continue;
        }
        char l2[48];
        snprintf(l2, sizeof(l2), "%d checks, %d OK  |  %d facts  >", s_hdr.nchecks, s_hdr.nchecks_ok, s_hdr.nfacts);
        draw_tile(k, g->items[k], gap + (k % cols) * (tw + gap), top + (k / cols) * (th + gap), tw, th,
                  s_hdr.name, s_hdr.status, s_hdr.summary[0] ? s_hdr.summary : NULL, l2);
    }
}

/* ---- level 3: item ------------------------------------------------------- */

static post_item_t s_shown;      /* item as last drawn (for partial live refresh) */
static struct { int y0, per_col, row_h, cw, gap; } s_tab;

static void draw_fact(int f, const post_fact_t *fa)
{
    const int row_h = s_tab.row_h, cw = s_tab.cw, badge_w = 84;
    int x = s_tab.gap + (f / s_tab.per_col) * (cw + s_tab.gap);
    int y = s_tab.y0 + (f % s_tab.per_col) * row_h;
    gfx_fill_rect(x, y, cw, row_h - 6, C_ROW);
    bool chk = fa->status != POST_NO_STATUS;
    int text_w = cw - 24 - (chk ? badge_w + 12 : 0);
    if (chk) {
        ui_badge(x + cw - badge_w - 6, y + 6, badge_w, row_h - 18, 2,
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


/* slider row: "Label  70 %" on the left, bar with knob on the right; redrawn on its own while dragging */
#define SLIDER_H 96
static void draw_slider(void)
{
    const rect_t r = s_ui.slider;
    const post_slider_t *sl = &s_item.slider;
    if (!r.w || !sl->get) {
        return;
    }
    int v = sl->get();
    v = v < sl->min ? sl->min : v > sl->max ? sl->max : v;
    const bool on = s_ui.pressed == TARGET_SLIDER;
    gfx_fill_rect(r.x, r.y, r.w, r.h, on ? C_TILE_ON : C_HDR);
    ui_frame(r.x, r.y, r.w, r.h, 3, C_DIM);
    char txt[32];
    snprintf(txt, sizeof(txt), "%s %3d %%", sl->label, v);
    const int tw = gfx_text_width(4, txt);
    gfx_text(r.x + 24, r.y + (r.h - 28) / 2, 4, C_TEXT, txt);
    const int pad = 36, knob = 20, bar_h = 16;
    s_ui.track_x = r.x + 24 + tw + pad + knob;
    s_ui.track_w = r.x + r.w - 24 - knob - s_ui.track_x;
    if (s_ui.track_w < 40) {                   /* too narrow (portrait): bar below the text is not worth it */
        s_ui.track_w = 0;
        return;
    }
    const int by = r.y + (r.h - bar_h) / 2;
    const int fill = (int)((int64_t)(v - sl->min) * s_ui.track_w / (sl->max - sl->min));
    gfx_fill_rect(s_ui.track_x, by, s_ui.track_w, bar_h, C_ROW);
    gfx_fill_rect(s_ui.track_x, by, fill, bar_h, C_ACCENT);
    gfx_fill_rect(s_ui.track_x + fill - knob, r.y + 18, 2 * knob, r.h - 36, C_TEXT);
}

/* finger at logical x on the slider: new value -> set() -> redraw only the row */
static void slider_drag(int x)
{
    const post_slider_t *sl = &s_item.slider;
    if (!sl->get || s_ui.track_w <= 0) {
        return;
    }
    int rel = x - s_ui.track_x;
    rel = rel < 0 ? 0 : rel > s_ui.track_w ? s_ui.track_w : rel;
    const int v = sl->min + (int)(((int64_t)rel * (sl->max - sl->min) + s_ui.track_w / 2) / s_ui.track_w);
    if (v != sl->get()) {
        sl->set(v);
    }
    draw_slider();
    gfx_flush();
}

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
    s_shown = s_item;                          /* remembered for partial live refresh */
    if (n == 0) {
        gfx_text(24, y0 + 20, 3, C_DIM, "no details recorded");
        return;
    }
    /* action buttons (tests) along the bottom */
    int bottom = foot_y() - gap;
    s_ui.nactions = s_item.nactions;
    if (s_item.nactions) {
        const int bh = 96, n_a = s_item.nactions;
        const int bw = (W - gap * (n_a + 1)) / n_a;
        int bi, bk;
        bool busy = post_action_busy(&bi, &bk);
        s_ui.drawn_busy_item = busy ? bi : -1;
        s_ui.drawn_busy_k = busy ? bk : -1;
        bottom -= bh + gap;
        for (int k = 0; k < n_a; k++) {
            rect_t r = { gap + k * (bw + gap), bottom + gap, bw, bh };
            s_ui.actions[k] = r;
            bool running = busy && bi == s_ui.item && bk == k;
            bool blocked = busy && !running && !s_item.actions[k].instant;   /* instant buttons stay live */
            uint16_t bg = running ? C_WARN : blocked ? C_ROW : (s_ui.pressed == TARGET_ACTION(k) ? C_TILE_ON : C_HDR);
            gfx_fill_rect(r.x, r.y, r.w, r.h, bg);
            ui_frame(r.x, r.y, r.w, r.h, 3, blocked ? C_ROW : C_DIM);
            const char *txt = running ? "RUNNING" : s_item.actions[k].label;
            int ts = gfx_text_width(4, txt) <= r.w - 24 ? 4 : gfx_text_width(3, txt) <= r.w - 16 ? 3 : 2;
            gfx_text(r.x + (r.w - gfx_text_width(ts, txt)) / 2, r.y + (r.h - 7 * ts) / 2, ts,
                     running ? C_BLACK : blocked ? C_DIM : C_TEXT, txt);
        }
    }
    /* slider (if any) above the buttons */
    s_ui.slider = (rect_t){ 0 };
    if (s_item.slider.get) {
        bottom -= SLIDER_H + gap;
        s_ui.slider = (rect_t){ gap, bottom + gap, W - 2 * gap, SLIDER_H };
        draw_slider();
    }
    const int avail = bottom - y0;
    int rows_fit = avail / 56;                 /* comfortable row height */
    int cols = (n + rows_fit - 1) / rows_fit;
    int max_cols = portrait() ? 2 : 3;
    if (cols > max_cols) {
        cols = max_cols;
    }
    if (cols < 1) {
        cols = 1;
    }
    s_tab.per_col = (n + cols - 1) / cols;
    s_tab.row_h = avail / s_tab.per_col;
    if (s_tab.row_h > 76) {
        s_tab.row_h = 76;
    }
    s_tab.cw = (W - gap * (cols + 1)) / cols;
    s_tab.gap = gap;
    s_tab.y0 = y0;
    for (int f = 0; f < n; f++) {
        draw_fact(f, &s_item.facts[f]);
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

static void ui_status_render_locked(void)
{
    if (!gfx_ready() || s_excl) {
        return;
    }
    if (ui_dialog_active()) {             /* a modal dialog is on top */
        gfx_begin_frame();
        ui_dialog_draw();
        gfx_end_frame();
        return;
    }
    build_groups();
    gfx_begin_frame();                    /* draw hidden, show at the next vsync */
    gfx_fill_rect(0, 0, gfx_w(), gfx_h(), C_BG);
    s_ui.ntiles = 0;
    s_ui.nactions = 0;
    s_ui.slider = (rect_t){ 0 };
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
    gfx_end_frame();
}

static void ui_status_set_portrait_locked(bool p)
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
    if (in(&s_ui.slider, x, y)) {
        return TARGET_SLIDER;
    }
    for (int k = 0; k < s_ui.nactions; k++) {
        if (in(&s_ui.actions[k], x, y)) {
            bool ok = post_action_is_instant(s_ui.item, k) || !post_action_busy(NULL, NULL);
            return ok ? TARGET_ACTION(k) : TARGET_NONE;
        }
    }
    for (int k = 0; k < s_ui.ntiles; k++) {
        if (in(&s_ui.tiles[k], x, y)) {
            return k;
        }
    }
    return TARGET_NONE;
}

static void ui_status_touch_locked(bool pressed, int nx, int ny)
{
    if (!gfx_ready()) {
        return;
    }
    if (s_excl) {                         /* full-screen test: control bar or tap = exit */
        live_touch(pressed, nx, ny);
        return;
    }
    if (ui_dialog_active()) {
        int dx, dy;
        gfx_from_native(nx, ny, &dx, &dy);
        s_ui.last_touch_us = esp_timer_get_time();
        ui_dialog_touch(pressed, dx, dy);
        return;
    }
    if (pressed) {
        s_ui.last_touch_us = esp_timer_get_time();
        int x, y;
        gfx_from_native(nx, ny, &x, &y);
        if (s_ui.pressed == TARGET_SLIDER ||                     /* dragging: follow the finger anywhere */
            (s_ui.pressed == TARGET_NONE && hit(x, y) == TARGET_SLIDER)) {
            s_ui.pressed = TARGET_SLIDER;
            slider_drag(x);
            return;
        }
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
    if (t == TARGET_SLIDER) {                 /* released: row back to normal colour */
        draw_slider();
        gfx_flush();
        return;
    }
    if (IS_ACTION(t)) {
        int k = -10 - t;
        ESP_LOGI(TAG, "action %d on item %d", k, s_ui.item);
        if (post_action_is_instant(s_ui.item, k)) {
            post_action_run_instant(s_ui.item, k);   /* quick, runs right here */
            ui_status_render();                      /* new value + button back to normal */
            return;
        }
        post_action_start(s_ui.item, k);
    } else if (t == TARGET_BACK) {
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

static void ui_status_tick_locked(void)
{
    if (!gfx_ready() || s_excl || ui_dialog_active()) {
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

static void ui_status_live_refresh_locked(void)
{
    if (!gfx_ready() || s_excl || ui_dialog_active() || s_ui.view != VIEW_ITEM || s_ui.pressed != TARGET_NONE) {
        return;
    }
    if (post_get(s_ui.item, &s_item) != 0) {
        return;
    }
    int bi, bk;
    if (!post_action_busy(&bi, &bk)) {
        bi = bk = -1;
    }
    if (s_item.nfacts != s_shown.nfacts || s_item.status != s_shown.status ||
        strcmp(s_item.summary, s_shown.summary) || bi != s_ui.drawn_busy_item || bk != s_ui.drawn_busy_k) {
        ui_status_render();              /* structure changed: full redraw */
        return;
    }
    bool any = false;
    for (int f = 0; f < s_item.nfacts; f++) {
        const post_fact_t *a = &s_item.facts[f], *b = &s_shown.facts[f];
        if (a->status != b->status || strcmp(a->value, b->value)) {
            draw_fact(f, a);             /* only the changed row */
            s_shown.facts[f] = *a;
            any = true;
        }
    }
    if (any) {
        gfx_flush();
    }
}

/* live-view state: caption + control bar (both drawn off-screen, placed by the PPA) */
static uint16_t *s_cap_buf;      /* W x CAP_H RGB565 */
static uint16_t *s_bar_buf;      /* W x BAR_H RGB565 */
static char s_last_cap[96];
static int s_last_rot = -1;
#define CAP_H 48
#define BAR_H 96
#define MAX_LIVE_BTN 6

static struct {
    const char *const *labels;
    int n;
    int pressed;                  /* button under the finger, -1 none */
    volatile int tapped;          /* released on a button, -1 none */
    bool dirty;                   /* bar needs redraw */
} s_lb = { .pressed = -1, .tapped = -1 };

void ui_status_live_buttons(const char *const *labels, int n)
{
    s_lb.labels = labels;
    s_lb.n = n > MAX_LIVE_BTN ? MAX_LIVE_BTN : n;
    s_lb.pressed = -1;
    s_lb.tapped = -1;
    s_lb.dirty = true;
}

int ui_status_live_button_poll(void)
{
    int t = s_lb.tapped;
    s_lb.tapped = -1;
    return t;
}

static int live_button_at(int x, int y)
{
    const int W = gfx_w(), H = gfx_h();
    if (s_lb.n == 0 || y < H - BAR_H) {
        return -1;
    }
    int k = x * s_lb.n / W;
    return k < 0 ? -1 : k >= s_lb.n ? s_lb.n - 1 : k;
}

/* exclusive-mode touch: buttons if a control bar is shown, otherwise tap = exit */
static void live_touch(bool pressed, int nx, int ny)
{
    if (s_lb.n == 0) {
        if (!pressed) {
            post_action_cancel();
        }
        return;
    }
    int x, y;
    gfx_from_native(nx, ny, &x, &y);
    if (pressed) {
        int k = live_button_at(x, y);
        if (k != s_lb.pressed) {
            s_lb.pressed = k;
            s_lb.dirty = true;
        }
    } else if (s_lb.pressed >= 0) {
        s_lb.tapped = s_lb.pressed;
        s_lb.pressed = -1;
        s_lb.dirty = true;
    }
}

static void draw_live_bar(int W, int H)
{
    if (!s_bar_buf) {
        s_bar_buf = heap_caps_aligned_calloc(128, 1280 * BAR_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
        if (!s_bar_buf) {
            return;
        }
    }
    gfx_target(s_bar_buf, W, BAR_H);
    gfx_fill_rect(0, 0, W, BAR_H, C_BLACK);
    const int bw = W / s_lb.n;
    for (int k = 0; k < s_lb.n; k++) {
        int x = k * bw + 6, w = bw - 12;
        gfx_fill_rect(x, 6, w, BAR_H - 12, k == s_lb.pressed ? C_TILE_ON : C_HDR);
        ui_frame(x, 6, w, BAR_H - 12, 3, C_DIM);
        const char *t = s_lb.labels[k];
        int ts = gfx_text_width(4, t) <= w - 16 ? 4 : gfx_text_width(3, t) <= w - 16 ? 3 : 2;
        gfx_text(x + (w - gfx_text_width(ts, t)) / 2, (BAR_H - 7 * ts) / 2, ts, C_TEXT, t);
    }
    gfx_target(NULL, 0, 0);
    esp_cache_msync(s_bar_buf, 1280 * BAR_H * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    gfx_blit_ppa(s_bar_buf, W, BAR_H, 0, H - BAR_H, 1.0f);
}

static void ui_status_exclusive_locked(bool on)
{
    if (on) {
        s_excl = true;
        s_ui.pressed = TARGET_NONE;
        s_last_cap[0] = 0;
        s_last_rot = (int)gfx_rotation();
        s_lb.dirty = true;
        gfx_fill_rect(0, 0, gfx_w(), gfx_h(), C_BLACK);
        gfx_flush();             /* from here on only the PPA writes the framebuffer */
    } else {
        s_excl = false;
        s_lb.n = 0;
        ui_status_render();
    }
}

static void ui_status_show_frame_locked(const uint16_t *rgb565, int w, int h, const char *caption)
{
    if (!gfx_ready()) {
        return;
    }
    const int W = gfx_w(), H = gfx_h();
    if (s_last_rot != (int)gfx_rotation()) {   /* turned: clear letterbox, redraw overlays */
        gfx_fill_rect(0, 0, W, H, C_BLACK);
        gfx_flush();
        s_last_rot = (int)gfx_rotation();
        s_last_cap[0] = 0;
        s_lb.dirty = true;
    }
    /* overlays are rendered off-screen and placed by the PPA: the CPU must not
     * write framebuffer lines the PPA also writes (cache write-backs corrupt them) */
    if (caption && strcmp(caption, s_last_cap)) {
        if (!s_cap_buf) {
            s_cap_buf = heap_caps_aligned_calloc(128, 1280 * CAP_H, sizeof(uint16_t), MALLOC_CAP_SPIRAM);
        }
        if (s_cap_buf) {
            strlcpy(s_last_cap, caption, sizeof(s_last_cap));
            gfx_target(s_cap_buf, W, CAP_H);
            gfx_fill_rect(0, 0, W, CAP_H, C_BLACK);
            gfx_text_n(16, (CAP_H - 21) / 2, 3, C_TEXT, caption, (W - 32) / 18);
            gfx_target(NULL, 0, 0);
            esp_cache_msync(s_cap_buf, 1280 * CAP_H * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
            gfx_blit_ppa(s_cap_buf, W, CAP_H, 0, 0, 1.0f);
        }
    }
    const int bar = s_lb.n ? BAR_H : 0;
    if (s_lb.n && s_lb.dirty) {
        s_lb.dirty = false;
        draw_live_bar(W, H);
    }
    /* image: fit between caption and control bar, scale in 1/16 steps (PPA precision) */
    float sx = (float)W / w, sy = (float)(H - CAP_H - bar) / h;
    float s = sx < sy ? sx : sy;
    s = (float)(int)(s * 16.0f) / 16.0f;
    if (s <= 0) {
        return;
    }
    int dw = (int)(w * s), dh = (int)(h * s);
    int dx = (W - dw) / 2, dy = CAP_H + (H - CAP_H - bar - dh) / 2;
    if (!gfx_blit_ppa(rgb565, w, h, dx, dy, s)) {
        gfx_blit_scaled(rgb565, w, h, dx, dy, dw, dh);   /* slow CPU fallback */
        gfx_flush();
    }
}

void ui_status_render(void)
{
    ui_draw_lock();
    ui_status_render_locked();
    ui_draw_unlock();
}

void ui_status_tick(void)
{
    ui_draw_lock();
    ui_status_tick_locked();
    ui_draw_unlock();
}

void ui_status_live_refresh(void)
{
    ui_draw_lock();
    ui_status_live_refresh_locked();
    ui_draw_unlock();
}

void ui_status_set_portrait(bool p)
{
    ui_draw_lock();
    ui_status_set_portrait_locked(p);
    ui_draw_unlock();
}

void ui_status_exclusive(bool on)
{
    ui_draw_lock();
    ui_status_exclusive_locked(on);
    ui_draw_unlock();
}

void ui_status_touch(bool pressed, int nx, int ny)
{
    ui_draw_lock();
    ui_status_touch_locked(pressed, nx, ny);
    ui_draw_unlock();
}

void ui_status_show_frame(const uint16_t *rgb565, int w, int h, const char *caption)
{
    ui_draw_lock();
    ui_status_show_frame_locked(rgb565, w, h, caption);
    ui_draw_unlock();
}

void ui_redraw(void)
{
    ui_status_render();
}

void ui_status_dialog_tick(void)
{
    ui_draw_lock();
    ui_dialog_tick();
    ui_draw_unlock();
}
