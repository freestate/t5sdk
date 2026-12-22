/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Host stub of esp_hosted.h (compat API) for components/net. */
#pragma once

#include <stdint.h>

typedef struct { uint32_t major1, minor1, patch1; } esp_hosted_coprocessor_fwver_t;

int esp_hosted_init(void);
int esp_hosted_connect_to_slave(void);
int esp_hosted_get_coprocessor_fwversion(esp_hosted_coprocessor_fwver_t *ver_info);
