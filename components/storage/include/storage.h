/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Storage for the M5Stack Tab5:
 *   microSD      FAT over SDMMC slot 0 (4-bit, G39..G44, IO powered by LDO_VO4), mounted into
 *                the VFS: plain fopen()/fread() under the base path (default "/sdcard")
 *   internal     LittleFS on the flash partition CONFIG_STORAGE_FLASH_PARTITION (default
 *                "storage", subtype littlefs), default base path "/data"; never formatted
 *                without storage_flash_format(token)
 *   NVS          storage_nvs_init(): nvs_flash_init(), never erases; storage_nvs_erase(token)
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
#include "sd_protocol_types.h"   /* sdmmc_card_t */

#ifdef __cplusplus
extern "C" {
#endif

/* ---- microSD (FAT) -------------------------------------------------------- */

typedef struct {
    bool mounted;
    char name[8];             /* card product name (CID) */
    uint32_t serial;          /* card serial number (CID): tells two cards apart */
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

/* ---- microSD mount manager -------------------------------------------------
 * The storage component owns the card: apps call storage_sd_ensure() (e.g. every
 * 1-2 s, or before they open a file) and use plain paths under the base path.
 * The manager mounts a card that appears, unmounts one that stopped answering and
 * tells subscribers what happened. storage_sd_mount()/_unmount() stay available for
 * an explicit user action ("Unmount - safe to remove"): after storage_sd_unmount()
 * ensure() leaves the card alone until storage_sd_mount() is called again.
 */

typedef enum {
    STORAGE_SD_UNMOUNTED = 0,  /* not tried yet, or unmounted on purpose (storage_sd_unmount) */
    STORAGE_SD_NOT_PRESENT,    /* no card answers, or the mounted card stopped answering */
    STORAGE_SD_READY,          /* mounted at the base path */
    STORAGE_SD_FAULT,          /* a card answers but cannot be mounted (no FAT volume, exFAT, ...) */
} storage_sd_state_t;

typedef enum {
    STORAGE_SD_EV_READY,       /* a card is mounted (first card, or the same card again) */
    STORAGE_SD_EV_CHANGED,     /* a card is mounted and it is not the card mounted before */
    STORAGE_SD_EV_GONE,        /* the mount is gone: card removed or unmounted */
} storage_sd_event_t;

/** Runs in the task that called ensure()/check()/mount()/unmount(), outside the storage
 *  lock (it may call storage_sd_info()). Keep it short. */
typedef void (*storage_sd_cb_t)(storage_sd_event_t ev, void *arg);

typedef struct {
    bool auto_mount;           /* false: ensure() does nothing (NVS "sd.auto_mount") */
    uint32_t freq_khz;         /* bus clock for the next mount, 400..40000 (NVS "sd.freq_khz") */
} storage_sd_config_t;

/** Mount if needed: mounted → CMD13 check (a removed card is unmounted, GONE); not mounted →
 *  try to mount (READY or CHANGED). Idempotent and cheap while the card is mounted.
 *  ESP_OK when mounted on return; ESP_ERR_INVALID_STATE after storage_sd_unmount() or with
 *  auto_mount off; otherwise the mount error (ESP_ERR_TIMEOUT no card, ESP_FAIL no FAT). */
esp_err_t storage_sd_ensure(void);
storage_sd_state_t storage_sd_state(void);
const char *storage_sd_state_str(storage_sd_state_t s);
/** Subscribe to card events (up to 4 subscribers). ESP_ERR_NO_MEM when full. */
esp_err_t storage_sd_on_event(storage_sd_cb_t cb, void *arg);
/** Load the NVS overrides (namespace "storage") over the Kconfig defaults; needs
 *  storage_nvs_init(). Without NVS the defaults stay and the NVS error is returned.
 *  ensure() calls it once by itself. Takes effect at the next mount. */
esp_err_t storage_sd_config_apply(void);
void storage_sd_config_get(storage_sd_config_t *cfg);
/** Validate, store in NVS and apply (next mount). ESP_ERR_INVALID_ARG out of range. */
esp_err_t storage_sd_config_set(const storage_sd_config_t *cfg);

/* ---- raw card access (maintenance tools: sd_manage format / tests) ----------
 * Exclusive access to the card without a file system, e.g. to format a factory exFAT
 * card that never mounts. Not for apps.
 */

/** Power the card and initialise slot 0 + the card, without mounting. Refuses while the card
 *  is mounted (ESP_ERR_INVALID_STATE: unmount first) or another raw session is open. Until
 *  storage_sd_raw_end() ensure() / mount() return ESP_ERR_INVALID_STATE at once. */
esp_err_t storage_sd_raw_begin(sdmmc_card_t **card);
/** Release slot 0 and the card power. remount: then mount through the manager (clears a
 *  storage_sd_unmount() hold; events as for ensure()) and return its result. */
esp_err_t storage_sd_raw_end(bool remount);

/* ---- internal flash (LittleFS) --------------------------------------------
 * The mount never formats. A partition without a mountable LittleFS is reported and left
 * as it is: the app asks the user ("Internal storage is damaged. Format it? All files will
 * be lost.", Cancel keeps running without /data) and only then calls storage_flash_format().
 * Headless apps never format on their own.
 */

/** Confirm token for storage_flash_format(). */
#define STORAGE_CONFIRM_FORMAT 0x46524D54u   /* "FRMT" */

typedef enum {
    STORAGE_FLASH_UNMOUNTED = 0,  /* not tried yet, unmounted, or formatted and not mounted again */
    STORAGE_FLASH_READY,          /* mounted at the base path */
    STORAGE_FLASH_NO_PARTITION,   /* no CONFIG_STORAGE_FLASH_PARTITION in the partition table */
    STORAGE_FLASH_BLANK,          /* no LittleFS, both superblocks (blocks 0, 1) read as erased
                                     flash (0xFF): never formatted, no files to lose */
    STORAGE_FLASH_CORRUPT,        /* no mountable LittleFS, but data on the partition: a
                                     damaged LittleFS or another file system; a format loses it */
    STORAGE_FLASH_FAULT,          /* other error: no memory, VFS full, flash read error */
} storage_flash_state_t;

/** Mount the LittleFS partition at base_path (NULL = CONFIG_STORAGE_FLASH_BASE_PATH). Never
 *  formats (unless CONFIG_STORAGE_FLASH_FORMAT_BLANK=y and the partition is BLANK).
 *  ESP_ERR_NOT_FOUND if the partition is missing, ESP_FAIL if it holds no mountable LittleFS
 *  (storage_flash_state() tells BLANK from CORRUPT), ESP_ERR_INVALID_STATE if mounted. */
esp_err_t storage_flash_mount(const char *base_path);
esp_err_t storage_flash_unmount(void);
bool storage_flash_mounted(void);
esp_err_t storage_flash_info(size_t *total_bytes, size_t *used_bytes);
storage_flash_state_t storage_flash_state(void);
const char *storage_flash_state_str(storage_flash_state_t s);
/** Format the LittleFS partition: every file on it is lost. Call only after the user said
 *  yes, then storage_flash_mount(). ESP_ERR_INVALID_ARG without confirm ==
 *  STORAGE_CONFIRM_FORMAT, ESP_ERR_INVALID_STATE while mounted (unmount first),
 *  ESP_ERR_NOT_FOUND without the partition. Afterwards the state is UNMOUNTED. */
esp_err_t storage_flash_format(uint32_t confirm);

/* ---- NVS -------------------------------------------------------------------
 * Nothing here erases on its own. An NVS partition the running IDF cannot use is reported
 * (STORAGE_NVS_NEEDS_ERASE) and left as it is: the app asks the user ("Settings storage
 * cannot be read. Erase all settings?") and only then calls storage_nvs_erase(). Without an
 * answer (headless) the app runs on without stored settings.
 */

/** Confirm token for storage_nvs_erase(): no stray call can wipe the settings. */
#define STORAGE_CONFIRM_ERASE 0x45524153u   /* "ERAS" */

typedef enum {
    STORAGE_NVS_UNINIT = 0,    /* storage_nvs_init() not called yet */
    STORAGE_NVS_READY,         /* initialised, nvs_open() works */
    STORAGE_NVS_NEEDS_ERASE,   /* full (ESP_ERR_NVS_NO_FREE_PAGES) or newer format
                                  (ESP_ERR_NVS_NEW_VERSION_FOUND): usable only after an erase */
    STORAGE_NVS_FAULT,         /* other error: no "nvs" partition, no memory, flash error */
} storage_nvs_state_t;

/** nvs_flash_init(). Never erases: on ESP_ERR_NVS_NO_FREE_PAGES / ESP_ERR_NVS_NEW_VERSION_FOUND
 *  the error is returned and storage_nvs_state() is STORAGE_NVS_NEEDS_ERASE. Idempotent. */
esp_err_t storage_nvs_init(void);
storage_nvs_state_t storage_nvs_state(void);
const char *storage_nvs_state_str(storage_nvs_state_t s);
/** Erase the whole default NVS partition (every stored setting: Wi-Fi network, SD config,
 *  camera calibration, ...) and initialise it again. Call only after the user said yes.
 *  ESP_ERR_INVALID_ARG without confirm == STORAGE_CONFIRM_ERASE (nothing is touched).
 *  Works in any state; NVS handles open at that moment become invalid (close them first).
 *  Returns the result of the erase, else of the new nvs_flash_init(). */
esp_err_t storage_nvs_erase(uint32_t confirm);

#ifdef __cplusplus
}
#endif
