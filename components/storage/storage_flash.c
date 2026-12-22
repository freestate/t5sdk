/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Internal flash: LittleFS (joltwallet/littlefs) on the partition
 * CONFIG_STORAGE_FLASH_PARTITION. LittleFS is power-loss safe and wear-levels
 * by itself. The mount never formats: a partition without a mountable LittleFS is
 * reported (BLANK: both superblocks read as erased flash; CORRUPT: anything else) and
 * left as it is. Only storage_flash_format() with the confirm token formats, after
 * the app has asked the user.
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
static storage_flash_state_t s_state = STORAGE_FLASH_UNMOUNTED;

#define LFS_BLOCK 4096                  /* esp_littlefs block size on SPI flash */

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

/* called with lock() held, after a failed lfs_mount: is the partition still erased flash?
 * LittleFS keeps its superblock pair in blocks 0 and 1; a formatted or used partition has
 * data there, a never-formatted (erased) one reads 0xFF. Reads only. */
static storage_flash_state_t classify(const esp_partition_t *part)
{
    static uint32_t buf[64];
    size_t len = part->size < 2 * LFS_BLOCK ? part->size : 2 * LFS_BLOCK;
    for (size_t off = 0; off < len; off += sizeof(buf)) {
        size_t n = len - off < sizeof(buf) ? len - off : sizeof(buf);
        esp_err_t e = esp_partition_read(part, off, buf, n);
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "read at 0x%x: %s", (unsigned)off, esp_err_to_name(e));
            return STORAGE_FLASH_FAULT;
        }
        for (size_t i = 0; i < n / sizeof(buf[0]); i++) {
            if (buf[i] != 0xffffffffu) {
                return STORAGE_FLASH_CORRUPT;
            }
        }
    }
    return STORAGE_FLASH_BLANK;
}

esp_err_t storage_flash_mount(const char *base_path)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (!s_mounted) {
        const char *label = CONFIG_STORAGE_FLASH_PARTITION;
        const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
        if (!part) {
            ESP_LOGW(TAG, "no partition '%s' in the partition table", label);
            s_state = STORAGE_FLASH_NO_PARTITION;
            e = ESP_ERR_NOT_FOUND;
        } else {
            strlcpy(s_base, base_path ? base_path : CONFIG_STORAGE_FLASH_BASE_PATH, sizeof(s_base));
            const esp_vfs_littlefs_conf_t conf = {
                .base_path = s_base,
                .partition_label = label,
                .format_if_mount_failed = false,     /* never: the user decides (storage_flash_format) */
            };
            e = esp_vfs_littlefs_register(&conf);
            if (e == ESP_FAIL) {                 /* lfs_mount failed: what is on the partition? */
                s_state = classify(part);
#if CONFIG_STORAGE_FLASH_FORMAT_BLANK
                if (s_state == STORAGE_FLASH_BLANK) {
                    ESP_LOGW(TAG, "'%s' is blank: formatting (CONFIG_STORAGE_FLASH_FORMAT_BLANK)", label);
                    e = esp_littlefs_format(label);
                    e = e == ESP_OK ? esp_vfs_littlefs_register(&conf) : e;
                    s_state = e == ESP_OK ? STORAGE_FLASH_READY : STORAGE_FLASH_FAULT;
                }
#endif
            }
            s_mounted = e == ESP_OK;
            if (s_mounted) {
                s_state = STORAGE_FLASH_READY;
                size_t total = 0, used = 0;
                esp_littlefs_info(label, &total, &used);
                ESP_LOGI(TAG, "LittleFS '%s' mounted at %s: %u KB, %u KB used", label, s_base,
                         (unsigned)(total >> 10), (unsigned)(used >> 10));
            } else if (e == ESP_FAIL && (s_state == STORAGE_FLASH_BLANK || s_state == STORAGE_FLASH_CORRUPT)) {
                ESP_LOGE(TAG, "LittleFS '%s' %s: not mounted, nothing changed "
                              "(storage_flash_format(STORAGE_CONFIRM_FORMAT) after asking the user)",
                         label, storage_flash_state_str(s_state));
            } else {
                if (e != ESP_FAIL) {
                    s_state = STORAGE_FLASH_FAULT;
                }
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
        if (!s_mounted) {
            s_state = STORAGE_FLASH_UNMOUNTED;
        }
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

esp_err_t storage_flash_format(uint32_t confirm)
{
    if (confirm != STORAGE_CONFIRM_FORMAT) {
        ESP_LOGE(TAG, "format refused: needs the confirm token");
        return ESP_ERR_INVALID_ARG;
    }
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e;
    const char *label = CONFIG_STORAGE_FLASH_PARTITION;
    if (s_mounted) {
        ESP_LOGW(TAG, "format refused: '%s' is mounted (unmount first)", label);
        e = ESP_ERR_INVALID_STATE;
    } else if (!esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label)) {
        s_state = STORAGE_FLASH_NO_PARTITION;
        e = ESP_ERR_NOT_FOUND;
    } else {
        ESP_LOGW(TAG, "FORMATTING LittleFS '%s' (all files are lost)", label);
        e = esp_littlefs_format(label);
        s_state = e == ESP_OK ? STORAGE_FLASH_UNMOUNTED : STORAGE_FLASH_FAULT;
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "format '%s': %s", label, esp_err_to_name(e));
        }
    }
    xSemaphoreGive(s_lock);
    return e;
}

storage_flash_state_t storage_flash_state(void)
{
    return s_state;
}

const char *storage_flash_state_str(storage_flash_state_t s)
{
    switch (s) {
    case STORAGE_FLASH_UNMOUNTED:    return "unmounted";
    case STORAGE_FLASH_READY:        return "ready";
    case STORAGE_FLASH_NO_PARTITION: return "no partition";
    case STORAGE_FLASH_BLANK:        return "blank (never formatted)";
    case STORAGE_FLASH_CORRUPT:      return "damaged";
    case STORAGE_FLASH_FAULT:        return "fault";
    }
    return "?";
}
