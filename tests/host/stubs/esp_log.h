/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of esp_log.h — logs are dropped. Each macro still references the
 * tag so an unused `static const char *TAG` is not a -Wunused error, and the
 * arguments in a dead branch: printf format checking, no -Wunused for values
 * that only feed a log line.
 */
#pragma once

#include <stdio.h>

/* never printed, but the format and its arguments are compiled (and type-checked) as on target,
 * so a variable used only in a log line is not -Wunused on the host */
#define HOST_LOG_DROP(tag, ...) do { (void)(tag); if (0) printf(__VA_ARGS__); } while (0)

#define ESP_LOGE(tag, ...) HOST_LOG_DROP(tag, __VA_ARGS__)
#define ESP_LOGW(tag, ...) HOST_LOG_DROP(tag, __VA_ARGS__)
#define ESP_LOGI(tag, ...) HOST_LOG_DROP(tag, __VA_ARGS__)
#define ESP_LOGD(tag, ...) HOST_LOG_DROP(tag, __VA_ARGS__)
#define ESP_LOGV(tag, ...) HOST_LOG_DROP(tag, __VA_ARGS__)
