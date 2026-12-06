/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Modal dialogs + on-screen keyboard.
 *
 *   ui_status_choose() : list picker (rows >= 96 px, paging)
 *   ui_status_input()  : text field + on-screen keyboard; the keyboard exists
 *                        only here, i.e. only when text can actually be entered.
 *                        The Tab5 Keyboard accessory types into the same field.
 *
 * Keyboard layout follows the M5Stack Tab5 Keyboard (A164): QWERTY, digit row on
 * top, Aa / sym keys, ";:" "'\"" "_=" in their places; esc/tab/ctrl/alt/arrows are
 * dropped for a finger-sized soft keyboard. Landscape: 12 key units per row,
 * portrait: 10 units with taller keys. Key height scales with a stored
 * percentage (NVS "ui"/"keyscale") so sizes can be tuned on the device.
 *
 * The dialog functions block the calling ACTION task; drawing and touch run in
 * the UI task under the draw lock.
 */
#include <stdio.h>
#include <string.h>
#include "ui_status.h"
#include "ui_internal.h"
#include "kbd.h"
#include "post_report.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "ui.dialog";

/* ---- key tables ------------------------------------------------------------ */

typedef enum { K_CHR, K_DEL, K_OK, K_CAPS, K_SYM, K_ABC, K_SPACE } kkind_t;

typedef struct {
    const char *lo;      /* label / output, normal */
    const char *up;      /* with caps (NULL = same as lo) */
    uint8_t w;           /* width in key units */
    uint8_t kind;
} kdef_t;

#define C(l, u)   { l, u, 1, K_CHR }
#define F(l, k)   { l, NULL, 1, k }
#define FW(l, k, w) { l, NULL, w, k }
#define END       { NULL, NULL, 0, 0 }

/* landscape: 12 units per row */
static const kdef_t L_ABC[][14] = {
    { C("1","!"), C("2","@"), C("3","#"), C("4","$"), C("5","%"), C("6","^"), C("7","&"), C("8","*"),
      C("9","("), C("0",")"), C("-","-"), C("+","+"), END },
    { C("q","Q"), C("w","W"), C("e","E"), C("r","R"), C("t","T"), C("y","Y"), C("u","U"), C("i","I"),
      C("o","O"), C("p","P"), C(";",":"), F("DEL", K_DEL), END },
    { F("Aa", K_CAPS), C("a","A"), C("s","S"), C("d","D"), C("f","F"), C("g","G"), C("h","H"), C("j","J"),
      C("k","K"), C("l","L"), C("'","\""), F("OK", K_OK), END },
    { F("sym", K_SYM), C("z","Z"), C("x","X"), C("c","C"), C("v","V"), C("b","B"), C("n","N"), C("m","M"),
      C(".",","), C("_","="), FW("space", K_SPACE, 2), END },
};
static const kdef_t L_SYM[][14] = {
    { C("`",0), C("~",0), C("!",0), C("?",0), C("@",0), C("#",0), C("$",0), C("%",0), C("^",0), C("&",0),
      C("*",0), C("|",0), END },
    { C("(",0), C(")",0), C("<",0), C(">",0), C("[",0), C("]",0), C("{",0), C("}",0), C("/",0), C("\\",0),
      C(":",0), F("DEL", K_DEL), END },
    { F("abc", K_ABC), C("\"",0), C("'",0), C("=",0), C("+",0), C("-",0), C("_",0), C(";",0), C(",",0),
      C(".",0), C("!",0), F("OK", K_OK), END },
    { F("abc", K_ABC), C(",",0), C(".",0), C("@",0), C("#",0), FW("space", K_SPACE, 5), C("?",0), C("!",0), END },
};
/* portrait: 10 units per row */
static const kdef_t P_ABC[][12] = {
    { C("1","!"), C("2","@"), C("3","#"), C("4","$"), C("5","%"), C("6","^"), C("7","&"), C("8","*"),
      C("9","("), C("0",")"), END },
    { C("q","Q"), C("w","W"), C("e","E"), C("r","R"), C("t","T"), C("y","Y"), C("u","U"), C("i","I"),
      C("o","O"), C("p","P"), END },
    { C("a","A"), C("s","S"), C("d","D"), C("f","F"), C("g","G"), C("h","H"), C("j","J"), C("k","K"),
      C("l","L"), F("DEL", K_DEL), END },
    { F("Aa", K_CAPS), C("z","Z"), C("x","X"), C("c","C"), C("v","V"), C("b","B"), C("n","N"), C("m","M"),
      C(".",","), C("_","="), END },
    { F("sym", K_SYM), C(";",":"), C("'","\""), FW("space", K_SPACE, 4), C("-","+"), C("@","#"), F("OK", K_OK), END },
};
static const kdef_t P_SYM[][12] = {
    { C("!",0), C("@",0), C("#",0), C("$",0), C("%",0), C("^",0), C("&",0), C("*",0), C("(",0), C(")",0), END },
    { C("`",0), C("~",0), C("?",0), C("|",0), C("<",0), C(">",0), C("[",0), C("]",0), C("{",0), C("}",0), END },
    { C("/",0), C("\\",0), C(":",0), C("\"",0), C("=",0), C("+",0), C("-",0), C("_",0), C(",",0), F("DEL", K_DEL), END },
    { F("abc", K_ABC), C(".",0), C(";",0), C("'",0), FW("space", K_SPACE, 4), C("@",0), F("OK", K_OK), END },
};

