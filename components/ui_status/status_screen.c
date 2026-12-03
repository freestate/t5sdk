/*
 * Boot Status Screen (1280x720 landscape).
 *
 *  +--------------------------------------------------------------+
 *  | TM5OS POWER-ON SELF-TEST                        [  PASS  ]   |  header
 *  | M5Stack Tab5  ESP32-P4 + ESP32-C6                            |
 *  | ESP-IDF v5.x | FW tm5os 0.1.0 | built ...                    |  info
 *  | [OK ] SoC ESP32-P4    | [OK ] INA226       | [N/F] microSD   |  3-col grid
 *  |       rev v1.0 ...    |       0x41 ...     |       no card   |
 *  | ...                                                          |
 *  | Uptime 00:00:12           OK 17  WARN 1  FAIL 0  N/F 2       |  footer
 *  +--------------------------------------------------------------+
 */
#include <stdbool.h>
#include <stdio.h>
#include "ui_status.h"
#include "gfx.h"
#include "post_report.h"
#include "esp_app_desc.h"
#include "esp_idf_version.h"
#include "esp_timer.h"

#define C_BG       RGB565(0x10, 0x14, 0x1C)
#define C_HDR      RGB565(0x1C, 0x2A, 0x44)
#define C_TEXT     RGB565(0xF0, 0xF0, 0xF0)
#define C_DIM      RGB565(0x9A, 0xA4, 0xB4)
#define C_OK       RGB565(0x2E, 0xB8, 0x5C)
#define C_WARN     RGB565(0xF2, 0xB1, 0x1F)
#define C_FAIL     RGB565(0xE5, 0x3E, 0x3E)
#define C_NF       RGB565(0x5A, 0x64, 0x74)
#define C_BLACK    RGB565(0, 0, 0)

/* Layout for the current rotation (landscape 1280x720 or portrait 720x1280). */
typedef struct {
    int W, H;
    bool portrait;
    int hdr_h, title_s, sub_y, badge_w, badge_h, badge_s;
    int info_y, grid_y, foot_y, cols;
} layout_t;

static layout_t layout(void)
{
    layout_t L = { .W = gfx_w(), .H = gfx_h(), .portrait = gfx_rotation() == GFX_ROT_PORTRAIT_CW };
    if (L.portrait) {
        L.hdr_h = 140; L.title_s = 3; L.sub_y = 96;
        L.badge_w = 196; L.badge_h = 66; L.badge_s = 5;
        L.info_y = 152; L.grid_y = 188; L.foot_y = L.H - 100; L.cols = 1;
    } else {
        L.hdr_h = 104; L.title_s = 4; L.sub_y = 68;
        L.badge_w = 260; L.badge_h = 76; L.badge_s = 6;
        L.info_y = 114; L.grid_y = 150; L.foot_y = L.H - 52; L.cols = 3;
    }
    return L;
}

#define ROW_H_MAX  51
#define ROW_H_MIN  40
#define BADGE_W    84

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

static void draw_footer(const layout_t *L)
{
    gfx_fill_rect(0, L->foot_y, L->W, L->H - L->foot_y, C_HDR);
    uint32_t sec = (uint32_t)(esp_timer_get_time() / 1000000);
    char buf[96];
    snprintf(buf, sizeof(buf), "Uptime %02lu:%02lu:%02lu", (unsigned long)(sec / 3600),
             (unsigned long)(sec / 60 % 60), (unsigned long)(sec % 60));
    gfx_text(24, L->foot_y + 15, 3, C_TEXT, buf);

    int ok, warn, fail, nf;
    post_tally(&ok, &warn, &fail, &nf);
    /* landscape: same line, right half. portrait: second line */
    int x = L->portrait ? 24 : 620;
    int y = L->portrait ? L->foot_y + 56 : L->foot_y + 15;
    snprintf(buf, sizeof(buf), "OK %d", ok);
    x = gfx_text(x, y, 3, C_OK, buf) + 36;
    snprintf(buf, sizeof(buf), "WARN %d", warn);
    x = gfx_text(x, y, 3, C_WARN, buf) + 36;
    snprintf(buf, sizeof(buf), "FAIL %d", fail);
    x = gfx_text(x, y, 3, C_FAIL, buf) + 36;
    snprintf(buf, sizeof(buf), "N/F %d", nf);
    gfx_text(x, y, 3, C_DIM, buf);
}

