# tab5_lvgl — LVGL 9 port

```c
ESP_ERROR_CHECK(tab5_init(NULL));
ESP_ERROR_CHECK(tab5_lvgl_start(NULL));   // landscape, autorotate, touch + keyboard
tab5_lvgl_lock(-1);
lv_obj_t *btn = lv_button_create(lv_screen_active());
tab5_lvgl_unlock();
```

- Display: partial rendering in the logical frame (1280×720 or 720×1280), two draw buffers in
  PSRAM (`CONFIG_TAB5_LVGL_BUF_LINES`), PPA rotate-copy into the panel frame buffer. Slowest
  flush measured: 10 ms for a 1280×120 area.
- Touch: pointer device, mapped to the current orientation.
- Tab5 Keyboard: keypad device on the default group (text areas receive characters, Backspace, Enter).
- Autorotate from the IMU; `LV_EVENT_RESOLUTION_CHANGED` fires on the display.
- Threading: LVGL runs in its own task. From other tasks wrap LVGL calls in
  `tab5_lvgl_lock()` / `tab5_lvgl_unlock()`; event callbacks already run in the LVGL task.
- Tests: `tab5_lvgl_simulate_tap(x, y, hold_ms)` feeds a synthetic touch; `tab5_lvgl_get_stats()`.

Recommended `sdkconfig.defaults`: see `examples/hello_lvgl` (heap allocator, larger fonts).
Known limitation: one frame buffer is drawn into while it is scanned out, so fast full-screen
animations can tear.
