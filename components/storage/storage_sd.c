/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * microSD: FAT over SDMMC slot 0. The controller is shared with the ESP32-C6
 * (slot 1, esp_hosted): IDF 5.5 counts initialised slots and the default host
 * config releases only its own slot (deinit_p), so unmounting the card leaves
 * Wi-Fi running. Initialising/releasing a slot happens under board_sdmmc_lock().
 *
 * Mount manager: one state (storage_sd_state_t), one card handle, events to
 * subscribers. Events are collected under the module lock and delivered after it
 * is released, so a callback may call back into storage_sd_info().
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
#include "nvs.h"
#include "sdkconfig.h"

static const char *TAG = "storage.sd";

#define LOCK_MS 5000

static SemaphoreHandle_t s_lock;           /* this module's state */
static StaticSemaphore_t s_lock_buf;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static sdmmc_card_t *s_card;
static sd_pwr_ctrl_handle_t s_pwr;
static char s_base[24];

static storage_sd_state_t s_state = STORAGE_SD_UNMOUNTED;
static bool s_raw;                         /* raw session open (storage_sd_raw_begin) */
static sdmmc_card_t s_raw_card;
static bool s_held;                        /* storage_sd_unmount() called: ensure() leaves the card alone */
static bool s_cfg_loaded;
static storage_sd_config_t s_cfg = { .auto_mount = true, .freq_khz = CONFIG_STORAGE_SD_FREQ_KHZ };

static struct {                            /* identity of the card mounted last */
    bool valid;
    uint32_t serial;
    int mfg_id, oem_id;
    char name[8];
} s_last;

#define MAX_SUBS 4
static struct {
    storage_sd_cb_t cb;
    void *arg;
} s_subs[MAX_SUBS];

#define NVS_NS        "storage"
#define NVS_AUTOMOUNT "sd.auto_mount"
#define NVS_FREQ      "sd.freq_khz"
#define FREQ_MIN      400
#define FREQ_MAX      40000

/* events collected under the lock, delivered after unlock() */
typedef struct {
    int n;
    storage_sd_event_t ev[2];
} pending_t;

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

static void post(pending_t *p, storage_sd_event_t ev)
{
    if (p->n < 2) {
        p->ev[p->n++] = ev;
    }
}

/* call without the lock */
static void deliver(const pending_t *p)
{
    if (!p->n) {
        return;
    }
    storage_sd_cb_t cb[MAX_SUBS];
    void *arg[MAX_SUBS];
    taskENTER_CRITICAL(&s_mux);
    for (int i = 0; i < MAX_SUBS; i++) {
        cb[i] = s_subs[i].cb;
        arg[i] = s_subs[i].arg;
    }
    taskEXIT_CRITICAL(&s_mux);
    for (int k = 0; k < p->n; k++) {
        for (int i = 0; i < MAX_SUBS; i++) {
            if (cb[i]) {
                cb[i](p->ev[k], arg[i]);
            }
        }
    }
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

/* called with lock() held */
static esp_err_t config_load(void)
{
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (e == ESP_ERR_NVS_NOT_FOUND) {          /* nothing stored: Kconfig defaults */
        s_cfg_loaded = true;
        return ESP_OK;
    }
    if (e != ESP_OK) {
        return e;
    }
    uint8_t am;
    uint32_t f;
    if (nvs_get_u8(h, NVS_AUTOMOUNT, &am) == ESP_OK) {
        s_cfg.auto_mount = am != 0;
    }
    if (nvs_get_u32(h, NVS_FREQ, &f) == ESP_OK && f >= FREQ_MIN && f <= FREQ_MAX) {
        s_cfg.freq_khz = f;
    }
    nvs_close(h);
    s_cfg_loaded = true;
    return ESP_OK;
}

/* called with lock() held: LDO on, host + slot config for slot 0 */
static esp_err_t power_and_config(sdmmc_host_t *host, sdmmc_slot_config_t *slot)
{
    const sd_pwr_ctrl_ldo_config_t ldo = { .ldo_chan_id = TAB5_SD_PWR_LDO_CHAN };
    esp_err_t e = sd_pwr_ctrl_new_on_chip_ldo(&ldo, &s_pwr);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "LDO_VO%d: %s", TAB5_SD_PWR_LDO_CHAN, esp_err_to_name(e));
        s_pwr = NULL;
        return e;
    }
    *host = (sdmmc_host_t)SDMMC_HOST_DEFAULT();       /* deinit_p: releases slot 0 only */
    host->slot = SDMMC_HOST_SLOT_0;
    host->max_freq_khz = (int)s_cfg.freq_khz;
    host->pwr_ctrl_handle = s_pwr;
    *slot = (sdmmc_slot_config_t)SDMMC_SLOT_CONFIG_DEFAULT();
    slot->clk = TAB5_SD_CLK;
    slot->cmd = TAB5_SD_CMD;
    slot->d0 = TAB5_SD_D0;
    slot->d1 = TAB5_SD_D1;
    slot->d2 = TAB5_SD_D2;
    slot->d3 = TAB5_SD_D3;
    slot->d4 = slot->d5 = slot->d6 = slot->d7 = GPIO_NUM_NC;
    slot->width = 4;
    slot->flags = SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    return ESP_OK;
}

