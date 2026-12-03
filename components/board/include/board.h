/*
 * Board support layer for the M5Stack Tab5 POST firmware.
 *
 * All functions are bounded in time: every I2C access uses
 * CONFIG_TAB5_I2C_XFER_TIMEOUT_MS, and no function waits on hardware
 * without a deadline.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "board_pins.h"
#include "pi4ioe5v6408.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Internal I2C bus (G31/G32) ---------------------------------------- */

/** Recover the bus if a slave holds SDA low, then create the I2C master bus. */
esp_err_t board_i2c_init(void);
i2c_master_bus_handle_t board_i2c_bus(void);

/** Address-only probe (ACK check) with the configured timeout. */
esp_err_t board_i2c_probe(uint8_t addr);
/** 8-bit register read/write. */
esp_err_t board_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len);
esp_err_t board_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val);
/** Burst write: reg followed by len data bytes (max 64). */
esp_err_t board_i2c_write(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len);
/** 16-bit (big-endian) register-address read, used by the ST712x touch IC. */
esp_err_t board_i2c_read_reg16(uint8_t addr, uint16_t reg, uint8_t *buf, size_t len);

/** Clock out up to 9 SCL pulses + STOP if SDA is held low. Returns true if the bus is idle afterwards. */
bool board_i2c_bus_recover(gpio_num_t sda, gpio_num_t scl);

/* ---- IO expanders / power sequencing ------------------------------------ */

/** Probe both PI4IOE5V6408 expanders. Missing expanders are reported, not fatal. */
esp_err_t board_power_init(void);
pi4ioe_t *board_iox1(void);   /* 0x43 */
pi4ioe_t *board_iox2(void);   /* 0x44 */

/**
 * Reset the ST7121 panel (and its TDDI touch) through IOX1:
 *   LCD_RST (P4) and TP_RST (P5) driven low for CONFIG_TAB5_LCD_RST_LOW_MS,
 *   then LCD_RST released to INPUT + PULL-UP (never actively driven high),
 *   TP_RST driven high, followed by CONFIG_TAB5_LCD_RST_SETTLE_MS.
 */
esp_err_t board_lcd_reset(void);

/** Schematic name of an expander pin (chip 1 = 0x43, 2 = 0x44), "?" if unknown. */
const char *board_iox_pin_name(int chip, int pin);
/** True if the last bus recovery at init had to clock out a stuck slave. */
bool board_i2c_was_recovered(void);

/* ---- RX8130CE RTC (stores UTC) ------------------------------------------ */
/** ESP_ERR_INVALID_STATE if the RTC holds no valid time (never set). */
esp_err_t board_rtc_get_utc(struct tm *t);
esp_err_t board_rtc_set_utc(const struct tm *t);

/** Drive WLAN_PWR_EN (IOX2 P0) for the ESP32-C6. */
esp_err_t board_wlan_power(bool on);

#ifdef __cplusplus
}
#endif
