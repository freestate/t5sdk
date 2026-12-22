/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Wi-Fi station over the ESP32-C6 (esp_wifi_remote + esp_hosted 3.x, SDIO).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "net.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_hosted.h"
#include "sdkconfig.h"

/* esp_hosted's constructor start (before app_main) resets the C6 while it has no power,
 * and board_c6_power_on() then holds it in reset: Wi-Fi never comes up (verified on
 * hardware with esp_hosted 3.0.10). net_init() starts esp_hosted itself instead. */
#if CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN
#error "t5sdk net: set CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n in sdkconfig.defaults (see documentation/HARDWARE_TRAPS.md #2)"
#endif
#include "nvs.h"
#include "board.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_timer.h"

static const char *TAG = "net";

#define BIT_GOT_IP     BIT0
#define BIT_FAIL       BIT1
#define BIT_SCAN_DONE  BIT2

static EventGroupHandle_t s_ev;
static SemaphoreHandle_t s_op;           /* serialises scan / connect (service vs. actions) */
static net_event_cb_t s_cb;
static volatile net_state_t s_state;
static TaskHandle_t s_service;
static esp_netif_t *s_sta;
static bool s_ready;
static bool s_wifi_inited;                /* esp_wifi_init() done: not repeated on a retry */
static char s_fw[36] = "-";               /* "major.minor.patch", three uint32 */

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        xEventGroupSetBits(s_ev, BIT_SCAN_DONE);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        ESP_LOGW(TAG, "disconnected (reason %d)", d ? d->reason : -1);
        xEventGroupClearBits(s_ev, BIT_GOT_IP);
        xEventGroupSetBits(s_ev, BIT_FAIL);
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        ESP_LOGI(TAG, "got IP " IPSTR, IP2STR(&e->ip_info.ip));
        xEventGroupSetBits(s_ev, BIT_GOT_IP);
    }
}

bool net_ready(void)
{
    return s_ready;
}

const char *net_c6_firmware(void)
{
    return s_fw;
}

esp_err_t net_init(uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (s_ready) {
        return ESP_OK;
    }
    /* the C6 must be powered (board_c6_power_on: RESET low, rail, pull-ups). Checked before
     * anything is created, so this documented error leaves no state behind. */
    ESP_RETURN_ON_FALSE(board_c6_powered(), ESP_ERR_INVALID_STATE, TAG, "C6 not powered");

    /* Every step below runs once and is remembered, so a retry after any failure resumes where
     * it stopped. A second default STA netif in particular must never be created: ESP-IDF
     * refuses the duplicate "WIFI_STA_DEF" key and esp_netif_create_default_wifi_sta() then
     * aborts on assert(netif). esp_hosted_init/connect_to_slave are idempotent themselves. */
    if (!s_ev) {
        s_ev = xEventGroupCreate();
        ESP_RETURN_ON_FALSE(s_ev, ESP_ERR_NO_MEM, TAG, "event group");
    }
    if (!s_op) {
        s_op = xSemaphoreCreateMutex();
        ESP_RETURN_ON_FALSE(s_op, ESP_ERR_NO_MEM, TAG, "op lock");
    }
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    esp_err_t e = esp_event_loop_create_default();
    ESP_RETURN_ON_FALSE(e == ESP_OK || e == ESP_ERR_INVALID_STATE, e, TAG, "event loop");
    if (!s_sta) {
        s_sta = esp_netif_create_default_wifi_sta();
        ESP_RETURN_ON_FALSE(s_sta, ESP_FAIL, TAG, "STA netif");
    }

    /* the C6 has power now: start the transport (SDMMC slot 1; the controller is shared with
     * the microSD slot, so initialise it under the board lock), then connect */
    ESP_RETURN_ON_FALSE(board_sdmmc_lock(5000), ESP_ERR_TIMEOUT, TAG, "SDMMC busy");
    int r = esp_hosted_init();
    board_sdmmc_unlock();
    ESP_RETURN_ON_FALSE(r == 0, ESP_FAIL, TAG, "esp_hosted_init failed (%d)", r);
    int r2 = esp_hosted_connect_to_slave();
    ESP_RETURN_ON_FALSE(r2 == 0, ESP_FAIL, TAG, "esp_hosted_connect_to_slave failed (%d)", r2);
    esp_hosted_coprocessor_fwver_t v = {0};
    if (esp_hosted_get_coprocessor_fwversion(&v) == 0) {
        snprintf(s_fw, sizeof(s_fw), "%lu.%lu.%lu", (unsigned long)v.major1, (unsigned long)v.minor1,
                 (unsigned long)v.patch1);
    }
    ESP_LOGI(TAG, "C6 co-processor firmware %s", s_fw);

    if (!s_wifi_inited) {
        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        ESP_RETURN_ON_ERROR(esp_wifi_init(&cfg), TAG, "esp_wifi_init");
        s_wifi_inited = true;
    }
    /* a failed handler registration is returned to the caller, not an abort; a retry re-registers
     * safely (esp_event overwrites a duplicate registration of the same handler) */
    ESP_RETURN_ON_ERROR(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL), TAG,
                        "wifi event handler");
    ESP_RETURN_ON_ERROR(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL), TAG,
                        "ip event handler");
    ESP_RETURN_ON_ERROR(esp_wifi_set_storage(WIFI_STORAGE_RAM), TAG, "storage");
    ESP_RETURN_ON_ERROR(esp_wifi_set_mode(WIFI_MODE_STA), TAG, "mode");
    ESP_RETURN_ON_ERROR(esp_wifi_start(), TAG, "start");
    s_ready = true;
    ESP_LOGI(TAG, "Wi-Fi STA up over ESP32-C6");
    return ESP_OK;
}

