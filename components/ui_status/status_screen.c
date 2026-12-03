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

#define HDR_H      104
#define INFO_Y     114
#define GRID_Y     150
#define FOOT_Y     668
#define COLS       3
#define ROWS       10
#define COL_W      (GFX_W / COLS)
#define ROW_H      51
#define BADGE_W    84
#define BADGE_H    40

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

static void draw_footer(void)
{
    gfx_fill_rect(0, FOOT_Y, GFX_W, GFX_H - FOOT_Y, C_HDR);
    uint32_t sec = (uint32_t)(esp_timer_get_time() / 1000000);
    char buf[96];
    snprintf(buf, sizeof(buf), "Uptime %02lu:%02lu:%02lu", (unsigned long)(sec / 3600),
             (unsigned long)(sec / 60 % 60), (unsigned long)(sec % 60));
    gfx_text(24, FOOT_Y + 15, 3, C_TEXT, buf);

    int ok, warn, fail, nf;
    post_tally(&ok, &warn, &fail, &nf);
    int x = 620;
    snprintf(buf, sizeof(buf), "OK %d", ok);
    x = gfx_text(x, FOOT_Y + 15, 3, C_OK, buf) + 36;
    snprintf(buf, sizeof(buf), "WARN %d", warn);
    x = gfx_text(x, FOOT_Y + 15, 3, C_WARN, buf) + 36;
    snprintf(buf, sizeof(buf), "FAIL %d", fail);
    x = gfx_text(x, FOOT_Y + 15, 3, C_FAIL, buf) + 36;
    snprintf(buf, sizeof(buf), "N/F %d", nf);
    gfx_text(x, FOOT_Y + 15, 3, C_DIM, buf);
}

void ui_status_render(void)
{
    if (!gfx_ready()) {
        return;
    }
    gfx_fill_rect(0, 0, GFX_W, GFX_H, C_BG);

    /* header */
    gfx_fill_rect(0, 0, GFX_W, HDR_H, C_HDR);
    gfx_text(24, 18, 4, C_TEXT, "TM5OS POWER-ON SELF-TEST");
    gfx_text(24, 68, 2, C_DIM, "M5Stack Tab5  |  ESP32-P4 + ESP32-C6  |  ST7121 1280x720");

    post_status_t overall = post_overall();
    const char *verdict = overall == POST_OK ? "PASS" : overall == POST_WARN ? "WARN" : "FAIL";
    badge(GFX_W - 24 - 260, 14, 260, 76, 6, status_color(overall), C_BLACK, verdict);

    /* info line */
    const esp_app_desc_t *app = esp_app_get_description();
    char info[160];
    snprintf(info, sizeof(info), "ESP-IDF %s  |  FW %s %s  |  built %s %s", esp_get_idf_version(),
             app->project_name, app->version, app->date, app->time);
    gfx_text_n(24, INFO_Y, 2, C_DIM, info, (GFX_W - 48) / 12);

    /* result grid: column-major so groups stay together */
    size_t n = post_count();
    post_result_t r;
    for (size_t i = 0; i < n && i < COLS * ROWS; i++) {
        if (post_get(i, &r) != 0) {
            break;
        }
        int col = (int)i / ROWS, row = (int)i % ROWS;
        int x = col * COL_W + 16, y = GRID_Y + row * ROW_H;
        badge(x, y + 3, BADGE_W, BADGE_H, 2, status_color(r.status), C_BLACK, status_short(r.status));
        int tx = x + BADGE_W + 12;
        int max_chars = (COL_W - BADGE_W - 40) / 12;
        gfx_text_n(tx, y + 2, 2, C_TEXT, r.name, max_chars);
        gfx_text_n(tx, y + 24, 2, C_DIM, r.detail, max_chars);
    }
    if (n > COLS * ROWS) {
        char more[48];
        snprintf(more, sizeof(more), "+%u more results on serial log", (unsigned)(n - COLS * ROWS));
        gfx_text(GFX_W - 24 - gfx_text_width(2, more), FOOT_Y - 22, 2, C_WARN, more);
    }

    draw_footer();
    gfx_flush();
}

void ui_status_tick(void)
{
    if (!gfx_ready()) {
        return;
    }
    draw_footer();
    gfx_flush();
}
