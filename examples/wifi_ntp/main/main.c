/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * wifi_ntp — connect to Wi-Fi through the ESP32-C6 and show the network time.
 *
 * net_service_start() does the Wi-Fi work in its own task: powers the C6,
 * brings up the link, connects with the stored network and reconnects after a
 * drop. Time is the app's part: on every connection the callback wakes
 * time_task, which fetches NTP and writes it to the RTC. An LVGL timer
 * refreshes the labels once per second.
 */
#include <string.h>
#include "tab5.h"
#include "tab5_lvgl.h"
#include "net.h"
#include "systime.h"
#include "storage.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "wifi_ntp";

static lv_obj_t *s_state, *s_net, *s_time;
static TaskHandle_t s_time_task;

/* Runs in the net service task: keep it short. NTP blocks for seconds, so it
 * only wakes time_task. The UI polls the state, so no LVGL calls here. */
static void on_net_event(net_event_t ev, esp_err_t err)
{
    ESP_LOGI(TAG, "net: %s (%s)", net_state_str(net_state()), esp_err_to_name(err));
    if (ev == NET_EV_CONNECTED && s_time_task) {
        xTaskNotifyGive(s_time_task);
    }
}

/* After every connection: NTP -> system clock -> RTC. NTP runs over UDP, so retry. */
static void time_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        esp_err_t e = ESP_FAIL;
        for (int attempt = 1; attempt <= 3 && e != ESP_OK; attempt++) {
            e = systime_sync_ntp(8000);
        }
        char buf[48];
        systime_format_local(buf, sizeof(buf));
        ESP_LOGI(TAG, "NTP: %s, local time %s", esp_err_to_name(e), buf);
    }
}

/* LVGL timer: runs in the LVGL task, so LVGL calls are safe without the lock */
static void refresh(lv_timer_t *t)
{
    net_status_t st;
    net_get_status(&st);
    lv_label_set_text_fmt(s_state, "Wi-Fi: %s", net_state_str(net_state()));
    if (st.connected) {
        lv_label_set_text_fmt(s_net, "%s  %s  %d dBm  ch %d", st.ssid, st.ip, st.rssi, st.channel);
    } else {
        lv_label_set_text(s_net, "-");
    }
    char buf[48];
    systime_format_local(buf, sizeof(buf));
    lv_label_set_text_fmt(s_time, "%s  (from %s)", buf, systime_source_str(systime_source()));
}

static void build_ui(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(scr, 32, 0);
    lv_obj_set_style_pad_row(scr, 24, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_40, 0);
    lv_label_set_text(title, "Wi-Fi and time");
    s_state = lv_label_create(scr);
    s_net = lv_label_create(scr);
    s_time = lv_label_create(scr);
    lv_timer_create(refresh, 1000, NULL);
    refresh(NULL);
}

/* First run without a stored network: try the one from menuconfig, if any. */
static void connect_from_config(void)
{
    char ssid[33];
    if (net_has_saved(ssid, sizeof(ssid))) {
        ESP_LOGI(TAG, "stored network: %s", ssid);
        return;
    }
    if (!CONFIG_EXAMPLE_WIFI_SSID[0]) {
        ESP_LOGW(TAG, "no stored network: set one in menuconfig (Example: Wi-Fi) "
                      "or connect once with the diagnostics app");
        return;
    }
    for (int i = 0; i < 300 && !net_ready(); i++) {   /* the service brings the link up (<= 30 s) */
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    /* stores the network on success; the service sees the connection and reports it */
    esp_err_t e = net_connect(CONFIG_EXAMPLE_WIFI_SSID, CONFIG_EXAMPLE_WIFI_PASSWORD, 20000);
    ESP_LOGI(TAG, "connect to %s: %s", CONFIG_EXAMPLE_WIFI_SSID, esp_err_to_name(e));
}

void app_main(void)
{
    ESP_ERROR_CHECK(tab5_init(NULL));                 /* first: releases SDIO D3 before the C6 is powered */

    /* Wi-Fi credentials live in NVS. storage_nvs_init() never erases: an unreadable NVS (full,
     * or written by a newer IDF) is reported and kept, and the example runs on without a stored
     * network. To recover, ask the user first ("Erase all settings?", safe answer "Keep") and
     * only on yes call storage_nvs_erase(STORAGE_CONFIRM_ERASE), as apps/diagnostics does. */
    if (storage_nvs_init() != ESP_OK) {
        ESP_LOGW(TAG, "NVS %s: no stored network, nothing saved, nothing erased",
                 storage_nvs_state_str(storage_nvs_state()));
    }

    xTaskCreate(time_task, "time", 4096, NULL, 2, &s_time_task);
    net_set_callback(on_net_event);
    ESP_ERROR_CHECK(net_service_start());             /* start early: esp_hosted is already running */

    ESP_ERROR_CHECK(tab5_lvgl_start(NULL));
    tab5_lvgl_lock(-1);
    build_ui();
    tab5_lvgl_unlock();

    connect_from_config();
}