static int cmp_rssi(const void *a, const void *b)
{
    return ((const net_ap_t *)b)->rssi - ((const net_ap_t *)a)->rssi;
}

static int scan_locked(net_ap_t *aps, int max, uint32_t timeout_ms);

int net_scan(net_ap_t *aps, int max, uint32_t timeout_ms)
{
    if (!s_ready || xSemaphoreTake(s_op, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return -1;
    }
    int n = scan_locked(aps, max, timeout_ms);
    xSemaphoreGive(s_op);
    return n;
}

static int scan_locked(net_ap_t *aps, int max, uint32_t timeout_ms)
{
    xEventGroupClearBits(s_ev, BIT_SCAN_DONE);
    wifi_scan_config_t sc = { .show_hidden = false };
    if (esp_wifi_scan_start(&sc, false) != ESP_OK) {
        return -1;
    }
    if (!(xEventGroupWaitBits(s_ev, BIT_SCAN_DONE, pdTRUE, pdFALSE, pdMS_TO_TICKS(timeout_ms)) & BIT_SCAN_DONE)) {
        esp_wifi_scan_stop();
        ESP_LOGW(TAG, "scan timeout");
        return -1;
    }
    uint16_t n = 0;
    esp_wifi_scan_get_ap_num(&n);
    wifi_ap_record_t *rec = calloc(n ? n : 1, sizeof(*rec));
    if (!rec) {
        esp_wifi_clear_ap_list();
        return -1;
    }
    esp_wifi_scan_get_ap_records(&n, rec);
    int out = 0;
    for (int i = 0; i < n && out < max; i++) {
        if (!rec[i].ssid[0]) {
            continue;                         /* hidden */
        }
        bool dup = false;                     /* one entry per SSID (strongest AP) */
        for (int k = 0; k < out; k++) {
            if (!strcmp(aps[k].ssid, (const char *)rec[i].ssid)) {
                dup = true;
                if (rec[i].rssi > aps[k].rssi) {
                    aps[k].rssi = rec[i].rssi;
                    aps[k].channel = rec[i].primary;
                }
            }
        }
        if (dup) {
            continue;
        }
        strlcpy(aps[out].ssid, (const char *)rec[i].ssid, sizeof(aps[out].ssid));
        aps[out].rssi = rec[i].rssi;
        aps[out].channel = rec[i].primary;
        aps[out].secured = rec[i].authmode != WIFI_AUTH_OPEN;
        out++;
    }
    free(rec);
    qsort(aps, out, sizeof(*aps), cmp_rssi);
    ESP_LOGI(TAG, "scan: %u APs, %d networks", n, out);
    return out;
}

static esp_err_t save_creds(const char *ssid, const char *pass)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open("wifi", NVS_READWRITE, &h), TAG, "nvs");
    nvs_set_str(h, "ssid", ssid);
    nvs_set_str(h, "pass", pass);
    esp_err_t e = nvs_commit(h);
    nvs_close(h);
    return e;
}

static esp_err_t connect_locked(const char *ssid, const char *pass, uint32_t timeout_ms);

/* Zero a secret in a local that is about to die. A plain memset there is a dead store the compiler
 * may remove; the volatile writes cannot be dropped (explicit_bzero semantics). */
