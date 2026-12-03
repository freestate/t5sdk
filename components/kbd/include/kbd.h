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

#ifdef __cplusplus
extern "C" {
#endif

/** Install the bus + task (idempotent). ESP_ERR_INVALID_STATE if G0/G1 are stuck low. */
esp_err_t kbd_init(void);
bool kbd_ready(void);
/** Keyboard answers on its address right now (updated by the task, ~1 Hz). */
bool kbd_present(void);
/** Incremented on every plug / unplug. */
uint32_t kbd_presence_changes(void);
/** I2C address in use (CONFIG_KBD_I2C_ADDR). */
uint8_t kbd_addr(void);
/** Current level of INT (G50). */
int kbd_int_level(void);
/** Characters typed since the last call (non-blocking). Returns the count; out is NUL-terminated. */
int kbd_read(char *out, int max);
/** Drop everything typed so far. */
void kbd_flush(void);

#ifdef __cplusplus
}
#endif
