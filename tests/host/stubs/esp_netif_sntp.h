/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of esp_netif_sntp.h — the API systime.c calls. Tests fake these
 * to control sync outcome.
 */
#pragma once

#include "esp_err.h"

typedef struct {
    char *server;
} esp_sntp_config_t;

#define ESP_NETIF_SNTP_DEFAULT_CONFIG(server) { .server = (server) }

esp_err_t esp_netif_sntp_init(const esp_sntp_config_t *conf);
void esp_netif_sntp_start(void);
esp_err_t esp_netif_sntp_sync_wait(uint32_t ticks);