/* called with lock() held; s_card == NULL */
static esp_err_t do_mount(pending_t *p)
{
    sdmmc_host_t host;
    sdmmc_slot_config_t slot;
    esp_err_t e = power_and_config(&host, &slot);
    if (e != ESP_OK) {
        s_state = STORAGE_SD_FAULT;
        return e;
    }
    const esp_vfs_fat_sdmmc_mount_config_t mc = {
        .format_if_mount_failed = false,               /* never erase a user's card */
        .max_files = CONFIG_STORAGE_SD_MAX_FILES,
        .allocation_unit_size = 16 * 1024,
    };
    if (!board_sdmmc_lock(LOCK_MS)) {
        release();
        return ESP_ERR_TIMEOUT;                        /* state unchanged: nothing was learnt */
    }
    e = esp_vfs_fat_sdmmc_mount(s_base, &host, &slot, &mc, &s_card);
    board_sdmmc_unlock();
    if (e != ESP_OK) {
        s_card = NULL;
        release();                                     /* power off again */
        /* no answer → no card; a card that answers but has no usable FAT volume → FAULT */
        s_state = e == ESP_ERR_TIMEOUT ? STORAGE_SD_NOT_PRESENT : STORAGE_SD_FAULT;
        ESP_LOGW(TAG, "mount %s: %s", s_base, esp_err_to_name(e));
        return e;
    }
    const sdmmc_cid_t *c = &s_card->cid;
    const bool same = s_last.valid && s_last.serial == c->serial && s_last.mfg_id == c->mfg_id &&
                      s_last.oem_id == c->oem_id && strncmp(s_last.name, c->name, sizeof(s_last.name)) == 0;
    const bool changed = s_last.valid && !same;
    post(p, changed ? STORAGE_SD_EV_CHANGED : STORAGE_SD_EV_READY);
    s_last.valid = true;
    s_last.serial = c->serial;
    s_last.mfg_id = c->mfg_id;
    s_last.oem_id = c->oem_id;
    strlcpy(s_last.name, c->name, sizeof(s_last.name));
    s_state = STORAGE_SD_READY;
    ESP_LOGI(TAG, "'%s' %llu MB mounted at %s, %d-bit @ %d kHz%s", c->name,
             (unsigned long long)(((uint64_t)s_card->csd.capacity * s_card->csd.sector_size) >> 20), s_base,
             s_card->log_bus_width ? 1 << s_card->log_bus_width : 1, (int)s_card->real_freq_khz,
             changed ? " (different card)" : "");
    return ESP_OK;
}

