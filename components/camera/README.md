# camera — SC202CS (M5Stack "SC2356") via esp_video

MIPI-CSI 1-lane RAW8 1280×720 → P4 ISP → RGB565. Custom IPA tuning in `ipa/` (AWB off, fixed
CCM); manual white balance through the ISP, stored in NVS ("camera").

| Function | Notes |
|---|---|
| `camera_init()` | Releases CAM_RST, detects the sensor (PID 0xEB52) |
| `camera_start()`, `camera_stop()` | Streaming on/off |
| `camera_grab(&f, timeout_ms)` + `camera_release(&f)` | One frame, bounded by `timeout_ms`. Call from one task |
| `camera_set/get_white_balance()`, `camera_save_white_balance()` | Gains 0.25–3.99 |

The project's `sdkconfig.defaults` must point `CONFIG_CAMERA_SC202CS_CUSTOMIZED_IPA_JSON_CONFIGURATION_FILE_PATH`
at `components/camera/ipa/sc202cs_tab5.json` (relative to the project directory).
Measured: ~15 fps to the screen at 1280×720 (PSRAM bandwidth).