static void wipe(void *p, size_t n)
{
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n--) {
        *v++ = 0;
    }
}

esp_err_t net_connect(const char *ssid, const char *pass, uint32_t timeout_ms)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    ESP_RETURN_ON_FALSE(xSemaphoreTake(s_op, pdMS_TO_TICKS(timeout_ms)) == pdTRUE, ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = connect_locked(ssid, pass, timeout_ms);
    xSemaphoreGive(s_op);
    return e;
}

static esp_err_t connect_locked(const char *ssid, const char *pass, uint32_t timeout_ms)
{
    wifi_config_t wc = {0};
    strlcpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strlcpy((char *)wc.sta.password, pass, sizeof(wc.sta.password));
    wc.sta.threshold.authmode = pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;

    esp_wifi_disconnect();
    xEventGroupClearBits(s_ev, BIT_GOT_IP | BIT_FAIL);
    ESP_RETURN_ON_ERROR(esp_wifi_set_config(WIFI_IF_STA, &wc), TAG, "set_config");
    ESP_LOGI(TAG, "connecting to '%s'", ssid);
    ESP_RETURN_ON_ERROR(esp_wifi_connect(), TAG, "connect");
    EventBits_t b = xEventGroupWaitBits(s_ev, BIT_GOT_IP | BIT_FAIL, pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    if (b & BIT_GOT_IP) {
        save_creds(ssid, pass);
        return ESP_OK;
    }
    esp_wifi_disconnect();
    return (b & BIT_FAIL) ? ESP_FAIL : ESP_ERR_TIMEOUT;
}

bool net_has_saved(char *ssid_out, size_t len)
{
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    size_t l = len;
    bool ok = nvs_get_str(h, "ssid", ssid_out, &l) == ESP_OK && ssid_out[0];
    nvs_close(h);
    return ok;
}

static esp_err_t load_creds(char ssid[33], char pass[65])
{
    ssid[0] = pass[0] = 0;
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READONLY, &h) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    size_t l1 = 33, l2 = 65;
    esp_err_t e = nvs_get_str(h, "ssid", ssid, &l1);
    if (e == ESP_OK) {
        nvs_get_str(h, "pass", pass, &l2);
    }
    nvs_close(h);
    return (e == ESP_OK && ssid[0]) ? ESP_OK : ESP_ERR_NOT_FOUND;
}

esp_err_t net_connect_saved(uint32_t timeout_ms)
{
    char ssid[33], pass[65];
    esp_err_t e = load_creds(ssid, pass);
    if (e == ESP_OK) {
        e = net_connect(ssid, pass, timeout_ms);
    }
    wipe(pass, sizeof(pass));
    return e;
}

/* ---- background service ---------------------------------------------------- */

const char *net_state_str(net_state_t st)
{
    switch (st) {
    case NET_STARTING:       return "starting";
    case NET_LINK_FAILED:    return "no link to C6";
    case NET_NO_CREDENTIALS: return "no network stored";
    case NET_CONNECTING:     return "connecting";
    case NET_CONNECTED:      return "connected";
    case NET_RETRY_WAIT:     return "waiting to retry";
    case NET_AUTO_OFF:       return "auto-connect off";
    default:                 return "idle";
    }
}

net_state_t net_state(void)
{
    return s_state;
}

void net_set_callback(net_event_cb_t cb)
{
    s_cb = cb;
}

/* ---- auto-connect setting (NVS "net"/"auto"; not in "wifi", which net_forget() erases) ---- */
static volatile int s_auto = -1;            /* -1 = not loaded yet */
static volatile bool s_kick;                /* setting switched on: try at once */

bool net_get_autoconnect(void)
{
    if (s_auto < 0) {
        uint8_t v = 1;
        nvs_handle_t h;
        if (nvs_open("net", NVS_READONLY, &h) == ESP_OK) {
            nvs_get_u8(h, "auto", &v);
            nvs_close(h);
        }
        s_auto = v ? 1 : 0;
    }
    return s_auto == 1;
}

esp_err_t net_set_autoconnect(bool on)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open("net", NVS_READWRITE, &h), TAG, "nvs");
    esp_err_t e = nvs_set_u8(h, "auto", on ? 1 : 0);
    if (e == ESP_OK) {
        e = nvs_commit(h);
    }
    nvs_close(h);
    ESP_RETURN_ON_ERROR(e, TAG, "nvs write");
    s_auto = on ? 1 : 0;
    if (on) {
        s_kick = true;
    }
    ESP_LOGI(TAG, "auto-connect %s", on ? "on" : "off");
    return ESP_OK;
}

