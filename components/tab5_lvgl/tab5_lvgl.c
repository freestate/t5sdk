/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * LVGL 9 port for the Tab5: partial rendering in the logical frame, PPA
 * rotate-copy into the panel frame buffer, touch + keyboard input devices,
 * optional IMU autorotate, own task and recursive lock.
 */
#include <string.h>
#include "tab5_lvgl.h"
#include "touch.h"
#include "kbd.h"
#include "imu.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_cache.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "tab5_lvgl";

static SemaphoreHandle_t s_lock;
static lv_display_t *s_disp;
static lv_indev_t *s_touch, *s_keys;
static uint16_t *s_fb;                       /* the panel frame buffer LVGL draws into */
static volatile display_orient_t s_orient;
static tab5_lvgl_stats_t s_stats;

/* synthetic tap (tab5_lvgl_simulate_tap) */
static portMUX_TYPE s_sim_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_sim_active;
static int s_sim_x, s_sim_y;
static int64_t s_sim_end_us;

bool tab5_lvgl_lock(int timeout_ms)
{
    if (!s_lock) {
        return false;
    }
    const TickType_t t = timeout_ms < 0 ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
    return xSemaphoreTakeRecursive(s_lock, t) == pdTRUE;
}

void tab5_lvgl_unlock(void)
{
    if (s_lock) {
        xSemaphoreGiveRecursive(s_lock);
    }
}

lv_display_t *tab5_lvgl_display(void) { return s_disp; }
lv_indev_t *tab5_lvgl_touch_indev(void) { return s_touch; }
lv_indev_t *tab5_lvgl_keyboard_indev(void) { return s_keys; }
display_orient_t tab5_lvgl_get_orientation(void) { return s_orient; }

void tab5_lvgl_get_stats(tab5_lvgl_stats_t *s)
{
    tab5_lvgl_lock(-1);
    *s = s_stats;
    tab5_lvgl_unlock();
}

static uint32_t tick_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

/* ---- display ------------------------------------------------------------- */

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    const int w = lv_area_get_width(area), h = lv_area_get_height(area);
    const int64_t t0 = esp_timer_get_time();
    /* the PPA reads the draw buffer by DMA: write the CPU-rendered pixels back first */
    esp_cache_msync(px_map, (size_t)w * h * 2, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    esp_err_t e = display_blit(s_fb, s_orient, (const uint16_t *)px_map, w, h, area->x1, area->y1, 1.0f);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "blit %dx%d @%d,%d: %s", w, h, (int)area->x1, (int)area->y1, esp_err_to_name(e));
    }
    const uint32_t dt = (uint32_t)(esp_timer_get_time() - t0);
    s_stats.flushes++;
    s_stats.flushed_px += (uint64_t)w * h;
    if (dt > s_stats.flush_us_max) {
        s_stats.flush_us_max = dt;
    }
    lv_display_flush_ready(disp);
}

void tab5_lvgl_set_orientation(display_orient_t o)
{
    if (!s_disp || !tab5_lvgl_lock(-1)) {
        return;
    }
    if (o != s_orient) {
        s_orient = o;
        /* LVGL re-lays out (LV_EVENT_RESOLUTION_CHANGED) and redraws everything;
         * both orientations cover the whole panel, so no stale pixels remain */
        lv_display_set_resolution(s_disp, display_logical_width(o), display_logical_height(o));
        lv_obj_invalidate(lv_display_get_screen_active(s_disp));
        ESP_LOGI(TAG, "orientation: %s", o == DISPLAY_LANDSCAPE ? "landscape" : "portrait");
    }
    tab5_lvgl_unlock();
}

static void autorotate_cb(lv_timer_t *t)
{
    (void)t;
    bool changed = false;
    imu_orient_t o = imu_orientation_update(&changed);
    if (changed) {
        tab5_lvgl_set_orientation(o == IMU_ORIENT_PORTRAIT_CW ? DISPLAY_PORTRAIT : DISPLAY_LANDSCAPE);
    }
}

/* ---- input ----------------------------------------------------------------- */

void tab5_lvgl_simulate_tap(int x, int y, int hold_ms)
{
    taskENTER_CRITICAL(&s_sim_mux);
    s_sim_x = x;
    s_sim_y = y;
    s_sim_end_us = esp_timer_get_time() + (int64_t)hold_ms * 1000;
    s_sim_active = true;
    taskEXIT_CRITICAL(&s_sim_mux);
}

static void touch_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    static lv_point_t last;
    taskENTER_CRITICAL(&s_sim_mux);
    const bool sim = s_sim_active;
    const bool sim_down = sim && esp_timer_get_time() < s_sim_end_us;
    const int sx = s_sim_x, sy = s_sim_y;
    if (sim && !sim_down) {
        s_sim_active = false;              /* report the release once */
    }
    taskEXIT_CRITICAL(&s_sim_mux);
    if (sim) {
        data->point.x = sx;
        data->point.y = sy;
        data->state = sim_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
        return;
    }
    touch_point_t p;
    if (touch_ready() && touch_read(&p) == ESP_OK && p.pressed) {
        int x, y;
        display_from_native(s_orient, p.x, p.y, &x, &y);
        last.x = x;
        last.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
    data->point = last;
}