void ui_status_render(void)
{
    if (!gfx_ready()) {
        return;
    }
    const layout_t L = layout();
    gfx_fill_rect(0, 0, L.W, L.H, C_BG);

    /* header */
    gfx_fill_rect(0, 0, L.W, L.hdr_h, C_HDR);
    gfx_text(24, 18, L.title_s, C_TEXT, "TM5OS POWER-ON SELF-TEST");
    gfx_text_n(24, L.sub_y, 2, C_DIM, L.portrait ? "M5Stack Tab5 | ESP32-P4 + ESP32-C6 | ST7121"
                                                 : "M5Stack Tab5  |  ESP32-P4 + ESP32-C6  |  ST7121 1280x720",
               (L.W - 48) / 12);

    post_status_t overall = post_overall();
    const char *verdict = overall == POST_OK ? "PASS" : overall == POST_WARN ? "WARN" : "FAIL";
    badge(L.W - 24 - L.badge_w, 14, L.badge_w, L.badge_h, L.badge_s, status_color(overall), C_BLACK, verdict);

    /* info line */
    const esp_app_desc_t *app = esp_app_get_description();
    char info[160];
    snprintf(info, sizeof(info), "ESP-IDF %s  |  FW %s %s  |  built %s %s", esp_get_idf_version(),
             app->project_name, app->version, app->date, app->time);
    gfx_text_n(24, L.info_y, 2, C_DIM, info, (L.W - 48) / 12);

    /* result grid: column-major so groups stay together */
    size_t n = post_count();
    int per_col = ((int)n + L.cols - 1) / L.cols;
    int avail = L.foot_y - L.grid_y - 8;
    int row_h = per_col ? avail / per_col : ROW_H_MAX;
    if (row_h > ROW_H_MAX) { row_h = ROW_H_MAX; }
    if (row_h < ROW_H_MIN) { row_h = ROW_H_MIN; }
    int rows = avail / row_h;
    int col_w = L.W / L.cols;
    int capacity = rows * L.cols;

    post_result_t r;
    for (int i = 0; i < (int)n && i < capacity; i++) {
        if (post_get(i, &r) != 0) {
            break;
        }
        int col = i / rows, row = i % rows;
        int x = col * col_w + 16, y = L.grid_y + row * row_h;
        badge(x, y + 3, BADGE_W, row_h - 8, 2, status_color(r.status), C_BLACK, status_short(r.status));
        int tx = x + BADGE_W + 12;
        int max_chars = (col_w - BADGE_W - 40) / 12;
        gfx_text_n(tx, y + 2, 2, C_TEXT, r.name, max_chars);
        gfx_text_n(tx, y + row_h / 2 - 2, 2, C_DIM, r.detail, max_chars);
    }
    if ((int)n > capacity) {
        char more[48];
        snprintf(more, sizeof(more), "+%u more on serial log", (unsigned)(n - capacity));
        gfx_text(L.W - 24 - gfx_text_width(2, more), L.foot_y - 22, 2, C_WARN, more);
    }

    draw_footer(&L);
    gfx_flush();
}

void ui_status_set_portrait(bool portrait)
{
    gfx_rot_t r = portrait ? GFX_ROT_PORTRAIT_CW : GFX_ROT_LANDSCAPE;
    if (r != gfx_rotation()) {
        gfx_set_rotation(r);
        ui_status_render();
    }
}

void ui_status_tick(void)
{
    if (!gfx_ready()) {
        return;
    }
    const layout_t L = layout();
    draw_footer(&L);
    gfx_flush();
}
