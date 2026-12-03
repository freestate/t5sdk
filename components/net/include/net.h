/*
 * Wi-Fi for the Tab5: the ESP32-P4 has no radio; esp_wifi_remote + esp_hosted
 * forward the standard esp_wifi API over SDIO to the ESP32-C6.
 * All calls are bounded by timeouts (POST rule: nothing may stall).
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

/** Netif + event loop + Wi-Fi STA over the C6. Idempotent. */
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
/** SNTP (pool.ntp.org): set the system clock. Requires a connection. */
esp_err_t net_sntp_sync(uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
