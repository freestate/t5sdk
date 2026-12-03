/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "storage.h"
#include "esp_log.h"
#include "nvs_flash.h"

static const char *TAG = "storage.nvs";

esp_err_t storage_nvs_init(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS %s: erasing (stored settings are lost)", esp_err_to_name(e));
        e = nvs_flash_erase();
        if (e == ESP_OK) {
            e = nvs_flash_init();
        }
    }
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "NVS init: %s", esp_err_to_name(e));
    }
    return e;
}