/* ---- dialog state ---------------------------------------------------------- */

enum { D_NONE, D_CHOOSE, D_INPUT };
#define T_NONE    (-1)
#define T_CANCEL  1000
#define T_PREV    1001
#define T_NEXT    1002
#define T_SHOW    1003
#define T_KEY     2000            /* + key index */
#define MAX_KEYS  64

typedef struct { int x, y, w, h; } rect_t;

static struct {
    volatile int type;
    const char *title;
    /* choose */
    const char *const *items;
    const char *const *detail;
    int n, page, per_page;
    rect_t rows[16];
    int row_ref[16], nrows;
    /* input */
    char *buf;
    size_t len;
    bool secret, show, caps, sym;
    const kdef_t *keys[MAX_KEYS];
    rect_t key_r[MAX_KEYS];
    int nkeys;
    /* common */
    rect_t cancel, prev, next, showbtn;
    int pressed;
    volatile int result;
    SemaphoreHandle_t done;
} s_d = { .pressed = T_NONE };

static int s_key_scale = -1;   /* % of default key height */

bool ui_dialog_active(void)
{
    return s_d.type != D_NONE;
}

int ui_status_key_scale(void)
{
    if (s_key_scale < 0) {
        s_key_scale = 100;
        nvs_handle_t h;
        uint8_t v;
        if (nvs_open("ui", NVS_READONLY, &h) == ESP_OK) {
            if (nvs_get_u8(h, "keyscale", &v) == ESP_OK && v >= 60 && v <= 160) {
                s_key_scale = v;
            }
            nvs_close(h);
        }
    }
    return s_key_scale;
}

static volatile bool s_scale_save_queued;

static void save_key_scale(void *arg)
{
    (void)arg;
    s_scale_save_queued = false;
    nvs_handle_t h;
    if (nvs_open("ui", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "keyscale", (uint8_t)s_key_scale);
        nvs_commit(h);
        nvs_close(h);
    }
}

void ui_status_set_key_scale(int percent)
{
    s_key_scale = percent < 60 ? 60 : percent > 160 ? 160 : percent;
    if (!s_scale_save_queued) {            /* NVS commit off the UI task */
        s_scale_save_queued = post_defer(save_key_scale, NULL);
    }
}

