# How to show the camera

Example: [`examples/camera_view`](../../examples/camera_view) — full-screen live view, about
15 fps, without LVGL.

The Tab5 camera (SC202CS, sold by M5Stack as "SC2356") delivers 1280×720 RAW8 over MIPI-CSI;
the ESP32-P4's image processor turns it into RGB565. The `camera` component wraps Espressif's
`esp_video` driver.

## 1. Add the component and its settings

- `CMakeLists.txt`: add `${SDK}/camera` and `${SDK}/storage` (for `storage_nvs_init()`).
- `main/CMakeLists.txt`: `PRIV_REQUIRES … camera storage`.
- `sdkconfig.defaults`: copy the camera block from the example. The tuning file path is
  **relative to your project directory**; adjust it if your app is not in `examples/`:

  ```
  CONFIG_CAMERA_SC202CS_CUSTOMIZED_IPA_JSON_CONFIGURATION_FILE_PATH="../../components/camera/ipa/sc202cs_tab5.json"
  ```

  Without this file the stock tuning lets the colours drift to blue
  ([hardware trap #12](../HARDWARE_TRAPS.md#12-camera-colours-drift-to-blue-on-esp32-p4-v1x-)).

## 2. Grab frames

```c
ESP_ERROR_CHECK(tab5_init(NULL));
storage_nvs_init();                         // white balance is stored in NVS; never erases it
ESP_ERROR_CHECK(camera_init());             // releases the camera from reset, checks its ID
ESP_ERROR_CHECK(camera_start());

for (;;) {
    camera_frame_t f;
    if (camera_grab(&f, 1000) != ESP_OK) {  // bounded: never waits longer than 1 s
        continue;
    }
    // f.pixels: RGB565, f.width x f.height (1280 x 720)
    camera_release(&f);                     // always, and soon: the driver has few buffers
}
```

Call `camera_grab()` from one task only. `camera_stop()` ends streaming; the camera goes
back into reset only on the next boot.

## 3. Show a frame

The fastest way is the PPA (the P4's 2D engine): it copies, scales and rotates the frame into
a frame buffer without the CPU — see [display-without-lvgl.md](display-without-lvgl.md):

```c
display_blit(fb, DISPLAY_LANDSCAPE, f.pixels, f.width, f.height, 0, 0, 1.0f);
display_flip(fb);
```

`scale` can shrink or enlarge (multiples of 1/16). In portrait, pass `DISPLAY_PORTRAIT`: the
PPA rotates while it copies. To show a frame inside an LVGL screen instead, copy it into an
`lv_canvas` or an image descriptor under `tab5_lvgl_lock()`; expect a lower frame rate.

## 4. White balance

Automatic white balance is off (it misbehaves on this chip revision). The gains are manual:

- `camera_set_white_balance(red_gain, blue_gain)` — 0.25 … 3.99, takes effect at once.
- `camera_save_white_balance()` — stores them in NVS; `camera_init()` loads them.
- The diagnostics app calibrates them for you: *Camera > SC2356 > White bal.*, pointed at
  white paper. The stored result is used by every app on the device.

## Performance

1280×720 at about 15 fps on screen (measured with the example). The limit is PSRAM bandwidth:
the display scan-out, the camera DMA and the PPA copy share it.
