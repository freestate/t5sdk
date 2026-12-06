/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Removable hardware (microSD, Tab5 Keyboard, NP-F550 battery): the Tab5 works
 * without any of it. Absence is reported as NOT_FITTED and never fails boot.
 */
#include <stdio.h>
#include "probes.h"
#include "post_report.h"
#include "board.h"
#include "kbd.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include <unistd.h>
#include "storage.h"
#include "sd_manage.h"
#include "post_ui.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "probe.opt";
static const char *G = "Removable";

static uint32_t ms_since(int64_t t0)
{
    return (uint32_t)((esp_timer_get_time() - t0) / 1000);
}

/* ---- microSD on SDMMC slot 0 (G39..G44, IOMUX), IO powered by LDO_VO4 ---- */
/* microSD through the storage component: mounted at boot (if a card is in), stays mounted */
#define SD_TEST_BYTES (4u << 20)
#define SD_TEST_CHUNK (32u << 10)
#define SD_TEST_FILE  "/sdcard/t5speed.bin"
static int s_sd_it = -1;
#define SD_ACT_MOUNT  1                 /* action index: [0 Speed test] [1 Mount/Unmount] [2 Format] */
static volatile int64_t s_fmt_t0;       /* format running since (us), 0 = idle */

static void sd_show(int it)
{
    post_action_set_label(it, SD_ACT_MOUNT, storage_sd_mounted() ? "Unmount" : "Mount");
    storage_sd_info_t i;
    if (storage_sd_info(&i) == ESP_OK) {
        post_fact_live(it, "State", "mounted at " CONFIG_STORAGE_SD_BASE_PATH);
        post_fact(it, "Card", "'%s', %llu MB", i.name, (unsigned long long)(i.capacity_bytes >> 20));
        post_fact_live(it, "Free", "%llu of %llu MB (FAT)", (unsigned long long)(i.free_bytes >> 20),
                       (unsigned long long)(i.total_bytes >> 20));
        post_fact(it, "Bus", "SDMMC slot 0, %u-bit @ %lu kHz", i.bus_width, (unsigned long)i.freq_khz);
    } else {
        post_fact_live(it, "State", "%s - insert a card, tap Mount", storage_sd_state_str(storage_sd_state()));
    }
}

/* [Speed test]: write + read back 4 MB, report MB/s, delete the file */
static void act_sd_speed(int it)
{
    if (!storage_sd_mounted()) {
        post_fact_live(it, "Speed", "no card mounted");
        return;
    }
    uint8_t *buf = heap_caps_malloc(SD_TEST_CHUNK, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!buf) {
        post_fact_live(it, "Speed", "no memory");
        return;
    }
    for (size_t k = 0; k < SD_TEST_CHUNK; k++) {
        buf[k] = (uint8_t)(k * 31 + 7);
    }
    post_fact_live(it, "Speed", "writing 4 MB...");
    FILE *f = fopen(SD_TEST_FILE, "wb");
    int64_t t0 = esp_timer_get_time();
    size_t done = 0;
    while (f && done < SD_TEST_BYTES && !post_action_cancelled() &&
           fwrite(buf, 1, SD_TEST_CHUNK, f) == SD_TEST_CHUNK) {
        done += SD_TEST_CHUNK;
    }
    if (f) {
        fflush(f);
        fsync(fileno(f));
        fclose(f);
    }
    const int64_t t1 = esp_timer_get_time();
    bool ok = done == SD_TEST_BYTES;
    size_t rd = 0;
    if (ok) {
        post_fact_live(it, "Speed", "reading 4 MB...");
        f = fopen(SD_TEST_FILE, "rb");
        while (f && rd < SD_TEST_BYTES && fread(buf, 1, SD_TEST_CHUNK, f) == SD_TEST_CHUNK) {
            ok = ok && buf[SD_TEST_CHUNK - 1] == (uint8_t)((SD_TEST_CHUNK - 1) * 31 + 7);
            rd += SD_TEST_CHUNK;
        }
        if (f) {
            fclose(f);
        }
    }
    const int64_t t2 = esp_timer_get_time();
    remove(SD_TEST_FILE);
    free(buf);
    if (!ok || rd != SD_TEST_BYTES) {
        post_check(it, POST_WARN, "Speed", "test failed (%u KB written, %u KB read)", (unsigned)(done >> 10),
                   (unsigned)(rd >> 10));
        return;
    }
    const float w = SD_TEST_BYTES / 1048576.0f / ((t1 - t0) / 1e6f), r = SD_TEST_BYTES / 1048576.0f / ((t2 - t1) / 1e6f);
    post_check(it, POST_OK, "Speed", "write %.1f MB/s, read %.1f MB/s (4 MB)", w, r);
    ESP_LOGI(TAG, "microSD speed: write %.1f MB/s, read %.1f MB/s", w, r);
    sd_show(it);
}