static bool in(const rect_t *r, int x, int y)
{
    return r->w > 0 && x >= r->x && x < r->x + r->w && y >= r->y && y < r->y + r->h;
}

static bool portrait(void)
{
    return gfx_rotation() == GFX_ROT_PORTRAIT_CW;
}

/* ---- drawing --------------------------------------------------------------- */

static int header(const char *title, bool show_toggle)
{
    const int W = gfx_w(), hh = portrait() ? 120 : 100;
    gfx_fill_rect(0, 0, W, hh, C_HDR);
    int bw = portrait() ? 200 : 240;
    s_d.cancel = (rect_t){ 0, 0, bw, hh };
    gfx_fill_rect(0, 0, bw, hh, s_d.pressed == T_CANCEL ? C_TILE_ON : C_TILE);
    gfx_text(24, (hh - 21) / 2, 3, C_TEXT, "< CANCEL");
    int right = W;
    if (show_toggle) {
        int sw = portrait() ? 150 : 180;
        s_d.showbtn = (rect_t){ W - sw, 0, sw, hh };
        gfx_fill_rect(W - sw, 0, sw, hh, s_d.pressed == T_SHOW ? C_TILE_ON : C_TILE);
        const char *t = s_d.show ? "HIDE" : "SHOW";
        gfx_text(W - sw + (sw - gfx_text_width(3, t)) / 2, (hh - 21) / 2, 3, C_TEXT, t);
        right = W - sw;
    } else {
        s_d.showbtn = (rect_t){ 0 };
    }
    int ts = portrait() ? 3 : 4;
    gfx_text_n(bw + 20, (hh - 7 * ts) / 2, ts, C_TEXT, title, (right - bw - 40) / (6 * ts));
    return hh;
}

static void draw_choose(void)
{
    const int W = gfx_w(), H = gfx_h();
    int hh = header(s_d.title, false);
    const int gap = 12, nav_h = 96, row_h = portrait() ? 110 : 96;
    int top = hh + gap, bottom = H - gap;
    int fit = (bottom - top) / row_h;
    bool paging = s_d.n > fit;
    if (paging) {
        fit = (bottom - nav_h - gap - top) / row_h;
    }
    s_d.per_page = fit < 1 ? 1 : fit;
    int pages = (s_d.n + s_d.per_page - 1) / s_d.per_page;
    if (s_d.page >= pages) {
        s_d.page = pages ? pages - 1 : 0;
    }
    s_d.nrows = 0;
    const int ts = portrait() ? 3 : 4;
    for (int i = 0; i < s_d.per_page; i++) {
        int k = s_d.page * s_d.per_page + i;
        if (k >= s_d.n || s_d.nrows >= 16) {
            break;
        }
        rect_t r = { gap, top + i * row_h, W - 2 * gap, row_h - 10 };
        s_d.rows[s_d.nrows] = r;
        s_d.row_ref[s_d.nrows++] = k;
        bool on = s_d.pressed == k;
        gfx_fill_rect(r.x, r.y, r.w, r.h, on ? C_TILE_ON : C_TILE);
        if (on) {
            ui_frame(r.x, r.y, r.w, r.h, 3, C_TEXT);
        }
        const char *d = s_d.detail ? s_d.detail[k] : NULL;
        int dw = d ? gfx_text_width(3, d) + 24 : 0;
        int lw = gfx_text_width(ts, s_d.items[k]);
        if (d && 20 + lw + 24 + dw > r.w) {
            /* label and detail do not fit side by side: label on top, detail below it */
            int y = r.y + (r.h - 7 * ts - 8 - 21) / 2;
            gfx_text_n(r.x + 20, y, ts, C_TEXT, s_d.items[k], (r.w - 40) / (6 * ts));
            gfx_text_n(r.x + 20, y + 7 * ts + 8, 3, C_DIM, d, (r.w - 40) / 18);
        } else {
            gfx_text_n(r.x + 20, r.y + (r.h - 7 * ts) / 2, ts, C_TEXT, s_d.items[k], (r.w - 40 - dw) / (6 * ts));
            if (d) {
                gfx_text(r.x + r.w - dw, r.y + (r.h - 21) / 2, 3, C_DIM, d);
            }
        }
    }
    s_d.prev = s_d.next = (rect_t){ 0 };
    if (paging) {
        int y = H - gap - nav_h, bw = W / 3;
        s_d.prev = (rect_t){ gap, y, bw, nav_h };
        s_d.next = (rect_t){ W - gap - bw, y, bw, nav_h };
        if (s_d.page > 0) {
            ui_badge(s_d.prev.x, y, bw, nav_h, 3, s_d.pressed == T_PREV ? C_TILE_ON : C_HDR, C_TEXT, "< PREV");
        }
        if (s_d.page < pages - 1) {
            ui_badge(s_d.next.x, y, bw, nav_h, 3, s_d.pressed == T_NEXT ? C_TILE_ON : C_HDR, C_TEXT, "NEXT >");
        }
        char pg[32];
        snprintf(pg, sizeof(pg), "%d / %d", s_d.page + 1, pages);
        gfx_text((W - gfx_text_width(3, pg)) / 2, y + (nav_h - 21) / 2, 3, C_DIM, pg);
    }
}

