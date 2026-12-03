# How to read touch, the Tab5 Keyboard and the orientation

Example: [`examples/hello_lvgl`](../../examples/hello_lvgl) — button, slider, text field and
autorotate.

## With LVGL (recommended)

`tab5_lvgl_start(NULL)` connects everything:

| Input | In LVGL | Turn it off with |
|---|---|---|
| Touch | pointer input device, already mapped to the current orientation | `.touch = false` |
| Tab5 Keyboard (A164) | keypad input device on the default group: text areas get characters, Backspace, Enter | `.keyboard = false` |
| Orientation (IMU) | the screen rotates after the device was turned and held for ~0.6 s; `LV_EVENT_RESOLUTION_CHANGED` fires on the display | `.autorotate = false` |

```c
tab5_lvgl_config_t cfg = TAB5_LVGL_CONFIG_DEFAULT();
cfg.autorotate = false;                          // fixed landscape
ESP_ERROR_CHECK(tab5_lvgl_start(&cfg));
```

For text input you can also use LVGL's on-screen keyboard (`lv_keyboard`); the example shows
both. The hardware keyboard types into the focused widget of the default group, which
`tab5_lvgl_start()` creates: text areas you create afterwards join it automatically.

`tab5_lvgl_set_orientation(DISPLAY_PORTRAIT)` rotates by hand; autorotate may turn it back on
the next turn of the device.

## Without LVGL

Read the drivers from **one task** of your own (LVGL must not be running, it reads them too):

```c
// touch: poll about every 20 ms
touch_point_t p;
if (touch_read(&p) == ESP_OK && p.pressed) {
    int x, y;
    display_from_native(DISPLAY_LANDSCAPE, p.x, p.y, &x, &y);   // native panel -> your view
}

// Tab5 Keyboard: characters typed since the last call
char keys[16];
int n = kbd_read(keys, sizeof(keys));            // ASCII, or KBD_KEY_BACKSPACE / _DEL / _ESC / _TAB / _UP ...
bool plugged = kbd_present();                    // hot-plug, updated about once per second

// orientation: call about 10 times per second
bool changed;
imu_orient_t o = imu_orientation_update(&changed);  // LANDSCAPE or PORTRAIT_CW; flat keeps the last one
```

Touch is single-point and polled; the touch interrupt line is not used yet. The keyboard's
special keys Backspace, Del, Esc, Tab and Up are verified on hardware; Enter and the other arrows not
yet. Ctrl/Alt combinations are dropped
([HARDWARE.md](../HARDWARE.md)).
