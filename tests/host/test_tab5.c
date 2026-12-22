/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host unit test for components/tab5/tab5.c (review T-15: F3-4).
 *
 * tab5_init() runs the bring-up once. A second call must not touch any driver:
 * on target board_power_init() re-applies the safe pin state regardless of the
 * rail owners (cuts the C6 under a running esp_hosted, the speaker and the
 * camera), and display_init() runs again. If the first call failed, later
 * calls return the same error without running anything either.
 *
 * Every stage init is a fake with a call counter; the result of each can be set.
 */
#include "mini_test.h"

#include <string.h>

#include "esp_err.h"
#include "board.h"
#include "display.h"
#include "touch.h"
#include "imu.h"
#include "kbd.h"
#include "systime.h"

/* ---- stage fakes ---------------------------------------------------------- */
enum { C6_PINS, I2C, POWER, LCD_RST, DISPLAY, TOUCH, IMU, KBD, SYSTIME, N_STAGES };
static int calls[N_STAGES];
static esp_err_t result[N_STAGES];

void board_c6_early_pins(void) { calls[C6_PINS]++; }
esp_err_t board_i2c_init(void) { calls[I2C]++; return result[I2C]; }
esp_err_t board_power_init(void) { calls[POWER]++; return result[POWER]; }
esp_err_t board_lcd_reset(void) { calls[LCD_RST]++; return result[LCD_RST]; }
esp_err_t display_init(void) { calls[DISPLAY]++; return result[DISPLAY]; }
esp_err_t touch_init(void) { calls[TOUCH]++; return result[TOUCH]; }
esp_err_t imu_init(void) { calls[IMU]++; return result[IMU]; }
esp_err_t kbd_init(void) { calls[KBD]++; return result[KBD]; }
esp_err_t systime_init(void) { calls[SYSTIME]++; return result[SYSTIME]; }
bool touch_ready(void) { return result[TOUCH] == ESP_OK; }
bool imu_ready(void) { return result[IMU] == ESP_OK; }
bool kbd_ready(void) { return result[KBD] == ESP_OK; }

/* Pull tab5.c in; reset_all() clears its once-guard (s_init_done) between scenarios. */
#include "../../components/tab5/tab5.c"

static void reset_all(void)
{
    memset(calls, 0, sizeof calls);
    for (int i = 0; i < N_STAGES; i++) result[i] = ESP_OK;
    s_init_done = false;
    s_init_result = ESP_OK;
}

static int total_calls(void)
{
    int n = 0;
    for (int i = 0; i < N_STAGES; i++) n += calls[i];
    return n;
}

static void test_first_call_runs_every_stage(void)
{
    reset_all();
    TEST_EQ(tab5_init(NULL), ESP_OK);
    for (int i = 0; i < N_STAGES; i++) TEST_EQ(calls[i], 1);
}

static void test_second_call_touches_nothing(void)
{
    reset_all();
    TEST_EQ(tab5_init(NULL), ESP_OK);
    int before = total_calls();
    TEST_EQ(tab5_init(NULL), ESP_OK);
    TEST_EQ(total_calls(), before);
    TEST_EQ(calls[POWER], 1);            /* the safe state is not re-applied */
    TEST_EQ(calls[DISPLAY], 1);
}

static void test_second_call_ignores_new_config(void)
{
    reset_all();
    tab5_config_t cfg = { 0 };           /* first call: board only, no display */
    TEST_EQ(tab5_init(&cfg), ESP_OK);
    TEST_EQ(calls[DISPLAY], 0);
    TEST_EQ(calls[LCD_RST], 0);
    int before = total_calls();
    tab5_config_t full = TAB5_CONFIG_DEFAULT();
    TEST_EQ(tab5_init(&full), ESP_OK);
    TEST_EQ(total_calls(), before);      /* later parts come up through their own inits */
}

static void test_failed_first_call_is_remembered(void)
{
    reset_all();
    result[DISPLAY] = ESP_ERR_TIMEOUT;   /* fatal stage */
    TEST_EQ(tab5_init(NULL), ESP_ERR_TIMEOUT);
    TEST_EQ(calls[DISPLAY], 1);
    TEST_EQ(calls[TOUCH], 0);            /* aborted after the fatal stage */
    int before = total_calls();

    result[DISPLAY] = ESP_OK;            /* even if a retry would now succeed */
    TEST_EQ(tab5_init(NULL), ESP_ERR_TIMEOUT);
    TEST_EQ(total_calls(), before);
    TEST_EQ(calls[POWER], 1);
}

static void test_optional_failure_still_ok_once(void)
{
    reset_all();
    result[IMU] = ESP_ERR_NOT_FOUND;     /* optional: warn, continue */
    TEST_EQ(tab5_init(NULL), ESP_OK);
    TEST_EQ(calls[SYSTIME], 1);
    int before = total_calls();
    TEST_EQ(tab5_init(NULL), ESP_OK);
    TEST_EQ(total_calls(), before);
    TEST_EQ(calls[IMU], 1);
}

int main(void)
{
    SUITE("test_tab5");
    test_first_call_runs_every_stage();
    test_second_call_touches_nothing();
    test_second_call_ignores_new_config();
    test_failed_first_call_is_remembered();
    test_optional_failure_still_ok_once();
    TALLY("test_tab5");
}
