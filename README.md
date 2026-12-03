# tm5os
M5Stack–Tab5 base firmware — bootable power-on self-test (POST).

Pure ESP-IDF (v5.4+), no managed components. Pin map, display timings and the
ST7121 init sequence follow the `espressif/m5stack_tab5` BSP v1.3.4.

## Layout

| Path | Purpose |
|---|---|
| `components/board/` | Pin map, I2C bus (with stuck-bus recovery), PI4IOE5V6408 driver, LCD reset / WLAN power sequencing |
| `components/probes/` | Result registry (`post_add`), deadline runner (`post_run`), probes: core, I2C, ESP32-C6, optional |
| `components/ui_status/` | ST7121 MIPI-DSI bring-up, framebuffer renderer, Boot Status Screen |
| `main/main.c` | Boot order |

## Boot order

1. **Core**: ESP32-P4 identity, 16 MB flash, 32 MB PSRAM size + alloc/pattern test
2. **Board**: I2C G31/G32, expanders 0x43/0x44, ST7121 reset: `LCD_RST` (0x43 P4) driven low, then released to input + pull-up
3. **I2C**: 0x43 0x44 0x41 0x68 0x32 0x10 0x40 0x55 (ACK and ID register check)
4. **ESP32-C6**: `WLAN_PWR_EN` (0x44 P0), `RESET` G15, `IO2` G14, SDIO enumeration on G8–G13
5. **Optional**: microSD (G39–G44), Tab5 Keyboard (G0/G1, INT G50), battery/charger (INA226 + 0x44). Each reports PRESENT or NOT_FITTED
6. **Display**: ST7121 720×1280 over 2-lane DSI, backlight G22, 1280×720 landscape status screen with uptime

Every probe runs in its own task under a hard deadline. A probe that hangs is
recorded as `TIMEOUT` and boot continues. All steps are logged via `ESP_LOG*`.

Severity: a missing on-board device is **FAIL**. A wrong ID, C6 without an SDIO
slave firmware, or an RTC with VLF set is **WARN**. Absent optional hardware is
**N/F** and never fails boot.

## Build / flash

```sh
. $IDF_PATH/export.sh
idf.py set-target esp32p4
idf.py build flash monitor
```

Tunables (timeouts, PSRAM test size, LCD reset timing/drive mode, DSI rate,
screen rotation) are under `idf.py menuconfig` → *Tab5 POST*.
