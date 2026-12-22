/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Host stub of esp_cache.h - esp_cache_msync only; each test defines it. */
#pragma once

#include <stddef.h>
#include "esp_err.h"

#define ESP_CACHE_MSYNC_FLAG_DIR_C2M (1 << 2)

esp_err_t esp_cache_msync(void *addr, size_t size, int flags);