/* [Mount] / [Unmount]: one button, toggles */
static void act_sd_mount(int it)
{
    esp_err_t e = storage_sd_mounted() ? storage_sd_unmount() : storage_sd_mount(NULL);
    if (e != ESP_OK) {
        post_fact_live(it, "State", "%s failed: %s", storage_sd_mounted() ? "unmount" : "mount", esp_err_to_name(e));
        return;
    }
    if (storage_sd_mounted()) {
        post_set(it, POST_OK, "mounted at " CONFIG_STORAGE_SD_BASE_PATH);
    } else {
        post_set(it, POST_NOT_FITTED, "unmounted - safe to remove the card");
    }
    sd_show(it);
}

/* [Format]: wipe the card (MBR + FAT32) after two confirmations. Refused while the card
 * is mounted: Unmount first, so nothing an app has open can be cut off. */
static void act_sd_format(int it)
{
    if (storage_sd_mounted()) {
        post_fact_live(it, "Format", "card is mounted - tap Unmount first");
        return;
    }
    static const char *const ask1[] = { "Cancel", "Format - ERASES ALL DATA" };
    static const char *const det1[] = { NULL, "new FAT32, may take a while" };
    if (post_ui_choose("Format the microSD card?", ask1, det1, 2, 30000) != 1) {
        post_fact_live(it, "Format", "cancelled");
        return;
    }
    static const char *const ask2[] = { "Cancel", "Yes, erase everything" };
    if (post_ui_choose("Really erase the whole card?", ask2, NULL, 2, 30000) != 1) {
        post_fact_live(it, "Format", "cancelled");
        return;
    }
    post_set(it, POST_WARN, "FORMATTING - do not remove the card");
    s_fmt_t0 = esp_timer_get_time();
    post_fact_live(it, "Format", "running, 0 s - do not remove the card");
    sdm_format_result_t r;
    esp_err_t e = sdm_format(SDM_CONFIRM_WIPE, &r);
    s_fmt_t0 = 0;
    if (e == ESP_OK && r.remount == ESP_OK) {
        post_set(it, POST_OK, "formatted FAT32, mounted at " CONFIG_STORAGE_SD_BASE_PATH);
        post_fact_live(it, "Format", "done in %lu s: card %.1f GiB, FAT32 %.1f GiB", (unsigned long)(r.duration_ms / 1000),
                       r.capacity_bytes / 1073741824.0, r.total_bytes / 1073741824.0);
    } else if (e == ESP_OK) {
        post_set(it, POST_WARN, "formatted, but mount failed: %s", esp_err_to_name(r.remount));
        post_fact_live(it, "Format", "done in %lu s, mount: %s", (unsigned long)(r.duration_ms / 1000),
                       esp_err_to_name(r.remount));
    } else {
        post_set(it, POST_FAIL, "format failed: %s", esp_err_to_name(e));
        post_fact_live(it, "Format", "FAILED: %s (see log)", esp_err_to_name(e));
    }
    sd_show(it);
}

/* live hook (item on screen, UI task): CMD13 only, never a mount attempt (a missing
 * card makes card init wait for its timeout). A removed card arrives as EV_GONE.
 * While a format runs: elapsed time, so the screen shows it is alive. */
static void sd_live(int it)
{
    const int64_t t0 = s_fmt_t0;
    if (t0) {
        post_fact_live(it, "Format", "running, %lu s - do not remove the card",
                       (unsigned long)((esp_timer_get_time() - t0) / 1000000));
        return;
    }
    if (storage_sd_mounted()) {
        storage_sd_check();
    }
}

/* mount manager events: runs in the task that caused them (UI, action or probe task) */
static void sd_event(storage_sd_event_t ev, void *arg)
{
    (void)arg;
    if (s_sd_it < 0) {
        return;
    }
    if (ev == STORAGE_SD_EV_GONE && storage_sd_state() == STORAGE_SD_NOT_PRESENT) {
        post_set(s_sd_it, POST_NOT_FITTED, "card removed");
    } else if (ev == STORAGE_SD_EV_CHANGED) {
        post_set(s_sd_it, POST_OK, "a different card is mounted");
    } else if (ev == STORAGE_SD_EV_READY) {
        post_set(s_sd_it, POST_OK, "mounted at " CONFIG_STORAGE_SD_BASE_PATH);
    }
    ESP_LOGI(TAG, "microSD event: %s (state %s)",
             ev == STORAGE_SD_EV_READY ? "READY" : ev == STORAGE_SD_EV_CHANGED ? "CHANGED" : "GONE",
             storage_sd_state_str(storage_sd_state()));
    sd_show(s_sd_it);
}

