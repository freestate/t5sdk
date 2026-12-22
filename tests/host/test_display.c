/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host unit test for components/display/display.c (review T-8: F3-2, F3-3, F3-18).
 *
 *   - display_flip()/display_blit() before a successful display_init() refuse
 *     without touching a NULL handle (on target xSemaphoreTake(NULL) asserts)
 *   - a display_init() failure after the vsync semaphore was created frees it,
 *     and every other object built so far
 *   - a failed init can be retried
 *   - a second display_init() after a successful one is a no-op: nothing is
 *     created, the backlight is not touched (on target a second DSI bus resets
 *     the running one and a second pair of 1.8 MB frame buffers leaks)
 *
 * esp_lcd, LDO, LEDC, PPA, cache and the semaphore calls are counting fakes;
 * the stubs in tests/host/stubs/ only declare them.
 */
#include "mini_test.h"

#include <stdarg.h>
#include <stdint.h>
#include <string.h>

#include "esp_err.h"
#include "esp_cache.h"
#include "esp_ldo_regulator.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "driver/ledc.h"
#include "driver/ppa.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

/* ---- failure injection: the call named here returns ESP_FAIL once ------- */
enum { FAIL_NONE, FAIL_DSI_BUS, FAIL_SEM, FAIL_CALLBACKS };
static int fail_at = FAIL_NONE;

/* ---- LEDC (backlight) --------------------------------------------------- */
static int ledc_timer_calls, ledc_channel_calls, ledc_duty_calls;
static uint32_t ledc_last_duty;
esp_err_t ledc_timer_config(const ledc_timer_config_t *t) { (void)t; ledc_timer_calls++; return ESP_OK; }
esp_err_t ledc_channel_config(const ledc_channel_config_t *c) { (void)c; ledc_channel_calls++; return ESP_OK; }
esp_err_t ledc_set_duty(ledc_mode_t m, ledc_channel_t ch, uint32_t duty)
{
    (void)m; (void)ch;
    ledc_duty_calls++;
    ledc_last_duty = duty;
    return ESP_OK;
}
esp_err_t ledc_update_duty(ledc_mode_t m, ledc_channel_t ch) { (void)m; (void)ch; return ESP_OK; }

/* ---- LDO ---------------------------------------------------------------- */
static int ldo_acquired, ldo_released;
esp_err_t esp_ldo_acquire_channel(const esp_ldo_channel_config_t *c, esp_ldo_channel_handle_t *out)
{
    (void)c;
    ldo_acquired++;
    *out = (esp_ldo_channel_handle_t)0x1d0;
    return ESP_OK;
}
esp_err_t esp_ldo_release_channel(esp_ldo_channel_handle_t ch) { (void)ch; ldo_released++; return ESP_OK; }

/* ---- esp_lcd: DSI bus, DBI IO, DPI panel -------------------------------- */
static int bus_new, bus_del, io_new, io_del, panel_new, panel_del, tx_calls, panel_inits, cb_regs;
static int draw_calls, draw_null_panel;
static uint16_t fb_a[720 * 1280], fb_b[720 * 1280];