static void draw_keyboard(int top, int bottom)
{
    const bool P = portrait();
    const int units = P ? 10 : 12;
    const int nrows = P ? (s_d.sym ? 4 : 5) : 4;
    const kdef_t *rows[5];
    for (int r = 0; r < nrows; r++) {
        rows[r] = P ? (s_d.sym ? P_SYM[r] : P_ABC[r]) : (s_d.sym ? L_SYM[r] : L_ABC[r]);
    }
    const int W = gfx_w(), gap = 8;
    int kh = (P ? 104 : 84) * ui_status_key_scale() / 100;
    int total = nrows * (kh + gap);
    if (total > bottom - top) {                    /* never overflow the screen */
        kh = (bottom - top) / nrows - gap;
        total = nrows * (kh + gap);
    }
    int y = bottom - total;
    const float uw = (float)(W - gap) / units;
    s_d.nkeys = 0;
    gfx_fill_rect(0, y - gap, W, total + gap, C_BLACK);
    for (int r = 0; r < nrows; r++, y += kh + gap) {
        float x = gap;
        for (const kdef_t *k = rows[r]; k->lo; k++) {
            int kx = (int)x, kw = (int)(uw * k->w) - gap;
            x += uw * k->w;
            if (s_d.nkeys >= MAX_KEYS) {
                continue;
            }
            int idx = s_d.nkeys++;
            s_d.keys[idx] = k;
            s_d.key_r[idx] = (rect_t){ kx, y, kw, kh };
            bool fn = k->kind != K_CHR && k->kind != K_SPACE;
            bool on = s_d.pressed == T_KEY + idx || (k->kind == K_CAPS && s_d.caps);
            uint16_t bg = on ? C_ACCENT : k->kind == K_OK ? C_OK : fn ? C_KEY_FN : C_KEY;
            gfx_fill_rect(kx, y, kw, kh, bg);
            const char *lab = (s_d.caps && k->up && k->kind == K_CHR) ? k->up : k->lo;
            int ts = gfx_text_width(5, lab) <= kw - 12 && kh >= 60 ? 5 : gfx_text_width(4, lab) <= kw - 10 ? 4 : 3;
            if (fn || k->kind == K_SPACE) {
                ts = ts > 3 ? 3 : ts;
            }
            gfx_text(kx + (kw - gfx_text_width(ts, lab)) / 2, y + (kh - 7 * ts) / 2, ts,
                     k->kind == K_OK && !on ? C_BLACK : C_TEXT, lab);
            /* secondary symbol (as printed on the Tab5 Keyboard), small, top-right */
            if (k->kind == K_CHR && k->up && strcmp(k->up, k->lo) && !(k->lo[0] >= 'a' && k->lo[0] <= 'z')) {
                gfx_text(kx + kw - 16, y + 6, 2, C_DIM, s_d.caps ? k->lo : k->up);
            }
        }
    }
}

