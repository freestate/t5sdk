/*
 * Wi-Fi station over the ESP32-C6 (esp_wifi_remote + esp_hosted 2.x, SDIO).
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
#include "nvs.h"
#include "esp_netif_sntp.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"

static const char *TAG = "net";

#define BIT_GOT_IP     BIT0
#define BIT_FAIL       BIT1
#define BIT_SCAN_DONE  BIT2

static EventGroupHandle_t s_ev;
static esp_netif_t *s_sta;
static bool s_ready;
static char s_fw[24] = "-";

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
    s_ev = xEventGroupCreate();
    ESP_RETURN_ON_FALSE(s_ev, ESP_ERR_NO_MEM, TAG, "event group");
    ESP_RETURN_ON_ERROR(esp_netif_init(), TAG, "netif");
    esp_err_t e = esp_event_loop_create_default();
    ESP_RETURN_ON_FALSE(e == ESP_OK || e == ESP_ERR_INVALID_STATE, e, TAG, "event loop");
    s_sta = esp_netif_create_default_wifi_sta();

    /* esp_hosted configures the SDIO slot without internal pull-ups; the Tab5's
     * C6 lines need them (our own SDIO probe only enumerated with pull-ups).
     * The slot was set up in esp_hosted's constructor, so enable them now. */
    static const gpio_num_t sdio_pull[] = { TAB5_C6_SDIO_CMD, TAB5_C6_SDIO_D0, TAB5_C6_SDIO_D1,
                                            TAB5_C6_SDIO_D2, TAB5_C6_SDIO_D3 };
    for (size_t i = 0; i < sizeof(sdio_pull) / sizeof(sdio_pull[0]); i++) {
        gpio_pullup_en(sdio_pull[i]);
    }

    /* explicit connect to the C6 (transport may already be up from the constructor) */
    int r = esp_hosted_connect_to_slave();
    ESP_RETURN_ON_FALSE(r == 0, ESP_FAIL, TAG, "esp_hosted_connect_to_slave failed (%d)", r);
    esp_hosted_coprocessor_fwver_t v = {0};
    if (esp_hosted_get_coprocessor_fwversion(&v) == 0) {
        snprintf(s_fw, sizeof(s_fw), "%lu.%lu.%lu", (unsigned long)v.major1, (unsigned long)v.minor1,
                 (unsigned long)v.patch1);
    }
    ESP_LOGI(TAG, "C6 co-processor firmware %s", s_fw);

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_RETURN_ON_ERROR(esp_wifi_init(&cfg), TAG, "esp_wifi_init");
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL));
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

int net_scan(net_ap_t *aps, int max, uint32_t timeout_ms)
{
    if (!s_ready) {
        return -1;
    }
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

esp_err_t net_connect(const char *ssid, const char *pass, uint32_t timeout_ms)
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "not initialised");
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

esp_err_t net_connect_saved(uint32_t timeout_ms)
{
    char ssid[33] = "", pass[65] = "";
    nvs_handle_t h;
    if (nvs_open("wifi", NVS_READONLY, &h) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    size_t l1 = sizeof(ssid), l2 = sizeof(pass);
    esp_err_t e = nvs_get_str(h, "ssid", ssid, &l1);
    if (e == ESP_OK) {
        nvs_get_str(h, "pass", pass, &l2);
    }
    nvs_close(h);
    if (e != ESP_OK || !ssid[0]) {
        return ESP_ERR_NOT_FOUND;
    }
    return net_connect(ssid, pass, timeout_ms);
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

esp_err_t net_sntp_sync(uint32_t timeout_ms)
{
    static bool inited;
    if (!inited) {
        esp_sntp_config_t c = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
        ESP_RETURN_ON_ERROR(esp_netif_sntp_init(&c), TAG, "sntp init");
        inited = true;
    } else {
        esp_netif_sntp_start();
    }
    esp_err_t e = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(timeout_ms));
    ESP_LOGI(TAG, "SNTP sync: %s", esp_err_to_name(e));
    return e;
}