static void emit(net_event_t ev, esp_err_t err)
{
    if (s_cb) {
        s_cb(ev, err);
    }
}

static void service_task(void *arg)
{
    s_state = NET_STARTING;
    esp_err_t e = board_c6_power_on();          /* idempotent; safe order RESET -> rail -> pull-ups */
    if (e == ESP_OK) {
        e = net_init(0);
    }
    if (e != ESP_OK) {
        s_state = NET_LINK_FAILED;
        emit(NET_EV_LINK_FAIL, e);
        s_service = NULL;
        vTaskDelete(NULL);
    }
    emit(NET_EV_LINK_UP, ESP_OK);
    bool was_up = false;
    int backoff_ms = 0;
    int64_t next_try = 0;
    for (;;) {
        const bool up = xEventGroupGetBits(s_ev) & BIT_GOT_IP;
        if (up != was_up) {
            was_up = up;
            s_state = up ? NET_CONNECTED : NET_RETRY_WAIT;
            if (up) {
                backoff_ms = 0;
            } else {
                next_try = esp_timer_get_time() + 2000 * 1000LL;   /* AP reboots etc.: short pause */
            }
            emit(up ? NET_EV_CONNECTED : NET_EV_DISCONNECTED, ESP_OK);
        }
        const int64_t now = esp_timer_get_time();
        if (s_kick) {
            s_kick = false;
            next_try = now;
            backoff_ms = 0;
        }
        if (!up && !net_get_autoconnect()) {
            if (s_state != NET_AUTO_OFF) {
                s_state = NET_AUTO_OFF;
                emit(NET_EV_AUTO_OFF, ESP_OK);
            }
        } else if (!up && now >= next_try) {
            char ssid[33], pass[65];
            if (load_creds(ssid, pass) != ESP_OK) {
                if (s_state != NET_NO_CREDENTIALS) {
                    s_state = NET_NO_CREDENTIALS;
                    emit(NET_EV_NO_CREDENTIALS, ESP_ERR_NOT_FOUND);
                }
                next_try = now + 5000 * 1000LL;
            } else if (xSemaphoreTake(s_op, 0) == pdTRUE) {     /* a manual connect/scan has priority */
                s_state = NET_CONNECTING;
                e = connect_locked(ssid, pass, CONFIG_NET_CONNECT_TIMEOUT_MS);
                xSemaphoreGive(s_op);
                if (e != ESP_OK) {
                    backoff_ms = backoff_ms ? backoff_ms * 2 : 2000;
                    backoff_ms = backoff_ms > CONFIG_NET_RETRY_MAX_MS ? CONFIG_NET_RETRY_MAX_MS : backoff_ms;
                    next_try = esp_timer_get_time() + (int64_t)backoff_ms * 1000;
                    s_state = NET_RETRY_WAIT;
                    ESP_LOGW(TAG, "auto-connect to '%s' failed (%s), retry in %d s", ssid, esp_err_to_name(e),
                             backoff_ms / 1000);
                    emit(NET_EV_CONNECT_FAILED, e);
                }
            }
            wipe(pass, sizeof(pass));
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

esp_err_t net_service_start(void)
{
    if (s_service) {
        return ESP_OK;
    }
    return xTaskCreate(service_task, "net_svc", 6144, NULL, 3, &s_service) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

esp_err_t net_forget(void)
{
    nvs_handle_t h;
    ESP_RETURN_ON_ERROR(nvs_open("wifi", NVS_READWRITE, &h), TAG, "nvs");
    nvs_erase_all(h);
    esp_err_t e = nvs_commit(h);
    nvs_close(h);
    if (s_ready) {
        esp_wifi_disconnect();
    }
    return e;
}

void net_get_status(net_status_t *st)
{
    memset(st, 0, sizeof(*st));
    if (!s_ready || !(xEventGroupGetBits(s_ev) & BIT_GOT_IP)) {
        return;
    }
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        st->connected = true;
        strlcpy(st->ssid, (const char *)ap.ssid, sizeof(st->ssid));
        st->rssi = ap.rssi;
        st->channel = ap.primary;
    }
    esp_netif_ip_info_t ip;
    if (esp_netif_get_ip_info(s_sta, &ip) == ESP_OK) {
        snprintf(st->ip, sizeof(st->ip), IPSTR, IP2STR(&ip.ip));
    }
}