static void draw_input(void)
{
    const int W = gfx_w(), H = gfx_h();
    int hh = header(s_d.title, s_d.secret);
    const int gap = 12, fh = portrait() ? 100 : 84;
    int fy = hh + gap;
    gfx_fill_rect(gap, fy, W - 2 * gap, fh, C_ROW);
    ui_frame(gap, fy, W - 2 * gap, fh, 2, C_ACCENT);
    /* masked or clear text, tail visible, cursor */
    char vis[80];
    size_t n = strlen(s_d.buf);
    const int ts = 4, maxc = (W - 2 * gap - 40) / (6 * ts) - 1;
    size_t from = n > (size_t)maxc ? n - maxc : 0;
    size_t k = 0;
    for (size_t i = from; i < n && k < sizeof(vis) - 2; i++) {
        vis[k++] = (s_d.secret && !s_d.show) ? '*' : s_d.buf[i];
    }
    vis[k++] = '_';
    vis[k] = 0;
    gfx_text(gap + 20, fy + (fh - 7 * ts) / 2, ts, C_TEXT, vis);
    char info[64];
    snprintf(info, sizeof(info), "%u chars  |  Tab5 Keyboard: type directly", (unsigned)n);
    gfx_text_n(gap, fy + fh + 10, 2, C_DIM, info, (W - 2 * gap) / 12);
    draw_keyboard(fy + fh + 40, H - gap);
}

void ui_dialog_draw(void)
{
    gfx_fill_rect(0, 0, gfx_w(), gfx_h(), C_BG);
    if (s_d.type == D_CHOOSE) {
        draw_choose();
    } else if (s_d.type == D_INPUT) {
        draw_input();
    }
}

/* ---- input handling (UI task, draw lock held) ------------------------------ */

static void finish(int result)
{
    s_d.result = result;
    s_d.type = D_NONE;
    s_d.pressed = T_NONE;
    xSemaphoreGive(s_d.done);
}

static void type_text(const char *t)
{
    size_t n = strlen(s_d.buf);
    for (; *t; t++) {
        char c = *t;
        if (c == '\b' || c == 0x7F) {             /* backspace (hardware keyboard) */
            if (n) {
                s_d.buf[--n] = 0;
            }
        } else if (c == '\r' || c == '\n') {       /* enter */
            finish(1);
            return;
        } else if (c == 0x1B) {                    /* esc */
            finish(0);
            return;
        } else if ((unsigned char)c >= 0x20 && n + 1 < s_d.len) {
            s_d.buf[n++] = c;
            s_d.buf[n] = 0;
        }
    }
}

static void press_key(const kdef_t *k)
{
    switch (k->kind) {
    case K_CHR:   type_text((s_d.caps && k->up) ? k->up : k->lo); break;
    case K_SPACE: type_text(" "); break;
    case K_DEL:   type_text("\b"); break;
    case K_OK:    finish(1); break;
    case K_CAPS:  s_d.caps = !s_d.caps; break;
    case K_SYM:   s_d.sym = true; break;
    case K_ABC:   s_d.sym = false; break;
    }
}

static int hit(int x, int y)
{
    if (in(&s_d.cancel, x, y)) {
        return T_CANCEL;
    }
    if (in(&s_d.showbtn, x, y)) {
        return T_SHOW;
    }
    if (s_d.type == D_CHOOSE) {
        for (int i = 0; i < s_d.nrows; i++) {
            if (in(&s_d.rows[i], x, y)) {
                return s_d.row_ref[i];
            }
        }
        if (in(&s_d.prev, x, y) && s_d.page > 0) {
            return T_PREV;
        }
        if (in(&s_d.next, x, y)) {
            return T_NEXT;
        }
    } else {
        for (int i = 0; i < s_d.nkeys; i++) {
            if (in(&s_d.key_r[i], x, y)) {
                return T_KEY + i;
            }
        }
    }
    return T_NONE;
}

