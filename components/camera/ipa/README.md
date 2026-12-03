# SC202CS (M5Stack "SC2356") IPA tuning for the Tab5

`sc202cs_tab5.json` is Espressif's `esp_cam_sensor/sensors/sc202cs/cfg/sc202cs_default.json`
(esp_cam_sensor 2.7.0, Apache-2.0) with two changes:

1. **`awb` removed.** On this Tab5 (ESP32-P4 v1.3, ESP-IDF 5.4.2) the automatic white
   balance drifted to ~2300 K within a second; the matching CCM boosts blue 4.5x and
   subtracts green, giving a blue, noisy picture (measured: G 17/63 -> 4/63).
2. **CCM fixed to the 5040 K matrix** (instead of the colour-temperature table).

White balance is applied manually through the ISP red/blue gains
(`V4L2_CID_RED_BALANCE` / `V4L2_CID_BLUE_BALANCE`), adjustable in the live view and
stored in NVS. Defaults (`CONFIG_CAMERA_WB_*_X1000`) were tuned by eye under ~4000 K.

Enabled via `CONFIG_CAMERA_SC202CS_CUSTOMIZED_IPA_JSON_CONFIGURATION_FILE` in `sdkconfig.defaults`.
