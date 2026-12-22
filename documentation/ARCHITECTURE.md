# t5sdk — architecture

How the SDK is put together, and why. Read this before you change a component or build on it.
For the individual functions see each component's `README.md` (index: [API.md](API.md));
for pins and buses see [HARDWARE.md](HARDWARE.md).

## 1. Layers

```
  your app (app_main)                      apps/diagnostics (self-test, not part of the SDK)
        │                                        │  post · probes · tests · ui_status
        ▼                                        ▼
  ┌───────────────┐  ┌──────────────────────────────────────────────────────────┐
  │  tab5_lvgl    │  │ tab5   — tab5_init(): one-call bring-up                  │  convenience
  └──────┬────────┘  └───────────────────────────┬──────────────────────────────┘
         ▼                                       ▼
  display · touch · kbd · imu · audio · camera · net · systime · storage           device drivers
         │                                       │
         ▼                                       ▼
  board  — internal I2C bus + recovery, IO expanders, rails, reset lines,          board layer
           C6 power-up, INA226, RTC
         │
         ▼
  ESP-IDF 5.5 (+ esp_codec_dev, esp_video, esp_hosted 3 / esp_wifi_remote, LVGL 9.2)
```

- **`board`** is the only component that touches the IO expanders and owns the internal
  I2C bus. Everything else goes through it.
- **Device drivers** each wrap one chip or subsystem. They depend on `board` (and `display`
  for `tab5_lvgl`), never on each other's internals.
- **`tab5`** and **`tab5_lvgl`** add nothing new to the hardware: they call the drivers in
  the right order and connect them to LVGL. An app can skip both and call the drivers itself.
- **Hardware never depends on UI.** No SDK component includes LVGL (except `tab5_lvgl`),
  the diagnostics registry or any drawing code. The diagnostics app reaches the screen only
  through its own `post_ui.h` interface.

| Component | Depends on (public · private) |
|---|---|
| `board` | esp_driver_i2c, esp_driver_gpio · esp_timer |
| `display` | esp_lcd · board, LEDC, PPA |
| `touch` | board · GPIO |
| `kbd` | — · board, I2C, GPIO |
| `imu` | board |
| `audio` | — · board, I2S, I2C, esp_codec_dev |
| `camera` | — · board, nvs_flash, esp_video, esp_cam_sensor |
| `net` | esp_wifi, esp_netif, esp_event · board, nvs_flash, esp_wifi_remote, esp_hosted |
| `systime` | — · board, esp_netif, lwip |
| `storage` | esp_driver_sdmmc, sdmmc, fatfs · board, nvs_flash, esp_partition, joltwallet/littlefs |
| `tab5` | — · board, display, touch, imu, kbd, systime, esp_timer |
| `tab5_lvgl` | lvgl, display · touch, kbd, imu |

## 2. Bring-up order

`tab5_init()` runs these steps. If you bring the board up by hand, keep the order: each
step fixes a trap found on real hardware.

| # | Step | Why it is here |
|---|---|---|
| 1 | `board_c6_early_pins()` | Keeps SDIO D3 (G8) from driving the still unpowered C6. With esp_hosted 2.x its constructor started SDIO before `app_main`; t5sdk now switches that auto-start off, so this is a safety net. |
| 2 | `board_i2c_init()` | Clocks out a slave that holds SDA low (e.g. after a reset mid-transfer), then creates the bus. |
| 3 | `board_power_init()` | The IO expanders keep their outputs across a P4 reset (speaker amp on, camera out of reset). Every owned output is put into a known safe state. |
| 4 | `board_lcd_reset()` | Resets panel and touch together. LCD_RST is released to input + pull-up, never driven high. |
| 5 | `display_init()` | DSI panel; both frame buffers cleared before the backlight comes on (no garbage flash). |
| 6 | `touch_init()`, `imu_init()`, `kbd_init()`, `systime_init()` | Optional parts: a failure only logs a warning. The IMU needs its 8 KB config image uploaded or reads zeros. |

Not started by `tab5_init()`, on purpose:

- **Wi-Fi** — `net_service_start()` powers the C6 itself (`board_c6_power_on()`: RESET low →
  WLAN_PWR_EN → settle → SDIO pull-ups; pull-ups before power would back-power the C6), then
  starts esp_hosted (`esp_hosted_init()`). esp_hosted's own start before `app_main` must be off
  (`CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n`): `net` refuses to build otherwise.
