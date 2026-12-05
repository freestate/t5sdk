#pragma once
#include "FreeRTOS.h"
void vTaskDelay(TickType_t ticks);
BaseType_t xTaskCreate(void (*fn)(void*), const char *n, unsigned s, void *a, unsigned p, TaskHandle_t *h);
