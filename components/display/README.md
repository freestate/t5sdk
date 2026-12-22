# display — ST7121 MIPI-DSI panel

720×1280 portrait panel, 2-lane MIPI-DSI @ 965 Mbps, DPI 70 MHz, RGB565, two frame buffers in
PSRAM, backlight on G22 (LEDC). Hardware only: drawing lives in the UI (LVGL port or the
diagnostics renderer).

**Init:** `display_init()` after `board_lcd_reset()` (`tab5_init()` does both). Clears both
frame buffers before the backlight comes on. Idempotent: once up, a second call returns `ESP_OK`
and touches nothing; a failed call releases what it built and can be retried.

## API

| Function | Notes |
|---|---|
| `display_info()` | Frame buffers, size, lanes, clocks, backlight (NULL before init) |
| `display_flip(buf)` | Show `buf`; returns once the previous buffer is no longer scanned out (≤ 50 ms); no-op before init |
| `display_backlight(pct)` | 0–100 % |
| `display_logical_width/height(o)` | `DISPLAY_LANDSCAPE` 1280×720, `DISPLAY_PORTRAIT` 720×1280 |
| `display_to_native()`, `display_from_native()` | Logical ⇄ panel coordinates (touch points are native) |
| `display_blit(fb, o, src, w, h, x, y, scale)` | PPA scale + rotate into a frame buffer. `src` must be written back from the CPU cache first. Thread-safe, blocking; `ESP_ERR_INVALID_STATE` before init |

## Orientation

The one place that knows which way is up. `CONFIG_DISPLAY_LANDSCAPE_ROT180=y` is correct for the
Tab5 (landscape with the USB-C side down; verified on hardware).
