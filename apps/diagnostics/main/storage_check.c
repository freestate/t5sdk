/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * The dialogs need the UI loop (touch) running, which starts only after POST: so boot
 * just records the state and keeps going without the store; storage_check_ask() then
 * starts the repair action, whose dialog appears on the first screen. Cancel or the
 * dialog timeout leave everything as it is; the action stays on Core > Storage.
 */
#include "storage_check.h"
#include "storage.h"
#include "post_report.h"
#include "post_ui.h"
#include "esp_log.h"
#include "sdkconfig.h"

static const char *TAG = "storage_check";

#define ASK_MS 60000            /* no answer → the safe choice (keep) */

static esp_err_t s_nvs_err;
static int s_it = -1;
static int s_act_nvs = -1;      /* action index of [Erase settings], -1 if not offered */
static int s_act_flash = -1;    /* action index of [Format /data], -1 if not offered */
static bool s_nvs_err_shown;    /* the "NVS error" fact exists */
static bool s_chain;            /* boot prompt: after the settings question, ask about /data too */

static bool flash_needs_format(void)
{
    const storage_flash_state_t st = storage_flash_state();
    return st == STORAGE_FLASH_BLANK || st == STORAGE_FLASH_CORRUPT;
}

static void flash_fact(void)
{
    size_t total, used;
    if (storage_flash_info(&total, &used) == ESP_OK) {
        post_fact(post_item("Core", "Flash"), "Filesystem", "LittleFS " CONFIG_STORAGE_FLASH_BASE_PATH ", %u of %u KB used",
                  (unsigned)(used >> 10), (unsigned)(total >> 10));
    }
}

void storage_check_boot(void)
{
    s_nvs_err = storage_nvs_init();
    if (s_nvs_err != ESP_OK) {
        ESP_LOGW(TAG, "settings (NVS) %s: running without them, nothing erased",
                 storage_nvs_state_str(storage_nvs_state()));
    }
    if (storage_flash_mount(NULL) != ESP_OK) {
        ESP_LOGW(TAG, "internal files (" CONFIG_STORAGE_FLASH_BASE_PATH ") %s: running without them, nothing formatted",
                 storage_flash_state_str(storage_flash_state()));
    }
}

static void nvs_show(int it)
{
    const storage_nvs_state_t st = storage_nvs_state();
    if (st == STORAGE_NVS_READY) {
        post_check(it, POST_OK, "Settings (NVS)", "ready");
        if (s_nvs_err_shown) {
            post_fact(it, "NVS error", "none any more");
        }
    } else {
        post_check(it, POST_WARN, "Settings (NVS)", "%s - not saved",
                   st == STORAGE_NVS_NEEDS_ERASE ? "unreadable, kept" : storage_nvs_state_str(st));
        post_fact(it, "NVS error", "%s", esp_err_to_name(s_nvs_err));
        s_nvs_err_shown = true;
    }
}

static void flash_show(int it)
{
    const storage_flash_state_t st = storage_flash_state();
    if (st == STORAGE_FLASH_READY) {
        post_check(it, POST_OK, "Files (" CONFIG_STORAGE_FLASH_BASE_PATH ")", "LittleFS mounted");
    } else if (st == STORAGE_FLASH_BLANK) {
        post_check(it, POST_WARN, "Files (" CONFIG_STORAGE_FLASH_BASE_PATH ")", "never formatted, not mounted");
    } else if (st == STORAGE_FLASH_CORRUPT) {
        post_check(it, POST_WARN, "Files (" CONFIG_STORAGE_FLASH_BASE_PATH ")", "damaged, not mounted, kept");
    } else {
        post_check(it, POST_WARN, "Files (" CONFIG_STORAGE_FLASH_BASE_PATH ")", "%s", storage_flash_state_str(st));
    }
}

/* the /data question: two confirmations, the safe answer first; Cancel / timeout / no UI keep
 * the partition untouched and the app runs on without /data */
