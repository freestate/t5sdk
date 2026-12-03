# net — Wi-Fi over the ESP32-C6

The P4 has no radio: `esp_wifi_remote` + `esp_hosted` (SDIO, 20 MHz) forward the standard
`esp_wifi` API to the C6 (co-processor firmware 1.4.1 on the tested unit).

| Function | Notes |
|---|---|
| `net_service_start()` | Background task: powers the C6, brings up the link, connects with the stored credentials, reconnects with back-off (2 s … `CONFIG_NET_RETRY_MAX_MS`) |
| `net_set_callback(cb)` | `NET_EV_LINK_UP / LINK_FAIL / NO_CREDENTIALS / CONNECTED / DISCONNECTED / CONNECT_FAILED`, called from the service task |
| `net_scan()`, `net_connect()` | Manual scan / connect (credentials are stored on success). Take precedence over the service |
| `net_forget()`, `net_get_status()`, `net_state()` | |
| `net_set_autoconnect(on)`, `net_get_autoconnect()` | Default on. Off: no connect at start, no reconnect after a drop (state `NET_AUTO_OFF`, event `NET_EV_AUTO_OFF`); an existing connection is kept, `net_connect()` still works. Stored in NVS namespace `net`, so `net_forget()` keeps it |

Needs ESP-IDF >= 5.5 (esp_hosted 3.x). Required `sdkconfig.defaults` (see `examples/wifi_ntp/`):
`CONFIG_ESP32P4_TAB5_C6_BOARD=y` (pins, 4-bit SDIO, reset G15),
`CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n` (the C6 has no power before `app_main`;
`net_init()` starts esp_hosted after `board_c6_power_on()`; the build stops with `#error` otherwise),
`CONFIG_EH_HOST_PORT_DMA_PREFER_SPIRAM=y` (internal RAM is too small),
`CONFIG_ESP_HOSTED_HOST_SDIO_CLK_KHZ=20000` (verified; 40 MHz untested).

Call `tab5_init()` (or `board_c6_early_pins()`) first in `app_main`, and `nvs_flash_init()` before `net`.