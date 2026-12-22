/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/* Host stub of FatFs ff.h: the types and calls sd_manage.c uses; tests fake the calls. */
#pragma once

#include <stdint.h>

typedef uint8_t BYTE;
typedef unsigned int UINT;
typedef uint32_t DWORD;
typedef uint64_t LBA_t;
typedef char TCHAR;

typedef enum {
    FR_OK = 0,
    FR_DISK_ERR,
    FR_MKFS_ABORTED = 14,
} FRESULT;

typedef struct {
    BYTE fmt;
    BYTE n_fat;
    UINT align;
    UINT n_root;
    DWORD au_size;
} MKFS_PARM;

#define FM_FAT32 0x02

FRESULT f_mkfs(const TCHAR *path, const MKFS_PARM *opt, void *work, UINT len);
FRESULT f_fdisk(BYTE pdrv, const LBA_t ptbl[], void *work);