esp_err_t esp_lcd_new_dsi_bus(const esp_lcd_dsi_bus_config_t *c, esp_lcd_dsi_bus_handle_t *out)
{
    (void)c;
    if (fail_at == FAIL_DSI_BUS) return ESP_FAIL;
    bus_new++;
    *out = (esp_lcd_dsi_bus_handle_t)0xb05;
    return ESP_OK;
}
esp_err_t esp_lcd_del_dsi_bus(esp_lcd_dsi_bus_handle_t b) { (void)b; bus_del++; return ESP_OK; }
esp_err_t esp_lcd_new_panel_io_dbi(esp_lcd_dsi_bus_handle_t b, const esp_lcd_dbi_io_config_t *c,
                                   esp_lcd_panel_io_handle_t *out)
{
    (void)b; (void)c;
    io_new++;
    *out = (esp_lcd_panel_io_handle_t)0x10;
    return ESP_OK;
}
esp_err_t esp_lcd_panel_io_del(esp_lcd_panel_io_handle_t io) { (void)io; io_del++; return ESP_OK; }
esp_err_t esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int cmd, const void *p, size_t n)
{
    (void)io; (void)cmd; (void)p; (void)n;
    tx_calls++;
    return ESP_OK;
}
esp_err_t esp_lcd_new_panel_dpi(esp_lcd_dsi_bus_handle_t b, const esp_lcd_dpi_panel_config_t *c,
                                esp_lcd_panel_handle_t *out)
{
    (void)b; (void)c;
    panel_new++;
    *out = (esp_lcd_panel_handle_t)0xd91;
    return ESP_OK;
}
esp_err_t esp_lcd_panel_del(esp_lcd_panel_handle_t p) { (void)p; panel_del++; return ESP_OK; }
esp_err_t esp_lcd_panel_init(esp_lcd_panel_handle_t p) { (void)p; panel_inits++; return ESP_OK; }
esp_err_t esp_lcd_dpi_panel_get_frame_buffer(esp_lcd_panel_handle_t p, uint32_t n, void **fb0, ...)
{
    (void)p;
    *fb0 = fb_a;
    if (n > 1) {
        va_list ap;
        va_start(ap, fb0);
        void **fb1 = va_arg(ap, void **);
        va_end(ap);
        *fb1 = fb_b;
    }
    return ESP_OK;
}
esp_err_t esp_lcd_dpi_panel_register_event_callbacks(esp_lcd_panel_handle_t p,
                                                     const esp_lcd_dpi_panel_event_callbacks_t *cbs, void *ctx)
{
    (void)p; (void)cbs; (void)ctx;
    if (fail_at == FAIL_CALLBACKS) return ESP_FAIL;
    cb_regs++;
    return ESP_OK;
}
esp_err_t esp_lcd_panel_draw_bitmap(esp_lcd_panel_handle_t p, int x0, int y0, int x1, int y1, const void *d)
{
    (void)x0; (void)y0; (void)x1; (void)y1; (void)d;
    draw_calls++;
    if (!p) draw_null_panel++;
    return ESP_OK;
}

/* ---- cache, task delay -------------------------------------------------- */
esp_err_t esp_cache_msync(void *addr, size_t size, int flags) { (void)addr; (void)size; (void)flags; return ESP_OK; }
void vTaskDelay(TickType_t t) { (void)t; }

/* ---- semaphores: live count; a take on NULL is FreeRTOS's configASSERT --- */
static int sem_created, sem_deleted, sem_take_null, sem_take_calls;
static char sem_obj;
SemaphoreHandle_t xSemaphoreCreateBinary(void)
{
    if (fail_at == FAIL_SEM) return NULL;
    sem_created++;
    return (SemaphoreHandle_t)&sem_obj;
}
void vSemaphoreDelete(SemaphoreHandle_t s)
{
    if (s) sem_deleted++;
}
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t t)
{
    (void)t;
    sem_take_calls++;
    if (!s) {
        sem_take_null++;
        return pdFALSE;
    }
    return pdTRUE;
}
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t s, BaseType_t *woken) { (void)s; if (woken) *woken = pdFALSE; return pdTRUE; }

/* ---- PPA ---------------------------------------------------------------- */
static int ppa_reg, ppa_ops;
esp_err_t ppa_register_client(const ppa_client_config_t *c, ppa_client_handle_t *out)
{
    (void)c;
    ppa_reg++;
    *out = (ppa_client_handle_t)0x9a;
    return ESP_OK;
}
esp_err_t ppa_unregister_client(ppa_client_handle_t c) { (void)c; return ESP_OK; }
esp_err_t ppa_do_scale_rotate_mirror(ppa_client_handle_t c, const ppa_srm_oper_config_t *op)
{
    (void)c; (void)op;
    ppa_ops++;
    return ESP_OK;
}

/* Pull display.c in: its statics (s_up, s_vsync, s_panel, ...) are visible here. */
#include "../../components/display/display.c"

/* every object built during init has been freed again */
static void expect_all_released(void)
{
    TEST_EQ(ldo_released, ldo_acquired);
    TEST_EQ(bus_del, bus_new);
    TEST_EQ(io_del, io_new);
    TEST_EQ(panel_del, panel_new);
    TEST_EQ(sem_deleted, sem_created);
    TEST_TRUE(s_phy_ldo == NULL && s_dsi == NULL && s_io == NULL && s_panel == NULL && s_vsync == NULL);
}

static void test_flip_blit_before_init_refuse(void)
{
    static uint16_t src[4];
    display_flip(fb_a);
    TEST_EQ(sem_take_null, 0);          /* on target: configASSERT(pxQueue) */
    TEST_EQ(sem_take_calls, 0);
    TEST_EQ(draw_calls, 0);
    TEST_EQ(draw_null_panel, 0);
    TEST_EQ(display_blit(fb_a, DISPLAY_LANDSCAPE, src, 2, 2, 0, 0, 1.0f), ESP_ERR_INVALID_STATE);
    TEST_EQ(ppa_reg, 0);
    TEST_EQ(ppa_ops, 0);
    TEST_TRUE(display_info() == NULL);
}

