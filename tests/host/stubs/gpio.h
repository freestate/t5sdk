/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once
#include "esp_err.h"
#include <stdint.h>
typedef struct { int dummy; } gpio_config_t;
typedef struct { int dummy; } gpio_input_config_t;
typedef enum { GPIO_MODE_INPUT=0 } gpio_mode_t;
esp_err_t gpio_config(const gpio_config_t *cfg);
void gpio_set_level(int pin, uint8_t val);
