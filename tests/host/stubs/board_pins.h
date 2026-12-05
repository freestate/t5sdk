/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once
#include "host_fakes.h"
#include "esp_attr.h"
#include "driver/gpio.h"

/* Tab5 Keyboard bus (components/board/include/board_pins.h) */
#define TAB5_KBD_I2C_PORT 1
#define TAB5_KBD_SDA      GPIO_NUM_0
#define TAB5_KBD_SCL      GPIO_NUM_1
#define TAB5_KBD_INT      GPIO_NUM_50
#define BCD2BIN(bcd) (((bcd) & 0xF) + (((bcd) & 0xF0) >> 4) * 10)
#define BIN2BCD(b)   ((b) - (b) / 10 * 6)
static inline esp_err_t board_rtc_write(uint8_t reg, const uint8_t *data, uint32_t len, uint32_t timeout){
  (void)reg;(void)timeout; return fake_i2c_write(len, data);
}
static inline esp_err_t board_rtc_read(uint8_t reg, uint8_t *out, uint32_t timeout){
  (void)timeout; return fake_i2c_read(reg, out);
}
