/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host unit test for components/board/board_power.c (with the real pi4ioe5v6408.c under it):
 * rail owners, reset-line bookkeeping, the safe boot state and the pin guard of
 * board_iox_output_write() (review F3-6, T-6). No hardware: board_i2c_probe / read_reg /
 * write_reg are faked against a register file per PI4IOE5V6408 (0x43, 0x44), and the
 * FreeRTOS mutex and delay calls are no-ops.
 */
#include "mini_test.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "board.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

/* ---- PI4IOE5V6408 register fake behind board_i2c_* ---------------------- */
static uint8_t iox_regs[2][0x20];   /* [0] = 0x43 (E1), [1] = 0x44 (E2) */
static bool iox_ack[2] = { true, true };
static int iox_writes[2];           /* register writes per chip */

static int chip_idx(uint8_t addr)
{
    return addr == TAB5_ADDR_IOX1 ? 0 : addr == TAB5_ADDR_IOX2 ? 1 : -1;
}

esp_err_t board_i2c_probe(uint8_t addr)
{
    const int c = chip_idx(addr);
    return c >= 0 && iox_ack[c] ? ESP_OK : ESP_ERR_TIMEOUT;
}
esp_err_t board_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len)
{
    const int c = chip_idx(addr);
    if (c < 0 || !iox_ack[c]) return ESP_ERR_TIMEOUT;
    for (size_t i = 0; i < len; i++) buf[i] = iox_regs[c][(reg + i) & 0x1F];
    return ESP_OK;
}
esp_err_t board_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val)
{
    const int c = chip_idx(addr);
    if (c < 0 || !iox_ack[c]) return ESP_ERR_TIMEOUT;
    iox_regs[c][reg & 0x1F] = val;
    iox_writes[c]++;
    return ESP_OK;
}

/* ---- board_rtc fake: board_power_init() enables the RTC backup (board_rtc.c, test_rtc) - */
static int rtc_init_calls;
static esp_err_t rtc_init_result = ESP_OK;
esp_err_t board_rtc_init(void)
{
    rtc_init_calls++;
    return rtc_init_result;
}

/* ---- FreeRTOS fakes ----------------------------------------------------- */
static int dummy_sem;
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return (SemaphoreHandle_t)&dummy_sem; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t) { (void)s; (void)t; return pdTRUE; }
BaseType_t xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return pdTRUE; }
void vTaskDelay(TickType_t t) { (void)t; }

/*
 * The stub esp_log.h drops its arguments, which leaves board_power.c's log-only locals
 * unused (-Wunused). Route the macros to a printf-checked sink instead: the arguments are
 * used and their formats checked, nothing is printed.
 */
#include "esp_log.h"
static void __attribute__((format(printf, 2, 3))) log_sink(const char *tag, const char *fmt, ...)
{
    (void)tag;
    (void)fmt;
}
#undef ESP_LOGE
#undef ESP_LOGW
#undef ESP_LOGI
#undef ESP_LOGD
#define ESP_LOGE(tag, ...) log_sink(tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) log_sink(tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) log_sink(tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) log_sink(tag, __VA_ARGS__)

/* Both production files define a file-scope TAG; one test unit holds both. */
#define TAG pi4ioe_TAG
#include "../../components/board/pi4ioe5v6408.c"
#undef TAG
#include "../../components/board/board_power.c"

/* ---- helpers ------------------------------------------------------------ */
static void iox_reset_fake(void)
{
    memset(iox_regs, 0, sizeof(iox_regs));
    for (int c = 0; c < 2; c++) {
        iox_regs[c][PI4IOE_REG_ID_CTRL] = 0xA0;   /* manufacturer 0b101 */
        iox_regs[c][PI4IOE_REG_OUT_HIZ] = 0xFF;   /* power-on default: hi-Z inputs */
        iox_ack[c] = true;
        iox_writes[c] = 0;
    }
    memset(s_owner, 0, sizeof(s_owner));
    memset(s_rst_asserted, 0, sizeof(s_rst_asserted));
}

