# net — Wi-Fi over the ESP32-C6

The P4 has no radio: `esp_wifi_remote` + `esp_hosted` (SDIO, 20 MHz) forward the standard
`esp_wifi` API to the C6 (co-processor firmware 1.4.1 on the tested unit).

| Function | Notes |
|---|---|
| `net_service_start()` | Background task: powers the C6, brings up the link, connects with the stored credentials, reconnects with back-off (2 s … `CONFIG_NET_RETRY_MAX_MS`) |
| `net_set_callback(cb)` | `NET_EV_LINK_UP / LINK_FAIL / NO_CREDENTIALS / CONNECTED / DISCONNECTED / CONNECT_FAILED`, called from the service task |
| `net_scan()`, `net_connect()` | Manual scan / connect (credentials are stored on success). Take precedence over the service |
| `net_forget()`, `net_get_status()`, `net_state()` | |

Required `sdkconfig.defaults` (see `apps/diagnostics/`): `CONFIG_ESP32P4_TAB5_C6_BOARD`,
`CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH=y` (the preset's active-low leaves the C6 in reset),
`CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y` (internal RAM is too small),
`CONFIG_ESP_HOSTED_SDIO_CLOCK_FREQ_KHZ=20000`.

Linking this component links esp_hosted, whose constructor runs at boot: call
`board_c6_early_pins()` first (or `tab5_init()`), and start the service early.
Credentials are stored in NVS (namespace `wifi`) in plain text (NVS encryption: open decision).
The app must call `nvs_flash_init()` first, or nothing is stored and `net_has_saved()` is always false.
