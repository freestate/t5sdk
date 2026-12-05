/* Minimal FreeRTOS task.h stub (functional). Signatures match what kbd.c uses:
   ulTaskNotifyTake(xReceiveMessage, xBlockTime), xTaskNotifyGive(task), and
   vTaskNotifyGiveFromISR(task, &woken). */
#pragma once

#include "FreeRTOS.h"

typedef void *TaskHandle_t;

BaseType_t xTaskCreate(void (*fn)(void *), const char *name, uint32_t stackDepth,
                       void *params, unsigned int prio, TaskHandle_t *handle);
void vTaskDelay(TickType_t ticks);
BaseType_t ulTaskNotifyTake(BaseType_t xReceiveMessage, TickType_t xBlockTime);
BaseType_t xTaskNotifyGive(TaskHandle_t task);
void vTaskNotifyGiveFromISR(TaskHandle_t task, BaseType_t *higherPriorityTaskWoken);
void vTaskStartScheduler(void);
