# t5sdk — roadmap

Last updated 2026-12-03. Goal: a base on which anyone can build a full application for the
M5Stack Tab5 without fighting the hardware, for **ESP-IDF** (today) and **Arduino** (planned).
The self-test stays a separate app (`apps/diagnostics`), not part of the SDK.

## 1. Positioning

"Tab5 SDK: every peripheral verified and safe, LVGL-ready, with a self-test."

What it offers over the Espressif `m5stack_tab5` BSP and M5Stack's own libraries
(their current state should be re-checked before the first release):

- Hardware traps already solved and documented ([HARDWARE_TRAPS.md](HARDWARE_TRAPS.md)):
  C6 reset polarity, SDIO D3 back-powering the unpowered C6, expander state surviving
  reboots, I2C bus recovery (and the IDF driver crash it can cause), keyboard protocol,
  camera colour tuning, rail and reset ownership.
- A self-test app that proves every peripheral on the user's own unit and produces a report
  for bug reports.
- Bounded, thread-safe APIs: nothing blocks forever, and who owns which pin or rail is explicit.

## 2. Principles

1. **Hardware never depends on UI.** SDK components depend only on ESP-IDF and each other.
   No SDK component knows about the diagnostics registry or any UI.
2. **Every call is bounded.** Timeouts on every bus access; long operations are cancellable.
3. **Ownership is explicit.** Rails via `board_rail_set(rail, owner, on)`, reset lines via
   `board_reset_line()`, one task per private bus (keyboard). Thread-safety is documented per function.
4. **Safe by default.** Known pin state on every boot, cold or warm.
5. **Runtime configuration first.** Kconfig only supplies defaults. Arduino builds use a
   precompiled ESP-IDF, where component Kconfig options cannot be changed (see §5).
6. **Verified on hardware.** Every hardware claim is marked verified / consistent / untested
   (legend in [HARDWARE.md](HARDWARE.md)).

## 3. Done

| Phase | Result |
|---|---|
| P1 library / UI split | `post` component (registry, runner, actions) with the `post_ui.h` interface; panel orientation lives in `display` |
| P2 LVGL port | `tab5_init()` one-call bring-up; `tab5_lvgl` (LVGL 9.2, PPA rotation, touch + keyboard input, IMU autorotate, app lock); `examples/hello_lvgl` |
| P3 layout and API docs | `components/`, `apps/`, `examples/`, `tools/`; one `README.md` per component; apps list their SDK components explicitly |
| P4 licensing | PolyForm Noncommercial 1.0.0, `THIRD_PARTY_NOTICES.md`, SPDX headers, `CONTRIBUTING.md` |
| P5 (part) | ESP-IDF 5.5 / esp_hosted 3.x; `storage` (microSD FAT, LittleFS, NVS); examples `wifi_ntp`, `camera_view`, `audio_loop`, `sd_files`; boot stage logging; `tools/ci/check.py` (builds, Kconfig, SPDX, docs) |

## 4. Next

P4 chip revisions: ESP-IDF 5.5 builds either for P4 rev < 3.0 (the tested Tab5: v1.3) or for
rev ≥ 3.0, never both. If Tab5 units with a rev 3 chip appear, the SDK needs a second build
configuration (and the Arduino core decides which one it supports).

### P5 — hardening and coverage
- [ ] LVGL tearing: one frame buffer is drawn while it is scanned out → double buffering with rotation.
- [ ] Open hardware verifications (see [HARDWARE.md § Missing test points](HARDWARE.md#4-missing-test-points)).
- [x] microSD (FAT) and internal flash (LittleFS): `storage` component.
- [ ] Missing peripherals: USB-A host, RS-485 (resolve the G19/G20 conflict),
      Grove port, M5-Bus, gyroscope, BLE via the C6, C6 firmware update, SDIO back to 40 MHz,
      charger policy (QC, CHG_EN).
- [ ] Power management: backlight dimming, light sleep, wake sources.

### P6 — Arduino
- [ ] **Route A (first): Arduino as an ESP-IDF component.** An example project with
      `espressif/arduino-esp32` as a component plus the SDK components. Works with the full
      SDK and Kconfig; targets PlatformIO (`framework = espidf, arduino`) and plain IDF.
- [ ] **Route B: Arduino library** (`Tab5SDK`) for Arduino IDE / PlatformIO `framework = arduino`,
      with C++ wrappers (`Tab5.begin()`, `Tab5.display`, ...). Constraints of the precompiled
      core: fixed sdkconfig (→ runtime config), core-bundled esp_hosted / esp_wifi_remote
      (`net` must use the core's Wi-Fi), IDF version fixed by the core.
- [ ] Arduino examples mirroring the IDF ones.

### P7 — publishing
- [ ] Component names with a prefix (`tab5_board`, ...) and namespaced headers before the first
      release (renames are free now, expensive later).
- [ ] ESP Component Registry, semantic versioning, changelog.
- [ ] CI: build all apps and examples for each supported IDF version.
- [ ] Diagnostics release binaries (and possibly a web flasher).
- [x] More examples: `wifi_ntp`, `camera_view`, `audio_loop`, `sd_files`.

### Open questions

| Topic | Options |
|---|---|
| ESP-IDF versions | decided: 5.5 (esp_hosted 3.x); 5.4 dropped |
| Component prefix | `tab5_` (proposed) |
| Arduino core | the arduino-esp32 release that supports the P4, and its IDF version |

## 5. Why runtime configuration matters for Arduino

A precompiled Arduino core ships one fixed `sdkconfig`. Kconfig symbols of our components do
not exist there, so every option the SDK reads must also be settable at runtime (init config
structs with defaults). Where Kconfig is only a default (I2C timeout, retry limits, backlight),
this is cheap to do now and expensive to retrofit later.