- **Audio** — `audio_init()`; the speaker amp stays off until `audio_speaker_enable()`.
- **Camera** — `camera_init()` releases CAM_RST only when the camera is used.

Fatal errors (I2C bus, expanders, display) are returned from `tab5_init()`; the app decides.

`tab5_init()` logs one line per step, numbered as in the table, with its result and duration,
then the total (measured on a Tab5; a failing fatal step logs `E tab5: [n] …: FAILED <error>`,
an optional one `W tab5: [n] …: <error>, continuing`):

```
I tab5: [3] IO expanders + safe state: ok (50 ms)
I tab5: [5] display: ok (1258 ms)
I tab5: [6] IMU: ok (298 ms)
I tab5: board up in 1989 ms: display 1, touch 1, imu 1, keyboard 1
```

Step 3 also logs the expander registers before and after the safe state, and names every
output it could not set (`safe state: E1.P1 SPK_EN -> LOW failed: …`) or had to skip because
its expander is absent.

## 3. Ownership

Shared hardware has exactly one owner, and the owner is visible in the API.

| Resource | Owner | How others use it |
|---|---|---|
| Internal I2C bus (G31/G32) | `board` | `board_i2c_*()` — one mutex around every transfer and every recovery |
| IO expander registers | `board` (private) | Reads: `board_iox_snapshot()`. Free pins only: `board_iox_output_write()` (refuses the rail, reset and `PWROFF_PULSE` pins with `ESP_ERR_NOT_ALLOWED`) |
| Power rails (SPK, EXT5V, USB5V, WLAN) | reference-counted per owner | `board_rail_set(rail, "owner", on)` — a rail stays on while any owner holds it |
| Reset lines (LCD, TP, CAM) | `board` | `board_reset_line(line, asserted)` |
| Keyboard bus (I2C1, G0/G1) | the `kbd` task | Characters through a queue: `kbd_read()` |
| SDIO + C6 RESET | esp_hosted (after `board_c6_power_on()`) | `net_*()` or the standard `esp_wifi` API |
| SDMMC controller (slot 0 microSD, slot 1 C6) | shared | Slot init/release under `board_sdmmc_lock()` (`storage`, `net`); each releases only its own slot |
| VFS (`/sdcard`, `/data`) | `storage` | Standard C file I/O; the microSD mount lifecycle belongs to `storage` (`storage_sd_ensure()`, events via `storage_sd_on_event()`) |
| I2S | `audio` | `audio_read()` / `audio_write()` |
| Frame buffers | `display` | `display_flip()`, `display_blit()`; LVGL through `tab5_lvgl` |

Never driven by the SDK on its own: the charger lines (`CHG_EN`, `nCHG_QC_EN`; an app may set
them with `board_iox_output_write()`) and `PWROFF_PULSE` (it switches the device off). The SDK
drives `PWROFF_PULSE` only when an app calls `board_pwroff_pulse()` explicitly (no SDK code
does; the pulse is not yet verified on hardware), and `board_iox_output_write()` refuses it.

Known gap: `esp_codec_dev` and `esp_video` (SCCB) use the I2C bus handle directly, so a bus
recovery is not serialised against them. They only talk while audio or camera are being set up.

### Shared resources and their locks

Where the table above names a shared owner or a mutex, this is the lock behind it. Every lock is
taken with a timeout (none blocks forever except where noted), and the caller gets an error,
not a hang, when it expires.

