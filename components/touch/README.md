# touch — ST7121 TDDI touch (0x55)

Polled single-point touch in native panel coordinates (720×1280). Map with
`display_from_native()`. The LVGL port does this for you.

| Function | Notes |
|---|---|
| `touch_init()` | Needs the panel out of reset (`board_lcd_reset()`). Reads FW version, resolution, slots |
| `touch_read(&p)` | Non-blocking: 3 bytes when idle, the full report (70 bytes at 100 kHz) while touched. Call from one task |
| `touch_last()`, `touch_fw_version()`, `touch_int_level()` | |

The full report must be read every time: the controller only clears its "coordinates ready" flag
then (reading only the first slot left the finger "down" forever — verified on hardware).
TP_INT (G23) is configured as an input; interrupt-driven reading is not implemented yet.
