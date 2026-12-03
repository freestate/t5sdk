/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/time.h>
#include "systime.h"
#include "board.h"
#include "esp_netif_sntp.h"
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "esp_check.h"

static const char *TAG = "systime";

static volatile systime_source_t s_src;

const char *systime_source_str(systime_source_t s)
{
    return s == SYSTIME_NTP ? "NTP" : s == SYSTIME_RTC ? "RTC" : "not set";
}

systime_source_t systime_source(void)
{
    return s_src;
}

/* UTC broken-down time -> epoch, independent of TZ (days-from-civil, H. Hinnant) */
static time_t utc_to_epoch(const struct tm *t)
{
    int y = t->tm_year + 1900, m = t->tm_mon + 1;
    y -= m <= 2;
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + t->tm_mday - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const long days = (long)era * 146097 + (long)doe - 719468;
    return (time_t)days * 86400 + t->tm_hour * 3600 + t->tm_min * 60 + t->tm_sec;
}

esp_err_t systime_init(void)
{
    setenv("TZ", CONFIG_SYSTIME_TZ, 1);
    tzset();
    struct tm rt;
    esp_err_t e = board_rtc_get_utc(&rt);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "RTC holds no valid time (%s): clock not set until NTP", esp_err_to_name(e));
        return ESP_ERR_INVALID_STATE;
    }
    struct timeval tv = { .tv_sec = utc_to_epoch(&rt) };
    settimeofday(&tv, NULL);
    s_src = SYSTIME_RTC;
    char buf[40];
    systime_format_local(buf, sizeof(buf));
    ESP_LOGI(TAG, "system clock from RTC: %s", buf);
    return ESP_OK;
}

/* SNTP needs any network interface that is up (Wi-Fi via net, Ethernet, ...) */
static esp_err_t sntp_sync(uint32_t timeout_ms)
{
    static bool inited;
    if (!inited) {
        esp_sntp_config_t c = ESP_NETIF_SNTP_DEFAULT_CONFIG(CONFIG_SYSTIME_NTP_SERVER);
        ESP_RETURN_ON_ERROR(esp_netif_sntp_init(&c), TAG, "sntp init");
        inited = true;
    } else {
        esp_netif_sntp_start();
    }
    esp_err_t e = esp_netif_sntp_sync_wait(pdMS_TO_TICKS(timeout_ms));
    ESP_LOGI(TAG, "SNTP sync: %s", esp_err_to_name(e));
    return e;
}

esp_err_t systime_sync_ntp(uint32_t timeout_ms)
{
    ESP_RETURN_ON_ERROR(sntp_sync(timeout_ms), TAG, "NTP");
    time_t now = time(NULL);
    struct tm utc;
    gmtime_r(&now, &utc);
    s_src = SYSTIME_NTP;
    esp_err_t e = board_rtc_set_utc(&utc);
    char buf[40];
    systime_format_local(buf, sizeof(buf));
    ESP_LOGI(TAG, "system clock from NTP: %s, RTC %s", buf, e == ESP_OK ? "updated" : "write FAILED");
    return e;
}

void systime_format_local(char *buf, size_t len)
{
    if (s_src == SYSTIME_NONE) {
        snprintf(buf, len, "not set");
        return;
    }
    time_t now = time(NULL);
    struct tm loc;
    localtime_r(&now, &loc);
    strftime(buf, len, "%Y-%m-%d %H:%M:%S %Z", &loc);
}
