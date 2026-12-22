/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of freertos/FreeRTOS.h — the few constants and types the
 * component sources use.
 */
#pragma once

#include <stdint.h>

typedef long BaseType_t;
typedef unsigned long UBaseType_t;
typedef uint32_t TickType_t;

#define pdTRUE      1
#define pdFALSE     0
#define pdPASS      1
#define pdFAIL      0
#define portMAX_DELAY ((TickType_t)0xffffffffUL)

#define pdMS_TO_TICKS(ms) ((TickType_t)(ms))
#define portYIELD_FROM_ISR(woken) ((void)(woken))

/* ESP-IDF port: spinlock-based critical sections (portmacro.h / task.h); single-threaded on the host */
#ifndef portMUX_INITIALIZER_UNLOCKED
typedef struct { int owner; } portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED { 0 }
#define taskENTER_CRITICAL(mux) ((void)(mux))
#define taskEXIT_CRITICAL(mux)  ((void)(mux))
#endif
