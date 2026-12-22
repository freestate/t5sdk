# t5sdk — API index

Where to find each SDK function. This page is only an index: the signatures and their exact
behaviour live in the **headers** (source of truth) and each component's **README** (init order,
threading, timing, caveats). How the components fit together: [ARCHITECTURE.md](ARCHITECTURE.md).

All functions are C (usable from C++), return `esp_err_t` where they can fail, and never block
without a bound.

## Find the component for a task

| I want to… | Component | Start with |
|---|---|---|
| Bring the whole board up | `tab5` | `tab5_init(NULL)` |
| Build a UI with LVGL | `tab5_lvgl` | `tab5_lvgl_start(NULL)`, `tab5_lvgl_lock()` |
| Draw without LVGL / show my own frame buffer | `display` | `display_info()`, `display_flip()`, `display_blit()` |
| Set the backlight | `display` | `display_backlight()` |
| Read touch | `touch` | `touch_read()` (+ `display_from_native()`) |
| Read the Tab5 Keyboard | `kbd` | `kbd_read()`, `kbd_present()` |
| Get orientation or acceleration | `imu` | `imu_orientation_update()`, `imu_read_mg()` |
| Play or record sound | `audio` | `audio_init()`, `audio_write()`, `audio_read()` |
| Get camera frames | `camera` | `camera_init()`, `camera_start()`, `camera_grab()` |
| Connect to Wi-Fi | `net` | `net_service_start()` or `net_connect()` |
| Get the correct time | `systime` | `systime_init()`, `systime_sync_ntp()` |
| Store files (microSD, internal flash) | `storage` | `storage_sd_ensure()`, `storage_flash_mount()`, then `fopen()` |
| Initialise NVS | `storage` | `storage_nvs_init()` (never erases: see `storage_nvs_state()`) |
| Switch a 5 V output (Grove, USB-A) | `board` | `board_rail_set()` |
| Talk to a chip on the internal I2C bus | `board` | `board_i2c_read_reg()`, `board_i2c_write_reg()` |
| Read battery voltage / current | `board` | `board_ina226_read()` |
| Drive an IO-expander pin or send the vendor power-off pulse | `board` | `board_iox_output_write()`, `board_pwroff_pulse()` |
| Look up a pin or I2C address | `board` | `board_pins.h` (`TAB5_*`), [HARDWARE.md](HARDWARE.md) |

## Components

### `tab5` — one-call bring-up · [`tab5.h`](../components/tab5/include/tab5.h) · [README](../components/tab5/README.md)

| Group | Functions |
|---|---|
| Init | `tab5_init(cfg)`, `tab5_config_t`, `TAB5_CONFIG_DEFAULT()` |

### `tab5_lvgl` — LVGL 9 port · [`tab5_lvgl.h`](../components/tab5_lvgl/include/tab5_lvgl.h) · [README](../components/tab5_lvgl/README.md)

| Group | Functions |
|---|---|
| Start | `tab5_lvgl_start(cfg)`, `tab5_lvgl_config_t`, `TAB5_LVGL_CONFIG_DEFAULT()` |
| Locking | `tab5_lvgl_lock(timeout_ms)`, `tab5_lvgl_unlock()` |
| Objects | `tab5_lvgl_display()`, `tab5_lvgl_touch_indev()`, `tab5_lvgl_keyboard_indev()` |
| Orientation | `tab5_lvgl_set_orientation()`, `tab5_lvgl_get_orientation()` |
| Testing | `tab5_lvgl_simulate_tap()`, `tab5_lvgl_get_stats()` |

### `display` — ST7121 MIPI-DSI panel · [`display.h`](../components/display/include/display.h) · [README](../components/display/README.md)

| Group | Functions |
|---|---|
| Init / info | `display_init()`, `display_info()` |
| Output | `display_flip(buf)`, `display_blit(fb, o, src, w, h, x, y, scale)` (PPA) |
| Backlight | `display_backlight(percent)` |
| Orientation | `display_logical_width(o)`, `display_logical_height(o)`, `display_to_native()`, `display_from_native()` |

### `touch` — ST7121 touch · [`touch.h`](../components/touch/include/touch.h) · [README](../components/touch/README.md)

| Group | Functions |
|---|---|
| Init / info | `touch_init()`, `touch_ready()`, `touch_fw_version()`, `touch_get_resolution()` |
| Read | `touch_read(&p)`, `touch_last()`, `touch_int_level()` |

### `kbd` — Tab5 Keyboard (A164) · [`kbd.h`](../components/kbd/include/kbd.h) · [README](../components/kbd/README.md)

| Group | Functions |
|---|---|
| Init | `kbd_init()`, `kbd_ready()` |
| Hot-plug | `kbd_present()`, `kbd_presence_changes()`, `kbd_addr()`, `kbd_int_level()` |
| Input | `kbd_read(out, max)`, `kbd_flush()` |

### `imu` — BMI270 accelerometer · [`imu.h`](../components/imu/include/imu.h) · [README](../components/imu/README.md)

| Group | Functions |
|---|---|
| Init | `imu_init()`, `imu_ready()` |
| Read | `imu_read_mg(mg)` |
| Orientation | `imu_orientation_update(&changed)`, `imu_orientation_current()` |

### `audio` — ES8388 + ES7210 · [`audio.h`](../components/audio/include/audio.h) · [README](../components/audio/README.md)

| Group | Functions |
|---|---|
| Init / info | `audio_init()`, `audio_backend_name()`, `audio_sample_rate()` |
| Stream | `audio_write(buf, n)`, `audio_read(buf, n)` |
| Levels | `audio_set_volume()`, `audio_get_volume()`, `audio_volume_db()`, `audio_set_mic_gain()` |
| Speaker | `audio_speaker_enable(on)` |

