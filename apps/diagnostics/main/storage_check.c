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

static const char *TAG = "storage_check";

#define ASK_MS 60000            /* no answer → the safe choice (keep) */

static esp_err_t s_nvs_err;
static int s_it = -1;
static int s_act_nvs = -1;      /* action index of [Erase settings], -1 if not offered */

void storage_check_boot(void)
{
    s_nvs_err = storage_nvs_init();
    if (s_nvs_err != ESP_OK) {
        ESP_LOGW(TAG, "settings (NVS) %s: running without them, nothing erased",
                 storage_nvs_state_str(storage_nvs_state()));
    }
}

static void nvs_show(int it)
{
    const storage_nvs_state_t st = storage_nvs_state();
    if (st == STORAGE_NVS_READY) {
        post_check(it, POST_OK, "Settings (NVS)", "ready");
    } else if (st == STORAGE_NVS_NEEDS_ERASE) {
        post_check(it, POST_WARN, "Settings (NVS)", "unreadable, not saved (%s)", esp_err_to_name(s_nvs_err));
    } else {
        post_check(it, POST_WARN, "Settings (NVS)", "%s (%s)", storage_nvs_state_str(st), esp_err_to_name(s_nvs_err));
    }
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

void storage_check_report(void)
{
    s_it = post_item("Core", "Storage");
    nvs_show(s_it);
    if (storage_nvs_state() == STORAGE_NVS_NEEDS_ERASE) {
        s_act_nvs = 0;
        post_action_add(s_it, "Erase settings", act_nvs_erase);
    }
}

void storage_check_ask(void)
{
    if (s_it >= 0 && s_act_nvs >= 0 && storage_nvs_state() == STORAGE_NVS_NEEDS_ERASE) {
        post_action_start(s_it, s_act_nvs);
    }
}
