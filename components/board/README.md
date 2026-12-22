# board — Tab5 board support (HAL core)

Internal I2C bus, the two PI4IOE5V6408 IO expanders (rails, reset lines), ESP32-C6
power-up, INA226 power monitor and RX8130CE RTC. Every other SDK component builds on it.

**Init:** `tab5_init()` does it in the right order. Manually:
`board_c6_early_pins()` → `board_i2c_init()` → `board_power_init()` → `board_lcd_reset()`.

## API overview

| Area | Functions | Notes |
|---|---|---|
| I2C (G31/G32, 400 kHz, touch 100 kHz) | `board_i2c_read_reg/_reg16`, `board_i2c_write_reg/_write`, `board_i2c_probe`, `board_i2c_xfer` | Every transfer bounded by `CONFIG_TAB5_I2C_XFER_TIMEOUT_MS`. Thread-safe: one mutex serialises all `board_i2c` transfers and recoveries; drivers outside the SDK use `board_i2c_xfer()` to share it |
| Bus health | `board_i2c_errors(addr)`, `board_i2c_recoveries()`, `board_i2c_recover_now()` | A timeout or a line held low triggers a rate-limited recovery (9 SCL clocks + STOP + controller reset) |
| Expanders | `board_iox_snapshot()`, `board_iox_level()`, `board_iox_present()`, `board_iox_output_write()`, `board_pwroff_pulse()` | Registers are private to this component; pin writes are read-modify-write under the per-chip expander lock. `board_iox_output_write()` refuses the pins an API owns (rails, reset lines, PWROFF_PULSE) with `ESP_ERR_NOT_ALLOWED`; the power-off pulse follows the vendor BSP (E2.P4, 3 cycles; not yet verified on hardware) |
| Rails | `board_rail_set(rail, owner, on)`, `board_rail_users()` | SPK_EN, EXT5V_EN, USB5V_EN, WLAN_PWR_EN. On while any owner holds it; idempotent per owner |
| Reset lines | `board_reset_line(line, asserted)`, `board_reset_asserted()`, `board_lcd_reset()` | LCD_RST released = input + pull-up (never driven high) |
| ESP32-C6 | `board_c6_early_pins()`, `board_c6_power_on()` | RESET low → WLAN_PWR_EN → settle → SDIO pull-ups. `net_service_start()` calls it |
| INA226 (0x41) | `board_ina226_init/_read/_id` | Battery side (2S pack), 5 mΩ shunt; current = shunt voltage / R, `power_mw` = bus voltage × current (both in software: same ADC values and resolution, 0.5 mA, as the chip's own current/power registers, so the calibration register is not used). Current sign and `ALERT` wiring not verified |
| RTC (0x32) | `board_rtc_init`, `board_rtc_status`, `board_rtc_get_utc`, `board_rtc_set_utc` | Stores UTC. Backup is a 70,000 µF supercap: `board_rtc_init()` (run by `board_power_init()` on every boot) sets CTRL1 INIEN (switch-over) and CHGEN (supercap charging), which the RTC clears when the supercap drains. `set_utc` range-checks every field (2000..2099, no leap second, days of the month) → `ESP_ERR_INVALID_ARG`, nothing written. `get_utc` rejects the time when VLF (backup power lost) is set, and a clock still in the M5Stack factory encoding (month 0..11, BCD weekday; `factory_format`, told apart by the weekday of the stored date) |

## Safe boot state

`board_power_init()` sets every output the SDK owns on every boot, because the expanders keep
their state across a P4 reset: speaker amp off, camera in reset, C6 off, USB-A VBUS off,
EXT5V on (M5Stack default), internal antenna; then the RTC's backup switch-over and supercap
charging on (`board_rtc_init()`, non-fatal). Never touched at boot: PWROFF_PULSE, CHG_EN,
nCHG_QC_EN. Opt-in writes for external drivers: `board_iox_output_write()` (free pins only),
`board_pwroff_pulse()` (the only way PWROFF_PULSE is driven).

## Kconfig

`TAB5_I2C_FREQ_HZ`, `TAB5_I2C_XFER_TIMEOUT_MS`, `TAB5_I2C_RECOVER_MIN_MS`, `TAB5_C6_RAIL_SETTLE_MS`,
`TAB5_LCD_RST_LOW_MS`, `TAB5_LCD_RST_SETTLE_MS`, LCD_RST drive mode.

## Caveats

- `esp_codec_dev` and `esp_video` (SCCB) use the bus handle directly (`board_i2c_bus()`); their
  transfers are serialised by the IDF driver but not against a recovery. Drivers that do not need the raw handle should use `board_i2c_xfer()` instead.
- `board_c6_early_pins()` runs first in `app_main` (`tab5_init()` does it): a safety net for SDIO D3
  (G8). esp_hosted 2.x's constructor drove it high while the C6 had no power; with esp_hosted 3.x
  t5sdk switches that start off (`CONFIG_ESP_HOSTED_AUTO_CALL_INIT_BEFORE_APP_MAIN=n`).