/* the pin is a driven output (DIR=1, HIZ=0) at this level */
static bool driven(int chip, int pin, int level)
{
    const uint8_t *r = iox_regs[chip - 1];
    return ((r[PI4IOE_REG_DIR] >> pin) & 1) && !((r[PI4IOE_REG_OUT_HIZ] >> pin) & 1) &&
           (int)((r[PI4IOE_REG_OUT] >> pin) & 1) == level;
}

static int total_writes(void) { return iox_writes[0] + iox_writes[1]; }

/* ---- tests -------------------------------------------------------------- */
static void test_init_applies_safe_state(void)
{
    iox_reset_fake();
    TEST_EQ((int)board_power_init(), (int)ESP_OK);
    TEST_TRUE(board_iox_present(1));
    TEST_TRUE(board_iox_present(2));
    TEST_TRUE(driven(1, IOX1_P_RF_SWITCH, 0));
    TEST_TRUE(driven(1, IOX1_P_SPK_EN, 0));
    TEST_TRUE(driven(1, IOX1_P_EXT5V_EN, 1));
    TEST_TRUE(driven(1, IOX1_P_CAM_RST, 0));
    TEST_TRUE(driven(2, IOX2_P_WLAN_PWR_EN, 0));
    TEST_TRUE(driven(2, IOX2_P_USB5V_EN, 0));
    /* never written at boot: PWROFF_PULSE and the charger lines stay hi-Z */
    TEST_EQ((iox_regs[1][PI4IOE_REG_DIR] >> IOX2_P_PWROFF_PULSE) & 1, 0);
    TEST_EQ((iox_regs[1][PI4IOE_REG_DIR] >> IOX2_P_CHG_EN) & 1, 0);
    TEST_EQ((iox_regs[1][PI4IOE_REG_DIR] >> IOX2_P_NCHG_QC_EN) & 1, 0);
    TEST_EQ(board_rail_users(BOARD_RAIL_EXT5V), 1);    /* owner "board" */
    TEST_EQ(board_rail_users(BOARD_RAIL_WLAN), 0);
    TEST_TRUE(board_reset_asserted(BOARD_RST_CAM));
}

static void test_init_missing_expander(void)
{
    iox_reset_fake();
    iox_ack[1] = false;
    TEST_EQ((int)board_power_init(), (int)ESP_ERR_NOT_FOUND);
    TEST_TRUE(board_iox_present(1));
    TEST_FALSE(board_iox_present(2));
    TEST_TRUE(driven(1, IOX1_P_SPK_EN, 0));            /* E1 still gets its safe state */
    TEST_EQ((int)board_rail_set(BOARD_RAIL_WLAN, "net", true), (int)ESP_ERR_INVALID_STATE);
    TEST_EQ((int)board_iox_output_write(2, IOX2_P_CHG_EN, true), (int)ESP_ERR_INVALID_STATE);
}

static void test_init_enables_rtc_backup(void)
{
    iox_reset_fake();
    rtc_init_calls = 0;
    TEST_EQ((int)board_power_init(), (int)ESP_OK);
    TEST_EQ(rtc_init_calls, 1);                        /* on every boot */
    rtc_init_result = ESP_ERR_TIMEOUT;                  /* RTC not answering: not fatal */
    TEST_EQ((int)board_power_init(), (int)ESP_OK);
    TEST_EQ(rtc_init_calls, 2);
    rtc_init_result = ESP_OK;
    iox_ack[0] = iox_ack[1] = false;                    /* even without expanders */
    TEST_EQ((int)board_power_init(), (int)ESP_ERR_NOT_FOUND);
    TEST_EQ(rtc_init_calls, 3);
}

