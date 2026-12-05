/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * microSD workshop: destructive card maintenance for tools such as the diagnostics app.
 * Not for apps: link it only where a user explicitly asks for these operations.
 * The card itself stays owned by the storage component (storage_sd_raw_begin/_end).
 */
#pragma once

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Confirm token: every destructive call needs it, so no stray call can wipe a card. */
#define SDM_CONFIRM_WIPE 0x57495045u   /* "WIPE" */

typedef struct {
    uint64_t capacity_bytes;   /* card size (CSD) */
    uint64_t total_bytes;      /* new FAT32 volume after the re-mount (0 if it did not mount) */
    uint32_t duration_ms;
    esp_err_t remount;         /* result of the re-mount through the storage manager */
} sdm_format_result_t;

/** Wipe the whole card: fresh MBR with one partition over the whole card, FAT32
 *  (FM_FAT32 forced, 2 FATs, 16 KB clusters), then mount it again through the manager.
 *  Works on cards that never mounted (factory exFAT). Refuses while the card is mounted
 *  (ESP_ERR_INVALID_STATE: unmount first) and without confirm == SDM_CONFIRM_WIPE
 *  (ESP_ERR_INVALID_ARG). Blocks for the whole format (512 GB: a few minutes, estimate). */
esp_err_t sdm_format(uint32_t confirm, sdm_format_result_t *result);

#ifdef __cplusplus
}
#endif
