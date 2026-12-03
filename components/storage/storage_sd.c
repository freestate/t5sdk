/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * microSD: FAT over SDMMC slot 0. The controller is shared with the ESP32-C6
 * (slot 1, esp_hosted): IDF 5.5 counts initialised slots and the default host
 * config releases only its own slot (deinit_p), so unmounting the card leaves
 * Wi-Fi running. Initialising/releasing a slot happens under board_sdmmc_lock().
 */
#include <string.h>
#include "storage.h"
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_vfs_fat.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "sdkconfig.h"

static const char *TAG = "storage.sd";

#define LOCK_MS 5000

static SemaphoreHandle_t s_lock;           /* this module's state */
static StaticSemaphore_t s_lock_buf;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static sdmmc_card_t *s_card;
static sd_pwr_ctrl_handle_t s_pwr;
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
    return xSemaphoreTake(s_lock, pdMS_TO_TICKS(LOCK_MS)) == pdTRUE;
}

static void unlock(void)
{
    xSemaphoreGive(s_lock);
}

/* called with lock() held */
static void release(void)
{
    if (s_card) {
        if (board_sdmmc_lock(LOCK_MS)) {
            esp_vfs_fat_sdcard_unmount(s_base, s_card);   /* also releases slot 0 only (deinit_p) */
            board_sdmmc_unlock();
        } else {
            ESP_LOGE(TAG, "SDMMC lock timeout: card left mounted");
            return;
        }
        s_card = NULL;
    }
    if (s_pwr) {
        sd_pwr_ctrl_del_on_chip_ldo(s_pwr);
        s_pwr = NULL;
    }
}

esp_err_t storage_sd_mount(const char *base_path)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = ESP_OK;
    if (s_card) {
        e = ESP_ERR_INVALID_STATE;
        goto out;
    }
    strlcpy(s_base, base_path ? base_path : CONFIG_STORAGE_SD_BASE_PATH, sizeof(s_base));

    const sd_pwr_ctrl_ldo_config_t ldo = { .ldo_chan_id = TAB5_SD_PWR_LDO_CHAN };
    e = sd_pwr_ctrl_new_on_chip_ldo(&ldo, &s_pwr);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "LDO_VO%d: %s", TAB5_SD_PWR_LDO_CHAN, esp_err_to_name(e));
        s_pwr = NULL;
        goto out;
    }
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();          /* deinit_p: releases slot 0 only */
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = CONFIG_STORAGE_SD_FREQ_KHZ;
    host.pwr_ctrl_handle = s_pwr;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = TAB5_SD_CLK;
    slot.cmd = TAB5_SD_CMD;
    slot.d0 = TAB5_SD_D0;
    slot.d1 = TAB5_SD_D1;
    slot.d2 = TAB5_SD_D2;
    slot.d3 = TAB5_SD_D3;
    slot.d4 = slot.d5 = slot.d6 = slot.d7 = GPIO_NUM_NC;
    slot.width = 4;
    slot.flags = SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    const esp_vfs_fat_sdmmc_mount_config_t mc = {
        .format_if_mount_failed = false,               /* never erase a user's card */
        .max_files = CONFIG_STORAGE_SD_MAX_FILES,
        .allocation_unit_size = 16 * 1024,
    };
    if (!board_sdmmc_lock(LOCK_MS)) {
        e = ESP_ERR_TIMEOUT;
        goto out;
    }
    e = esp_vfs_fat_sdmmc_mount(s_base, &host, &slot, &mc, &s_card);
    board_sdmmc_unlock();
    if (e != ESP_OK) {
        s_card = NULL;
        ESP_LOGW(TAG, "mount %s: %s", s_base, esp_err_to_name(e));
        goto out;
    }
    ESP_LOGI(TAG, "'%s' %llu MB mounted at %s, %d-bit @ %d kHz", s_card->cid.name,
             (unsigned long long)(((uint64_t)s_card->csd.capacity * s_card->csd.sector_size) >> 20), s_base,
             s_card->log_bus_width ? 1 << s_card->log_bus_width : 1, (int)s_card->real_freq_khz);
out:
    if (e != ESP_OK && !s_card) {
        release();                                    /* power off again */
    }
    unlock();
    return e;
}

esp_err_t storage_sd_unmount(void)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = s_card ? ESP_OK : ESP_ERR_INVALID_STATE;
    if (s_card) {
        release();
        e = s_card ? ESP_ERR_TIMEOUT : ESP_OK;
        ESP_LOGI(TAG, "%s unmounted", s_base);
    }
    unlock();
    return e;
}

bool storage_sd_mounted(void)
{
    return s_card != NULL;
}

esp_err_t storage_sd_info(storage_sd_info_t *info)
{
    ESP_RETURN_ON_FALSE(info, ESP_ERR_INVALID_ARG, TAG, "info");
    memset(info, 0, sizeof(*info));
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (s_card) {
        info->mounted = true;
        strlcpy(info->name, s_card->cid.name, sizeof(info->name));
        info->capacity_bytes = (uint64_t)s_card->csd.capacity * s_card->csd.sector_size;
        info->freq_khz = (uint32_t)s_card->real_freq_khz;
        info->bus_width = s_card->log_bus_width ? 1 << s_card->log_bus_width : 1;
        e = esp_vfs_fat_info(s_base, &info->total_bytes, &info->free_bytes);
    }
    unlock();
    return e;
}

esp_err_t storage_sd_check(void)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (s_card) {
        e = sdmmc_get_status(s_card);                 /* CMD13: a removed card does not answer */
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "card stopped answering (%s): unmounting %s", esp_err_to_name(e), s_base);
            release();
            e = ESP_ERR_NOT_FOUND;
        }
    }
    unlock();
    return e;
}
