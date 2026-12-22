/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Tab5 Keyboard accessory (A164): I2C on G0 (SDA) / G1 (SCL), INT on G50.
 *
 * One task owns the keyboard bus: hot-plug detection, string-mode setup and
 * event reads all happen there, so callers never touch I2C. Typed characters
 * are delivered through a queue (kbd_read()); the G50 interrupt only wakes
 * the task, it never does I2C itself.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Install the bus + task (idempotent). ESP_ERR_INVALID_STATE if G0/G1 are stuck low.
 *  Same as kbd_init_on_bus(NULL). */
esp_err_t kbd_init(void);
/** Install the task on a bus the caller already owns (it must run on the keyboard port, G0/G1):
 *  no bus of its own is created and no bus recovery is done; NULL = own bus, as kbd_init().
 *  The task adds / removes its 0x6D device there and probes it for presence. It never resets the
 *  caller's bus (i2c_master_bus_reset takes no driver lock and would break another task's transfer,
 *  HARDWARE_TRAPS #5): on a probe timeout it logs once, backs off (next check after
 *  CONFIG_KBD_PRESENCE_MS + 4 s) and leaves recovery to the bus owner. On its own bus (kbd_init)
 *  it resets the bus instead. Idempotent for the same bus; ESP_ERR_INVALID_STATE when already
 *  running on a different one. */
esp_err_t kbd_init_on_bus(i2c_master_bus_handle_t bus);
bool kbd_ready(void);
/** Keyboard answers on its address right now (updated by the task, ~1 Hz; while absent an INT edge
 *  probes early, at most once per CONFIG_KBD_INT_PROBE_MIN_MS). */
bool kbd_present(void);
/** Incremented on every plug / unplug. */
uint32_t kbd_presence_changes(void);
/** I2C address in use (CONFIG_KBD_I2C_ADDR). */
uint8_t kbd_addr(void);
/** Current level of INT (G50). */
int kbd_int_level(void);
/* Codes kbd_read() delivers for special keys (values match LVGL's LV_KEY_*). */
#define KBD_KEY_UP         0x11
#define KBD_KEY_DOWN       0x12
#define KBD_KEY_RIGHT      0x13
#define KBD_KEY_LEFT       0x14
#define KBD_KEY_BACKSPACE  0x08   /* '\b' */
#define KBD_KEY_TAB        0x09   /* '\t' */
#define KBD_KEY_ENTER      0x0D   /* '\r' */
#define KBD_KEY_ESC        0x1B
#define KBD_KEY_DEL        0x7F

/** Characters typed since the last call (non-blocking). Returns the count; out is NUL-terminated.
 *  Printable keys as ASCII, special keys as KBD_KEY_*. Unknown keys are dropped (logged).
 *  Ctrl/Alt chords are not in this stream (their ASCII control codes collide with KBD_KEY_*):
 *  they arrive through kbd_read_events() with mods set. */
int kbd_read(char *out, int max);
/** Drop everything typed so far (characters and events). */
void kbd_flush(void);

/* Event stream, alongside the character stream. String mode reports keys, not switch
 * transitions, so every key is delivered as one press followed by one release. */
#define KBD_MOD_CTRL  0x01   /* the keyboard's modifier byte (string mode) */
#define KBD_MOD_ALT   0x04

typedef struct {
    char key;          /* printable ASCII (Shift already applied by the keyboard) or KBD_KEY_* */
    uint8_t mods;      /* KBD_MOD_* held with the key; 0 for a plain key. A chord's letter is
                        * lower-case (Ctrl+S and Ctrl+s are one chord) */
    bool pressed;      /* true = press, false = release */
} kbd_event_t;

/** Key events since the last call (non-blocking), oldest first. Returns the count (<= max).
 *  Independent of kbd_read(): every plain key goes to both streams, so read the one you use
 *  (an unread stream fills up and drops, like the character queue). */
int kbd_read_events(kbd_event_t *out, int max);

#ifdef __cplusplus
}
#endif
