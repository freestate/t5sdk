/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host unit test for components/board/board_rtc.c — the pure RX8130 BCD
 * conversion and status logic (bcd/unbcd, board_rtc_status, board_rtc_get_utc,
 * board_rtc_set_utc). No hardware: board_i2c_read_reg / write_reg / write are
 * faked against an in-memory register file. Uses the REAL board.h (declarations)
 * so the API matches the target exactly.
 *
 * Testable logic:
 *   board_rtc_status:  bcd_valid = every field within range, one-hot weekday, not the
 *                      M5Stack factory encoding (factory_format); vlf = flag bit
 *   board_rtc_get_utc: BCD regs -> struct tm (year+100, month-1)
 *   board_rtc_set_utc: struct tm -> BCD regs (round-trips with get_utc)
 */
#include "mini_test.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

#define REG_SEC    0x10
#define REG_MIN    0x11
#define REG_HOUR   0x12
#define REG_WDAY   0x13
#define REG_DATE   0x14
#define REG_MONTH  0x15
#define REG_YEAR   0x16
#define REG_FLAG   0x1D
#define REG_CTRL0  0x1E
#define REG_CTRL1  0x1F
#define FLAG_VLF   0x02

#include "board.h"   /* board_rtc_status_t, board_i2c_* decls, TAB5_ADDR_RX8130, REG_* */

/* ---- board_i2c fakes (RX8130 register file) ----------------------------- */
static uint8_t rtc_regs[0x40];
esp_err_t board_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len)
{
    (void)addr;
    for (size_t i = 0; i < len; i++) buf[i] = rtc_regs[reg + i];
    return ESP_OK;
}
esp_err_t board_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val)
{
    (void)addr;
    rtc_regs[reg] = val;
    return ESP_OK;
}
esp_err_t board_i2c_write(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len)
{
    (void)addr;
    for (size_t i = 0; i < len; i++) rtc_regs[reg + i] = buf[i];
    return ESP_OK;
}

/* Pull board_rtc.c in so its statics (bcd, unbcd) and functions are testable. */
#include "../../components/board/board_rtc.c"


static void rtc_load(int y, int mo, int d, int h, int mi, int s, int wday)
{
    rtc_regs[REG_SEC]    = (uint8_t)(((s / 10) << 4) | (s % 10));
    rtc_regs[REG_MIN]    = (uint8_t)(((mi / 10) << 4) | (mi % 10));
    rtc_regs[REG_HOUR]   = (uint8_t)(((h / 10) << 4) | (h % 10));
    rtc_regs[REG_WDAY]   = (uint8_t)(1u << wday);
    rtc_regs[REG_DATE]   = (uint8_t)(((d / 10) << 4) | (d % 10));
    rtc_regs[REG_MONTH]  = (uint8_t)(((mo / 10) << 4) | (mo % 10));
    rtc_regs[REG_YEAR]   = (uint8_t)(((y / 10) << 4) | (y % 10));
    rtc_regs[REG_FLAG]   = 0; /* VLF clear */
}

static void test_status_valid(void)
{
    rtc_load(26, 7, 12, 15, 30, 45, 2); /* 2026-07-12 15:30:45, Tue */
    board_rtc_status_t st;
    TEST_EQ((int)board_rtc_status(&st), (int)ESP_OK);
    TEST_TRUE(st.bcd_valid);
    TEST_FALSE(st.vlf);
}

static void test_status_invalid_bcd(void)
{
    rtc_load(26, 7, 12, 15, 30, 45, 2);
    /* bcd_ok() checks digits only, on the RAW byte (get_utc masks hour with 0x3F later):
     * 0x99 is valid BCD, so the invalid case needs a nibble > 9 */
    rtc_regs[REG_HOUR] = 0x9A;
    board_rtc_status_t st;
    board_rtc_status(&st);
    TEST_FALSE(st.bcd_valid);
}

static void test_status_vlf(void)
{
    rtc_load(26, 7, 12, 15, 30, 45, 2);
    rtc_regs[REG_FLAG] = 0x02; /* VLF set */
    board_rtc_status_t st;
    board_rtc_status(&st);
    TEST_TRUE(st.vlf);
    /* VLF does not invalidate the BCD */
    TEST_TRUE(st.bcd_valid);
}

static void test_get_utc(void)
{
    rtc_load(26, 7, 12, 15, 30, 45, 2);
    struct tm t;
    TEST_EQ((int)board_rtc_get_utc(&t), (int)ESP_OK);
    TEST_EQ(t.tm_sec, 45);
    TEST_EQ(t.tm_min, 30);
    TEST_EQ(t.tm_hour, 15);
    TEST_EQ(t.tm_mday, 12);
    TEST_EQ(t.tm_mon, 6);    /* month 7 -> tm_mon 6 (0-based) */
    TEST_EQ(t.tm_year, 126); /* 2026 -> tm_year 126 (since 1900) */
    TEST_EQ(t.tm_wday, 2);   /* Tue */
}

static void test_get_utc_no_time(void)
{
    memset(rtc_regs, 0, sizeof(rtc_regs)); /* all BCD 0 -> invalid (month 0) */
    struct tm t;
    TEST_EQ((int)board_rtc_get_utc(&t), (int)ESP_ERR_INVALID_STATE);
}