### `camera` — SC202CS via esp_video · [`camera.h`](../components/camera/include/camera.h) · [README](../components/camera/README.md)

| Group | Functions |
|---|---|
| Init / info | `camera_init()`, `camera_backend_name()`, `camera_sensor_name()`, `camera_chip_id()` |
| Stream | `camera_start()`, `camera_grab(&f, timeout_ms)`, `camera_release(&f)`, `camera_stop()` |
| White balance | `camera_set_white_balance()`, `camera_get_white_balance()`, `camera_save_white_balance()`, `camera_white_balance_calibrated()` |

### `net` — Wi-Fi over the ESP32-C6 · [`net.h`](../components/net/include/net.h) · [README](../components/net/README.md)

| Group | Functions |
|---|---|
| Background service | `net_service_start()`, `net_set_callback()`, `net_state()`, `net_state_str()` |
| Manual control | `net_init()`, `net_ready()`, `net_scan()`, `net_connect()`, `net_connect_saved()` |
| Credentials | `net_has_saved()`, `net_forget()` |
| Auto-connect | `net_set_autoconnect()`, `net_get_autoconnect()` |
| Status | `net_get_status()`, `net_c6_firmware()` |

Linking `net` adds esp_hosted to the app, which starts SDIO at boot — see
[ARCHITECTURE.md §7](ARCHITECTURE.md#7-building-an-app-on-the-sdk).

### `systime` — RTC, system clock, NTP · [`systime.h`](../components/systime/include/systime.h) · [README](../components/systime/README.md)

| Group | Functions |
|---|---|
| Init | `systime_init()` (time zone + clock from the RTC) |
| Sync | `systime_sync_ntp(timeout_ms)` |
| Status | `systime_source()`, `systime_source_str()`, `systime_format_local()` |

### `storage` — microSD, internal flash, NVS · [`storage.h`](../components/storage/include/storage.h) · [README](../components/storage/README.md)

| Group | Functions |
|---|---|
| microSD (FAT) | `storage_sd_mount()`, `storage_sd_unmount()`, `storage_sd_mounted()`, `storage_sd_info()`, `storage_sd_check()` |
| microSD raw access (tools) | `storage_sd_raw_begin()`, `storage_sd_raw_end()` — used by `sd_manage` |
| microSD mount manager | `storage_sd_ensure()`, `storage_sd_state()`, `storage_sd_state_str()`, `storage_sd_on_event()`, `storage_sd_config_get()`, `storage_sd_config_set()`, `storage_sd_config_apply()` |
| Internal flash (LittleFS) | `storage_flash_mount()` (never formats), `storage_flash_unmount()`, `storage_flash_mounted()`, `storage_flash_info()`, `storage_flash_state()`, `storage_flash_state_str()`, `storage_flash_format(STORAGE_CONFIRM_FORMAT)` — only after the user said yes |
| NVS | `storage_nvs_init()` (never erases), `storage_nvs_state()`, `storage_nvs_state_str()`, `storage_nvs_erase(STORAGE_CONFIRM_ERASE)` — only after the user said yes |

### `sd_manage` — microSD workshop (tools only) · [`sd_manage.h`](../components/sd_manage/include/sd_manage.h) · [README](../components/sd_manage/README.md)

| Group | Functions |
|---|---|
| Format | `sdm_format(SDM_CONFIRM_WIPE, &result)` — wipes the card: MBR + FAT32. Linked by the diagnostics app only |

### `board` — board layer · [`board.h`](../components/board/include/board.h), [`board_pins.h`](../components/board/include/board_pins.h) · [README](../components/board/README.md)

| Group | Functions |
|---|---|
| I2C bus | `board_i2c_init()`, `board_i2c_bus()`, `board_i2c_probe()`, `board_i2c_read_reg()`, `board_i2c_write_reg()`, `board_i2c_write()`, `board_i2c_read_reg16()`, `board_i2c_xfer()` |
| I2C recovery | `board_i2c_bus_recover()`, `board_i2c_was_recovered()`, `board_i2c_errors()`, `board_i2c_recoveries()`, `board_i2c_recover_now()` |
| IO expanders | `board_power_init()`, `board_iox_present()`, `board_iox_id()`, `board_iox_id_ok()`, `board_iox_snapshot()`, `board_iox_driven()`, `board_iox_level()`, `board_iox_pin_name()`, `board_iox_output_write()`, `board_pwroff_pulse()` |
| Rails | `board_rail_set(rail, owner, on)`, `board_rail_users()`, `board_rail_name()` |
| Reset lines | `board_reset_line()`, `board_reset_asserted()`, `board_lcd_reset()` |
| ESP32-C6 | `board_c6_early_pins()`, `board_c6_power_on()`, `board_c6_powered()`, `board_c6_release_reset()` |
| SDMMC controller | `board_sdmmc_lock()`, `board_sdmmc_unlock()` |
| Power monitor (INA226) | `board_ina226_init()`, `board_ina226_read()`, `board_ina226_id()` |
| RTC (RX8130CE) | `board_rtc_init()` (called by `board_power_init()`), `board_rtc_status()`, `board_rtc_get_utc()`, `board_rtc_set_utc()` |
| Pins and addresses | `board_pins.h`: `TAB5_I2C_*`, `TAB5_ADDR_*`, GPIO numbers |

## Stability

The API is not frozen yet. Before the first release the components get a `tab5_` prefix and
namespaced headers (see [ROADMAP.md](ROADMAP.md), P7); this index will be updated with them.
