/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "host_fakes.h"
#include "sdkconfig.h"
#include "board_pins.h"
#define TAB5_ADDR_RX8130 0x32

/* I2C helpers used by board_rtc.c and kbd.c; each test defines the ones it needs */
esp_err_t board_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len);
esp_err_t board_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val);
esp_err_t board_i2c_write(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len);
bool board_i2c_bus_recover(gpio_num_t sda, gpio_num_t scl);
typedef struct {
  uint8_t raw[7];
  uint8_t flags;
  bool vlf;
  bool bcd_valid;
  bool factory_format;   /* mirrors components/board/include/board.h */
} board_rtc_status_t;
esp_err_t board_rtc_status(board_rtc_status_t *st);
static inline void kbd_get(uint8_t *data, uint8_t len){
  uint8_t i; for(i=0;i<len;i++) data[i]=fake_kbd_row;
}