/* the mount manager's loop: a card that is inserted gets mounted, one that is pulled
 * unmounted. Own task: without a card ensure() waits for the card-init timeout. After
 * an explicit Unmount ensure() does nothing until Mount is tapped. */
static void sd_manager_task(void *arg)
{
    (void)arg;
    for (;;) {
        const storage_sd_state_t st = storage_sd_state();
        vTaskDelay(pdMS_TO_TICKS(st == STORAGE_SD_READY ? 2000 : 5000));
        storage_sd_ensure();
    }
}

void probe_sdcard(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    s_sd_it = post_item(G, "microSD");
    post_fact(s_sd_it, "Pins", "D0-3 39-42, CLK 43, CMD 44, no card-detect pin");
    post_fact(s_sd_it, "IO power", "LDO_VO4");
    post_action_add(s_sd_it, "Speed test", act_sd_speed);
    post_action_add(s_sd_it, "Mount", act_sd_mount);         /* SD_ACT_MOUNT; label follows the state */
    post_action_add(s_sd_it, "Format", act_sd_format);
    post_set_live(s_sd_it, sd_live);
    static bool subscribed;                            /* the probe may run again (re-test) */
    if (!subscribed) {
        subscribed = storage_sd_on_event(sd_event, NULL) == ESP_OK;
    }
    esp_err_t e = storage_sd_ensure();                 /* NVS config + mount if a card is in */
    sd_show(s_sd_it);
    static bool task_started;
    if (!task_started) {
        task_started = xTaskCreate(sd_manager_task, "sd_mgr", 6144, NULL, 2, NULL) == pdPASS;
    }
    if (e == ESP_OK) {
        storage_sd_info_t i;
        storage_sd_info(&i);
        post_add(G, "microSD", POST_OK, ms_since(t0), "PRESENT %s %llu MB, %llu MB free", i.name,
                 (unsigned long long)(i.capacity_bytes >> 20), (unsigned long long)(i.free_bytes >> 20));
    } else if (e == ESP_ERR_INVALID_STATE) {
        post_add(G, "microSD", POST_NOT_FITTED, ms_since(t0), "auto-mount off (NVS storage/sd.auto_mount)");
    } else if (e == ESP_FAIL) {
        post_add(G, "microSD", POST_WARN, ms_since(t0), "card found, no FAT volume (format it on a PC)");
    } else {
        post_add(G, "microSD", POST_NOT_FITTED, ms_since(t0), "no card (%s)", esp_err_to_name(e));
    }
}

/* ---- Tab5 Keyboard: driver in components/kbd, this only reports it ------ */
static int s_kbd_idx = -1;      /* result slot in the POST registry */
static uint32_t s_kbd_seen;     /* kbd_presence_changes() last reported */

static void kbd_report(uint32_t dur)
{
    const bool present = kbd_present();
    const int int_lvl = kbd_int_level();
    if (s_kbd_idx < 0) {
        s_kbd_idx = present
            ? post_add(G, "Keyboard", POST_OK, dur, "PRESENT @0x%02X on G0/G1, INT G50=%d", kbd_addr(), int_lvl)
            : post_add(G, "Keyboard", POST_NOT_FITTED, dur, "no keyboard @0x%02X on G0/G1, INT G50=%d", kbd_addr(),
                       int_lvl);
    } else if (present) {
        post_set(s_kbd_idx, POST_OK, "PRESENT @0x%02X on G0/G1, INT G50=%d (hot-plug)", kbd_addr(), int_lvl);
    } else {
        post_set(s_kbd_idx, POST_NOT_FITTED, "removed; INT G50=%d", int_lvl);
    }
    post_fact(s_kbd_idx, "Present", "%s", present ? "yes" : "no");
    post_fact(s_kbd_idx, "I2C address", "0x%02X (A164)", kbd_addr());
    post_fact(s_kbd_idx, "INT (G50)", "%s", int_lvl ? "HIGH" : "LOW");
    post_fact(s_kbd_idx, "Bus", "I2C1, SDA G0, SCL G1");
    post_fact(s_kbd_idx, "Hot-plug", "kbd task, ACK check every 1 s");
}

