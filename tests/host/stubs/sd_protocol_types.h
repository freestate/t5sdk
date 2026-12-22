/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Host stub of sd_protocol_types.h: only the sdmmc_card_t fields the SDK sources read. */
#pragma once

#include <stdint.h>

typedef struct {
    int capacity;        /* sectors */
    int sector_size;     /* bytes */
} sdmmc_csd_t;

typedef struct {
    char name[8];
    uint32_t serial;
    int mfg_id, oem_id;
} sdmmc_cid_t;

typedef struct {
    sdmmc_csd_t csd;
    sdmmc_cid_t cid;
    int log_bus_width;
    int real_freq_khz;
} sdmmc_card_t;
