#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Each probe records its own results via post_add(). Arg is unused (NULL). */
void probe_core(void *arg);        /* chip info, flash size, PSRAM size + pattern test */
void probe_i2c(void *arg);         /* internal I2C device census + ID checks */
void probe_board_state(void *arg);/* end of boot: expander pin tables, rails, audio/camera pins */
void probe_imu(void *arg);
/** Attach live-value hooks to their items (call once after all probes ran). */
void probe_live_register(void);
/* live helpers shared with probe_board.c */
void probe_board_live_pins(int item);
void probe_board_live_power(int item);        /* BMI270 accelerometer: init + gravity magnitude */
void probe_c6(void *arg);          /* ESP32-C6: WLAN_PWR_EN, RESET, IO2, SDIO */
void probe_sdcard(void *arg);      /* optional: microSD on SDMMC slot 0 */
void probe_keyboard(void *arg);    /* optional: Tab5 Keyboard on G0/G1, INT G50 */
/** Hot-plug check for the keyboard (call ~1 Hz). Returns true if presence changed. */
bool probe_keyboard_poll(void);
/** Characters typed on the Tab5 Keyboard since the last call (string mode). Returns count. */
int probe_keyboard_read_chars(char *out, int max);
void probe_battery(void *arg);     /* optional: battery / charger via 0x44 + INA226 */

/* SDMMC host is shared by the C6 (slot 1) and microSD (slot 0) probes. */
bool probe_sdmmc_lock(uint32_t timeout_ms);
void probe_sdmmc_unlock(void);

/* Set by probe_i2c: touch firmware version read from 0x55 (-1 if unknown). */
extern int g_probe_touch_fw;

#ifdef __cplusplus
}
#endif
