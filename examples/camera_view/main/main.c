/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * camera_view — camera live view without LVGL.
 *
 * Shows the two lowest layers of the display path: the PPA copies each camera
 * frame into the hidden frame buffer, then display_flip() shows it. Two frame
 * buffers mean the panel never scans out a half-drawn frame.
 */
#include "tab5.h"
#include "display.h"
#include "camera.h"
#include "storage.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "camera_view";

void app_main(void)
{
    ESP_ERROR_CHECK(tab5_init(NULL));

    /* the camera's white balance is stored in NVS (calibrate it with the diagnostics app).
     * storage_nvs_init() never erases: an unreadable NVS (full, or written by a newer IDF)
     * is reported and kept. This example has no way to ask, so it runs on with the default
     * white balance; an app with a UI asks "Erase all settings?" and only on yes calls
     * storage_nvs_erase(STORAGE_CONFIRM_ERASE) (apps/diagnostics: Core > Storage). */
    if (storage_nvs_init() != ESP_OK) {
        ESP_LOGW(TAG, "NVS %s: default white balance, nothing saved, nothing erased",
                 storage_nvs_state_str(storage_nvs_state()));
    }

    ESP_ERROR_CHECK(camera_init());            /* releases CAM_RST, detects the sensor */
    ESP_ERROR_CHECK(camera_start());
    ESP_LOGI(TAG, "%s (0x%04X) streaming", camera_sensor_name(), camera_chip_id());

    const display_info_t *di = display_info();
    int back = di->num_fbs > 1 ? 1 : 0;        /* fb[0] is on screen after display_init() */
    int frames = 0;
    int64_t t0 = esp_timer_get_time();

    for (;;) {
        camera_frame_t f;
        if (camera_grab(&f, 1000) != ESP_OK) { /* bounded: a stalled sensor cannot hang us */
            ESP_LOGW(TAG, "no frame within 1 s");
            continue;
        }
        /* 1280x720 frame into the landscape view at scale 1. The PPA reads the frame
         * by DMA, so no cache write-back is needed: the CPU never touched it. */
        display_blit(di->fb[back], DISPLAY_LANDSCAPE, f.pixels, f.width, f.height, 0, 0, 1.0f);
        camera_release(&f);                    /* give the buffer back to the driver quickly */
        display_flip(di->fb[back]);            /* waits until the old buffer is off screen */
        if (di->num_fbs > 1) {
            back ^= 1;
        }

        if (++frames == 60) {
            int64_t now = esp_timer_get_time();
            ESP_LOGI(TAG, "%.1f fps", frames * 1e6 / (double)(now - t0));
            frames = 0;
            t0 = now;
        }
    }
}
