/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Audio abstraction for the Tab5: ES7210 microphones -> I2S RX,
 * I2S TX -> ES8388 DAC -> NS4150B speaker amp / headphone jack.
 * Mono, 16-bit, CONFIG_AUDIO_SAMPLE_RATE.
 *
 * Backend chosen in menuconfig (Tab5 audio). Callers only use this header.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** I2S + both codecs. Idempotent. */
esp_err_t audio_init(void);
/** Human-readable backend name ("esp_codec_dev 1.5", "native"). */
const char *audio_backend_name(void);
int audio_sample_rate(void);

/** Blocking read of exactly n mono samples from the microphones. */
esp_err_t audio_read(int16_t *buf, size_t n);
/** Blocking write of n mono samples to the DAC. The speaker stays silent unless the
 *  amplifier is on: audio_speaker_enable(true) (it is off after every boot). */
esp_err_t audio_write(const int16_t *buf, size_t n);

esp_err_t audio_set_volume(int percent);
int audio_get_volume(void);
/** Output attenuation in dB for a volume setting (backend curve; 0 dB = full scale). */
float audio_volume_db(int percent);
esp_err_t audio_set_mic_gain(int db);
/** Speaker amplifier (SPK_EN, 0x43 P1). */
esp_err_t audio_speaker_enable(bool on);

#ifdef __cplusplus
}
#endif
