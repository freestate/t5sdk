/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of freertos/queue.h — a real, functional FIFO so tests can
 * assert on exactly what kbd.c enqueued (order, content, drops).
 */
#pragma once

#include "FreeRTOS.h"
#include <stdlib.h>
#include <string.h>

typedef void *QueueHandle_t;

typedef struct {
    void *buf;
    UBaseType_t cap;
    size_t item;
    UBaseType_t head;
    UBaseType_t count;
} fake_queue_t;

#define FAKE_QUEUE(q) ((fake_queue_t *)(q))

static inline QueueHandle_t xQueueCreate(UBaseType_t len, size_t item_size)
{
    if (!len || !item_size) return 0;
    fake_queue_t *f = (fake_queue_t *)calloc(1, sizeof(fake_queue_t));
    if (!f) return 0;
    f->buf = calloc(len, item_size);
    if (!f->buf) {
        free(f);
        return 0;
    }
    f->cap = len;
    f->item = item_size;
    f->head = 0;
    f->count = 0;
    return (QueueHandle_t)f;
}

static inline BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
    (void)wait;
    fake_queue_t *f = FAKE_QUEUE(q);
    if (f->count == f->cap) return pdFAIL;
    size_t slot = (f->head + f->count) % f->cap;
    memcpy((char *)f->buf + slot * f->item, item, f->item);
    f->count++;
    return pdPASS;
}

static inline BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait)
{
    (void)wait;
    fake_queue_t *f = FAKE_QUEUE(q);
    if (f->count == 0) return pdFAIL;
    memcpy(item, (char *)f->buf + f->head * f->item, f->item);
    f->head = (f->head + 1) % f->cap;
    f->count--;
    return pdPASS;
}

static inline BaseType_t xQueueReset(QueueHandle_t q)
{
    fake_queue_t *f = FAKE_QUEUE(q);
    f->head = 0;
    f->count = 0;
    return pdPASS;
}

static inline UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q)
{
    return FAKE_QUEUE(q)->count;
}