void probe_keyboard(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    esp_err_t e = kbd_init();
    if (e != ESP_OK) {
        s_kbd_idx = post_add(G, "Keyboard", e == ESP_ERR_INVALID_STATE ? POST_NOT_FITTED : POST_WARN, ms_since(t0),
                             "keyboard bus: %s", esp_err_to_name(e));
        return;
    }
    /* give the task its first presence check */
    for (int i = 0; i < 20 && kbd_presence_changes() == 0 && !kbd_present(); i++) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    s_kbd_seen = kbd_presence_changes();
    kbd_report(ms_since(t0));
}

bool probe_keyboard_poll(void)
{
    if (s_kbd_idx < 0 || !kbd_ready() || kbd_presence_changes() == s_kbd_seen) {
        return false;
    }
    s_kbd_seen = kbd_presence_changes();
    kbd_report(0);
    return true;
}

/* ---- Battery / charger: INA226 (0x41) + charge lines on 0x44 ------------- */
void probe_battery(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();

    int vbus_mv = -1;
    board_power_reading_t pr = {0};
    board_ina226_init();
    if (board_ina226_read(&pr) == ESP_OK) {
        vbus_mv = pr.bus_mv;
    }

    char chg[40] = "charge lines n/a";
    board_iox_regs_t x2;
    bool x2ok = board_iox_snapshot(2, &x2) == ESP_OK;
    if (x2ok) {
        /* CHG_STAT is an input -> IN register; CHG_EN / nCHG_QC_EN are outputs -> OUT latch */
        snprintf(chg, sizeof(chg), "CHG_STAT=%d CHG_EN=%d nQC=%d", (x2.in >> IOX2_P_CHG_STAT) & 1,
                 (x2.out >> IOX2_P_CHG_EN) & 1, (x2.out >> IOX2_P_NCHG_QC_EN) & 1);
    }
    ESP_LOGI(TAG, "INA226 Vbus=%d mV shunt=%ld uV current=%ld mA; %s", vbus_mv, (long)pr.shunt_uv,
             (long)pr.current_ma, chg);

    int it = post_item(G, "Battery");
    post_fact(it, "Pack", "NP-F550, 2S Li-ion 7.4 V nominal");
    if (vbus_mv >= 0) {
        post_fact(it, "Voltage", "%d.%03d V (INA226)", vbus_mv / 1000, vbus_mv % 1000);
        /* rough linear estimate between ~6.0 V (cut-off) and 8.4 V (full); not a fuel gauge */
        int pct = (vbus_mv - 6000) * 100 / (8400 - 6000);
        pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
        if (vbus_mv >= CONFIG_POST_BATT_PRESENT_MV) {
            post_fact(it, "Charge (est.)", "~%d %% (voltage only, under load)", pct);
        }
        post_fact(it, "Shunt", "%ld uV", (long)pr.shunt_uv);
        post_fact(it, "Current", "%ld mA (sign unverified)", (long)pr.current_ma);
    }
    if (x2ok) {
        const uint8_t in = x2.in, out = x2.out;
        post_fact(it, "CHG_STAT (E2.P6)", "%s (meaning unmapped)", (in >> IOX2_P_CHG_STAT) & 1 ? "HIGH" : "LOW");
        post_fact(it, "CHG_EN (E2.P7)", "%s", (out >> IOX2_P_CHG_EN) & 1 ? "charging enabled" : "charging disabled");
        post_fact(it, "nCHG_QC_EN (E2.P5)", "%s", (out >> IOX2_P_NCHG_QC_EN) & 1 ? "QC off" : "QC on (active low)");
        post_fact(it, "Charger", "IP2326");
    }

    if (vbus_mv < 0 && !x2ok) {
        post_add(G, "Battery", POST_SKIPPED, ms_since(t0), "INA226 and 0x44 unavailable");
    } else if (vbus_mv < 0) {
        post_add(G, "Battery", POST_WARN, ms_since(t0), "INA226 unreadable; %s", chg);
    } else if (vbus_mv >= CONFIG_POST_BATT_PRESENT_MV) {
        post_add(G, "Battery", POST_OK, ms_since(t0), "PRESENT %d.%02d V, NP-F550", vbus_mv / 1000,
                 (vbus_mv % 1000) / 10);
    } else {
        post_add(G, "Battery", POST_NOT_FITTED, ms_since(t0), "no pack (Vbus %d mV)", vbus_mv);
    }
}
