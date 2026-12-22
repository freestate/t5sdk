/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * ESP32-C6 > Wi-Fi
 * Boot: only starts the net service (link to the C6, auto-connect, reconnect)
 * and returns at once; the service reports through on_net(), which also runs
 * the NTP sync (systime) after every new connection.
 * Buttons: [Connect] scan -> choose -> password -> connect (stored), [Forget] (asks first).
 */
#include <stdio.h>
#include <string.h>
#include "tests.h"
#include "post_report.h"
#include "net.h"
#include "systime.h"
#include "post_ui.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "test.wifi";
static const char *G = "ESP32-C6";
static const char *N = "Wi-Fi";

static int s_it = -1;
static int64_t s_t0;

static void show_status(int it)
{
    net_status_t st;
    net_get_status(&st);
    if (st.connected) {
        post_fact_live(it, "Connection", "%.24s", st.ssid);
        post_fact_live(it, "IP address", "%s", st.ip);
        post_fact_live(it, "Signal", "%d dBm, channel %u", st.rssi, st.channel);
    } else {
        post_fact_live(it, "Connection", "%s", net_state_str(net_state()));
    }
}

/* NTP -> system clock -> RTC; result on the Wi-Fi and the RTC item */
static void sync_time(int it)
{
    esp_err_t e = ESP_FAIL;
    for (int attempt = 1; attempt <= 3 && e != ESP_OK; attempt++) {     /* NTP over UDP: retry */
        e = systime_sync_ntp(8000);
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "NTP attempt %d/3 failed: %s", attempt, esp_err_to_name(e));
        }
    }
    char buf[40];
    systime_format_local(buf, sizeof(buf));
    int rtc = post_find("Board", "RTC");
    if (e != ESP_OK) {
        post_check(it, POST_WARN, "NTP", "sync failed (%s)", esp_err_to_name(e));
        return;
    }
    post_check(it, POST_OK, "NTP", "%s", buf);
    if (rtc >= 0) {
        post_check(rtc, POST_OK, "Time valid", "yes, set from NTP");
        post_check(rtc, POST_OK, "VLF flag", "cleared");
        post_set(rtc, POST_OK, "RX8130CE, set from NTP %s", buf);
    }
}

/* net service events (net_svc task) */
static void on_net(net_event_t ev, esp_err_t err)
{
    const int it = s_it;
    net_status_t st;
    switch (ev) {
    case NET_EV_LINK_UP:
        post_check(it, POST_OK, "Link to C6", "SDIO transport + RPC up");
        post_fact(it, "C6 firmware", "%s", net_c6_firmware());
        post_duration(it, (uint32_t)((esp_timer_get_time() - s_t0) / 1000));
        break;
    case NET_EV_LINK_FAIL:
        post_check(it, POST_FAIL, "Link to C6", "%s", esp_err_to_name(err));
        post_summary(it, "no link to the ESP32-C6");
        break;
    case NET_EV_NO_CREDENTIALS:
        post_fact(it, "Connection", "no network stored - tap Connect");
        post_summary(it, "C6 fw %s, no network stored", net_c6_firmware());
        break;
    case NET_EV_CONNECTED:
        net_get_status(&st);
        post_check(it, POST_OK, "Connection", "%.24s", st.ssid);
        post_fact(it, "IP address", "%s", st.ip);
        post_fact(it, "Signal", "%d dBm, channel %u", st.rssi, st.channel);
        post_summary(it, "connected: %.24s, %s", st.ssid, st.ip);
        sync_time(it);
        break;
    case NET_EV_DISCONNECTED:
        post_fact(it, "Connection", "lost - reconnecting");
        post_summary(it, "disconnected, reconnecting");
        break;
    case NET_EV_CONNECT_FAILED:
        post_fact(it, "Connection", "failed (%s), retrying", esp_err_to_name(err));
        post_summary(it, "auto-connect failed, retrying");
        break;
    case NET_EV_AUTO_OFF:
        post_fact(it, "Connection", "auto-connect off - tap Connect");
        post_summary(it, "C6 fw %s, auto-connect off", net_c6_firmware());
        break;
    }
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
        post_fact_live(it, "State", n == 0 ? "no networks found" : "scan failed (link down / busy)");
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
    int k = post_ui_choose("Choose Wi-Fi network", pn, pd, n, 120000);
    if (k < 0) {
        post_fact_live(it, "State", "cancelled");
        return;
    }
    static char pass[65];
    pass[0] = 0;
    if (aps[k].secured) {
        char title[64];
        snprintf(title, sizeof(title), "Password for %.32s", aps[k].ssid);
        if (!post_ui_input(title, pass, sizeof(pass), true, 300000)) {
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
    show_status(it);              /* NTP follows via the service's CONNECTED event */
}

static void show_auto(int it)
{
    post_fact_live(it, "Auto-connect", "%s", net_get_autoconnect() ? "ON - connects at boot, reconnects"
                                                                    : "OFF - only with Connect");
}

/* [Auto-connect]: toggle, stored in NVS (kept by Forget) */
static void act_auto(int it)
{
    esp_err_t e = net_set_autoconnect(!net_get_autoconnect());
    if (e != ESP_OK) {
        post_fact_live(it, "State", "auto-connect: save failed (%s)", esp_err_to_name(e));
    }
    show_auto(it);
}

/* [Forget]: deletes SSID + password from NVS, so it asks first (Cancel is the safe answer;
 * no UI or a timeout also cancel). Re-entering needs the password, which may not be at hand. */
static void act_forget(int it)
{
    char ssid[33] = "";
    if (!net_has_saved(ssid, sizeof(ssid))) {
        post_fact_live(it, "State", "no stored network");
        return;
    }
    static const char *const ask[] = { "Cancel", "Forget" };
    const char *det[] = { "keep the stored network", ssid };
    if (post_ui_choose("Forget the stored network?", ask, det, 2, 30000) != 1) {
        post_fact_live(it, "State", "forget cancelled");
        return;
    }
    esp_err_t e = net_forget();
    if (e == ESP_OK) {
        post_fact_live(it, "State", "stored network forgotten");
    } else {
        post_fact_live(it, "State", "forget failed: %s", esp_err_to_name(e));
    }
    show_status(it);
}

void test_wifi_init(void *arg)
{
    (void)arg;
    s_t0 = esp_timer_get_time();
    s_it = post_item(G, N);
    post_fact(s_it, "Driver", "esp_wifi_remote + esp_hosted 3.0 (SDIO)");
    post_fact(s_it, "Service", "background: auto-connect, reconnect");
    show_auto(s_it);
    post_fact(s_it, "Connection", "starting");
    post_fact(s_it, "State", "-");
    post_action_add(s_it, "Connect", act_connect);
    post_action_add(s_it, "Forget", act_forget);
    post_action_add_instant(s_it, "Auto-connect", act_auto);
    net_set_callback(on_net);
    esp_err_t e = net_service_start();
    post_add(G, N, e == ESP_OK ? POST_OK : POST_FAIL, 0, e == ESP_OK ? "starting link to the C6" : "service start failed");
    ESP_LOGI(TAG, "net service %s", e == ESP_OK ? "started" : "FAILED");
}
