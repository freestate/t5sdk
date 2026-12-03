/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * hello_lvgl — the smallest useful app on the Tab5 SDK.
 *
 *   tab5_init()        board, display, touch, IMU, Tab5 Keyboard, clock
 *   tab5_lvgl_start()  LVGL with touch, keyboard and IMU autorotate
 *
 * Tap the button, type into the field (on-screen keyboard or the Tab5 Keyboard
 * accessory), drag the slider to change the backlight, turn the Tab5 to rotate.
 */
#include "tab5.h"
#include "tab5_lvgl.h"
#include "display.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "hello";

static lv_obj_t *s_btn, *s_count, *s_orient, *s_ta, *s_kb;
static int s_taps;

static void on_button(lv_event_t *e)
{
    s_taps++;
    lv_label_set_text_fmt(s_count, "Tapped %d x", s_taps);
    ESP_LOGI(TAG, "button tapped (%d)", s_taps);
}

static void on_slider(lv_event_t *e)
{
    display_backlight(lv_slider_get_value(lv_event_get_target(e)));
}

static void on_text(lv_event_t *e)
{
    const lv_event_code_t code = lv_event_get_code(e);
    if (!s_kb) {
        return;                                 /* events during setup */
    }
    if (code == LV_EVENT_CLICKED && lv_event_get_target(e) == s_ta) {
        /* a tap opens the on-screen keyboard; the Tab5 Keyboard types without it */
        lv_keyboard_set_textarea(s_kb, s_ta);
        lv_obj_remove_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
    } else if (code == LV_EVENT_READY || code == LV_EVENT_CANCEL) {
        lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);
        ESP_LOGI(TAG, "text: \"%s\"", lv_textarea_get_text(s_ta));
    }
}

static void on_resolution(lv_event_t *e)
{
    lv_display_t *d = lv_event_get_target(e);
    lv_label_set_text_fmt(s_orient, "%s  %d x %d",
                          tab5_lvgl_get_orientation() == DISPLAY_LANDSCAPE ? "Landscape" : "Portrait",
                          (int)lv_display_get_horizontal_resolution(d), (int)lv_display_get_vertical_resolution(d));
}

static void build_ui(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(scr, 24, 0);
    lv_obj_set_style_pad_row(scr, 20, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_40, 0);
    lv_label_set_text(title, "Hello Tab5");

    s_orient = lv_label_create(scr);
    lv_obj_set_style_text_font(s_orient, &lv_font_montserrat_20, 0);

    s_btn = lv_button_create(scr);
    lv_obj_set_size(s_btn, 360, 100);
    lv_obj_add_event_cb(s_btn, on_button, LV_EVENT_CLICKED, NULL);
    lv_obj_t *bl = lv_label_create(s_btn);
    lv_label_set_text(bl, LV_SYMBOL_OK "  Tap me");
    lv_obj_center(bl);

    s_count = lv_label_create(scr);
    lv_label_set_text(s_count, "Tapped 0 x");

    lv_obj_t *slider = lv_slider_create(scr);
    lv_obj_set_width(slider, LV_PCT(60));
    lv_slider_set_range(slider, 5, 100);
    lv_slider_set_value(slider, display_info()->backlight_pct, LV_ANIM_OFF);
    lv_obj_add_event_cb(slider, on_slider, LV_EVENT_VALUE_CHANGED, NULL);

    s_ta = lv_textarea_create(scr);
    lv_obj_set_width(s_ta, LV_PCT(80));
    lv_textarea_set_one_line(s_ta, true);
    lv_textarea_set_placeholder_text(s_ta, "Type here (touch or Tab5 Keyboard)");
    lv_obj_add_event_cb(s_ta, on_text, LV_EVENT_ALL, NULL);
    lv_group_focus_obj(s_ta);                  /* hardware keys go to the text field */

    s_kb = lv_keyboard_create(lv_layer_top());  /* on-screen keyboard, shown on demand */
    lv_obj_set_size(s_kb, LV_PCT(100), LV_PCT(45));
    lv_obj_align(s_kb, LV_ALIGN_BOTTOM_MID, 0, 0);
    lv_obj_add_event_cb(s_kb, on_text, LV_EVENT_ALL, NULL);
    lv_obj_add_flag(s_kb, LV_OBJ_FLAG_HIDDEN);

    lv_display_add_event_cb(tab5_lvgl_display(), on_resolution, LV_EVENT_RESOLUTION_CHANGED, NULL);
    lv_obj_send_event(scr, LV_EVENT_REFRESH, NULL);
    lv_label_set_text_fmt(s_orient, "%s  %d x %d",
                          tab5_lvgl_get_orientation() == DISPLAY_LANDSCAPE ? "Landscape" : "Portrait",
                          (int)lv_display_get_horizontal_resolution(NULL), (int)lv_display_get_vertical_resolution(NULL));
}

#if CONFIG_EXAMPLE_SELFTEST
static void log_stats(const char *when)
{
    tab5_lvgl_stats_t st;
    tab5_lvgl_get_stats(&st);
    ESP_LOGI(TAG, "selftest %s: %lu flushes, %llu px, slowest %lu us", when, (unsigned long)st.flushes,
             (unsigned long long)st.flushed_px, (unsigned long)st.flush_us_max);
}

static void selftest(void)
{
    vTaskDelay(pdMS_TO_TICKS(1500));
    log_stats("first frame");
    lv_area_t a;
    tab5_lvgl_lock(-1);
    lv_obj_get_coords(s_btn, &a);
    tab5_lvgl_unlock();
    tab5_lvgl_simulate_tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, 150);
    vTaskDelay(pdMS_TO_TICKS(600));
    ESP_LOGI(TAG, "selftest tap: %s (taps = %d)", s_taps == 1 ? "PASS" : "FAIL", s_taps);
    tab5_lvgl_set_orientation(DISPLAY_PORTRAIT);
    vTaskDelay(pdMS_TO_TICKS(800));
    tab5_lvgl_lock(-1);
    const char *txt = lv_label_get_text(s_orient);
    lv_obj_get_coords(s_btn, &a);
    tab5_lvgl_unlock();
    ESP_LOGI(TAG, "selftest portrait: label '%s'", txt);
    tab5_lvgl_simulate_tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2, 150);
    vTaskDelay(pdMS_TO_TICKS(600));
    ESP_LOGI(TAG, "selftest tap in portrait: %s (taps = %d)", s_taps == 2 ? "PASS" : "FAIL", s_taps);
    log_stats("after rotation");
    tab5_lvgl_set_orientation(DISPLAY_LANDSCAPE);
}
#endif

void app_main(void)
{
    ESP_ERROR_CHECK(tab5_init(NULL));               /* defaults: display, touch, keyboard, IMU, clock */
    ESP_ERROR_CHECK(tab5_lvgl_start(NULL));         /* landscape, autorotate, touch + keyboard */

    tab5_lvgl_lock(-1);
    build_ui();
    tab5_lvgl_unlock();
    ESP_LOGI(TAG, "UI ready");
#if CONFIG_EXAMPLE_SELFTEST
    selftest();
#endif
}
