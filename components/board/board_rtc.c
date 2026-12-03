/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * RX8130CE real-time clock (I2C 0x32). Stores UTC.
 * Register layout and init follow M5Stack's M5Tab5-Keyboard-UserDemo driver
 * (MIT): time 0x10..0x16 BCD, weekday one-hot (bit0 = Sunday),
 * CTRL1 (0x1F) |= INIEN | CHSEL, flags (0x1D) cleared after setting the time.
 */
#include <string.h>
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"

static const char *TAG = "board.rtc";

#define REG_SEC    0x10
#define REG_FLAG   0x1D
#define REG_CTRL0  0x1E
#define REG_CTRL1  0x1F
#define CTRL1_INIEN 0x10
#define CTRL1_CHSEL 0x20

static uint8_t bcd(int v)   { return (uint8_t)(((v / 10) << 4) | (v % 10)); }
static int unbcd(uint8_t v) { return (v >> 4) * 10 + (v & 0x0F); }

static bool bcd_ok(uint8_t v) { return (v & 0x0F) <= 9 && (v >> 4) <= 9; }

#define FLAG_VLF   0x02

esp_err_t board_rtc_status(board_rtc_status_t *st)
{
    memset(st, 0, sizeof(*st));
    ESP_RETURN_ON_ERROR(board_i2c_read_reg(TAB5_ADDR_RX8130, REG_SEC, st->raw, 7), TAG, "time read");
    ESP_RETURN_ON_ERROR(board_i2c_read_reg(TAB5_ADDR_RX8130, REG_FLAG, &st->flags, 1), TAG, "flag read");
    st->vlf = st->flags & FLAG_VLF;
    bool ok = true;
    for (int i = 0; i < 7; i++) {
        if (i != 3 && !bcd_ok(st->raw[i])) {
            ok = false;
        }
    }
    uint8_t mon = st->raw[5] & 0x1F, day = st->raw[4] & 0x3F;
    st->bcd_valid = ok && mon >= 0x01 && mon <= 0x12 && day >= 0x01 && day <= 0x31;
    return ESP_OK;
}

esp_err_t board_rtc_get_utc(struct tm *t)
{
    board_rtc_status_t st;
    ESP_RETURN_ON_ERROR(board_rtc_status(&st), TAG, "read");
    if (st.vlf || !st.bcd_valid) {
        ESP_LOGW(TAG, "no valid time (%s)", st.vlf ? "VLF set: backup power was lost" : "never set");
        return ESP_ERR_INVALID_STATE;
    }
    const uint8_t *r = st.raw;
    memset(t, 0, sizeof(*t));
    t->tm_sec = unbcd(r[0] & 0x7F);
    t->tm_min = unbcd(r[1] & 0x7F);
    t->tm_hour = unbcd(r[2] & 0x3F);
    t->tm_mday = unbcd(r[4] & 0x3F);
    t->tm_mon = unbcd(r[5] & 0x1F) - 1;
    t->tm_year = unbcd(r[6]) + 100;                  /* 20xx */
    for (int d = 0; d < 7; d++) {
        if (r[3] & (1 << d)) {
            t->tm_wday = d;
        }
    }
    return ESP_OK;
}

esp_err_t board_rtc_set_utc(const struct tm *t)
{
    uint8_t r[7] = {
        bcd(t->tm_sec), bcd(t->tm_min), bcd(t->tm_hour),
        (uint8_t)(1u << (t->tm_wday & 7)),
        bcd(t->tm_mday), bcd(t->tm_mon + 1), bcd(t->tm_year % 100),
    };
    uint8_t c1 = 0;
    board_i2c_read_reg(TAB5_ADDR_RX8130, REG_CTRL1, &c1, 1);
    ESP_RETURN_ON_ERROR(board_i2c_write_reg(TAB5_ADDR_RX8130, REG_CTRL1, c1 | CTRL1_INIEN | CTRL1_CHSEL), TAG, "ctrl1");
    ESP_RETURN_ON_ERROR(board_i2c_write(TAB5_ADDR_RX8130, REG_SEC, r, 7), TAG, "time");
    ESP_RETURN_ON_ERROR(board_i2c_write_reg(TAB5_ADDR_RX8130, REG_FLAG, 0x00), TAG, "flags");
    ESP_LOGI(TAG, "RTC set to %04d-%02d-%02d %02d:%02d:%02d UTC", t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
             t->tm_hour, t->tm_min, t->tm_sec);
    return ESP_OK;
}
