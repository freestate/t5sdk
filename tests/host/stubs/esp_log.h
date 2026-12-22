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

#define ESP_LOGE(tag, ...) do { (void)(tag); if (0) { printf(__VA_ARGS__); } } while (0)
#define ESP_LOGW(tag, ...) do { (void)(tag); if (0) { printf(__VA_ARGS__); } } while (0)
#define ESP_LOGI(tag, ...) do { (void)(tag); if (0) { printf(__VA_ARGS__); } } while (0)
#define ESP_LOGD(tag, ...) do { (void)(tag); if (0) { printf(__VA_ARGS__); } } while (0)
#define ESP_LOGV(tag, ...) do { (void)(tag); if (0) { printf(__VA_ARGS__); } } while (0)
