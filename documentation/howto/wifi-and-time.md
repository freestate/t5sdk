# How to connect to Wi-Fi and get the correct time

Example: [`examples/wifi_ntp`](../../examples/wifi_ntp) — a status page with the network, the
IP address and the local time.

The ESP32-P4 has no radio. Wi-Fi runs on the ESP32-C6 next to it; the `net` component talks
to it over SDIO, and from then on you can use the normal ESP-IDF `esp_wifi` API too.

## 1. Add the component and its settings

- `CMakeLists.txt`: add `${SDK}/net` and `${SDK}/storage` to `EXTRA_COMPONENT_DIRS`.
- `main/CMakeLists.txt`: `PRIV_REQUIRES … net systime storage`.
- `sdkconfig.defaults`: copy the Wi-Fi block from the example. All lines are required:
  `CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n` (otherwise the C6 is reset before it has
  power and never starts; `net` refuses to build without it —
  [hardware trap #2](../HARDWARE_TRAPS.md#2-the-c6-must-not-be-started-before-it-has-power-)), and
  the PSRAM buffer option ([trap #10](../HARDWARE_TRAPS.md#10-the-esp_hosted-buffers-do-not-fit-in-internal-ram-)).

## 2. Start the service

```c
ESP_ERROR_CHECK(tab5_init(NULL));        // first: it protects the C6 before it is powered
storage_nvs_init();                      // the network is stored in NVS; never erases (see the example)
net_set_callback(on_net_event);
ESP_ERROR_CHECK(net_service_start());    // powers the C6, then starts esp_hosted
```

`net_service_start()` starts a task that powers the C6, brings up the link, connects with the
stored network and reconnects after a drop (back-off 2 s … 60 s). It never blocks your code.

## 3. Give it a network

The service connects to the network stored in NVS. It gets there in one of two ways:

- **`net_connect(ssid, password, timeout_ms)`** — connects and, on success, stores the network.
  The example takes SSID and password from `idf.py menuconfig` → *Example: Wi-Fi*.
- **The diagnostics app** — `ESP32-C6 > Wi-Fi > Connect`. Apps with the default partition
  layout share the same NVS, so the network stays stored when you flash your own app.

`net_scan()` lists networks (strongest first) if you want to build your own picker.
`net_set_autoconnect(false)` keeps the service from connecting on its own (stored in NVS);
then only `net_connect()` connects.
`net_forget()` deletes the stored network. The password is stored in **plain text**.

## 4. Get the time

The RTC keeps the time while the Tab5 is off. `tab5_init()` loads it into the system clock
at boot, so `time()` / `localtime()` are right from the start once the clock was set once.

Setting it from the network is your app's job. `systime_sync_ntp()` blocks for up to its
timeout, so do not call it in the net callback (that would stall the Wi-Fi service). Wake a
task instead:

```c
static void on_net_event(net_event_t ev, esp_err_t err)      // runs in the net service task
{
    if (ev == NET_EV_CONNECTED) {
        xTaskNotifyGive(s_time_task);
    }
}

static void time_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        esp_err_t e = ESP_FAIL;
        for (int attempt = 1; attempt <= 3 && e != ESP_OK; attempt++) {   // NTP is UDP: retry
            e = systime_sync_ntp(8000);                                     // also writes the RTC
        }
    }
}
```

`systime_format_local()` gives `YYYY-MM-DD HH:MM:SS TZ`; `systime_source()` tells you whether
the clock came from the RTC or from NTP. The time zone is `CONFIG_SYSTIME_TZ`
(default `CET-1CEST,M3.5.0,M10.5.0/3`, Central Europe), the server `CONFIG_SYSTIME_NTP_SERVER`.

## 5. Watch the state

`net_state()` / `net_state_str()`: `starting`, `no network stored`, `connecting`, `connected`,
`waiting to retry`, `no link to C6`. `net_get_status()` adds SSID, IP, RSSI and channel. The example
polls them once per second from an LVGL timer, which runs in the LVGL task and needs no lock.
If you update LVGL from the callback instead, take `tab5_lvgl_lock()` first.

Measured on a Tab5: connected about 7 s after `net_service_start()`, NTP about 1 s later.
