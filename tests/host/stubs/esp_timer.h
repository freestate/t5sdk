/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of esp_timer.h — deterministic clock. Tests advance time with
 * host_set_now_us() / host_advance_us() instead of sleeping, so debounce
 * windows are testable in milliseconds of wall time.
 */
#pragma once

#include <stdint.h>

static int64_t s_host_now_us = 0;

static inline void host_set_now_us(int64_t v) { s_host_now_us = v; }
static inline void host_advance_us(int64_t d) { s_host_now_us += d; }

static inline int64_t esp_timer_get_time(void) { return s_host_now_us; }
