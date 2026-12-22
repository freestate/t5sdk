/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Minimal FreeRTOS task.h stub (functional). Signatures match what kbd.c uses:
   ulTaskNotifyTake(xReceiveMessage, xBlockTime), xTaskNotifyGive(task), and
   vTaskNotifyGiveFromISR(task, &woken). */
#pragma once

#include "FreeRTOS.h"

typedef void *TaskHandle_t;

BaseType_t xTaskCreate(void (*fn)(void *), const char *name, uint32_t stackDepth,
                       void *params, unsigned int prio, TaskHandle_t *handle);
/* ESP-IDF freertos/idf_additions.h: the stack from heap_caps (e.g. PSRAM), the TCB internal */
BaseType_t xTaskCreateWithCaps(void (*fn)(void *), const char *name, uint32_t stackDepth,
                               void *params, unsigned int prio, TaskHandle_t *handle, uint32_t caps);
void vTaskDelay(TickType_t ticks);
void vTaskDelete(TaskHandle_t task);
BaseType_t ulTaskNotifyTake(BaseType_t xReceiveMessage, TickType_t xBlockTime);
BaseType_t xTaskNotifyGive(TaskHandle_t task);
void vTaskNotifyGiveFromISR(TaskHandle_t task, BaseType_t *higherPriorityTaskWoken);
void vTaskStartScheduler(void);

/* ESP-IDF SMP critical sections: a spinlock object, no-ops on the single-threaded host */
typedef struct { int unused; } portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED { 0 }
#define taskENTER_CRITICAL(mux) ((void)(mux))
#define taskEXIT_CRITICAL(mux)  ((void)(mux))
