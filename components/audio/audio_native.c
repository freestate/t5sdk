/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Placeholder for hand-written ES8388 / ES7210 drivers (no managed components).
 * Select it in menuconfig to build without esp_codec_dev; every call reports
 * ESP_ERR_NOT_SUPPORTED until the drivers are written.
 */
#include "audio.h"
#include "sdkconfig.h"

const char *audio_backend_name(void) { return "native (not implemented)"; }
int audio_sample_rate(void) { return CONFIG_AUDIO_SAMPLE_RATE; }
esp_err_t audio_init(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t audio_read(int16_t *buf, size_t n) { (void)buf; (void)n; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t audio_write(const int16_t *buf, size_t n) { (void)buf; (void)n; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t audio_set_volume(int percent) { (void)percent; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t audio_set_mic_gain(int db) { (void)db; return ESP_ERR_NOT_SUPPORTED; }
esp_err_t audio_speaker_enable(bool on) { (void)on; return ESP_ERR_NOT_SUPPORTED; }
int audio_get_volume(void) { return 0; }
float audio_volume_db(int percent) { (void)percent; return -96.0f; }