void ui_dialog_touch(bool pressed, int x, int y)
{
    if (!ui_dialog_active()) {
        return;
    }
    if (pressed) {
        int t = hit(x, y);
        if (t != s_d.pressed) {
            s_d.pressed = t;
            ui_redraw();
        }
        return;
    }
    int t = s_d.pressed;
    s_d.pressed = T_NONE;
    if (t == T_NONE) {
        return;
    }
    if (t == T_CANCEL) {
        finish(s_d.type == D_CHOOSE ? -1 : 0);
    } else if (t == T_SHOW) {
        s_d.show = !s_d.show;
    } else if (t == T_PREV) {
        s_d.page--;
    } else if (t == T_NEXT) {
        s_d.page++;
    } else if (t >= T_KEY) {
        press_key(s_d.keys[t - T_KEY]);
    } else if (s_d.type == D_CHOOSE) {
        finish(t);
    }
    ui_redraw();
}

void ui_dialog_tick(void)
{
    if (s_d.type != D_INPUT) {
        return;
    }
    char chars[32];
    if (kbd_read(chars, sizeof(chars)) > 0) {
        type_text(chars);
        ui_redraw();
    }
}

/* ---- blocking API (action tasks) ------------------------------------------- */

static bool run(uint32_t timeout_ms)
{
    if (!s_d.done) {
        s_d.done = xSemaphoreCreateBinary();
    }
    xSemaphoreTake(s_d.done, 0);
    ui_redraw();
    /* wait in slices: a cancelled action (post_action_cancel) closes its dialog too */
    const int64_t end = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    bool ok = false;
    while (!ok && !post_action_cancelled() && esp_timer_get_time() < end) {
        ok = xSemaphoreTake(s_d.done, pdMS_TO_TICKS(100)) == pdTRUE;
    }
    if (!ok) {                                   /* timeout / cancel: close the dialog ourselves */
        ui_draw_lock();
        if (s_d.type != D_NONE) {                /* unless the user finished it just now */
            s_d.type = D_NONE;
            s_d.result = -1;
        } else {
            ok = true;
        }
        ui_draw_unlock();
    }
    ui_redraw();
    return ok;
}

int ui_status_choose(const char *title, const char *const *items, const char *const *detail, int n,
                     uint32_t timeout_ms)
{
    if (n <= 0 || ui_dialog_active()) {
        return -1;
    }
    ui_draw_lock();
    s_d.title = title;
    s_d.items = items;
    s_d.detail = detail;
    s_d.n = n;
    s_d.page = 0;
    s_d.pressed = T_NONE;
    s_d.type = D_CHOOSE;
    ui_draw_unlock();
    run(timeout_ms);
    ESP_LOGI(TAG, "choose '%s' -> %d", title, s_d.result);
    return s_d.result;
}

bool ui_status_input(const char *title, char *buf, size_t len, bool secret, uint32_t timeout_ms)
{
    if (!buf || len < 2 || ui_dialog_active()) {
        return false;
    }
    ui_draw_lock();
    s_d.title = title;
    s_d.buf = buf;
    s_d.len = len;
    s_d.secret = secret;
    s_d.show = false;
    s_d.caps = false;
    s_d.sym = false;
    s_d.pressed = T_NONE;
    s_d.type = D_INPUT;
    ui_draw_unlock();
    kbd_flush();                                       /* drop keys typed before the dialog */
    run(timeout_ms);
    ESP_LOGI(TAG, "input '%s' -> %s (%u chars)", title, s_d.result == 1 ? "OK" : "cancel", (unsigned)strlen(buf));
    return s_d.result == 1;
}