/* called with lock() held; s_card != NULL. ESP_ERR_NOT_FOUND: card gone, unmounted */
static esp_err_t do_check(pending_t *p)
{
    esp_err_t e = sdmmc_get_status(s_card);            /* CMD13: a removed card does not answer */
    if (e == ESP_OK) {
        return ESP_OK;
    }
    ESP_LOGW(TAG, "card stopped answering (%s): unmounting %s", esp_err_to_name(e), s_base);
    release();
    if (s_card) {
        return ESP_ERR_TIMEOUT;                        /* SDMMC lock timeout, still mounted */
    }
    s_state = STORAGE_SD_NOT_PRESENT;
    post(p, STORAGE_SD_EV_GONE);
    return ESP_ERR_NOT_FOUND;
}

esp_err_t storage_sd_mount(const char *base_path)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    pending_t p = { 0 };
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (!s_card && !s_raw) {
        if (!s_cfg_loaded) {
            config_load();
        }
        strlcpy(s_base, base_path ? base_path : CONFIG_STORAGE_SD_BASE_PATH, sizeof(s_base));
        s_held = false;                                /* explicit mount: the manager may act again */
        e = do_mount(&p);
    }
    unlock();
    deliver(&p);
    return e;
}

esp_err_t storage_sd_unmount(void)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    pending_t p = { 0 };
    esp_err_t e = ESP_ERR_INVALID_STATE;
    s_held = true;                                     /* also when nothing is mounted: stay off */
    if (s_card) {
        release();
        e = s_card ? ESP_ERR_TIMEOUT : ESP_OK;
        if (e == ESP_OK) {
            post(&p, STORAGE_SD_EV_GONE);
            ESP_LOGI(TAG, "%s unmounted", s_base);
        }
    }
    if (!s_card) {
        s_state = STORAGE_SD_UNMOUNTED;
    }
    unlock();
    deliver(&p);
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
        info->serial = s_card->cid.serial;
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
    pending_t p = { 0 };
    esp_err_t e = s_card ? do_check(&p) : ESP_ERR_INVALID_STATE;
    unlock();
    deliver(&p);
    return e;
}

esp_err_t storage_sd_ensure(void)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    pending_t p = { 0 };
    esp_err_t e;
    if (!s_cfg_loaded) {
        config_load();                                 /* without NVS: Kconfig defaults, retried next time */
    }
    if (s_raw) {
        e = ESP_ERR_INVALID_STATE;                     /* maintenance tool owns the card */
    } else if (s_held || !s_cfg.auto_mount) {
        e = s_card ? ESP_OK : ESP_ERR_INVALID_STATE;   /* a mount made by hand stays usable */
    } else {
        e = s_card ? do_check(&p) : ESP_ERR_NOT_FOUND;
        if (e == ESP_ERR_NOT_FOUND) {                  /* nothing mounted (any more): try the slot */
            if (!s_base[0]) {
                strlcpy(s_base, CONFIG_STORAGE_SD_BASE_PATH, sizeof(s_base));
            }
            e = do_mount(&p);
        }
    }
    unlock();
    deliver(&p);
    return e;
}

storage_sd_state_t storage_sd_state(void)
{
    return s_state;
}

const char *storage_sd_state_str(storage_sd_state_t s)
{
    switch (s) {
    case STORAGE_SD_UNMOUNTED:   return "unmounted";
    case STORAGE_SD_NOT_PRESENT: return "no card";
    case STORAGE_SD_READY:       return "ready";
    case STORAGE_SD_FAULT:       return "fault";
    }
    return "?";
}

esp_err_t storage_sd_on_event(storage_sd_cb_t cb, void *arg)
{
    ESP_RETURN_ON_FALSE(cb, ESP_ERR_INVALID_ARG, TAG, "cb");
    esp_err_t e = ESP_ERR_NO_MEM;
    taskENTER_CRITICAL(&s_mux);
    for (int i = 0; i < MAX_SUBS; i++) {
        if (!s_subs[i].cb) {
            s_subs[i].cb = cb;
            s_subs[i].arg = arg;
            e = ESP_OK;
            break;
        }
    }
    taskEXIT_CRITICAL(&s_mux);
    return e;
}

esp_err_t storage_sd_config_apply(void)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = config_load();
    unlock();
    return e;
}