/* Tab5 Keyboard: one character per press/release pair */
static void keys_read_cb(lv_indev_t *indev, lv_indev_data_t *data)
{
    (void)indev;
    static char buf[32];
    static int len, pos;
    static bool released = true;
    static uint32_t key;
    if (!released) {                       /* second half of the previous key */
        data->key = key;
        data->state = LV_INDEV_STATE_RELEASED;
        released = true;
        data->continue_reading = pos < len;
        return;
    }
    if (pos >= len) {
        len = kbd_read(buf, sizeof(buf));
        pos = 0;
    }
    if (pos >= len) {
        data->key = key;
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    const unsigned char c = (unsigned char)buf[pos++];
    key = c == '\b'               ? LV_KEY_BACKSPACE
        : c == 0x7F               ? LV_KEY_DEL
        : c == '\r' || c == '\n' ? LV_KEY_ENTER
        : c == 0x1B               ? LV_KEY_ESC
        : c;                         /* KBD_KEY_UP..LEFT already equal LV_KEY_UP..LEFT */
    data->key = key;
    data->state = LV_INDEV_STATE_PRESSED;
    released = false;
    data->continue_reading = true;
}

/* ---- task ------------------------------------------------------------------ */

static void lvgl_task(void *arg)
{
    (void)arg;
    for (;;) {
        uint32_t wait = 10;
        if (tab5_lvgl_lock(-1)) {
            wait = lv_timer_handler();
            tab5_lvgl_unlock();
        }
        wait = wait == LV_NO_TIMER_READY || wait > 30 ? 30 : wait < 1 ? 1 : wait;
        vTaskDelay(pdMS_TO_TICKS(wait));
    }
}

esp_err_t tab5_lvgl_start(const tab5_lvgl_config_t *cfg)
{
    const tab5_lvgl_config_t def = TAB5_LVGL_CONFIG_DEFAULT();
    if (!cfg) {
        cfg = &def;
    }
    ESP_RETURN_ON_FALSE(!s_disp, ESP_ERR_INVALID_STATE, TAG, "already started");
    const display_info_t *di = display_info();
    ESP_RETURN_ON_FALSE(di, ESP_ERR_INVALID_STATE, TAG, "display not initialised (tab5_init)");
    s_lock = xSemaphoreCreateRecursiveMutex();
    ESP_RETURN_ON_FALSE(s_lock, ESP_ERR_NO_MEM, TAG, "lock");

    /* one frame buffer, always on screen: the PPA writes the changed areas into it */
    s_fb = di->fb[0];
    display_flip(s_fb);
    s_orient = cfg->orientation;

    lv_init();
    lv_tick_set_cb(tick_ms);

    const int w = display_logical_width(s_orient), h = display_logical_height(s_orient);
    const int bw = display_logical_width(DISPLAY_LANDSCAPE);      /* widest logical row */
    const size_t buf_bytes = (size_t)bw * CONFIG_TAB5_LVGL_BUF_LINES * 2;
    void *b1 = heap_caps_aligned_calloc(128, 1, buf_bytes, MALLOC_CAP_SPIRAM);
    void *b2 = heap_caps_aligned_calloc(128, 1, buf_bytes, MALLOC_CAP_SPIRAM);
    ESP_RETURN_ON_FALSE(b1 && b2, ESP_ERR_NO_MEM, TAG, "draw buffers (2 x %u KB)", (unsigned)(buf_bytes >> 10));

    s_disp = lv_display_create(w, h);
    lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(s_disp, b1, b2, buf_bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(s_disp, flush_cb);

    s_touch = lv_indev_create();                 /* also carries simulated taps */
    lv_indev_set_type(s_touch, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_touch, touch_read_cb);
    lv_indev_set_display(s_touch, s_disp);
    if (cfg->touch && !touch_ready()) {
        ESP_LOGW(TAG, "touch not initialised: pointer only reports simulated taps");
    }

    lv_group_t *g = lv_group_create();
    lv_group_set_default(g);
    if (cfg->keyboard) {
        s_keys = lv_indev_create();
        lv_indev_set_type(s_keys, LV_INDEV_TYPE_KEYPAD);
        lv_indev_set_read_cb(s_keys, keys_read_cb);
        lv_indev_set_display(s_keys, s_disp);
        lv_indev_set_group(s_keys, g);
        if (!kbd_ready()) {
            ESP_LOGW(TAG, "keyboard driver not running (kbd_init): no hardware key input");
        }
    }
    if (cfg->autorotate) {
        if (imu_ready()) {
            lv_timer_create(autorotate_cb, 100, NULL);
        } else {
            ESP_LOGW(TAG, "IMU not initialised: autorotate off");
        }
    }
    ESP_RETURN_ON_FALSE(xTaskCreate(lvgl_task, "lvgl", CONFIG_TAB5_LVGL_TASK_STACK, NULL,
                                    CONFIG_TAB5_LVGL_TASK_PRIORITY, NULL) == pdPASS,
                        ESP_ERR_NO_MEM, TAG, "task");
    ESP_LOGI(TAG, "LVGL %d.%d.%d up: %dx%d %s, 2 x %u KB draw buffers (PSRAM), PPA rotation",
             LVGL_VERSION_MAJOR, LVGL_VERSION_MINOR, LVGL_VERSION_PATCH, w, h,
             s_orient == DISPLAY_LANDSCAPE ? "landscape" : "portrait", (unsigned)(buf_bytes >> 10));
    return ESP_OK;
}
