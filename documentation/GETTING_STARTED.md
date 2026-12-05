# t5sdk — getting started

From nothing to your own app on the M5Stack Tab5 in about half an hour (most of it is the
ESP-IDF download). You will build the example, flash it, then create an app of your own.
Arduino support is planned (see [ROADMAP.md](ROADMAP.md)); this guide is for ESP-IDF.

## 1. What you need

- An **M5Stack Tab5** and a **USB-C data cable** (a charge-only cable will not show a port).
- A computer with Linux, macOS or Windows.
- **ESP-IDF v5.5** — t5sdk is developed and tested on **v5.5.6**. Version 5.4 is no longer supported
  (the Wi-Fi stack needs esp_hosted 3.x, which needs 5.5).
- Internet access on the first build: ESP-IDF downloads LVGL and the Espressif components the
  SDK uses (exact versions are pinned in each project's `dependencies.lock`).

## 2. Install ESP-IDF

Follow Espressif's guide for your system and pick **v5.5.6** (or the newest v5.5.x):
<https://docs.espressif.com/projects/esp-idf/en/v5.5.6/esp32p4/get-started/index.html>

Make sure the ESP32-P4 tools are installed (`./install.sh esp32p4`, or `all`). Then, in every
new terminal, load the environment:

```sh
. ~/esp/esp-idf/export.sh        # Linux / macOS; on Windows use the "ESP-IDF 5.5 CMD" shortcut
idf.py --version                 # should print v5.5.x
```

## 3. Get t5sdk

```sh
git clone https://github.com/freestate/t5sdk.git
cd t5sdk
```

## 4. Build and flash the example

Connect the Tab5 with the USB-C cable. It shows up as a USB serial port (USB-Serial/JTAG,
`303a:1001`): `/dev/ttyACM0` on Linux, `/dev/cu.usbmodem…` on macOS, `COMx` on Windows.

```sh
cd examples/hello_lvgl
idf.py set-target esp32p4                 # once per fresh checkout
idf.py build
idf.py -p /dev/ttyACM0 flash monitor      # your port here; Ctrl+] leaves the monitor
```

On the screen you should see **Hello Tab5**, the current orientation, a button, a slider and
a text field:

- tap the button — the counter goes up;
- drag the slider — the backlight changes;
- tap the text field — an on-screen keyboard opens (the Tab5 Keyboard accessory types directly);
- turn the Tab5 — the UI rotates between landscape and portrait.

The monitor shows the boot log: `tab5_init()` logs one line per bring-up step (`[1] … [6]`) and
ends with `board up in … ms: display 1, touch 1, imu 1, keyboard …`.

## 5. Your own app

An app is an ordinary ESP-IDF project that pulls in the SDK components it needs. Create it
anywhere — it does not have to live inside the t5sdk checkout:

```
my_app/
  CMakeLists.txt
  sdkconfig.defaults
  main/
    CMakeLists.txt
    main.c
```

Tell the build where t5sdk is (put this in your shell profile to make it permanent):

```sh
export T5SDK_PATH=/path/to/t5sdk
```

**`my_app/CMakeLists.txt`** — list only the SDK components you use:

```cmake
cmake_minimum_required(VERSION 3.16)
if(NOT DEFINED ENV{T5SDK_PATH})
    message(FATAL_ERROR "Set T5SDK_PATH to your t5sdk checkout")
endif()
set(SDK "$ENV{T5SDK_PATH}/components")
set(EXTRA_COMPONENT_DIRS ${SDK}/board ${SDK}/display ${SDK}/touch ${SDK}/imu ${SDK}/kbd
                         ${SDK}/systime ${SDK}/tab5 ${SDK}/tab5_lvgl)
set(COMPONENTS main)          # build only what main needs
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(my_app)
```

**`my_app/main/CMakeLists.txt`**:

```cmake
idf_component_register(SRCS "main.c"
                       PRIV_REQUIRES tab5 tab5_lvgl)
```

**`my_app/sdkconfig.defaults`** — copy `examples/hello_lvgl/sdkconfig.defaults`. It sets the
target and its chip revision, 16 MB flash, the 32 MB PSRAM, the CPU clock and the LVGL fonts. Without it the build
uses ESP-IDF's defaults and the app will not start on the Tab5.

**`my_app/main/main.c`**:

```c
#include "tab5.h"
#include "tab5_lvgl.h"

void app_main(void)
{
    ESP_ERROR_CHECK(tab5_init(NULL));         // board, display, touch, IMU, keyboard, clock
    ESP_ERROR_CHECK(tab5_lvgl_start(NULL));   // LVGL in its own task: touch, keyboard, autorotate

    tab5_lvgl_lock(-1);                       // LVGL calls from other tasks need the lock
    lv_obj_t *label = lv_label_create(lv_screen_active());
    lv_label_set_text(label, "Hello from my app");
    lv_obj_center(label);
    tab5_lvgl_unlock();
}
```

Build and flash it like the example:

```sh
cd my_app
idf.py set-target esp32p4
idf.py -p /dev/ttyACM0 build flash monitor
```

Two rules that save you a long debugging session:

1. **`tab5_init()` (or `board_c6_early_pins()`) is the first thing in `app_main`.**
2. **List only the SDK components you use** in `EXTRA_COMPONENT_DIRS`, not the whole
   `components/` directory. Every listed component is built; `net`, for example, then needs its
   Wi-Fi settings even if you never use Wi-Fi. [ARCHITECTURE.md](ARCHITECTURE.md) explains why.

## 6. Adding more hardware

Add the component to `EXTRA_COMPONENT_DIRS` and to `PRIV_REQUIRES` in `main/CMakeLists.txt`.
Some need extra lines in `sdkconfig.defaults` — copy them from
[`apps/diagnostics/sdkconfig.defaults`](../apps/diagnostics/sdkconfig.defaults), which uses everything.

| Component | You call | Extra `sdkconfig.defaults` |
|---|---|---|
| `audio` | `audio_init()`, `audio_write()`, `audio_read()` | — |
| `camera` | `camera_init()`, `camera_start()`, `camera_grab()` | The "Camera" block. The IPA path is relative to **your** project: point it at `$T5SDK_PATH/components/camera/ipa/sc202cs_tab5.json` |
| `storage` | `storage_sd_ensure()`, `storage_flash_mount()`, `storage_nvs_init()` | `CONFIG_FATFS_LFN_HEAP=y`; with camera + Wi-Fi `CONFIG_VFS_MAX_COUNT=16`; a LittleFS partition for `/data` ([howto/storage.md](howto/storage.md)) |
| `net` (Wi-Fi) | `nvs_flash_init()`, then `net_service_start()`, `net_connect()` | The "Wi-Fi via ESP32-C6" block, including `CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n` (the build stops without it) |

Step-by-step recipes with examples: [howto/](howto/README.md). Which function does what: [API.md](API.md). What each component expects, and its caveats: the
`README.md` in its folder. Why a setting is needed: [HARDWARE_TRAPS.md](HARDWARE_TRAPS.md).

## 7. Check your unit

If something does not work and you suspect the hardware, flash the self-test app. It checks
every chip and bus and shows the result on the screen in about 5 seconds:

```sh
cd $T5SDK_PATH/apps/diagnostics
idf.py set-target esp32p4
idf.py -p /dev/ttyACM0 build flash monitor
```

## 8. Troubleshooting

| Problem | What to do |
|---|---|
| No serial port appears | Use a data cable; try another USB port. On Linux add yourself to the group that owns the port (`dialout` on Debian/Ubuntu, `uucp` on Arch), then log in again |
| `Failed to connect to ESP32-P4` | Close other programs that hold the port (a second monitor, a serial terminal), then retry |
| Build fails right after changing target or options | `idf.py fullclean`, then build again |
| Flashing stops: `requires chip revision in range v3.1 - v3.99 (this chip is revision v1.3)` | `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` is missing: copy it from the example, delete `sdkconfig`, rebuild ([hardware trap #15](HARDWARE_TRAPS.md#15-esp32-p4-rev--30-and-rev--30-need-different-builds-)) |
| A change in `sdkconfig.defaults` has no effect | It only applies when `sdkconfig` is created. Delete `sdkconfig` (or run `idf.py menuconfig`) and rebuild |
| Out-of-memory errors or a restart loop right after boot | `sdkconfig.defaults` is missing the PSRAM / flash lines: copy them from the example, delete `sdkconfig`, rebuild |
| Wi-Fi never connects | See [HARDWARE_TRAPS.md](HARDWARE_TRAPS.md) #1, #2 and #10 — all three settings are required |