void storage_sd_config_get(storage_sd_config_t *cfg)
{
    if (cfg && lock()) {
        *cfg = s_cfg;
        unlock();
    }
}

esp_err_t storage_sd_config_set(const storage_sd_config_t *cfg)
{
    ESP_RETURN_ON_FALSE(cfg && cfg->freq_khz >= FREQ_MIN && cfg->freq_khz <= FREQ_MAX, ESP_ERR_INVALID_ARG, TAG,
                        "freq_khz %d..%d", FREQ_MIN, FREQ_MAX);
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    nvs_handle_t h;
    esp_err_t e = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (e == ESP_OK) {
        e = nvs_set_u8(h, NVS_AUTOMOUNT, cfg->auto_mount ? 1 : 0);
        if (e == ESP_OK) {
            e = nvs_set_u32(h, NVS_FREQ, cfg->freq_khz);
        }
        if (e == ESP_OK) {
            e = nvs_commit(h);
        }
        nvs_close(h);
    }
    if (e == ESP_OK) {
        s_cfg = *cfg;
        s_cfg_loaded = true;
    } else {
        ESP_LOGW(TAG, "config not stored: %s", esp_err_to_name(e));
    }
    unlock();
    return e;
}

esp_err_t storage_sd_raw_begin(sdmmc_card_t **card)
{
    ESP_RETURN_ON_FALSE(card, ESP_ERR_INVALID_ARG, TAG, "card");
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (s_card) {
        ESP_LOGW(TAG, "raw access refused: %s is mounted (unmount first)", s_base);
    } else if (s_raw) {
        ESP_LOGW(TAG, "raw access refused: another session is open");
    } else {
        if (!s_cfg_loaded) {
            config_load();
        }
        sdmmc_host_t host;
        sdmmc_slot_config_t slot;
        e = power_and_config(&host, &slot);
        if (e == ESP_OK) {
            if (!board_sdmmc_lock(LOCK_MS)) {
                e = ESP_ERR_TIMEOUT;
            } else {
                e = host.init();                       /* no-op if the C6 slot already started it */
                if (e == ESP_OK) {
                    e = sdmmc_host_init_slot(SDMMC_HOST_SLOT_0, &slot);
                    if (e == ESP_OK) {
                        e = sdmmc_card_init(&host, &s_raw_card);
                        if (e != ESP_OK) {
                            sdmmc_host_deinit_slot(SDMMC_HOST_SLOT_0);
                        }
                    }
                }
                board_sdmmc_unlock();
            }
            if (e != ESP_OK) {
                ESP_LOGW(TAG, "raw card init: %s", esp_err_to_name(e));
                release();                             /* LDO off */
            }
        }
        if (e == ESP_OK) {
            s_raw = true;
            *card = &s_raw_card;
            ESP_LOGI(TAG, "raw session: '%s' %llu sectors of %d B", s_raw_card.cid.name,
                     (unsigned long long)s_raw_card.csd.capacity, s_raw_card.csd.sector_size);
        }
    }
    unlock();
    return e;
}

esp_err_t storage_sd_raw_end(bool remount)
{
    ESP_RETURN_ON_FALSE(lock(), ESP_ERR_TIMEOUT, TAG, "busy");
    pending_t p = { 0 };
    esp_err_t e = ESP_ERR_INVALID_STATE;
    if (s_raw) {
        if (board_sdmmc_lock(LOCK_MS)) {
            sdmmc_host_deinit_slot(SDMMC_HOST_SLOT_0);
            board_sdmmc_unlock();
            release();                                 /* LDO off */
            s_raw = false;
            s_state = STORAGE_SD_UNMOUNTED;
            e = ESP_OK;
            if (remount) {
                s_held = false;
                if (!s_base[0]) {
                    strlcpy(s_base, CONFIG_STORAGE_SD_BASE_PATH, sizeof(s_base));
                }
                e = do_mount(&p);
            }
        } else {
            e = ESP_ERR_TIMEOUT;                       /* session stays open: retry */
        }
    }
    unlock();
    deliver(&p);
    return e;
}
