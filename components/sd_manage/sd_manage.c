/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * FAT32 format over the raw diskio path (IDF's own esp_vfs_fat_sdcard_format_cfg() needs a
 * mounted card, which a factory exFAT card never is):
 *   storage_sd_raw_begin → ff_diskio_register_sdmmc → f_fdisk (one partition, 100 %)
 *   → f_mkfs(FM_FAT32) → unregister → storage_sd_raw_end(remount).
 * f_mkfs on logical drive "<pdrv>:" with VolToPart[pdrv].pt == 0 (IDF default) and without
 * FM_SFD writes a fresh MBR itself (ff.c f_mkfs); f_fdisk first matches IDF's partition_card().
 */
#include <stdio.h>
#include <string.h>
#include "sd_manage.h"
#include "storage.h"
#include "ff.h"
#include "diskio_impl.h"
#include "diskio_sdmmc.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"

static const char *TAG = "sd_manage";

#define AU_BYTES (16 * 1024)   /* same allocation unit as storage's mount config */

/* f_mkfs writes the FAT in work-buffer sized chunks: a large DMA-capable buffer keeps a
 * 512 GB format (~268 MB of FAT) at bus speed instead of thousands of small writes */
static void *work_alloc(size_t *len)
{
    static const size_t sizes[] = { 64 * 1024, 32 * 1024, 16 * 1024, 4096 };
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        void *b = heap_caps_aligned_alloc(64, sizes[i], MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (b) {
            *len = sizes[i];
            return b;
        }
    }
    return NULL;
}

esp_err_t sdm_format(uint32_t confirm, sdm_format_result_t *result)
{
    ESP_RETURN_ON_FALSE(confirm == SDM_CONFIRM_WIPE, ESP_ERR_INVALID_ARG, TAG, "format needs the confirm token");
    sdm_format_result_t r = { .remount = ESP_ERR_INVALID_STATE };
    const int64_t t0 = esp_timer_get_time();

    sdmmc_card_t *card;
    ESP_RETURN_ON_ERROR(storage_sd_raw_begin(&card), TAG, "no raw access to the card");
    r.capacity_bytes = (uint64_t)card->csd.capacity * card->csd.sector_size;

    esp_err_t e = ESP_OK;
    BYTE pdrv = FF_DRV_NOT_USED;
    size_t len = 0;
    void *work = work_alloc(&len);
    if (!work) {
        e = ESP_ERR_NO_MEM;
    } else if (ff_diskio_get_drive(&pdrv) != ESP_OK || pdrv == FF_DRV_NOT_USED) {
        e = ESP_ERR_NO_MEM;
        ESP_LOGE(TAG, "no free FatFs drive");
    } else {
        ff_diskio_register_sdmmc(pdrv, card);
        char drv[3] = { (char)('0' + pdrv), ':', 0 };
        ESP_LOGW(TAG, "WIPING '%s' (%llu MB): new MBR + FAT32, work buffer %u KB", card->cid.name,
                 (unsigned long long)(r.capacity_bytes >> 20), (unsigned)(len >> 10));
        LBA_t plist[] = { 100, 0, 0, 0 };              /* one partition, whole card */
        FRESULT fr = f_fdisk(pdrv, plist, work);
        if (fr != FR_OK) {
            ESP_LOGE(TAG, "f_fdisk: FRESULT %d", fr);
            e = ESP_FAIL;
        } else {
            const MKFS_PARM opt = { .fmt = FM_FAT32, .n_fat = 2, .align = 0, .n_root = 0, .au_size = AU_BYTES };
            fr = f_mkfs(drv, &opt, work, len);
            if (fr != FR_OK) {
                ESP_LOGE(TAG, "f_mkfs(FAT32): FRESULT %d", fr);   /* 14 FR_MKFS_ABORTED: card too small for FAT32 */
                e = ESP_FAIL;
            }
        }
        ff_diskio_unregister(pdrv);
    }
    heap_caps_free(work);

    /* re-mount only after a successful format; otherwise just give the card back */
    r.remount = storage_sd_raw_end(e == ESP_OK);
    if (e == ESP_OK && r.remount == ESP_OK) {
        storage_sd_info_t i;
        if (storage_sd_info(&i) == ESP_OK) {
            r.total_bytes = i.total_bytes;
        }
    }
    r.duration_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    if (e == ESP_OK) {
        ESP_LOGI(TAG, "format done in %lu ms; re-mount: %s", (unsigned long)r.duration_ms, esp_err_to_name(r.remount));
    }
    if (result) {
        *result = r;
    }
    return e;
}
