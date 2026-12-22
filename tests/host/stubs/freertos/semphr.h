/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Host stub of freertos/semphr.h; each test defines the calls. */
#pragma once

#include "FreeRTOS.h"

typedef struct host_semaphore *SemaphoreHandle_t;

SemaphoreHandle_t xSemaphoreCreateMutex(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t ticks);
BaseType_t xSemaphoreGive(SemaphoreHandle_t s);
SemaphoreHandle_t xSemaphoreCreateBinary(void);
void vSemaphoreDelete(SemaphoreHandle_t s);
BaseType_t xSemaphoreGiveFromISR(SemaphoreHandle_t s, BaseType_t *higher_prio_task_woken);

/* statically allocated mutex (configSUPPORT_STATIC_ALLOCATION); each test defines the call */
#ifndef HOST_STATIC_SEMAPHORE
#define HOST_STATIC_SEMAPHORE
typedef struct { void *pad[10]; } StaticSemaphore_t;
SemaphoreHandle_t xSemaphoreCreateMutexStatic(StaticSemaphore_t *buf);
#endif
