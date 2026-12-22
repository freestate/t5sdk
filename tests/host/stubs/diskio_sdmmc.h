/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Host stub of FatFs diskio_sdmmc.h (ESP-IDF): declarations only, tests fake the calls. */
#pragma once

#include "sd_protocol_types.h"

void ff_diskio_register_sdmmc(unsigned char pdrv, sdmmc_card_t *card);
