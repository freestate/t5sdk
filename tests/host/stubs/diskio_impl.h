/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Host stub of FatFs diskio_impl.h (ESP-IDF): declarations only, tests fake the calls. */
#pragma once

#include "esp_err.h"
#include "ff.h"

#define FF_DRV_NOT_USED 0xFF

typedef struct ff_diskio_impl_t ff_diskio_impl_t;
void ff_diskio_register(BYTE pdrv, const ff_diskio_impl_t *impl);
#define ff_diskio_unregister(pdrv_) ff_diskio_register(pdrv_, NULL)
esp_err_t ff_diskio_get_drive(BYTE *out_pdrv);
