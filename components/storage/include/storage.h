/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Storage for the M5Stack Tab5:
 *   microSD      FAT over SDMMC slot 0 (4-bit, G39..G44, IO powered by LDO_VO4), mounted into
 *                the VFS: plain fopen()/fread() under the base path (default "/sdcard")
 *   internal     LittleFS on the flash partition CONFIG_STORAGE_FLASH_PARTITION (default
 *                "storage", subtype littlefs), default base path "/data"
 *   NVS          storage_nvs_init(): nvs_flash_init() with erase-and-retry
 *
 * The SDMMC controller is shared with the ESP32-C6 link (slot 1, net): mount and
 * unmount take board_sdmmc_lock() and release only slot 0, so Wi-Fi keeps running.
 * The Tab5 has no card-detect pin: storage_sd_check() asks the card itself.
 * All functions are thread-safe and bounded (SDMMC transfers time out in the driver).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- microSD (FAT) -------------------------------------------------------- */

typedef struct {
    bool mounted;
    char name[8];             /* card product name (CID) */
    uint64_t capacity_bytes;  /* card size */
    uint64_t total_bytes;     /* FAT volume size */
    uint64_t free_bytes;
    uint32_t freq_khz;        /* bus clock in use */
    uint8_t bus_width;        /* 1 or 4 */
} storage_sd_info_t;

/** Power the card, mount its FAT volume at base_path (NULL = CONFIG_STORAGE_SD_BASE_PATH).
 *  Never formats a card. ESP_ERR_TIMEOUT if no card answers, ESP_FAIL if it has no FAT
 *  volume, ESP_ERR_INVALID_STATE if already mounted. */
esp_err_t storage_sd_mount(const char *base_path);
/** Unmount and power the card down. Call before the card is removed. */
esp_err_t storage_sd_unmount(void);
bool storage_sd_mounted(void);
esp_err_t storage_sd_info(storage_sd_info_t *info);
/** Is the mounted card still there? If it stopped answering (removed), it is unmounted and
 *  ESP_ERR_NOT_FOUND is returned. ESP_ERR_INVALID_STATE if nothing is mounted. */
esp_err_t storage_sd_check(void);

/* ---- internal flash (LittleFS) -------------------------------------------- */

/** Mount the LittleFS partition at base_path (NULL = CONFIG_STORAGE_FLASH_BASE_PATH);
 *  formats it if it holds no LittleFS yet. ESP_ERR_NOT_FOUND if the partition is missing. */
esp_err_t storage_flash_mount(const char *base_path);
esp_err_t storage_flash_unmount(void);
bool storage_flash_mounted(void);
esp_err_t storage_flash_info(size_t *total_bytes, size_t *used_bytes);

/* ---- NVS ------------------------------------------------------------------- */

/** nvs_flash_init(); erases and retries if the partition is full or from a newer format
 *  (this loses the stored settings). Idempotent. */
esp_err_t storage_nvs_init(void);

#ifdef __cplusplus
}
#endif
