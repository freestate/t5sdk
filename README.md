# t5sdk — Tab5 SDK

A base for building applications on the **M5Stack Tab5** (ESP32-P4 + ESP32-C6, 1280×720 MIPI-DSI
touch display, 16 MB flash, 32 MB PSRAM) without fighting the hardware: every peripheral
brought up in a verified order, bounded and thread-safe APIs, an LVGL port, and a
self-test app that proves a unit works.

Status: in development on ESP-IDF **v5.5** (tested with v5.5.6, ESP32-P4 rev v1.3). Arduino support is planned (see
[`documentation/ROADMAP.md`](documentation/ROADMAP.md)). Hardware notes are verified on a real Tab5 unless marked otherwise.

## Layout

| Path | What |
|---|---|
| `components/` | The SDK: one ESP-IDF component per subsystem, each with a `README.md` |
| `apps/diagnostics/` | Self-test (POST) app: checks every chip and bus, touch UI with live values and test actions |
| `examples/hello_lvgl/` | Minimal LVGL app: button, slider, text field (touch or Tab5 Keyboard), autorotate |
| `examples/wifi_ntp/` | Wi-Fi through the ESP32-C6, NTP time, RTC (LVGL status page) |
| `examples/camera_view/` | Camera live view drawn straight into the frame buffer (no LVGL) |
| `examples/sd_files/` | Files on the microSD card (FAT) and the internal flash (LittleFS), card hot-plug |
| `examples/audio_loop/` | Tone, record, play back: blocking audio in a worker task, LVGL buttons |
| `documentation/` | User docs: [getting started](documentation/GETTING_STARTED.md), [how-to guides](documentation/howto/README.md), [diagnostics](documentation/DIAGNOSTICS.md), [architecture](documentation/ARCHITECTURE.md), [API index](documentation/API.md), [hardware traps](documentation/HARDWARE_TRAPS.md), [hardware reference](documentation/HARDWARE.md) (pin map, verified status), [roadmap](documentation/ROADMAP.md) |
| `tools/` | `flash_stable.sh` (flash the latest release), `tab5_console.py` (drive the diagnostics console), `ci/check.py` (build, Kconfig, SPDX and docs checks; see [CONTRIBUTING.md](CONTRIBUTING.md)) |

## SDK components

| Component | Purpose |
|---|---|
| [`tab5`](components/tab5) | `tab5_init()`: one-call bring-up in the right order |
| [`tab5_lvgl`](components/tab5_lvgl) | LVGL 9 port: display with PPA rotation, touch, keyboard, IMU autorotate |
| [`board`](components/board) | I2C bus + recovery, IO expanders, rails and reset lines, C6 power-up, shared SDMMC lock, INA226, RTC |
| [`display`](components/display) | ST7121 MIPI-DSI panel, frame buffers, backlight, orientation mapping, PPA blit |
| [`touch`](components/touch) | ST7121 touch |
| [`kbd`](components/kbd) | Tab5 Keyboard accessory (A164): hot-plug, typing |
| [`imu`](components/imu) | BMI270 accelerometer, orientation |
| [`audio`](components/audio) | ES8388 speaker / headphones, ES7210 microphones |
| [`camera`](components/camera) | SC202CS camera via esp_video, tuned ISP, white balance |
| [`net`](components/net) | Wi-Fi over the ESP32-C6 (esp_hosted), background connect / reconnect |
| [`systime`](components/systime) | RTC ⇄ system clock ⇄ NTP |
| [`storage`](components/storage) | microSD (FAT), internal flash (LittleFS), NVS init |

## Quick start (ESP-IDF v5.5)

Step by step, including your own app and troubleshooting: [documentation/GETTING_STARTED.md](documentation/GETTING_STARTED.md).

```sh
. $IDF_PATH/export.sh
cd examples/hello_lvgl
idf.py set-target esp32p4
idf.py build flash monitor
```

A new app: copy `examples/hello_lvgl`, keep its `CMakeLists.txt` pattern — list the SDK
components you use in `EXTRA_COMPONENT_DIRS` and keep `set(COMPONENTS main)`. Each SDK
component brings its own managed dependencies and required settings (e.g. `net` needs its
Wi-Fi block in `sdkconfig.defaults`, `storage` a LittleFS partition for `/data`).

```c
#include "tab5.h"
#include "tab5_lvgl.h"

void app_main(void)
{
    ESP_ERROR_CHECK(tab5_init(NULL));        // board, display, touch, IMU, keyboard, clock
    ESP_ERROR_CHECK(tab5_lvgl_start(NULL));  // LVGL in its own task
    tab5_lvgl_lock(-1);
    lv_label_set_text(lv_label_create(lv_screen_active()), "Hello Tab5");
    tab5_lvgl_unlock();
}
```

## Diagnostics app

```sh
cd apps/diagnostics && idf.py set-target esp32p4 && idf.py build flash monitor
```

Boots in ~5 s to a touch UI: Core, Board, Display, IMU, Audio, Camera, ESP32-C6, Removable.
Every probe runs under a deadline; absent optional hardware is "not fitted", never a failure.
Test actions: audio record/play/tone, camera live view and white balance, Wi-Fi connect and
auto-connect switch, microSD speed test and mount/unmount, backlight slider, I2C bus recovery,
on-screen keyboard. With `CONFIG_T5SDK_DEBUG_CONSOLE` the USB serial port
accepts commands (`items`, `show`, `act`, `tap`, `tasks`, …), driven by `tools/tab5_console.py`.
User guide (results, manual tests, bug reports): [documentation/DIAGNOSTICS.md](documentation/DIAGNOSTICS.md).

## Hardware notes the SDK takes care of

- esp_hosted must not start the ESP32-C6 link before `app_main`: the C6 has no power yet. The
  SDK starts it after the power-up sequence and `net` refuses to build with the auto-start on.
- ESP-IDF 5.5 builds for ESP32-P4 rev ≥ 3.0 by default; the Tab5 (rev v1.3) needs
  `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y`.
- The IO expanders keep their state across a P4 reset: a safe state is applied on every boot.
- `i2c_master_bus_reset()` takes no driver lock: recovering during another transfer crashes
  the I2C ISR — all transfers and recoveries are serialised.
- The touch controller needs the full report read, or the finger never lifts.

All of them, with cause and fix: [documentation/HARDWARE_TRAPS.md](documentation/HARDWARE_TRAPS.md).

## Licence

t5sdk is **source-available**, not open source: it is licensed under the
[PolyForm Noncommercial License 1.0.0](LICENSE).

- Free for personal, hobby, educational, research and non-profit use.
- **Commercial use needs a separate licence** from the author: ask via
  [GitHub issues](https://github.com/freestate/t5sdk/issues).
- Third-party parts keep their own licences (Apache-2.0, MIT, BSD-3-Clause, ESPRESSIF MIT): see
  [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md). Ship it with every firmware you distribute.
- Contributions: see [`CONTRIBUTING.md`](CONTRIBUTING.md).




>[!NOTE]
> Disclaimer & License
>• AI-Assisted Development: Parts or all of this codebase were created using agentic AI workflows.
>• Compliance: Every effort has been made to respect applicable laws, regulations, and third-party rights during development.
>• No Warranty: The software is provided "as is" without warranty. Audit and test thoroughly before relying on it.
>• License: Available strictly for noncommercial purposes under the PolyForm Noncommercial License 1.0.0.



Earlier versions were published under AGPL-3.0; copies obtained under that licence keep it.