static void test_two_owners(void)
{
    iox_reset_fake();
    board_power_init();
    TEST_EQ((int)board_rail_set(BOARD_RAIL_SPK, "audio", true), (int)ESP_OK);
    TEST_EQ((int)board_rail_set(BOARD_RAIL_SPK, "beeper", true), (int)ESP_OK);
    TEST_EQ(board_rail_users(BOARD_RAIL_SPK), 2);
    TEST_TRUE(driven(1, IOX1_P_SPK_EN, 1));
    TEST_EQ((int)board_rail_set(BOARD_RAIL_SPK, "audio", true), (int)ESP_OK);   /* idempotent */
    TEST_EQ(board_rail_users(BOARD_RAIL_SPK), 2);
    TEST_EQ((int)board_rail_set(BOARD_RAIL_SPK, "audio", false), (int)ESP_OK);
    TEST_EQ(board_rail_users(BOARD_RAIL_SPK), 1);
    TEST_TRUE(driven(1, IOX1_P_SPK_EN, 1));             /* the other owner keeps it on */
    TEST_EQ((int)board_rail_set(BOARD_RAIL_SPK, "beeper", false), (int)ESP_OK);
    TEST_EQ(board_rail_users(BOARD_RAIL_SPK), 0);
    TEST_TRUE(driven(1, IOX1_P_SPK_EN, 0));
}

static void test_unknown_owner_release_changes_nothing(void)
{
    iox_reset_fake();
    board_power_init();
    board_rail_set(BOARD_RAIL_WLAN, "net", true);
    /* a release by an owner that holds nothing is a no-op (releases are idempotent per owner):
     * the rail stays on for its real owner */
    TEST_EQ((int)board_rail_set(BOARD_RAIL_WLAN, "intruder", false), (int)ESP_OK);
    TEST_EQ(board_rail_users(BOARD_RAIL_WLAN), 1);
    TEST_TRUE(driven(2, IOX2_P_WLAN_PWR_EN, 1));
    TEST_EQ((int)board_rail_set(BOARD_RAIL_EXT5V, "nobody", false), (int)ESP_OK);
    TEST_TRUE(driven(1, IOX1_P_EXT5V_EN, 1));           /* "board" still holds EXT5V */
}

static void test_rail_arg_checks_and_full_table(void)
{
    iox_reset_fake();
    board_power_init();
    TEST_EQ((int)board_rail_set(BOARD_RAIL_N, "x", true), (int)ESP_ERR_INVALID_ARG);
    TEST_EQ((int)board_rail_set(BOARD_RAIL_SPK, NULL, true), (int)ESP_ERR_INVALID_ARG);
    TEST_EQ(board_rail_users(BOARD_RAIL_N), 0);
    static const char *const names[] = { "a", "b", "c", "d" };
    for (int i = 0; i < 4; i++) {
        TEST_EQ((int)board_rail_set(BOARD_RAIL_USB5V, names[i], true), (int)ESP_OK);
    }
    TEST_EQ((int)board_rail_set(BOARD_RAIL_USB5V, "e", true), (int)ESP_ERR_NO_MEM);
    TEST_EQ(board_rail_users(BOARD_RAIL_USB5V), 4);
    TEST_TRUE(driven(2, IOX2_P_USB5V_EN, 1));
}

static void test_output_write_refuses_owned_pins(void)
{
    iox_reset_fake();
    board_power_init();
    board_rail_set(BOARD_RAIL_WLAN, "net", true);
    uint8_t e1_before[0x20], e2_before[0x20];
    memcpy(e1_before, iox_regs[0], sizeof(e1_before));
    memcpy(e2_before, iox_regs[1], sizeof(e2_before));
    const int w0 = total_writes();
    static const struct { uint8_t chip, pin; } owned[] = {
        { 1, IOX1_P_SPK_EN }, { 1, IOX1_P_EXT5V_EN }, { 2, IOX2_P_USB5V_EN }, { 2, IOX2_P_WLAN_PWR_EN },
        { 1, IOX1_P_LCD_RST }, { 1, IOX1_P_TP_RST }, { 1, IOX1_P_CAM_RST },
        { 2, IOX2_P_PWROFF_PULSE },
    };
    for (size_t i = 0; i < sizeof(owned) / sizeof(owned[0]); i++) {
        TEST_EQ((int)board_iox_output_write(owned[i].chip, owned[i].pin, false), (int)ESP_ERR_NOT_ALLOWED);
        TEST_EQ((int)board_iox_output_write(owned[i].chip, owned[i].pin, true), (int)ESP_ERR_NOT_ALLOWED);
    }
    TEST_EQ(total_writes(), w0);                        /* not a single register written */
    TEST_EQ(memcmp(e1_before, iox_regs[0], sizeof(e1_before)), 0);
    TEST_EQ(memcmp(e2_before, iox_regs[1], sizeof(e2_before)), 0);
    TEST_TRUE(driven(2, IOX2_P_WLAN_PWR_EN, 1));        /* the C6 keeps its power */
    TEST_EQ(board_rail_users(BOARD_RAIL_WLAN), 1);
}

