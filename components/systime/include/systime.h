/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * System time: RX8130CE RTC (UTC) -> system clock at boot, NTP -> system
 * clock -> RTC once the network is up. Local time zone from Kconfig.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <time.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SYSTIME_NONE = 0,   /* clock not set (RTC invalid, no NTP yet) */
    SYSTIME_RTC,        /* set from the RTC at boot */
    SYSTIME_NTP,        /* set from NTP (and written to the RTC) */
} systime_source_t;

/** Set TZ and load the system clock from the RTC. ESP_ERR_INVALID_STATE if the RTC holds no valid time. */
esp_err_t systime_init(void);
/** NTP sync over any network interface that is up, then write UTC to the RTC. Blocks up to timeout_ms. */
esp_err_t systime_sync_ntp(uint32_t timeout_ms);
systime_source_t systime_source(void);
const char *systime_source_str(systime_source_t s);
/** Local time as "YYYY-MM-DD HH:MM:SS TZ" (or "not set"). */
void systime_format_local(char *buf, size_t len);

#ifdef __cplusplus
}
#endif
