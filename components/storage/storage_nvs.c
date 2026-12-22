/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * NVS: init without ever erasing. A partition that is full (NO_FREE_PAGES) or written by a
 * newer NVS format (NEW_VERSION_FOUND, e.g. after flashing an older IDF build) is reported
 * as STORAGE_NVS_NEEDS_ERASE; only storage_nvs_erase() with the confirm token erases it,
 * after the app has asked the user. Headless apps run on without stored settings.
 */
#include "storage.h"
#include "esp_log.h"
#include "nvs_flash.h"

static const char *TAG = "storage.nvs";

static storage_nvs_state_t s_state = STORAGE_NVS_UNINIT;

static storage_nvs_state_t state_of(esp_err_t e)
{
    if (e == ESP_OK) {
        return STORAGE_NVS_READY;
    }
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        return STORAGE_NVS_NEEDS_ERASE;
    }
    return STORAGE_NVS_FAULT;
}

esp_err_t storage_nvs_init(void)
{
    esp_err_t e = nvs_flash_init();
    s_state = state_of(e);
    if (s_state == STORAGE_NVS_NEEDS_ERASE) {
        ESP_LOGE(TAG, "NVS cannot be read (%s): running without stored settings. Nothing was erased; "
                      "storage_nvs_erase(STORAGE_CONFIRM_ERASE) after asking the user clears it",
                 esp_err_to_name(e));
    } else if (e != ESP_OK) {
        ESP_LOGE(TAG, "NVS init: %s", esp_err_to_name(e));
    }
    return e;
}

storage_nvs_state_t storage_nvs_state(void)
{
    return s_state;
}

const char *storage_nvs_state_str(storage_nvs_state_t s)
{
    switch (s) {
    case STORAGE_NVS_UNINIT:      return "not initialised";
    case STORAGE_NVS_READY:       return "ready";
    case STORAGE_NVS_NEEDS_ERASE: return "unreadable, needs erase";
    case STORAGE_NVS_FAULT:       return "fault";
    }
    return "?";
}

esp_err_t storage_nvs_erase(uint32_t confirm)
{
    if (confirm != STORAGE_CONFIRM_ERASE) {
        ESP_LOGE(TAG, "erase refused: needs the confirm token");
        return ESP_ERR_INVALID_ARG;
    }
    ESP_LOGW(TAG, "ERASING the whole NVS partition (all stored settings)");
    esp_err_t e = nvs_flash_erase();                  /* de-initialises first if needed */
    if (e != ESP_OK) {
        s_state = STORAGE_NVS_FAULT;
        ESP_LOGE(TAG, "NVS erase: %s", esp_err_to_name(e));
        return e;
    }
    return storage_nvs_init();
}
