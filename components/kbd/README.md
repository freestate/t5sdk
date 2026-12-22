# kbd — Tab5 Keyboard accessory (A164)

I2C on G0/G1 (own bus, I2C1), INT on G50, address 0x6D. One task owns the bus: hot-plug (ACK
check every second; while absent an INT edge probes early, at most once per
`CONFIG_KBD_INT_PROBE_MIN_MS`, default 100 ms), "string mode" setup, event reads. Characters arrive through a queue.

| Function | Notes |
|---|---|
| `kbd_init()` | Bus + task. `ESP_ERR_INVALID_STATE` if G0/G1 are stuck low |
| `kbd_init_on_bus(bus)` | Task on a bus the caller owns (on G0/G1): no own bus, no bus recovery. The task adds its 0x6D device there; on a probe timeout it backs off and logs once, but never resets the caller's bus (HARDWARE_TRAPS #5; only its own bus is reset). `NULL` = `kbd_init()` |
| `kbd_read(out, max)` | Characters typed since the last call, non-blocking. Printable keys as ASCII, special keys as `KBD_KEY_*` (Backspace 0x08, Tab 0x09, Enter 0x0D, Esc 0x1B, Del 0x7F, arrows 0x11–0x14 = LVGL's `LV_KEY_*`) |
| `kbd_read_events(out, max)` | Key events since the last call, non-blocking: `kbd_event_t` {key, mods, pressed}, one press + one release per key (string mode reports keys, not switch transitions). `key` as in `kbd_read`, `mods` = `KBD_MOD_CTRL` / `KBD_MOD_ALT` |
| `kbd_flush()` | Drop pending characters and events |
| `kbd_present()`, `kbd_presence_changes()` | Hot-plug state |

Thread-safe (queues). Every plain key goes to both streams; use one consumer per stream you read
(the LVGL port reads characters). An unread stream fills up and drops.
In string mode the keyboard sends each key as a NUL-terminated string: one character for printable
keys (Shift applied), the lower-case name for special keys (`backspace`, `del`, `esc`, `tab`, `up`
verified on hardware), plus a modifier byte (1 Ctrl, 4 Alt, 5 Ctrl+Alt; Alt alone sends nothing).
The driver maps the names to codes; unknown names are dropped and logged (`kbd: ignored: ...`),
never typed. Ctrl/Alt chords (Ctrl+S, Ctrl+Z, Alt+X, Ctrl+Left) arrive on the event stream only,
with `mods` set and the letter lower-case; one that resolves to no key is dropped and logged
(`kbd: ignored: mod ...`). Ctrl+S / Ctrl+Z verified on hardware through the same decoding (DeckOS). Typing incl. special keys verified by hand. Open: whether INT
signals key presses (the task polls every `CONFIG_KBD_POLL_MS` while the keyboard is present).
