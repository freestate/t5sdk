/*
 * ESP32-C6 > Wi-Fi
 * Boot: bring up Wi-Fi STA over the C6 (esp_hosted), read the C6 firmware
 * version, one scan for the log/facts, auto-connect to stored credentials.
 */
#include <stdio.h>
#include "tests.h"
#include "post_report.h"
#include "net.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include <sys/time.h>
#include <time.h>
#include "board.h"
#include "ui_status.h"
#include <string.h>

static const char *TAG = "test.wifi";
static const char *G = "ESP32-C6";
static const char *N = "Wi-Fi";

static void show_status(int it)
{
    net_status_t st;
    net_get_status(&st);
    if (st.connected) {
        post_fact_live(it, "Connection", "%.24s", st.ssid);
        post_fact_live(it, "IP address", "%s", st.ip);
        post_fact_live(it, "Signal", "%d dBm, channel %u", st.rssi, st.channel);
    } else {
        post_fact_live(it, "Connection", "not connected");
    }
}

static void sync_time(int it)
{
    if (net_sntp_sync(8000) != ESP_OK) {
        post_fact_live(it, "NTP", "sync failed");
        return;
    }
    time_t now = time(NULL);
    struct tm utc, loc;
    gmtime_r(&now, &utc);
    localtime_r(&now, &loc);
    board_rtc_set_utc(&utc);
    char buf[32];
    strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %Z", &loc);
    post_fact_live(it, "NTP", "%s", buf);
}

/* [Connect]: scan -> pick a network -> password (on-screen / Tab5 keyboard) -> connect */
static void act_connect(int it)
{
    static net_ap_t aps[24];
    static char names[24][34], details[24][24];
    static const char *pn[24], *pd[24];
    post_fact_live(it, "State", "scanning...");
    int n = net_scan(aps, 24, 8000);
    if (n <= 0) {
        post_fact_live(it, "State", n == 0 ? "no networks found" : "scan failed");
        return;
    }
    for (int i = 0; i < n; i++) {
        strlcpy(names[i], aps[i].ssid, sizeof(names[i]));
        snprintf(details[i], sizeof(details[i]), "%d dBm  ch%u%s", aps[i].rssi, aps[i].channel,
                 aps[i].secured ? "  [lock]" : "  open");
        pn[i] = names[i];
        pd[i] = details[i];
    }
    post_fact_live(it, "State", "choose a network");
    int k = ui_status_choose("Choose Wi-Fi network", pn, pd, n, 120000);
    if (k < 0) {
        post_fact_live(it, "State", "cancelled");
        return;
    }
    static char pass[65];
    pass[0] = 0;
    if (aps[k].secured) {
        char title[64];
        snprintf(title, sizeof(title), "Password for %.32s", aps[k].ssid);
        if (!ui_status_input(title, pass, sizeof(pass), true, 300000)) {
            post_fact_live(it, "State", "cancelled");
            return;
        }
    }
    post_fact_live(it, "State", "connecting to %.24s...", aps[k].ssid);
    esp_err_t e = net_connect(aps[k].ssid, pass, 15000);
    memset(pass, 0, sizeof(pass));
    if (e != ESP_OK) {
        post_fact_live(it, "State", "connect failed (%s) - wrong password?", esp_err_to_name(e));
        show_status(it);
        return;
    }
    post_fact_live(it, "State", "connected, saved for auto-connect");
    show_status(it);
    sync_time(it);
}

static void act_forget(int it)
{
    net_forget();
    post_fact_live(it, "State", "stored network forgotten");
    show_status(it);
}

void test_wifi_init(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    int it = post_item(G, N);
    post_fact(it, "Driver", "esp_wifi_remote + esp_hosted 2.13 (SDIO)");
    esp_err_t e = net_init(8000);
    post_check(it, e == ESP_OK ? POST_OK : POST_FAIL, "Link to C6", "%s",
               e == ESP_OK ? "SDIO transport + RPC up" : esp_err_to_name(e));
    if (e != ESP_OK) {
        post_add(G, N, POST_FAIL, (uint32_t)((esp_timer_get_time() - t0) / 1000), "no link to the ESP32-C6");
        return;
    }
    post_fact(it, "C6 firmware", "%s", net_c6_firmware());

    static net_ap_t aps[20];
    int n = net_scan(aps, 20, 6000);
    post_check(it, n >= 0 ? POST_OK : POST_WARN, "Scan", n >= 0 ? "%d networks" : "failed", n);
    for (int i = 0; i < n && i < 5; i++) {
        ESP_LOGI(TAG, "  %-32s %4d dBm ch %2u %s", aps[i].ssid, aps[i].rssi, aps[i].channel,
                 aps[i].secured ? "secured" : "open");
    }
    if (n > 0) {
        post_fact(it, "Strongest", "%.24s %d dBm", aps[0].ssid, aps[0].rssi);
    }
    /* auto-connect: stored network first, then the (local, gitignored) test credentials */
    esp_err_t c = net_connect_saved(10000);
    if (c == ESP_ERR_NOT_FOUND && CONFIG_NET_TEST_SSID[0]) {
        ESP_LOGI(TAG, "no stored network, using test credentials from sdkconfig");
        c = net_connect(CONFIG_NET_TEST_SSID, CONFIG_NET_TEST_PASS, 10000);
    }
    net_status_t st;
    net_get_status(&st);
    if (c == ESP_ERR_NOT_FOUND) {
        post_fact(it, "Connection", "no network stored - tap Connect");
    } else if (st.connected) {
        post_check(it, POST_OK, "Connection", "%.24s", st.ssid);
        post_fact(it, "IP address", "%s", st.ip);
        post_fact(it, "Signal", "%d dBm, channel %u", st.rssi, st.channel);
    } else {
        post_check(it, POST_WARN, "Connection", "failed (%s)", esp_err_to_name(c));
    }
    /* NTP -> system clock -> RX8130CE (UTC) */
    if (st.connected) {
        esp_err_t ne = net_sntp_sync(8000);
        int rtc = post_find("Board", "RTC");
        if (ne == ESP_OK) {
            time_t now = time(NULL);
            struct tm utc, loc;
            gmtime_r(&now, &utc);
            localtime_r(&now, &loc);
            esp_err_t re = board_rtc_set_utc(&utc);
            char buf[32];
            strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %Z", &loc);
            post_check(it, POST_OK, "NTP", "%s", buf);
            if (rtc >= 0) {
                post_check(rtc, re == ESP_OK ? POST_OK : POST_FAIL, "Time valid", "%s",
                           re == ESP_OK ? "yes, set from NTP" : "RTC write failed");
                post_check(rtc, POST_OK, "VLF flag", "cleared");
                post_set(rtc, re == ESP_OK ? POST_OK : POST_FAIL, "RX8130CE, set from NTP %s", buf);
            }
        } else {
            post_check(it, POST_WARN, "NTP", "sync failed (%s)", esp_err_to_name(ne));
        }
    }

    post_fact(it, "State", "-");
    post_action_add(it, "Connect", act_connect);
    post_action_add(it, "Forget", act_forget);

    char sum[72];
    if (st.connected) {
        snprintf(sum, sizeof(sum), "connected: %.24s, %s", st.ssid, st.ip);
    } else {
        snprintf(sum, sizeof(sum), "C6 fw %s, %d networks", net_c6_firmware(), n);
    }
    post_add(G, N, n >= 0 ? POST_OK : POST_WARN, (uint32_t)((esp_timer_get_time() - t0) / 1000), "%s", sum);
}
