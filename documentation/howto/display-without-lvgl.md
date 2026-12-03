# How to draw on the screen without LVGL

Example: [`examples/camera_view`](../../examples/camera_view) (draws camera frames this way).
The diagnostics app uses the same path for its own small renderer.

LVGL is the easy way to build a UI (`tab5_lvgl`). If you only need to show images, video or
your own graphics, you can write the frame buffers yourself. Do not do both at the same time:
`tab5_lvgl_start()` takes over the frame buffers.

## 1. The frame buffers

```c
ESP_ERROR_CHECK(tab5_init(NULL));                // includes display_init()
const display_info_t *di = display_info();
// di->fb[0], di->fb[1]: two buffers in PSRAM, RGB565, di->width x di->height = 720 x 1280
```

The panel is **portrait in memory** (720 wide, 1280 high). `fb[0]` is on screen after
`display_init()`. Both buffers start black; the backlight comes on after they were cleared.

## 2. Draw into the hidden buffer, then flip

```c
int back = 1;
for (;;) {
    draw_into(di->fb[back]);                     // CPU or PPA
    display_flip(di->fb[back]);                  // show it; returns when the old one is off screen
    back ^= 1;
}
```

`display_flip()` waits for the panel (at most 50 ms), so the loop runs at the panel's pace and
the panel never shows a half-drawn frame. With one buffer you would draw into the visible
image and see tearing.

## 3. Coordinates and rotation

Pixel `(x, y)` of the native buffer is `fb[y * di->width + x]`. For landscape (1280×720 as
the user sees it, USB-C side down), convert your logical coordinates:

```c
int px, py;
display_to_native(DISPLAY_LANDSCAPE, x, y, &px, &py);
fb[py * di->width + px] = color;                 // RGB565
```

`display_logical_width(o)` / `display_logical_height(o)` give the size for an orientation;
`display_from_native()` converts touch points the other way.

## 4. Copy images with the PPA

Per-pixel CPU drawing of a full 1280×720 screen is slow (PSRAM bandwidth: ~75 ms). For images,
let the PPA copy, scale and rotate in one go:

```c
display_blit(di->fb[back], DISPLAY_LANDSCAPE, img, img_w, img_h, x, y, 1.0f);
```

- The source must be readable by DMA. If the **CPU wrote** it, write it back from the cache first:
  `esp_cache_msync(img, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED)`.
  Camera frames come from DMA and need nothing.
- `display_blit()` blocks until the copy is done and is thread-safe.

## 5. Backlight

`display_backlight(percent)`, 1 … 100, 0 = off. The Tab5's backlight driver gets no darker below about
20 % PWM, so the SDK maps 1 … 100 % onto that usable range: 1 % is dim but still clearly lit.
