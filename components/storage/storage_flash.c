/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Internal flash: LittleFS (joltwallet/littlefs) on the partition
 * CONFIG_STORAGE_FLASH_PARTITION. LittleFS is power-loss safe and wear-levels
 * by itself; a partition without a LittleFS is formatted on the first mount.
 */
#include <string.h>
#include "storage.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_partition.h"
#include "esp_littlefs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

static const char *TAG = "storage.flash";

static SemaphoreHandle_t s_lock;
static StaticSemaphore_t s_lock_buf;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static bool s_mounted;
static char s_base[24];

static bool lock(void)
{
    if (!s_lock) {
        taskENTER_CRITICAL(&s_mux);
        if (!s_lock) {
            s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
        }
        taskEXIT_CRITICAL(&s_mux);
    }
    return xSemaphoreTake(s_lock, pdMS_TO_TICKS(5000)) == pdTRUE;
}

esp_err_t storage_flash_mount(const char *base_path)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (!s_mounted) {
        const char *label = CONFIG_STORAGE_FLASH_PARTITION;
        if (!esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label)) {
            ESP_LOGW(TAG, "no partition '%s' in the partition table", label);
            e = ESP_ERR_NOT_FOUND;
        } else {
            strlcpy(s_base, base_path ? base_path : CONFIG_STORAGE_FLASH_BASE_PATH, sizeof(s_base));
            const esp_vfs_littlefs_conf_t conf = {
                .base_path = s_base,
                .partition_label = label,
                .format_if_mount_failed = true,      /* internal partition: ours to format */
            };
            e = esp_vfs_littlefs_register(&conf);
            s_mounted = e == ESP_OK;
            if (s_mounted) {
                size_t total = 0, used = 0;
                esp_littlefs_info(label, &total, &used);
                ESP_LOGI(TAG, "LittleFS '%s' mounted at %s: %u KB, %u KB used", label, s_base,
                         (unsigned)(total >> 10), (unsigned)(used >> 10));
            } else {
                ESP_LOGE(TAG, "LittleFS '%s': %s", label, esp_err_to_name(e));
            }
        }
    }
    xSemaphoreGive(s_lock);
    return e;
}

esp_err_t storage_flash_unmount(void)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (s_mounted) {
        e = esp_vfs_littlefs_unregister(CONFIG_STORAGE_FLASH_PARTITION);
        s_mounted = e != ESP_OK;
    }
    xSemaphoreGive(s_lock);
    return e;
}

bool storage_flash_mounted(void)
{
    return s_mounted;
}

esp_err_t storage_flash_info(size_t *total_bytes, size_t *used_bytes)
{
    ESP_RETURN_ON_FALSE(total_bytes && used_bytes, ESP_ERR_INVALID_ARG, TAG, "args");
    *total_bytes = *used_bytes = 0;
    ESP_RETURN_ON_FALSE(s_mounted, ESP_ERR_INVALID_STATE, TAG, "not mounted");
    return esp_littlefs_info(CONFIG_STORAGE_FLASH_PARTITION, total_bytes, used_bytes);
}
