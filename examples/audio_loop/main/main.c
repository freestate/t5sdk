/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * audio_loop — play a tone, record 3 s from the microphones, play it back.
 *
 * audio_read() / audio_write() block until all samples are transferred, so
 * they run in a worker task. LVGL callbacks only queue a command; the worker
 * reports back by updating a label under the LVGL lock.
 */
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "tab5.h"
#include "tab5_lvgl.h"
#include "audio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

static const char *TAG = "audio_loop";

#define RECORD_S 3

typedef enum { CMD_TONE, CMD_RECORD, CMD_PLAY } cmd_t;

static QueueHandle_t s_cmds;
static lv_obj_t *s_status;
static int16_t *s_rec;             /* RECORD_S seconds of mono samples, PSRAM */
static size_t s_rec_n;             /* samples recorded so far (0 = nothing to play) */

static void set_status(const char *fmt, ...)
{
    char buf[96];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    ESP_LOGI(TAG, "%s", buf);
    tab5_lvgl_lock(-1);            /* called from the worker task, not from LVGL */
    lv_label_set_text(s_status, buf);
    tab5_lvgl_unlock();
}

/* peak level of a buffer in dB full scale (0 dB = clipping) */
static float peak_dbfs(const int16_t *s, size_t n)
{
    int peak = 1;
    for (size_t i = 0; i < n; i++) {
        int v = abs(s[i]);
        peak = v > peak ? v : peak;
    }
    return 20.0f * log10f(peak / 32768.0f);
}

static void audio_task(void *arg)
{
    const int rate = audio_sample_rate();
    const size_t max_n = (size_t)rate * RECORD_S;
    cmd_t cmd;
    for (;;) {
        xQueueReceive(s_cmds, &cmd, portMAX_DELAY);
        switch (cmd) {
        case CMD_TONE: {
            const size_t n = rate / 2;                      /* 0.5 s, 1 kHz at -6 dBFS */
            for (size_t i = 0; i < n; i++) {
                s_rec[i] = (int16_t)(16384 * sinf(2.0f * (float)M_PI * 1000.0f * i / rate));
            }
            s_rec_n = 0;                                    /* the buffer no longer holds a recording */
            set_status("Playing 1 kHz tone");
            audio_speaker_enable(true);                     /* the amp is off unless switched on */
            audio_write(s_rec, n);
            audio_speaker_enable(false);
            set_status("Tone done");
            break;
        }
        case CMD_RECORD:
            audio_speaker_enable(false);                    /* no feedback from the speaker */
            set_status("Recording %d s ...", RECORD_S);
            if (audio_read(s_rec, max_n) == ESP_OK) {
                s_rec_n = max_n;
                set_status("Recorded %d s, peak %.0f dBFS", RECORD_S, peak_dbfs(s_rec, s_rec_n));
            } else {
                set_status("Recording failed");
            }
            break;
        case CMD_PLAY:
            if (!s_rec_n) {
                set_status("Nothing recorded yet");
                break;
            }
            set_status("Playing the recording");
            audio_speaker_enable(true);
            audio_write(s_rec, s_rec_n);
            audio_speaker_enable(false);
            set_status("Playback done");
            break;
        }
        xQueueReset(s_cmds);                                /* drop taps made while busy */
    }
}

static void on_button(lv_event_t *e)
{
    cmd_t cmd = (cmd_t)(intptr_t)lv_event_get_user_data(e);
    xQueueSend(s_cmds, &cmd, 0);                            /* never block the LVGL task */
}

static void on_volume(lv_event_t *e)
{
    audio_set_volume(lv_slider_get_value(lv_event_get_target(e)));   /* safe while audio plays */
}

static void add_button(lv_obj_t *parent, const char *text, cmd_t cmd)
{
    lv_obj_t *b = lv_button_create(parent);
    lv_obj_set_size(b, 300, 100);
    lv_obj_add_event_cb(b, on_button, LV_EVENT_CLICKED, (void *)(intptr_t)cmd);
    lv_obj_t *l = lv_label_create(b);
    lv_label_set_text(l, text);
    lv_obj_center(l);
}

static void build_ui(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_flex_flow(scr, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(scr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(scr, 24, 0);
    lv_obj_set_style_pad_row(scr, 24, 0);

    lv_obj_t *title = lv_label_create(scr);
    lv_obj_set_style_text_font(title, &lv_font_montserrat_40, 0);
    lv_label_set_text(title, "Audio loop");

    lv_obj_t *row = lv_obj_create(scr);
    lv_obj_remove_style_all(row);
    lv_obj_set_size(row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_column(row, 24, 0);
    lv_obj_set_style_pad_row(row, 24, 0);
    add_button(row, "Tone", CMD_TONE);
    add_button(row, "Record 3 s", CMD_RECORD);
    add_button(row, "Play", CMD_PLAY);

    lv_obj_t *vol = lv_slider_create(scr);
    lv_obj_set_width(vol, 600);
    lv_slider_set_range(vol, 0, 100);
    lv_slider_set_value(vol, audio_get_volume(), LV_ANIM_OFF);
    lv_obj_add_event_cb(vol, on_volume, LV_EVENT_VALUE_CHANGED, NULL);

    s_status = lv_label_create(scr);
    lv_label_set_text(s_status, "Ready");
}

void app_main(void)
{
    ESP_ERROR_CHECK(tab5_init(NULL));
    ESP_ERROR_CHECK(audio_init());
    ESP_LOGI(TAG, "audio: %s, %d Hz mono", audio_backend_name(), audio_sample_rate());

    s_rec = heap_caps_malloc((size_t)audio_sample_rate() * RECORD_S * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    s_cmds = xQueueCreate(4, sizeof(cmd_t));
    ESP_ERROR_CHECK(s_rec && s_cmds ? ESP_OK : ESP_ERR_NO_MEM);

    ESP_ERROR_CHECK(tab5_lvgl_start(NULL));
    tab5_lvgl_lock(-1);
    build_ui();
    tab5_lvgl_unlock();

    xTaskCreate(audio_task, "audio", 4096, NULL, 3, NULL);
}