static void ask_flash(int it)
{
    if (!flash_needs_format()) {
        post_fact_live(it, "Format", "not needed: " CONFIG_STORAGE_FLASH_BASE_PATH " is %s",
                       storage_flash_state_str(storage_flash_state()));
        return;
    }
    const bool blank = storage_flash_state() == STORAGE_FLASH_BLANK;
    static const char *const ask1[] = { "Cancel, keep it as it is", "Format - ERASES ALL FILES" };
    const char *det1[] = { "runs on without " CONFIG_STORAGE_FLASH_BASE_PATH,
                           blank ? "never formatted, no files" : "damaged, files are lost" };
    static const char *const ask2[] = { "Cancel", "Yes, format " CONFIG_STORAGE_FLASH_BASE_PATH };
    if (post_ui_choose("Format internal storage?", ask1, det1, 2, ASK_MS) != 1 ||
        post_ui_choose("Really erase " CONFIG_STORAGE_FLASH_BASE_PATH "?", ask2, NULL, 2, ASK_MS) != 1) {
        post_fact_live(it, "Format", "cancelled - " CONFIG_STORAGE_FLASH_BASE_PATH " kept, not mounted");
        return;
    }
    esp_err_t e = storage_flash_format(STORAGE_CONFIRM_FORMAT);
    if (e == ESP_OK) {
        e = storage_flash_mount(NULL);
    }
    flash_show(it);
    if (e == ESP_OK) {
        flash_fact();
        post_fact_live(it, "Format", "formatted, mounted at " CONFIG_STORAGE_FLASH_BASE_PATH);
    } else {
        post_fact_live(it, "Format", "FAILED: %s", esp_err_to_name(e));
    }
}

static void act_flash_format(int it)
{
    ask_flash(it);
}

/* [Erase settings]: two confirmations, the safe answer first. Without a UI (or on timeout)
 * post_ui_choose() returns -1: kept. */
static void act_nvs_erase(int it)
{
    if (storage_nvs_state() != STORAGE_NVS_NEEDS_ERASE) {
        post_fact_live(it, "Erase settings", "not needed: settings are %s", storage_nvs_state_str(storage_nvs_state()));
        return;
    }
    static const char *const ask1[] = { "Keep, run without settings", "Erase all settings" };
    static const char *const det1[] = { "nothing is deleted", "Wi-Fi, SD, camera, backlight" };
    static const char *const ask2[] = { "Cancel", "Yes, erase all settings" };
    if (post_ui_choose("Settings unreadable. Erase?", ask1, det1, 2, ASK_MS) != 1 ||
        post_ui_choose("Really erase all settings?", ask2, NULL, 2, ASK_MS) != 1) {
        post_fact_live(it, "Erase settings", "kept - running without settings");
        return;
    }
    s_nvs_err = storage_nvs_erase(STORAGE_CONFIRM_ERASE);
    nvs_show(it);
    if (s_nvs_err == ESP_OK) {
        post_fact_live(it, "Erase settings", "erased - restart to use the defaults");
    } else {
        post_fact_live(it, "Erase settings", "FAILED: %s", esp_err_to_name(s_nvs_err));
    }
}

static void act_nvs_erase_then_flash(int it)
{
    act_nvs_erase(it);
    if (s_chain) {                    /* boot prompt: one action, both questions in turn */
        s_chain = false;
        if (flash_needs_format()) {
            ask_flash(it);
        }
    }
}

void storage_check_report(void)
{
    s_it = post_item("Core", "Storage");
    nvs_show(s_it);
    flash_show(s_it);
    int k = 0;
    if (storage_nvs_state() == STORAGE_NVS_NEEDS_ERASE) {
        s_act_nvs = k++;
        post_action_add(s_it, "Erase settings", act_nvs_erase_then_flash);
    }
    if (flash_needs_format()) {
        s_act_flash = k++;
        post_action_add(s_it, "Format " CONFIG_STORAGE_FLASH_BASE_PATH, act_flash_format);
    }
    if (storage_flash_mounted()) {
        flash_fact();
    }
}

void storage_check_ask(void)
{
    if (s_it < 0) {
        return;
    }
    if (s_act_nvs >= 0 && storage_nvs_state() == STORAGE_NVS_NEEDS_ERASE) {
        s_chain = true;
        if (!post_action_start(s_it, s_act_nvs)) {
            s_chain = false;
        }
    } else if (s_act_flash >= 0 && flash_needs_format()) {
        post_action_start(s_it, s_act_flash);
    }
}
