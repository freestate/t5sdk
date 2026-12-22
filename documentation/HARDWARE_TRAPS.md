# t5sdk — hardware traps (solved)

Problems found while bringing up a real Tab5 (ESP32-P4 rev v1.3, ESP-IDF 5.4.2 and 5.5.6), what causes
them, and how the SDK avoids them. **Do not undo these fixes** — each one was found on
hardware, most of them the hard way. If you bring the board up without `tab5_init()`, you
have to handle them yourself.

Status marks as in [HARDWARE.md](HARDWARE.md): ✅ verified on hardware, 🟡 consistent, not exercised.

## Quick list

| # | Symptom | Fix in the SDK |
|---|---|---|
| 1 | Wi-Fi never comes up, C6 stays silent (esp_hosted 2.x) | Fixed in esp_hosted 3.x |
| 2 | C6 reset or driven before it has power | `CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n` (enforced by `net`) |
| 3 | C6 back-powered through the SDIO pull-ups | `board_c6_power_on()` sequence |
| 4 | Speaker on / camera running after a reset | `board_power_init()` safe state |
| 5 | Crash in the I2C ISR during a bus recovery | One mutex around all `board_i2c` transfers and recoveries |
| 6 | Stuck I2C bus after a reset mid-transfer | Recovery before the bus is created, and at runtime |
| 7 | Touch "finger never lifts", UI hangs | Read the full 70-byte report |
| 8 | LCD_RST is an open-drain line | Released to input + pull-up, never driven high |
| 9 | IMU reads all zeros | Upload the 8 KB BMI270 config image |
| 10 | Main task cannot be created with Wi-Fi linked | `CONFIG_EH_HOST_PORT_DMA_PREFER_SPIRAM=y` |
| 11 | Wi-Fi code runs in apps that don't use it (esp_hosted 2.x) | List SDK components explicitly per app |
| 12 | Camera image drifts blue | Custom IPA JSON, AWB off, manual white balance |
| 13 | Landscape image upside down | `CONFIG_DISPLAY_LANDSCAPE_ROT180=y` |
| 14 | Keyboard presence wrong | Presence from the I2C ACK, not from INT |
| 15 | Flashing refused: chip revision v1.3 not in v3.1–v3.99 (ESP-IDF 5.5) | `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` |

## Details

### 1. esp_hosted 2.x's Tab5 preset used the wrong C6 reset polarity ✅

- **Symptom (esp_hosted 2.x, ESP-IDF 5.4):** esp_hosted waits for the co-processor and times
  out; the C6 never enumerates on SDIO.
- **Cause:** the 2.x preset drove the C6 RESET line (G15) active-low. G15 is the C6's EN pin:
  LOW = reset, HIGH = run.
- **Fix then:** `CONFIG_ESP_HOSTED_SDIO_RESET_ACTIVE_HIGH=y`. **Now:** esp_hosted 3.x (ESP-IDF 5.5)
  drives the reset as an EN pin and has no polarity option any more. Nothing to set.


### 2. The C6 must not be started before it has power ✅

- **Symptom (esp_hosted 3.x):** with its default settings, Wi-Fi never comes up: `no link to C6`,
  `sdmmc_card_init failed`. With esp_hosted 2.x: SDIO D3 driven high into the unpowered C6.
- **Cause:** by default esp_hosted starts from a constructor, before `app_main`: it resets the C6
  and initialises SDIO while the C6 rail is still off (the safe state switches it off). 3.x then
  gives up; t5sdk's power-up sequence afterwards holds RESET low, so the C6 never runs.
  (2.x had no switch for this; its SDMMC driver drove D3/G8 high into the unpowered C6.)
- **Fix:** `CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n`. `net_init()` starts esp_hosted
  itself after `board_c6_power_on()`. **`net` refuses to build with the auto-start on** (`#error`),
  so this cannot be forgotten. `board_c6_early_pins()` (first call in `app_main`, done by
  `tab5_init()`) stays as a safety net for D3.


### 3. The C6 must be powered in order ✅

- **Symptom:** unreliable C6 start, or the C6 powered through its I/O pins.
- **Cause:** SDIO pull-ups to the P4's 3V3 back-power an unpowered C6.
- **Fix:** `board_c6_power_on()`: RESET (G15) low → WLAN_PWR_EN on → settle
  (`CONFIG_TAB5_C6_RAIL_SETTLE_MS`) → only then the SDIO pull-ups. RESET stays low; esp_hosted
  takes it over. `net_service_start()` calls this for you.

### 4. The IO expanders keep their state across a P4 reset ✅

- **Symptom:** after a reset during audio playback the speaker amp is still on; after a reset
  during camera live view the camera is out of reset.
- **Cause:** the two PI4IOE5V6408 expanders have their reset tied to `CHIP_PU` of the module,
  not to the P4's reset; a software restart or panic leaves their outputs latched.
- **Fix:** `board_power_init()` puts every output the SDK owns into a safe state on every boot:
  speaker off, camera in reset, C6 rail off, USB-A 5 V off, EXT 5 V on, internal antenna.
  Verified with restarts during playback and during live view.

### 5. `i2c_master_bus_reset()` takes no driver lock ✅

- **Symptom:** crash in the I2C ISR when a bus recovery runs while another task reads touch.
- **Cause:** ESP-IDF's `i2c_master_bus_reset()` does not take the driver's bus lock, so it can
  reset the controller in the middle of another transfer.
- **Fix:** one mutex around every `board_i2c_*` transfer and every recovery. Verified with
  20 forced recoveries during touch polling. Remaining gap: `esp_codec_dev` and `esp_video` use
  the bus handle directly and are not covered (they only talk during audio / camera setup).