| Resource | Lock | Taken by | Held for | Wait limit |
|---|---|---|---|---|
| Internal I2C bus, transfers and recoveries | `s_xfer` mutex in `board_i2c.c` | every `board_i2c_*()` call, the bus recovery | one transaction (per-transfer timeout `CONFIG_TAB5_I2C_XFER_TIMEOUT_MS`, default 50 ms) | 4 x the transfer timeout |
| I2C device-handle table | `s_dev_lock` in `board_i2c.c` | `board_i2c_*()` before the transfer (released before `s_xfer` is taken) | one table lookup / insert | 4 x the transfer timeout |
| One IO expander's registers | per-chip mutex (`pi4ioe5v6408.c`) | `board` read-modify-write of an expander register | one read + one write | 8 x the transfer timeout |
| Power-rail owner table | `s_rail_lock` in `board_power.c` | `board_rail_set()` | the owner update + one expander write | 500 ms |
| SDMMC controller (slot 0 microSD, slot 1 C6) | `board_sdmmc_lock()` | `storage` around SD mount / unmount, `net_init()` around `esp_hosted_init()` | one slot init or release (not the transfers: the IDF driver serialises those) | caller's timeout (`storage` and `net`: 5 s) |
| microSD mount state | module lock in `storage_sd.c` | all `storage_sd_*()` calls | one state change (mount, unmount, ensure) | 5 s |
| Internal flash FS state | module lock in `storage_flash.c` | `storage_flash` calls | one state change | 5 s |
| Wi-Fi scan / connect | `s_op` mutex in `net_wifi.c` | `net_scan()`, `net_connect()`, the `net_svc` auto-connect (try-only, it yields to a manual call) | one whole scan or connect | the caller's `timeout_ms` |
| LVGL | recursive mutex, `tab5_lvgl_lock()` | the `lvgl` task around every tick; any other task touching LVGL | one LVGL call sequence | the caller's timeout (`-1` = forever) |

**Rule: never hold one lock while taking another.** Application code takes one of these at a
time and releases it before the next. The SDK itself nests only inside these fixed chains,
always downwards, never back up:

- `s_rail_lock` -> expander lock -> `s_xfer` (a rail change writes one expander register)
- `storage_sd` module lock -> `board_sdmmc_lock()` (a mount or unmount inits or releases slot 0)

No SDK code takes `tab5_lvgl_lock()` while holding any other lock. Callbacks from `storage_sd`
(`storage_sd_on_event()`) and `net` (`net_set_callback()`) are delivered with no SDK lock held,
so they may take the LVGL lock to update the UI. LVGL event callbacks already
run with the LVGL lock held, so a `storage_*()` or `board_*()` call from a callback nests below
LVGL; that order is safe, but keep long-blocking calls (`net_scan()`, `net_connect()`, a mount)
out of callbacks: they stall the UI for their whole timeout. Run them in a task and post the
result back under the lock.

## 4. Tasks and threading

The SDK creates these tasks; everything else runs in the caller's task.

| Task | Created by | Priority | Stack | Job |
|---|---|---|---|---|
| `lvgl` | `tab5_lvgl_start()` | 4 (`CONFIG_TAB5_LVGL_TASK_PRIORITY`) | 8 KB | LVGL timer handler, input devices, autorotate |
| `kbd` | `kbd_init()` | 3 | 3 KB | Keyboard hot-plug (ACK every 1 s), event reads → queue |
| `net_svc` | `net_service_start()` | 3 | 6 KB | Link up, auto-connect, reconnect with back-off |

Rules:

- **LVGL** runs in its own task. From any other task wrap LVGL calls in
  `tab5_lvgl_lock()` / `tab5_lvgl_unlock()`. Event callbacks already run in the LVGL task.
- **Single-consumer calls** — `touch_read()`, `imu_orientation_update()`, `camera_grab()`,
  `kbd_read()`: call each from one task only. With `tab5_lvgl` that task is the LVGL task.
- **Thread-safe** — `board_*` functions once `tab5_init()` (or the board init calls) has run, `display_blit()`, `audio_set_volume()` while
  another task streams, `tab5_lvgl_set_orientation()`, all `storage_*` functions (SDMMC slot changes under
  `board_sdmmc_lock()`). The component READMEs state this per function.
- **Callbacks** from `net` (`net_set_callback()`) run in the `net_svc` task: keep them short,
  and take the LVGL lock before touching the UI.

## 5. Bounded calls and errors

- **Nothing waits forever.** Every I2C transfer has a timeout
  (`CONFIG_TAB5_I2C_XFER_TIMEOUT_MS`); every blocking call takes a `timeout_ms` or has a fixed
  upper bound (`display_flip()` ≤ 50 ms). The exception is explicit: `tab5_lvgl_lock(-1)`.
