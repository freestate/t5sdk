/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of esp_err.h — real error codes so assertions on ESP_ERR_*
 * values behave like they do on-device.
 */
#pragma once

#include <stdint.h>

typedef int esp_err_t;

#define ESP_OK          0
#define ESP_FAIL        -1
#define ESP_ERR_NO_MEM      0x101
#define ESP_ERR_INVALID_ARG 0x102
#define ESP_ERR_INVALID_STATE 0x103
#define ESP_ERR_INVALID_SIZE 0x104
#define ESP_ERR_NOT_FOUND     0x105
#define ESP_ERR_NOT_SUPPORTED 0x106
#define ESP_ERR_TIMEOUT       0x107
#define ESP_ERR_INVALID_RESPONSE 0x108
#define ESP_ERR_NOT_ALLOWED   0x10D

static inline const char *esp_err_to_name(esp_err_t e)
{
    switch (e) {
    case ESP_OK:                return "OK (0x0)";
    case ESP_FAIL:              return "ESP_FAIL (-1)";
    case ESP_ERR_NO_MEM:        return "ESP_ERR_NO_MEM (0x101)";
    case ESP_ERR_INVALID_ARG:   return "ESP_ERR_INVALID_ARG (0x102)";
    case ESP_ERR_INVALID_STATE: return "ESP_ERR_INVALID_STATE (0x103)";
    case ESP_ERR_INVALID_SIZE:  return "ESP_ERR_INVALID_SIZE (0x104)";
    case ESP_ERR_NOT_FOUND:     return "ESP_ERR_NOT_FOUND (0x105)";
    case ESP_ERR_NOT_SUPPORTED: return "ESP_ERR_NOT_SUPPORTED (0x106)";
    case ESP_ERR_TIMEOUT:       return "ESP_ERR_TIMEOUT (0x107)";
    case ESP_ERR_INVALID_RESPONSE: return "ESP_ERR_INVALID_RESPONSE (0x108)";
    case ESP_ERR_NOT_ALLOWED:   return "ESP_ERR_NOT_ALLOWED (0x10D)";
    default:                    return "UNKNOWN";
    }
}