### 6. A slave can hold SDA low after a reset ✅

- **Symptom:** every transfer on the internal bus fails after a reset during a transfer.
- **Cause:** a slave was mid-byte when the P4 reset and keeps SDA low, waiting for clocks.
- **Fix:** `board_i2c_init()` clocks out up to 9 SCL pulses + STOP before creating the bus. At
  runtime, a transfer that times out or fails with SDA/SCL low triggers a bus reset, rate-limited
  by `CONFIG_TAB5_I2C_RECOVER_MIN_MS`. A recovery with a real SDA short is still to be tested.

### 7. The touch controller needs the whole report read ✅

- **Symptom:** after the first touch the finger never lifts; the UI hangs on the first tile.
- **Cause:** the ST7121 keeps its "coordinates ready" flag (ADV_INFO bit 3) set until all 10
  slots of the report have been read. Reading only slot 0 never clears it.
- **Fix:** `touch_read()` reads the full 70-byte report while touched (3 bytes when idle).

### 8. LCD_RST is released, never driven high ✅

- **Rule:** the Tab5 pin list specifies LCD_RST (expander 0x43, P4) for the ST7121 as
  "drive low during reset, then input pull-up", i.e. open-drain. Driving it high actively is
  not what the board expects, and was never tested.
- **Fix:** `board_lcd_reset()` drives it low for the pulse (together with TP_RST), then
  releases it to input + pull-up (open-drain emulation on the expander). It reads back high
  and the panel initialises.

### 9. The BMI270 reads zeros without its config image ✅

- **Symptom:** the IMU answers with the right chip ID, but every axis reads 0.
- **Cause:** the BMI270 needs an 8 KB configuration image (from Bosch) uploaded after every
  power-up; `INTERNAL_STATUS` stays 0x00 until then.
- **Fix:** `imu_init()` uploads it (`bmi270_config.h`, ~250 ms).

### 10. The esp_hosted buffers do not fit in internal RAM ✅

- **Symptom:** boot aborts in `app_startup`: the main task cannot be created.
- **Cause:** with esp_hosted's buffers in internal RAM (tried with 2.x and 10/10 queues) not
  enough internal RAM is left for the main task (assert in `app_startup`).
- **Fix:** buffers in PSRAM. esp_hosted 3.x: `CONFIG_EH_HOST_PORT_DMA_PREFER_SPIRAM=y`
  (2.x: `CONFIG_ESP_HOSTED_MEMPOOL_PREFER_SPIRAM=y`).


### 11. Linking `net` started esp_hosted in every app (esp_hosted 2.x) ✅

- **Symptom (2.x):** an app without Wi-Fi still initialised SDIO at boot (and ran into trap 2).
- **Cause:** esp_hosted 2.x was linked whole-archive and started from a constructor. Pointing
  `EXTRA_COMPONENT_DIRS` at the whole `components/` directory linked `net` into every app.
- **Now:** with the auto-start off (trap 2) esp_hosted 3.x compiles no constructor. Listing only the
  components you use is still the rule: every listed component is built and brings its settings
  ([ARCHITECTURE.md §7](ARCHITECTURE.md#7-building-an-app-on-the-sdk)).


### 12. Camera colours drift to blue on ESP32-P4 v1.x ✅

- **Symptom:** the live image drifts towards blue.
- **Cause:** the automatic white balance of the stock IPA tuning misbehaves on P4 rev v1.x.
- **Fix:** custom tuning `components/camera/ipa/sc202cs_tab5.json` (AWB removed, fixed colour
  matrix) plus a manual white balance stored in NVS. The app's `sdkconfig.defaults` must point
  `CONFIG_CAMERA_SC202CS_CUSTOMIZED_IPA_JSON_CONFIGURATION_FILE_PATH` at it (path relative to
  the project directory). Proper automatic white balance is still open.

### 13. Landscape is the panel rotated by 180° ✅

- **Symptom:** the landscape image is upside down with the USB-C side at the bottom.
- **Fix:** `CONFIG_DISPLAY_LANDSCAPE_ROT180=y` (default). The `display` component is the only
  place that knows the orientation; LVGL and the diagnostics renderer both use it.

### 14. Tab5 Keyboard: INT does not tell presence reliably 🟡

- **Observed:** INT (G50) reads low while the keyboard is plugged in, high without it. Its
  behaviour on key presses is not verified.
- **Fix:** presence is the ACK on address 0x6D, checked every second by the `kbd` task; INT only
  wakes the task early. Hot-plug is detected within ~1 s.

### 15. ESP32-P4 rev < 3.0 and rev ≥ 3.0 need different builds ✅

- **Symptom (ESP-IDF 5.5):** flashing stops with `bootloader/bootloader.bin requires chip revision
  in range v3.1 - v3.99 (this chip is revision v1.3)`. Without that check the image would not boot.
- **Cause:** ESP-IDF 5.5 builds for P4 rev ≥ 3.0 by default. The revisions differ so much in
  hardware that one image cannot support both ("mutually exclusive").
- **Fix:** `CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y` in every `sdkconfig.defaults` (the tested Tab5 has
  rev v1.3). Should Tab5 units with a rev 3 chip appear, they need a build without it.

## Left alone on purpose

| Line | Why the firmware does not drive it |
|---|---|
| `PWROFF_PULSE` (0x44 P4) | Pulsing it switches the device off: only an explicit `board_pwroff_pulse()` call drives it, `board_iox_output_write()` refuses it |
| `CHG_EN`, `nCHG_QC_EN` (0x44 P7, P5) | Charger policy is undecided; the lines stay as the factory left them (QC enabled) |
