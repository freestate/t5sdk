/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * sd_files — files on the internal flash (LittleFS) and on a microSD card (FAT).
 *
 *   /data     internal flash: a boot counter that survives restarts
 *   /sdcard   microSD: card info, write + read back a file, list the root
 *
 * The storage component owns the card: every 2 s storage_sd_ensure() mounts a card
 * that appeared and unmounts one that was pulled (the Tab5 has no card-detect pin,
 * ensure() asks the card). The event callback says what happened.
 * Output goes to the serial log (idf.py monitor).
 */
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include "tab5.h"
#include "storage.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "sd_files";

static void boot_counter(void)
{
    unsigned n = 0;
    FILE *f = fopen("/data/boots.txt", "r");
    if (f) {
        fscanf(f, "%u", &n);
        fclose(f);
    }
    f = fopen("/data/boots.txt", "w");
    if (f) {
        fprintf(f, "%u\n", ++n);
        fclose(f);
    }
    size_t total, used;
    storage_flash_info(&total, &used);
    ESP_LOGI(TAG, "internal flash: boot #%u, %u of %u KB used", n, (unsigned)(used >> 10), (unsigned)(total >> 10));
}

static void use_card(void)
{
    storage_sd_info_t i;
    if (storage_sd_info(&i) == ESP_OK) {
        ESP_LOGI(TAG, "microSD '%s': %llu MB, %llu MB free, %u-bit @ %lu kHz", i.name,
                 (unsigned long long)(i.capacity_bytes >> 20), (unsigned long long)(i.free_bytes >> 20),
                 i.bus_width, (unsigned long)i.freq_khz);
    }
    const char *msg = "hello from the Tab5\n";
    FILE *f = fopen("/sdcard/t5sdk.txt", "w");          /* long names need CONFIG_FATFS_LFN_HEAP (set) */
    if (!f) {
        ESP_LOGE(TAG, "cannot write /sdcard/t5sdk.txt");
        return;
    }
    fputs(msg, f);
    fclose(f);
    char buf[64] = "";
    f = fopen("/sdcard/t5sdk.txt", "r");
    if (f) {
        fgets(buf, sizeof(buf), f);
        fclose(f);
    }
    ESP_LOGI(TAG, "write + read back: %s", strcmp(buf, msg) == 0 ? "OK" : "MISMATCH");

    DIR *d = opendir("/sdcard");
    int shown = 0;
    for (struct dirent *e; d && (e = readdir(d)) && shown < 10; shown++) {
        ESP_LOGI(TAG, "  %s%s", e->d_name, e->d_type == DT_DIR ? "/" : "");
    }
    if (d) {
        closedir(d);
    }
}

static volatile bool s_new_card;

/* runs inside storage_sd_ensure(), in app_main's task */
static void on_card(storage_sd_event_t ev, void *arg)
{
    (void)arg;
    switch (ev) {
    case STORAGE_SD_EV_READY:   ESP_LOGI(TAG, "card ready");             s_new_card = true; break;
    case STORAGE_SD_EV_CHANGED: ESP_LOGI(TAG, "a different card is in"); s_new_card = true; break;
    case STORAGE_SD_EV_GONE:    ESP_LOGW(TAG, "card removed");           break;
    }
}

void app_main(void)
{
    ESP_ERROR_CHECK(tab5_init(NULL));
    if (storage_nvs_init() != ESP_OK) {                 /* never erases; the SD config falls back to Kconfig */
        ESP_LOGW(TAG, "NVS %s: running without stored settings (nothing was erased)",
                 storage_nvs_state_str(storage_nvs_state()));
    }

    /* the mount never formats; this example cannot ask, so it reports and runs on without /data */
    if (storage_flash_mount(NULL) == ESP_OK) {
        boot_counter();
    } else if (storage_flash_state() == STORAGE_FLASH_BLANK) {
        ESP_LOGW(TAG, "/data: partition never formatted - not mounted. Format it from an app that asks "
                      "(storage_flash_format), or set CONFIG_STORAGE_FLASH_FORMAT_BLANK=y");
    } else {
        ESP_LOGW(TAG, "/data not mounted (%s): nothing was formatted", storage_flash_state_str(storage_flash_state()));
    }

    storage_sd_on_event(on_card, NULL);
    for (;;) {
        storage_sd_ensure();                            /* mount / notice removal */
        if (s_new_card) {
            s_new_card = false;
            use_card();
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}