static void test_output_write_accepts_free_pins(void)
{
    iox_reset_fake();
    board_power_init();
    TEST_EQ((int)board_iox_output_write(1, IOX1_P_RF_SWITCH, true), (int)ESP_OK);   /* external antenna */
    TEST_TRUE(driven(1, IOX1_P_RF_SWITCH, 1));
    TEST_EQ((int)board_iox_output_write(2, IOX2_P_CHG_EN, true), (int)ESP_OK);
    TEST_TRUE(driven(2, IOX2_P_CHG_EN, 1));
    TEST_TRUE(driven(1, IOX1_P_EXT5V_EN, 1));           /* neighbours untouched */
    TEST_TRUE(driven(2, IOX2_P_WLAN_PWR_EN, 0));
    TEST_EQ((int)board_iox_output_write(3, 0, true), (int)ESP_ERR_INVALID_ARG);
    TEST_EQ((int)board_iox_output_write(1, 8, true), (int)ESP_ERR_INVALID_ARG);
}

static void test_pwroff_pulse_only_via_its_call(void)
{
    iox_reset_fake();
    board_power_init();
    const uint8_t out_before = iox_regs[1][PI4IOE_REG_OUT];
    TEST_EQ((int)board_pwroff_pulse(), (int)ESP_OK);
    TEST_EQ(iox_regs[1][PI4IOE_REG_OUT], out_before);   /* ends cleared, other bits kept */
    TEST_EQ(iox_writes[1] > 0, 1);
}

/*
 * Review F3-4, characterised here, NOT fixed in board_power.c: a second board_power_init()
 * re-applies the safe state regardless of the owners, so a rail an owner still holds is
 * switched off and the owner table no longer matches the pin. The guard belongs to
 * tab5_init() (a separate fix); when board_power_init() itself learns to respect owners,
 * flip these expectations.
 */
static void test_second_init_reapplies_safe_state_f3_4(void)
{
    iox_reset_fake();
    board_power_init();
    board_rail_set(BOARD_RAIL_WLAN, "net", true);
    board_rail_set(BOARD_RAIL_SPK, "audio", true);
    TEST_EQ((int)board_power_init(), (int)ESP_OK);
    TEST_TRUE(driven(2, IOX2_P_WLAN_PWR_EN, 0));        /* F3-4: C6 power cut under its owner */
    TEST_TRUE(driven(1, IOX1_P_SPK_EN, 0));
    TEST_EQ(board_rail_users(BOARD_RAIL_WLAN), 1);      /* ... while the owner is still listed */
    TEST_EQ(board_rail_users(BOARD_RAIL_SPK), 1);
    TEST_EQ(board_rail_users(BOARD_RAIL_EXT5V), 1);     /* "board" not added twice */
    TEST_TRUE(driven(1, IOX1_P_EXT5V_EN, 1));
}

int main(void)
{
    SUITE("test_power");
    test_init_applies_safe_state();
    test_init_missing_expander();
    test_init_enables_rtc_backup();
    test_two_owners();
    test_unknown_owner_release_changes_nothing();
    test_rail_arg_checks_and_full_table();
    test_output_write_refuses_owned_pins();
    test_output_write_accepts_free_pins();
    test_pwroff_pulse_only_via_its_call();
    test_second_init_reapplies_safe_state_f3_4();
    TALLY("test_power");
}
