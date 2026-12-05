/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of driver/gpio.h — types/constants from ESP-IDF; function
 * declarations only (each test binary provides its own fakes).
 */
#pragma once

#include <stdint.h>
#include "../esp_err.h"

typedef int gpio_num_t;

#define GPIO_NUM_0  0
#define GPIO_NUM_1  1
#define GPIO_NUM_8  8
#define GPIO_NUM_9  9
#define GPIO_NUM_10 10
#define GPIO_NUM_11 11
#define GPIO_NUM_12 12
#define GPIO_NUM_13 13
#define GPIO_NUM_14 14
#define GPIO_NUM_15 15
#define GPIO_NUM_22 22
#define GPIO_NUM_23 23
#define GPIO_NUM_31 31
#define GPIO_NUM_32 32
#define GPIO_NUM_39 39
#define GPIO_NUM_40 40
#define GPIO_NUM_41 41
#define GPIO_NUM_42 42
#define GPIO_NUM_43 43
#define GPIO_NUM_44 44
#define GPIO_NUM_50 50

#define GPIO_NUM_MAX 51
#define BIT64(n) ((uint64_t)1 << (n))

typedef uint64_t gpio_bit_mask_t;

typedef enum {
    GPIO_MODE_DISABLE = 0,
    GPIO_MODE_INPUT = 1,
    GPIO_MODE_OUTPUT = 2,
    GPIO_MODE_OUTPUT_OD = 3,
    GPIO_MODE_INPUT_OUTPUT = 4,
} gpio_mode_t;

typedef enum {
    GPIO_PULLUP_DISABLE = 0,
    GPIO_PULLUP_ENABLE = 1,
    GPIO_PULLDOWN_DISABLE = 0,
    GPIO_PULLDOWN_ENABLE = 1,
} gpio_pullup_t;

typedef enum {
    GPIO_INTR_DISABLE = 0,
    GPIO_INTR_POSEDGE = 1,
    GPIO_INTR_NEGEDGE = 2,
    GPIO_INTR_ANYEDGE = 3,
    GPIO_INTR_POSEDGE_NEGEDGE = 4,
} gpio_int_type_t;

typedef struct {
    uint32_t mode;
    uint32_t pull_up_en;
    uint32_t pull_down_en;
    uint32_t intr_type;
    gpio_bit_mask_t pin_bit_mask;
    uint32_t flags;
} gpio_config_t;

typedef void (*gpio_isr_t)(void *);

esp_err_t gpio_config(const gpio_config_t *p);
esp_err_t gpio_install_isr_service(int intr_alloc_flags);
esp_err_t gpio_isr_handler_add(gpio_num_t gpio_num, gpio_isr_t isr_handler, void *args);
int gpio_get_level(gpio_num_t gpio_num);
void gpio_set_level(int gpio, int level);
void host_gpio_set_level(int gpio, int level);
