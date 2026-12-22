/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Wi-Fi for the Tab5: the ESP32-P4 has no radio; esp_wifi_remote + esp_hosted
 * forward the standard esp_wifi API over SDIO to the ESP32-C6.
 * All calls are bounded by timeouts (SDK rule: nothing may stall).
 * Credentials are stored in NVS (namespace "wifi", plain text): the app must call
 * nvs_flash_init() before using this component.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char ssid[33];
    int8_t rssi;
    uint8_t channel;
    bool secured;
} net_ap_t;

typedef struct {
    bool connected;
    char ssid[33];
    char ip[16];
    int8_t rssi;
    uint8_t channel;
} net_status_t;

/** Netif + event loop + Wi-Fi STA over the C6. Idempotent. Needs board_c6_power_on() first
 *  (ESP_ERR_INVALID_STATE otherwise, and nothing is created); net_service_start() does both.
 *  Safe to call again after any error: each step runs once, a retry resumes where it stopped.
 *  timeout_ms is not used yet: the call is bounded by esp_hosted's own RPC timeouts. */
esp_err_t net_init(uint32_t timeout_ms);
bool net_ready(void);
/** C6 co-processor firmware version string ("2.x.y"), "-" if unknown. */
const char *net_c6_firmware(void);

/** Blocking scan, results sorted by RSSI (strongest first). Returns count. */
int net_scan(net_ap_t *aps, int max, uint32_t timeout_ms);
/** Connect and wait for an IP. On success the credentials are stored (NVS). */
esp_err_t net_connect(const char *ssid, const char *pass, uint32_t timeout_ms);
/** Connect with stored credentials, if any (ESP_ERR_NOT_FOUND otherwise). */
esp_err_t net_connect_saved(uint32_t timeout_ms);
esp_err_t net_forget(void);
bool net_has_saved(char *ssid_out, size_t len);
void net_get_status(net_status_t *st);
/* ---- background service --------------------------------------------------
 * net_service_start(): one task powers the C6 (board_c6_power_on), brings up
 * the link (net_init),
 * connects with the stored credentials and reconnects after a drop with
 * back-off (2 s .. CONFIG_NET_RETRY_MAX_MS). Manual net_scan / net_connect
 * calls take precedence. Events go to the callback, called from that task. */
typedef enum {
    NET_IDLE = 0, NET_STARTING, NET_LINK_FAILED, NET_NO_CREDENTIALS, NET_CONNECTING, NET_CONNECTED, NET_RETRY_WAIT,
    NET_AUTO_OFF,       /* auto-connect switched off: no connect at start, no reconnect */
} net_state_t;

typedef enum {
    NET_EV_LINK_UP, NET_EV_LINK_FAIL, NET_EV_NO_CREDENTIALS, NET_EV_CONNECTED, NET_EV_DISCONNECTED,
    NET_EV_CONNECT_FAILED, NET_EV_AUTO_OFF,
} net_event_t;

typedef void (*net_event_cb_t)(net_event_t ev, esp_err_t err);

/** Starts the background service (task "net_svc"): powers the C6, runs net_init(), then
 *  auto-connects to the stored network and reconnects after drops, reporting through the
 *  callback. Returns ESP_OK at once if it is already running. If start-up fails the service
 *  reports NET_EV_LINK_FAIL and ends; calling net_service_start() again retries. */
esp_err_t net_service_start(void);
/** Auto-connect (default on), stored in NVS (namespace "net", kept by net_forget()).
 *  Off: the service neither connects at start nor reconnects after a drop; an existing
 *  connection is kept and net_connect() still works. On: the service tries at once. */
esp_err_t net_set_autoconnect(bool on);
bool net_get_autoconnect(void);
void net_set_callback(net_event_cb_t cb);
net_state_t net_state(void);
const char *net_state_str(net_state_t st);


#ifdef __cplusplus
}
#endif
