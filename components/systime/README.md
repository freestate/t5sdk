# systime — RTC ⇄ system clock ⇄ NTP

| Function | Notes |
|---|---|
| `systime_init()` | Sets TZ (`CONFIG_SYSTIME_TZ`, default Europe/Berlin) and loads the clock from the RTC (UTC). `ESP_ERR_INVALID_STATE` if the RTC has no valid time |
| `systime_sync_ntp(timeout_ms)` | SNTP (`CONFIG_SYSTIME_NTP_SERVER`) over any interface that is up, then writes UTC to the RTC. Blocking |
| `systime_source()`, `systime_format_local()` | `RTC`, `NTP` or not set |

Does not depend on `net`: works with any network interface.
