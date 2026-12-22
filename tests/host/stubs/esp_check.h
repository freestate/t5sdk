/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of esp_check.h — early-return macros, format args dropped.
 */
#pragma once

#include "esp_err.h"

#define ESP_RETURN_ON_ERROR(x, tag, ...) do { \
    esp_err_t __e = (x); \
    if (__e != ESP_OK) return __e; \
} while (0)

#define ESP_RETURN_ON_FALSE(cond, err, tag, ...) do { \
    if (!(cond)) return (err); \
} while (0)

/* goto variants: set the caller's `ret`, jump to its cleanup label (as ESP-IDF does) */
#define ESP_GOTO_ON_ERROR(x, goto_tag, log_tag, ...) do { \
    esp_err_t __e = (x); \
    if (__e != ESP_OK) { ret = __e; goto goto_tag; } \
} while (0)

#define ESP_GOTO_ON_FALSE(cond, err, goto_tag, log_tag, ...) do { \
    if (!(cond)) { ret = (err); goto goto_tag; } \
} while (0)
