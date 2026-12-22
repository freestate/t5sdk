/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of esp_heap_caps.h - the capability bits kbd.c passes to xTaskCreateWithCaps.
 */
#pragma once

#define MALLOC_CAP_8BIT    (1 << 2)
#define MALLOC_CAP_SPIRAM  (1 << 10)

/* heap_caps allocation (ESP-IDF values); each test that allocates defines the calls */
#include <stddef.h>
#include <stdint.h>
#define MALLOC_CAP_DMA      (1 << 3)
#define MALLOC_CAP_INTERNAL (1 << 11)
void *heap_caps_aligned_alloc(size_t alignment, size_t size, uint32_t caps);
void heap_caps_free(void *ptr);