- **I2C recovery at runtime.** A transfer that times out, or fails while SDA/SCL are held low,
  triggers a bus reset (9 clocks + STOP), at most once per `CONFIG_TAB5_I2C_RECOVER_MIN_MS`.
  Error counters per address: `board_i2c_errors()`, `board_i2c_recoveries()`.
- **Errors are `esp_err_t`.** Missing optional hardware (keyboard unplugged, RTC never set) is a
  state, not a crash: `kbd_present()`, `systime_source()`, `ESP_ERR_INVALID_STATE` /
  `ESP_ERR_NOT_FOUND`.
- **Background services retry.** The Wi-Fi service reconnects with back-off (2 s up to
  `CONFIG_NET_RETRY_MAX_MS`). Network time is the app's job: on `NET_EV_CONNECTED`, wake a
  task of your own that calls `systime_sync_ntp()` (it blocks; never call it in the callback).
  `examples/wifi_ntp` shows this.

## 6. Configuration

Today options come from Kconfig (`idf.py menuconfig`); `sdkconfig.defaults` of each app carries
everything the board needs. Init functions that take a config struct (`tab5_init()`,
`tab5_lvgl_start()`) accept `NULL` for the defaults.

Planned for Arduino (see [ROADMAP.md](ROADMAP.md) §5): every Kconfig option the SDK reads
becomes a runtime setting with the Kconfig value as its default, because a precompiled
Arduino core has a fixed `sdkconfig`.

## 7. Building an app on the SDK

Each app is its own ESP-IDF project. List only the SDK components you use:

```cmake
cmake_minimum_required(VERSION 3.16)
set(SDK "${CMAKE_CURRENT_LIST_DIR}/../../components")   # path to t5sdk/components
set(EXTRA_COMPONENT_DIRS ${SDK}/board ${SDK}/display ${SDK}/touch ${SDK}/imu ${SDK}/kbd
                         ${SDK}/systime ${SDK}/tab5 ${SDK}/tab5_lvgl)
set(COMPONENTS main)          # build only what main (and its dependencies) need
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(my_app)
```

and in `main/CMakeLists.txt`: `idf_component_register(SRCS "main.c" PRIV_REQUIRES tab5 tab5_lvgl display)`.

**List only what you use, not the whole `components/` directory.** Every listed component is
built and linked, and brings its managed dependencies and required settings: `net`, for
example, needs the Wi-Fi block in `sdkconfig.defaults` even in an app without Wi-Fi.
(With esp_hosted 2.x, linking `net` even started SDIO at boot; t5sdk now prevents that.) `examples/hello_lvgl` is the reference setup.

## 8. The diagnostics app

`apps/diagnostics` is a separate app built on the SDK, not part of it:

- `post` — registry of tests, runner (one worker task per probe, cancellable, bounded),
  actions, deferred NVS writes, and the `post_ui.h` interface (choose, text input, frame view).
- `probes` / `tests` — one test per chip or bus; they use SDK APIs and `post_ui.h` only.
- `ui_status` — its own small renderer (no LVGL) that implements `post_ui.h`.

It is both the self-test for users and the proof that every SDK claim holds on hardware.

## 9. Co-processor (ESP32-C6)

`net_c6_firmware()` returns the C6 co-processor firmware as `"major.minor.patch"`, or `"-"`
when it is unknown. `net_init()` asks for it once, over esp_hosted RPC
(`esp_hosted_get_coprocessor_fwversion()`), right after the SDIO transport connects and before
Wi-Fi starts; `"-"` means `net_init()` has not run yet or the query failed. On a stock Tab5 it
reports `1.4.1`.

Expect one error line at every link start with esp_hosted 3.x (IDF 5.5): the C6 firmware 1.4.1
predates the host's version handshake, so the init event reports `coprocessor=0.0.0`, esp_hosted
logs `major version mismatch - OTA coprocessor from host` and falls back to RPC V2 (`Default RPC
to V2`). The fallback is complete for what `net` uses: scan, connect, DHCP, reconnect and the
version query itself (which then answers `1.4.1`). DeckOS runs this pairing on every boot
(2026-12-06 to 12-08) and gates its own connect on the query: an unknown version (`"-"`) counts
as a link failure before any association is tried. Updating the C6 firmware (the "OTA" the log
suggests) is outside this SDK.