static void test_set_then_get_roundtrip(void)
{
    struct tm t = {
        .tm_sec = 59, .tm_min = 58, .tm_hour = 23,
        .tm_mday = 31, .tm_mon = 11, .tm_year = 129, .tm_wday = 3,
    }; /* 2029-12-31 23:58:59, Wed */
    TEST_EQ((int)board_rtc_set_utc(&t), (int)ESP_OK);

    /* The BCD bytes must be written (spot-check a few regs). */
    TEST_EQ(rtc_regs[REG_SEC], 0x59);
    TEST_EQ(rtc_regs[REG_MIN], 0x58);
    TEST_EQ(rtc_regs[REG_HOUR], 0x23);
    TEST_EQ(rtc_regs[REG_DATE], 0x31);
    TEST_EQ(rtc_regs[REG_MONTH], 0x12); /* 12 (Dec, 1-based) */
    TEST_EQ(rtc_regs[REG_YEAR], 0x29);  /* 29 (2029 % 100) */

    struct tm out;
    TEST_EQ((int)board_rtc_get_utc(&out), (int)ESP_OK);
    TEST_EQ(out.tm_sec, 59);
    TEST_EQ(out.tm_min, 58);
    TEST_EQ(out.tm_hour, 23);
    TEST_EQ(out.tm_mday, 31);
    TEST_EQ(out.tm_mon, 11);
    TEST_EQ(out.tm_year, 129);
    TEST_EQ(out.tm_wday, 3);
}

/* the factory-format rule (DeckOS D5): M5Stack's firmware writes MONTH 0..11 and WEEK as BCD */
static void test_factory_format_is_not_valid(void)
{
    rtc_load(26, 11, 8, 10, 0, 0, 0);                  /* 2026-12-08 (Tue), factory-written: */
    rtc_regs[REG_WDAY] = 0x02;                         /* WEEK BCD 2 = Tue, MONTH 11 = December */
    board_rtc_status_t st;
    TEST_EQ((int)board_rtc_status(&st), (int)ESP_OK);
    TEST_TRUE(st.factory_format);                      /* read as datasheet: Nov 8 with Monday - */
    TEST_FALSE(st.bcd_valid);                          /* no match; the factory reading matches */
    struct tm t;
    TEST_EQ((int)board_rtc_get_utc(&t), (int)ESP_ERR_INVALID_STATE);
    rtc_load(26, 12, 8, 10, 0, 0, 2);                  /* the same instant, datasheet-written */
    board_rtc_status(&st);
    TEST_FALSE(st.factory_format);
    TEST_TRUE(st.bcd_valid);
    TEST_EQ((int)board_rtc_get_utc(&t), (int)ESP_OK);
    TEST_EQ(t.tm_mon, 11);
    TEST_EQ(t.tm_wday, 2);
    rtc_load(26, 0, 15, 10, 0, 0, 0);                  /* factory January (month 0): never valid */
    rtc_regs[REG_WDAY] = 0x04;                         /* 2026-01-15 is a Thursday, BCD 4 */
    board_rtc_status(&st);
    TEST_TRUE(st.factory_format);
    TEST_FALSE(st.bcd_valid);
}

static void test_vlf_with_invalid_bcd_is_not_valid(void)
{
    rtc_load(26, 7, 12, 15, 30, 45, 2);
    rtc_regs[REG_FLAG] = 0x02;                         /* VLF */
    rtc_regs[REG_MIN] = 0x7A;                          /* and a bad BCD nibble */
    board_rtc_status_t st;
    board_rtc_status(&st);
    TEST_TRUE(st.vlf);
    TEST_FALSE(st.bcd_valid);
    struct tm t;
    TEST_EQ((int)board_rtc_get_utc(&t), (int)ESP_ERR_INVALID_STATE);
}

static void test_out_of_range_fields_and_weekday(void)
{
    board_rtc_status_t st;
    rtc_load(26, 7, 12, 15, 60, 45, 2);                /* minute 60: valid BCD, not a time */
    board_rtc_status(&st);
    TEST_FALSE(st.bcd_valid);
    rtc_load(26, 7, 12, 24, 30, 45, 2);                /* hour 24 */
    board_rtc_status(&st);
    TEST_FALSE(st.bcd_valid);
    rtc_load(26, 7, 12, 15, 30, 45, 2);
    rtc_regs[REG_WDAY] = 0x06;                         /* two weekday bits */
    board_rtc_status(&st);
    TEST_FALSE(st.bcd_valid);
}

static void test_bcd_unbcd_roundtrip(void)
{
    static const int vals[] = { 0, 1, 9, 10, 45, 59 };
    for (unsigned i = 0; i < sizeof(vals) / sizeof(vals[0]); i++) {
        TEST_EQ(unbcd(bcd((uint8_t)vals[i])), (int)vals[i]);
    }
}

int main(void)
{
    SUITE("test_rtc");
    test_status_valid();
    test_status_invalid_bcd();
    test_status_vlf();
    test_get_utc();
    test_get_utc_no_time();
    test_set_then_get_roundtrip();
    test_factory_format_is_not_valid();
    test_vlf_with_invalid_bcd_is_not_valid();
    test_out_of_range_fields_and_weekday();
    test_bcd_unbcd_roundtrip();
    TALLY("test_rtc");
}
