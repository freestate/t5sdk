# How-to guides

Short recipes for one task each. Every guide has a complete example under `examples/` that
builds and runs on a Tab5; build it like `hello_lvgl` in [GETTING_STARTED.md](../GETTING_STARTED.md).

| I want to… | Guide | Example |
|---|---|---|
| Connect to Wi-Fi and get the correct time | [wifi-and-time.md](wifi-and-time.md) | `examples/wifi_ntp` |
| Show the camera | [camera.md](camera.md) | `examples/camera_view` |
| Play and record sound | [audio.md](audio.md) | `examples/audio_loop` |
| Draw on the screen without LVGL | [display-without-lvgl.md](display-without-lvgl.md) | `examples/camera_view` |
| Store files on the microSD card or the internal flash | [storage.md](storage.md) | `examples/sd_files` |
| Read touch, the Tab5 Keyboard and the orientation | [input.md](input.md) | `examples/hello_lvgl` |

Not possible yet (no SDK support): USB-A host, RS-485, Grove, BLE. See the
[roadmap](../ROADMAP.md).
