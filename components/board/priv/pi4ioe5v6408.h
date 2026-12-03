/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Minimal PI4IOE5V6408 8-bit I2C GPIO expander driver.
 *
 * All pin changes are read-modify-write on the live registers, so
 * pins this firmware does not own (e.g. PWROFF_PULSE) are never disturbed.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PI4IOE_REG_ID_CTRL     0x01  /* [7:5] manufacturer = 0b101, [4:2] FW rev, [0] SW reset */
#define PI4IOE_REG_DIR         0x03  /* 1 = output                         */
#define PI4IOE_REG_OUT         0x05  /* output latch                       */
#define PI4IOE_REG_OUT_HIZ     0x07  /* 1 = output high-impedance          */
#define PI4IOE_REG_IN_DEFAULT  0x09
#define PI4IOE_REG_PULL_EN     0x0B  /* 1 = pull resistor enabled          */
#define PI4IOE_REG_PULL_SEL    0x0D  /* 1 = pull-up, 0 = pull-down         */
#define PI4IOE_REG_IN          0x0F  /* input status                       */
#define PI4IOE_REG_INT_MASK    0x11
#define PI4IOE_REG_INT_STAT    0x13

#define PI4IOE_MFR_ID          0x5   /* bits [7:5] of REG_ID_CTRL          */

typedef struct {
    uint8_t addr;
    bool present;
    uint8_t id_reg;
    SemaphoreHandle_t lock;
} pi4ioe_t;

/** Probe the expander and validate the manufacturer ID. Never resets it. */
esp_err_t pi4ioe_init(pi4ioe_t *dev, uint8_t addr);

esp_err_t pi4ioe_read(pi4ioe_t *dev, uint8_t reg, uint8_t *val);
esp_err_t pi4ioe_update_bits(pi4ioe_t *dev, uint8_t reg, uint8_t mask, uint8_t val);

/** Configure as push-pull output and set level (latch is written before the driver is enabled). */
esp_err_t pi4ioe_set_output(pi4ioe_t *dev, uint8_t pin, bool level);
/** Configure as input with internal pull-up (pull-up enabled before the driver is released). */
esp_err_t pi4ioe_set_input_pullup(pi4ioe_t *dev, uint8_t pin);
/** Configure as input with pull disabled. */
esp_err_t pi4ioe_set_input_floating(pi4ioe_t *dev, uint8_t pin);
esp_err_t pi4ioe_get_level(pi4ioe_t *dev, uint8_t pin, bool *level);
esp_err_t pi4ioe_read_inputs(pi4ioe_t *dev, uint8_t *val);

#ifdef __cplusplus
}
#endif
