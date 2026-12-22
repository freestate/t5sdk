# M5Stack Tab5 — pin map and bus reference (hardware-checked)

Verified against a real Tab5 (ESP32-P4 rev v1.3) with the t5sdk diagnostics app on ESP-IDF v5.4.2 and v5.5.6,
last updated 2026-12-03. Each entry carries a status mark (legend below); what is still open and
how to check it is listed in [Missing test points](#4-missing-test-points).

"Factory state" = what the pins held when t5sdk first booted. Since the safe-state change t5sdk
drives every pin it owns on each boot: SPK_EN low, CAM_RST low (camera init releases it),
WLAN_PWR_EN low (C6 power-up switches it on), USB5V_EN low, EXT5V_EN high, RF switch low.

**Status legend**

| Mark | Meaning |
|---|---|
| ✅ | Verified on hardware: device answered with correct ID, or the function demonstrably worked |
| 🟡 | Consistent only: register state / BSP agree, but the pin's *function* was not exercised |
| ⬜ | Not tested yet |
| ⚠️ | Discrepancy, or found on hardware but missing from the original list |

---

### 1. Internal I2C Bus (`G31` SDA, `G32` SCL) — ✅

Bus scan at 400 kHz found: `0x10 0x28 0x32 0x36 0x40 0x41 0x43 0x44 0x55 0x68`.

* **PI4IOE5V6408-1 (`0x43`) — GPIO Expander 1** (`RST` tied to `CHIP_PU`) — ✅ ID reg `0xA0` (mfr 5)
  * `E1.P0`: `RF_INT_EXT_SWITCH` (`LOW` = internal 3D antenna, `HIGH` = external MMCX/SMA) — 🟡 output, factory state LOW
  * `E1.P1`: `SPK_EN` (NS4150B speaker amplifier enable) — ✅ output, factory state HIGH; tone and playback audible with SPK_EN on (rail owner "audio")
  * `E1.P2`: `EXT5V_EN` (5V power enable for M5-Bus, Ext.Port 10P, and HY2.0-4P) — 🟡 output, factory state HIGH
  * `E1.P3`: ⚠️ **not in original list** — configured as output (factory state LOW), function unknown
  * `E1.P4`: `LCD_RST` *(ST7121: drive low during reset, then input pull-up)* — ✅ pulsed low → released to input+PU, reads back HIGH, panel initialises and displays
  * `E1.P5`: `TP_RST` (Touch reset) — 🟡 output; touch `0x55` answers after release (not proven that P5 alone gates it)
  * `E1.P6`: `CAM_RST` (Camera reset) — ✅ output, factory state HIGH; with P6 low the sensor `0x36` does not answer, after release it answers with PID `0xEB52`
  * `E1.P7`: `HP_DET` (3.5mm headphone jack detect input) — 🟡 input, read LOW (no headphones plugged)

* **PI4IOE5V6408-2 (`0x44`) — GPIO Expander 2** (`RST` tied to `CHIP_PU`) — ✅ ID reg `0xA0` (mfr 5)
  * `E2.P0`: `WLAN_PWR_EN` (Powers ESP32-C6 wireless module) — ✅ set HIGH → C6 enumerates over SDIO, Wi-Fi works (esp_hosted)
  * `E2.P1`, `E2.P2`: ⚠️ **not in original list** — configured as inputs without pull resistors, function unknown
  * `E2.P3`: `USB5V_EN` (USB-A Host 5V VBUS enable) — 🟡 output, factory state LOW
  * `E2.P4`: `PWROFF_PLUSE` (System power-off pulse) — 🟡 output, LOW. Never touched by t5sdk on its own: driven only by an explicit `board_pwroff_pulse()` call (vendor sequence, unverified on hardware); `board_iox_output_write()` refuses it
  * `E2.P5`: `nCHG_QC_EN` (IP2326 Quick Charge enable, active low) — 🟡 output, factory state LOW (= QC enabled). t5sdk leaves it as found; M5Stack's reference init sets it HIGH (QC off) → open decision
  * `E2.P6`: `CHG_STAT` (IP2326 charging status input) — 🟡 input; read 1 on one boot and 0 on the next, meaning not mapped
  * `E2.P7`: `CHG_EN` (IP2326 charge enable) — 🟡 output, factory state HIGH

* **ST7121 Touch (`0x55`)** — ✅ 16-bit reg `0x0000` = FW `1` → ST7121 variant (FW `3` would be ST7123). Interrupt on `G23` (`TP_INT`) — ⬜ configured as input, level shown live (Display > Touch); behaviour while touched not yet observed (t5sdk polls at 50 Hz)
  * Touch input — ✅ resolution reg `0x0005..0x0008` = 720×1280, 10 slots; report at `0x0014` (7 bytes/point, bit7 = valid). Coordinates = native panel frame, **no mirroring** (verified by tapping tiles in landscape). Bus speed 100 kHz
  * ⚠️ The **whole report** (all 10 slots) must be read: reading only slot 0 leaves ADV_INFO bit 3 set, the finger never lifts (verified: UI hung)
* **BMI270 (`0x68`)**: 6-axis IMU — ✅ `CHIP_ID` = `0x24`. Interrupt to `PMS150G-U06` — ⬜
  * Accelerometer — ✅ |g| = 999–1001 mg at rest (±2 g, 100 Hz). **Needs the 8 KB Bosch config image uploaded at init**; without it all axes read 0 (`INTERNAL_STATUS` 0x00 → 0x01 after upload)
  * Axes (measured, matches M5Stack's "IMU orientation of axes" drawing): **+X up** in landscape (X=+994 mg upright); **−Y up** after turning the Tab5 90° counter-clockwise (Y=−917 mg); **+Z out of the back** (Z=−930 mg lying face-up)
  * Autorotate — ✅ landscape ⇄ portrait (content 90° CW), switches after 0.6 s stable; keeps orientation while lying flat
  * Gyroscope — ⬜ not enabled yet
* **RX8130CE (`0x32`)**: RTC — ✅ responds, oscillator running, VLF clear. ✅ Time set from NTP (stored as UTC), read back at boot into the system clock (matches NTP to the second). Backup supply: a 70,000 µF / 3.3 V supercapacitor (M5Stack Tab5 spec); register `0x1F` bit 4 `INIEN` (switch-over) and bit 5 `CHGEN` (backup charging, right for a supercap; RX8130CE register manual §15.5, Tables 34/35) are 0 after the RTC's own power-on reset and are set by `board_rtc_init()` on every boot (`board_power_init()`), not only when the time is set. Backup across power-off — ⬜ (check: battery out until VLF, boot without Wi-Fi, `0x1F` & `0x30` = `0x30`, then time kept over a power-off). Interrupt to `PMS150G-U06` — ⬜
* **INA226 (`0x41`)**: Bus voltage & current monitor — ✅ mfr `0x5449`, die `0x2260`; Vbus 8.31–8.37 V = **battery side** (2S pack). Shunt 5 mΩ (M5Tab5-UserDemo), current = shunt / R; sign (charge vs. discharge) — ⬜. Configured: avg 16, 1.1 ms. Power = bus voltage × current in software (`power_mw`); the calibration register is not used. `ALERT` pin wiring — ⬜ unknown (needed for a hardware over-current interrupt)
  * Scope note (rail measurements): the INA226 sits on the **battery side** of the power path. On USB power it never sees the ESP32-C6 rail (`WLAN_PWR_EN`, `E2.P0`) or any other load rail: it reads a constant ~1 mA at the pack voltage whatever the firmware does. Measured on DeckOS (2026-12-06): a build with the C6 rail on and one with it dark both read 1 mA @ 8,251 mV at boot and at idle. A per-rail current differential therefore needs battery-only operation (USB unplugged); on USB the INA226 proves nothing about a rail.
* **ES8388 (`0x10`)**: Audio codec — ✅ ACK, `CONTROL1` = `0x06` (chip has no ID register)
* **ES7210 (`0x40`)**: Mic ADC / AEC front-end — ✅ `CHIP_ID` = `7210`
* **`0x36` — camera sensor** — ✅ reg16 `0x3107` = `0xEB52` = **SC202CS** (Espressif driver name; M5Stack calls it SC2356). Only answers while `CAM_RST` (E1.P6) is released
* ⚠️ **`0x28` — not in original list**: unidentified. Reg8 `0x00..` reads `FD 4D 4D 4D …`. Candidate: the `PMS150G-U06` wake-up controller (unconfirmed)

---

### 2. High-Speed & Dedicated Peripheral Interfaces

* **LCD (ST7121 — 720×1280 native, used as 1280×720 landscape, MIPI-DSI)** — ✅
  * 2 data lanes @ 965 Mbps, DPI 70 MHz, D-PHY supply LDO_VO3 2.5 V (timings from Espressif BSP v1.3.4) — ✅ image shown
  * Backlight (`LEDA`): `G22` (LEDC PWM, 5 kHz, 13-bit) — ✅. ⚠️ Dimming range is limited: below ~20 % duty the backlight gets no darker (tested at 5 kHz, 1 kHz and 200 Hz: same minimum; 200 Hz flickers). `display_backlight()` maps 1–100 % linearly onto 20–100 % duty
  * Orientation: landscape needs a **180° rotation** relative to t5sdk's initial mapping (`CONFIG_DISPLAY_LANDSCAPE_ROT180=y`, display component) — ✅; portrait (Tab5 turned 90° CCW) — ✅

* **Camera (MIPI-CSI 24P)** — ✅ 1-lane RAW8 1280×720 → ISP → RGB565 live view, ~15 fps on screen. Custom IPA tuning (AWB off, manual white balance stored in NVS). XCLK not needed (G36 experiment unused)

* **Audio I2S Bus (Shared by ES8388 & ES7210)** — ✅ 1 kHz tone and playback audible, microphone recording with levels (mic gain 37 dB), 16 kHz mono
  * `MCLK`: `G30` | `SCLK`: `G27` | `LRCK`: `G29`
  * `DSDIN` (ES8388 playback): `G26` | `ASDOUT` (ES7210 mic capture): `G28`

* **ESP32-C6 Co-processor (SDIO2)** — ✅
  * `SDIO2_D0`: `G11` | `SDIO2_D1`: `G10` | `SDIO2_D2`: `G9` | `SDIO2_D3`: `G8`
  * `SDIO2_CMD`: `G13` | `SDIO2_CK`: `G12` — ✅ SDIO slave enumerated: OCR `0xA0FFFF00`, 2 IO functions, 20 MHz, 4-bit
  * `RESET`: `G15` — ✅ held low during power-up, C6 boots after release. It is the C6 EN pin (LOW = reset, HIGH = run). ⚠️ esp_hosted 2.x's Tab5 preset used **active-low** reset and needed `CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH=y`; esp_hosted 3.x drives it correctly
  * ⚠️ With esp_hosted 2.x the SDMMC driver (started by its constructor) drove **`D3`/`G8` high** while the C6 was still unpowered → t5sdk releases G8 first thing in `app_main`. t5sdk now disables esp_hosted's start before `app_main`
  * Wi-Fi via esp_hosted 2.13 (IDF 5.4) and 3.0.10 (IDF 5.5) over SDIO @ 20 MHz — ✅ scan, connect, DHCP, NTP, reconnect. C6 co-processor firmware 1.4.1 (older than the host; esp_hosted 3.x logs a major-version mismatch and falls back to RPC V2)
  * `IO2`: `G14` — 🟡 configured as input, reads LOW after C6 boot; role (handshake/IRQ?) not verified

* **microSD Card Slot**
  * **SDIO Mode**: `DAT0` `G39`, `DAT1` `G40`, `DAT2` `G41`, `DAT3` `G42`, `CLK` `G43`, `CMD` `G44` — ✅ 4-bit @ 20 MHz, 64 GB card (`SR64G`): FAT mount, write 4.5 MB/s / read 1.4 MB/s, unmount/remount while Wi-Fi (slot 1) stays connected. IO domain powered by LDO_VO4. No card-detect pin
  * **SPI Mode**: `MISO` `G39`, `CS` `G42`, `SCK` `G43`, `MOSI` `G44` — ⬜

* **USB Interfaces**
  * `USB-C`: Device / Flashing / Serial + Power In — ✅ enumerates as `303a:1001` (USB-Serial/JTAG); flashing and serial log work
  * `USB-A`: `USB2 OTG` Host, 5V switched via `USB5V_EN` — ⬜

---

### 3. External & Expansion Interfaces

* **RS-485 (`HC1.25-6P`, SIT3088 transceiver)** — ⬜
  * `TX`: `G20` | `RX`: `G21` | `DIR`: `G34` (6–24V `SYS_IN` power input)
  * ⚠️ The Espressif BSP header defines `BSP_USB_POS` = `G20` and `BSP_USB_NEG` = `G19`. That overlaps RS-485 TX (`G20`) and M5-Bus MISO (`G19`). Check which is right

* **HY2.0-4P (Grove Port.A)** — ⬜
  * `G53` (Yellow), `G54` (White), `5V` (gated by `EXT5V_EN`), `GND`

* **Ext.Port (`2.54-10P` — Tab5 Keyboard Port)** — ✅ with A164 Tab5 Keyboard
  * `SDA`: `G0` | `SCL`: `G1` — ✅ keyboard answers at I2C **`0x6D`** (separate bus, I2C1). Without the keyboard: idle HIGH, no responder
  * `INT`: `G50` — ✅ reads **LOW while the keyboard is connected**, HIGH when it is absent (internal pull-up)
  * Hot-plug — ✅ plug and unplug detected within ~1 s (kbd task: ACK check on 0x6D every second)
  * Typing — ✅ "string mode" (REG 0x10 = 2, events at 0x40/0x50): each key a NUL-terminated string, printable keys as one character (Shift applied), special keys by lower-case name (`backspace`, `del`, `esc`, `tab`, `up` seen on hardware), modifier byte 1 Ctrl / 4 Alt / 5 Ctrl+Alt (Alt alone sends nothing). Typing incl. special keys verified by hand 2026-12-03. Whether INT signals key presses (driver polls every 30 ms) — ⬜

* **M5-Bus (Rear 30-Pin Header)** — ⬜
  * **SPI**: `MOSI` `G18`, `MISO` `G19`, `SCK` `G5`
  * **UARTs**: `TXD0` `G37` / `RXD0` `G38`, `PC_TX` `G6` / `PC_RX` `G7`
  * **Internal I2C**: `SDA` `G31`, `SCL` `G32` — ✅ (same bus as §1)
  * **GPIOs**: `G2`, `G3`, `G4`, `G16`, `G17` (`PB_IN`), `G35`, `G45`, `G47`, `G48`, `G51`, `G52` (`PB_OUT`)
  * **Power/Reset**: `3V3`, `5V`, `BAT`, `HVIN`, `RST/EN`, `GND`

---

### 4. Missing test points

What is still unverified, and what it takes to verify it.

**Software only (can be added to the diagnostics app, no extra hardware):**

| Item | Test |
|---|---|
| `TP_INT` `G23` | Shown live on Display > Touch: touch the screen and watch the level |
| `TP_RST` `E1.P5` | Hold P5 LOW and check that `0x55` disappears from the bus while `LCD_RST` stays released |
| `0x28` identity | Read more registers, then match against the PMS150G-U06 firmware / M5Stack schematic |
| `IO2` `G14` | Log the level across C6 reset, boot and SDIO init to find its role |
| BMI270 / RX8130 → PMS150G INT | Trigger an IMU or RTC interrupt, and check whether `0x28` (if it is the PMS150G) reports it |
| RTC backup | Read the time back after a power-off (checks the backup supply) |
| microSD SPI mode | Mount over SDSPI on `G39/G42/G43/G44` |

**Needs someone at the device:**

| Item | Test |
|---|---|
| `HP_DET` `E1.P7` | Plug and unplug headphones; P7 should toggle |
| microSD hot-plug | Pull the card while Removable > microSD is open: "card removed"; insert it, tap `Mount` |
| `CHG_STAT` `E2.P6` | Plug and unplug USB-C power; map the level to charging/not charging |
| Headphone output (ES8388) | Plug in headphones and play the test tone (speaker path ✅) |
| `CHG_EN` `E2.P7`, `nCHG_QC_EN` `E2.P5` | Toggle and watch the INA226 current / charger behaviour |

**Needs extra hardware or a meter:**

| Item | Test |
|---|---|
| `EXT5V_EN` `E1.P2` | Multimeter on the Grove / M5-Bus 5V pin, with P2 toggled |
| `USB5V_EN` `E2.P3` + USB-A host | USB stick or keyboard on USB-A; VBUS should follow P3 |
| `RF_INT_EXT_SWITCH` `E1.P0` | Wi-Fi RSSI with the internal vs external antenna (Wi-Fi works now; needs an MMCX antenna) |
| RS-485 `G20/G21/G34` | Loopback or an RS-485 adapter. Also resolve the `G20`/`G19` conflict with the BSP |
| Grove `G53/G54` | Loopback, or any Grove I2C unit |
| M5-Bus SPI/UART/GPIO | Loopback jumpers on the rear header |
| `PWROFF_PULSE` `E2.P4` | Only deliberately: pulsing it powers the device off |
| Keyboard INT on key presses | Watch Removable > Keyboard `INT (G50)` while typing: does it pulse? If yes, the driver can stop polling (optimisation only) |

---

### 5. Boot timeline

Milliseconds since reset, from the ESP log timestamps (`I (<ms>) ...`). The SDK baseline is what
this SDK itself has measured; the DeckOS column is a **reference only** (an application on this
SDK with its own boot policy), not the t5sdk baseline.

| Milestone | t5sdk (measured) | How to measure it on the SDK |
|---|---|---|
| `tab5_init()` step 3, IO expanders + safe state | 50 ms (step duration) | `tab5_init()` log, see [ARCHITECTURE.md](ARCHITECTURE.md) section 2 |
| `tab5_init()` step 5, display | 1,258 ms (step duration) | same log |
| `tab5_init()` step 6, IMU (config image upload) | 298 ms (step duration) | same log |
| Board up (end of `tab5_init()`) | 1,989 ms after `tab5_init()` started | `board up in ... ms` line |
| First LVGL frame (`hello_lvgl`) | not measured yet | needs a first-flush stamp (`docs/tasks/2026-12-05-sdk-metrics.md`) |
| C6 link up, IP, first NTP sync (`wifi_ntp`) | not measured yet | `net` log lines `Wi-Fi STA up over ESP32-C6`, the got-IP event, the NTP sync |

DeckOS reference (2026-12-08, debug build e222e0c, IDF 5.5.6, esp_hosted 3.0.10, C6 firmware
1.4.1, three fresh boots; single values are from boot 1):

| Milestone | DeckOS (ms since reset) |
|---|---|
| `app_main()` called | 2,167 |
| C6 powered (RESET G15 low, WLAN_PWR_EN on, 50 ms settle, SDIO pull-ups) | 2,671 |
| Display port up (ST7121, 2 DSI lanes) | 4,396 |
| `app_main()` returns (boot done) | 4,962 - 4,972 |
| First frame swapped, backlight on | 5,008 |
| esp_hosted SDIO transport start (DeckOS defers it to first frame + 1,500 ms) | 6,512 |
| C6 reset released -> SDIO bus applied | 6,546 -> 8,109 |
| SDIO card init done | 8,217 |
| C6 firmware version over RPC (`net_c6_firmware()`) | 8,421 |
| Wi-Fi STA up (link up, no connect yet) | 8,638 - 8,671 |
| IP lease (autoconnect to a saved network) | 12,665 - 13,685 |
| First HTTP GET answered (status 200) | 12,835 - 13,838 |

Read: the C6 transport needs ~2.1 s from its start to a usable Wi-Fi STA, most of it (~1.6 s)
the co-processor's own reset and boot; association plus DHCP took another 4-5 s on the
reference network.


---

### 6. Release baselines

Fixed reference points to compare later changes against. Each row is measured on the tagged commit.

#### v0.1.0 (`4fb9ef7`, 2026-12-09, ESP-IDF v5.5.6)

The baseline before the 2026-12-09 SDK review fixes.

| Check | Result |
|---|---|
| `tools/ci/check.py` (spdx, docs, build) | 9 of 9 build configurations OK, no warnings in SDK code, no unknown Kconfig symbols |
| Strict re-check of the 45 C sources (`-Wextra -Wshadow -Wformat=2 -Wundef`) | 4 × `-Wundef` (`#if CONFIG_X` on an unset bool), nothing else |
| Host unit tests (`make -B -C tests/host`) | 163 / 163 |

| App | `.bin` | Share of the 6 MB `factory` partition | Static internal RAM | SDK components' share of flash |
|---|---|---|---|---|
| diagnostics | 1,372,912 B | 22 % | 189,680 B | 189 KB (14.2 %, mostly the status UI and its fonts) |
| wifi_ntp | 1,118,784 B | 18 % | 107,276 B | 35 KB (3.2 %) |
| audio_loop | 816,896 B | 13 % | — | 32 KB (4.1 %) |
| hello_lvgl | 755,520 B | 12 % | 91,950 B | 29 KB (4.0 %) |
| camera_view | 678,464 B | 11 % | — | 28 KB (4.3 %) |
| sd_files | 504,224 B | 8 % | 95,170 B | 29 KB (5.9 %) |

Sizes from `python -m esp_idf_size` on the CI builds. Its per-archive view attributes all merged
string literals to `esp_timer`, so the 45–157 KB it shows there are the image's strings, not the timer driver.

Boot timeline of the diagnostics app built from the tag (`tools/flash_stable.sh -t v0.1.0`), measured
2026-12-09 over three resets through USB (RTS). Bootloader values are its own log timestamps (ms since reset);
later values are host receive times (±50 ms). The three runs differed by at most 12 ms.

| Milestone | ms since reset | Note |
|---|---|---|
| 2nd-stage bootloader starts | 27 | |
| App image loaded and verified | 366 | 1.37 MB from flash at 40 MHz DIO (`CONFIG_ESP32P4_REV_MIN_0` allows no faster clock) |
| PSRAM found | 589 | |
| PSRAM memory test done | 1,500 | **≈ 910 ms**: the 32 MB test (`CONFIG_SPIRAM_MEMTEST`) |
| `app_main()` called | ≈ 1,555 | |
| Display step starts (diagnostics brings the display up last) | ≈ 5,020 | after all other probes |
| ST7121 init sequence sent | ≈ 6,225 | 30 commands; 1,150 ms of it are fixed delays (120 ms after reset, 880 ms from the table, 5 ms after each command) |
| Display up | ≈ 6,275 | the diagnostics step takes 1,395 ms in total |
| POST complete | ≈ 7,030 | the POST runner's own clock: 5,520 ms |

The `tab5_init()` step durations in section 5 (display 1,258 ms, IMU 298 ms, board up 1,989 ms) are the
v0.1.0 values for an SDK app. Flash JEDEC ID read by the diagnostics: `464018`. Not yet measured on this
tag: a power-on boot (as opposed to a USB reset), first LVGL frame, LVGL flush times, current draw on battery.
