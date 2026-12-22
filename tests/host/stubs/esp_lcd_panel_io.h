/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Host stub of esp_lcd_panel_io.h - the calls display.c uses; each test defines them. */
#pragma once

#include <stddef.h>
#include "esp_err.h"
#include "esp_lcd_types.h"

esp_err_t esp_lcd_panel_io_tx_param(esp_lcd_panel_io_handle_t io, int lcd_cmd, const void *param, size_t param_size);
esp_err_t esp_lcd_panel_io_del(esp_lcd_panel_io_handle_t io);