static void test_early_failure_unwinds(void)
{
    fail_at = FAIL_DSI_BUS;
    TEST_EQ(display_init(), ESP_FAIL);
    fail_at = FAIL_NONE;
    TEST_EQ(sem_created, 0);
    expect_all_released();
    TEST_FALSE(s_up);
}

static void test_sem_failure_unwinds(void)
{
    fail_at = FAIL_SEM;
    TEST_EQ(display_init(), ESP_ERR_NO_MEM);
    fail_at = FAIL_NONE;
    expect_all_released();
    TEST_FALSE(s_up);
}

static void test_failure_after_vsync_frees_it(void)
{
    int created = sem_created;
    fail_at = FAIL_CALLBACKS;
    TEST_EQ(display_init(), ESP_FAIL);
    fail_at = FAIL_NONE;
    TEST_EQ(sem_created, created + 1);  /* the failure really came after the semaphore */
    expect_all_released();               /* F3-18: s_vsync leaked here */
    TEST_FALSE(s_up);
    TEST_TRUE(display_info() == NULL);

    /* still refused after a failed init */
    display_flip(fb_a);
    TEST_EQ(sem_take_null, 0);
    TEST_EQ(draw_calls, 0);
}

static void test_init_succeeds_after_failures(void)
{
    TEST_EQ(display_init(), ESP_OK);
    TEST_TRUE(s_up);
    const display_info_t *i = display_info();
    TEST_TRUE(i != NULL);
    if (i) {
        TEST_TRUE(i->fb[0] == fb_a && i->fb[1] == fb_b);
        TEST_EQ(i->backlight_pct, CONFIG_DISPLAY_BACKLIGHT_PERCENT);
    }
    TEST_EQ(bus_new - bus_del, 1);
    TEST_EQ(panel_new - panel_del, 1);
    TEST_EQ(sem_created - sem_deleted, 1);
    TEST_EQ(cb_regs, 1);
}

static void test_second_init_is_noop(void)
{
    display_backlight(37);
    int snapshot[] = { ledc_timer_calls, ledc_channel_calls, ledc_duty_calls, ldo_acquired, bus_new, io_new,
                       panel_new, tx_calls, panel_inits, sem_created, cb_regs, ldo_released, bus_del, io_del,
                       panel_del, sem_deleted };
    const display_info_t *before = display_info();

    TEST_EQ(display_init(), ESP_OK);

    int after[] = { ledc_timer_calls, ledc_channel_calls, ledc_duty_calls, ldo_acquired, bus_new, io_new,
                    panel_new, tx_calls, panel_inits, sem_created, cb_regs, ldo_released, bus_del, io_del,
                    panel_del, sem_deleted };
    for (size_t k = 0; k < sizeof snapshot / sizeof snapshot[0]; k++) {
        if (snapshot[k] != after[k]) printf("  counter #%u changed: %d -> %d\n", (unsigned)k, snapshot[k], after[k]);
        TEST_EQ(after[k], snapshot[k]);
    }
    TEST_TRUE(display_info() == before);
    TEST_EQ(display_info()->backlight_pct, 37);  /* the backlight was not switched off and on */
    TEST_TRUE(s_up);
}

static void test_flip_blit_after_init_work(void)
{
    static uint16_t src[4];
    display_flip(fb_b);
    TEST_EQ(draw_calls, 1);
    TEST_EQ(draw_null_panel, 0);
    TEST_EQ(sem_take_null, 0);
    TEST_EQ(sem_take_calls, 2);          /* drop stale + wait for refresh-done */
    TEST_EQ(display_blit(fb_a, DISPLAY_PORTRAIT, src, 2, 2, 0, 0, 1.0f), ESP_OK);
    TEST_EQ(ppa_reg, 1);
    TEST_EQ(ppa_ops, 1);
}

int main(void)
{
    SUITE("test_display");
    test_flip_blit_before_init_refuse();
    test_early_failure_unwinds();
    test_sem_failure_unwinds();
    test_failure_after_vsync_frees_it();
    test_init_succeeds_after_failures();
    test_second_init_is_noop();
    test_flip_blit_after_init_work();
    TALLY("test_display");
}
