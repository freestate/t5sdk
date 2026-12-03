# kbd — Tab5 Keyboard accessory (A164)

I2C on G0/G1 (own bus, I2C1), INT on G50, address 0x6D. One task owns the bus: hot-plug (ACK
check every second), "string mode" setup, event reads. Characters arrive through a queue.

| Function | Notes |
|---|---|
| `kbd_init()` | Bus + task. `ESP_ERR_INVALID_STATE` if G0/G1 are stuck low |
| `kbd_read(out, max)` | Characters typed since the last call, non-blocking. `\b` backspace, `\r` enter, 0x1B esc |
| `kbd_flush()` | Drop pending characters |
| `kbd_present()`, `kbd_presence_changes()` | Hot-plug state |

Thread-safe (queue). Use one consumer: the LVGL port, or your own loop.
Unverified: key codes of special keys and INT behaviour on key presses (see `documentation/HARDWARE.md`).
