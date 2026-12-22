/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Host stub of esp_ldo_regulator.h - acquire/release only; each test defines them. */
#pragma once

#include "esp_err.h"

typedef struct ldo_regulator_channel_t *esp_ldo_channel_handle_t;

typedef struct {
    int chan_id;
    int voltage_mv;
} esp_ldo_channel_config_t;

esp_err_t esp_ldo_acquire_channel(const esp_ldo_channel_config_t *config, esp_ldo_channel_handle_t *out_handle);
esp_err_t esp_ldo_release_channel(esp_ldo_channel_handle_t chan);
