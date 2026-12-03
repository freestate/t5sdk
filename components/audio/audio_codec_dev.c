/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Audio backend: Espressif esp_codec_dev (same setup as the Tab5 BSP v1.3.4):
 * one I2S port in standard (Philips) mode, full duplex, P4 is I2S master,
 * ES8388 (0x10) as DAC, ES7210 (0x40) as ADC, both I2S slaves.
 */
#include "audio.h"
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "sdkconfig.h"

static const char *TAG = "audio";

#define I2S_MCLK  GPIO_NUM_30
#define I2S_BCLK  GPIO_NUM_27
#define I2S_WS    GPIO_NUM_29
#define I2S_DOUT  GPIO_NUM_26   /* -> ES8388 DSDIN */
#define I2S_DIN   GPIO_NUM_28   /* <- ES7210 ASDOUT */

static i2s_chan_handle_t s_tx, s_rx;
static esp_codec_dev_handle_t s_spk, s_mic;
static int s_vol = CONFIG_AUDIO_VOLUME;

const char *audio_backend_name(void)
{
    return "esp_codec_dev 1.5";
}

int audio_sample_rate(void)
{
    return CONFIG_AUDIO_SAMPLE_RATE;
}

esp_err_t audio_speaker_enable(bool on)
{
    return board_rail_set(BOARD_RAIL_SPK, "audio", on);
}

esp_err_t audio_init(void)
{
    if (s_spk && s_mic) {
        return ESP_OK;
    }
    i2s_chan_config_t cc = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
    cc.auto_clear = true;
    ESP_RETURN_ON_ERROR(i2s_new_channel(&cc, &s_tx, &s_rx), TAG, "i2s channels");
    i2s_std_config_t std = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(CONFIG_AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO),
        .gpio_cfg = { .mclk = I2S_MCLK, .bclk = I2S_BCLK, .ws = I2S_WS, .dout = I2S_DOUT, .din = I2S_DIN },
    };
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std), TAG, "tx std");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &std), TAG, "rx std");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "tx en");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx), TAG, "rx en");

    audio_codec_i2s_cfg_t i2s_cfg = { .port = 0, .rx_handle = s_rx, .tx_handle = s_tx };
    const audio_codec_data_if_t *data_if = audio_codec_new_i2s_data(&i2s_cfg);
    ESP_RETURN_ON_FALSE(data_if, ESP_FAIL, TAG, "i2s data if");
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();

    /* ES8388 playback (esp_codec_dev uses 8-bit I2C addresses: 0x10 << 1) */
    audio_codec_i2c_cfg_t i2c_dac = { .port = TAB5_I2C_PORT, .addr = ES8388_CODEC_DEFAULT_ADDR,
                                      .bus_handle = board_i2c_bus() };
    const audio_codec_ctrl_if_t *ctrl_dac = audio_codec_new_i2c_ctrl(&i2c_dac);
    ESP_RETURN_ON_FALSE(ctrl_dac, ESP_FAIL, TAG, "es8388 ctrl");
    es8388_codec_cfg_t dac_cfg = {
        .ctrl_if = ctrl_dac,
        .gpio_if = gpio_if,
        .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
        .master_mode = false,
        .pa_pin = -1,                      /* amp is on the IO expander, handled here */
        .hw_gain = { .pa_voltage = 5.0, .codec_dac_voltage = 3.3 },
    };
    const audio_codec_if_t *dac = es8388_codec_new(&dac_cfg);
    ESP_RETURN_ON_FALSE(dac, ESP_FAIL, TAG, "es8388 codec");
    esp_codec_dev_cfg_t spk_cfg = { .dev_type = ESP_CODEC_DEV_TYPE_OUT, .codec_if = dac, .data_if = data_if };
    s_spk = esp_codec_dev_new(&spk_cfg);

    /* ES7210 capture (0x40 << 1), MIC1 + MIC2 */
    audio_codec_i2c_cfg_t i2c_adc = { .port = TAB5_I2C_PORT, .addr = ES7210_CODEC_DEFAULT_ADDR,
                                      .bus_handle = board_i2c_bus() };
    const audio_codec_ctrl_if_t *ctrl_adc = audio_codec_new_i2c_ctrl(&i2c_adc);
    ESP_RETURN_ON_FALSE(ctrl_adc, ESP_FAIL, TAG, "es7210 ctrl");
    es7210_codec_cfg_t adc_cfg = { .ctrl_if = ctrl_adc };
    const audio_codec_if_t *adc = es7210_codec_new(&adc_cfg);
    ESP_RETURN_ON_FALSE(adc, ESP_FAIL, TAG, "es7210 codec");
    esp_codec_dev_cfg_t mic_cfg = { .dev_type = ESP_CODEC_DEV_TYPE_IN, .codec_if = adc, .data_if = data_if };
    s_mic = esp_codec_dev_new(&mic_cfg);
    ESP_RETURN_ON_FALSE(s_spk && s_mic, ESP_FAIL, TAG, "codec dev");

    esp_codec_dev_sample_info_t fs = {
        .sample_rate = CONFIG_AUDIO_SAMPLE_RATE,
        .channel = 1,
        .bits_per_sample = 16,
    };
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(s_spk, &fs) == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "open spk");
    ESP_RETURN_ON_FALSE(esp_codec_dev_open(s_mic, &fs) == ESP_CODEC_DEV_OK, ESP_FAIL, TAG, "open mic");
    audio_set_volume(CONFIG_AUDIO_VOLUME);
    audio_set_mic_gain(CONFIG_AUDIO_MIC_GAIN_DB);
    ESP_LOGI(TAG, "audio up: %d Hz mono 16-bit, vol %d %%, mic gain %d dB", CONFIG_AUDIO_SAMPLE_RATE,
             CONFIG_AUDIO_VOLUME, CONFIG_AUDIO_MIC_GAIN_DB);
    return ESP_OK;
}

esp_err_t audio_read(int16_t *buf, size_t n)
{
    ESP_RETURN_ON_FALSE(s_mic, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    return esp_codec_dev_read(s_mic, buf, (int)(n * sizeof(int16_t))) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

esp_err_t audio_write(const int16_t *buf, size_t n)
{
    ESP_RETURN_ON_FALSE(s_spk, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    return esp_codec_dev_write(s_spk, (void *)buf, (int)(n * sizeof(int16_t))) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}

esp_err_t audio_set_volume(int percent)
{
    ESP_RETURN_ON_FALSE(s_spk, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    percent = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    if (esp_codec_dev_set_out_vol(s_spk, percent) != ESP_CODEC_DEV_OK) {
        return ESP_FAIL;
    }
    s_vol = percent;
    return ESP_OK;
}

int audio_get_volume(void)
{
    return s_vol;
}

float audio_volume_db(int percent)
{
    /* esp_codec_dev default curve: linear 0 % = -50 dB .. 100 % = 0 dB */
    return percent <= 0 ? -96.0f : -50.0f + 0.5f * percent;
}

esp_err_t audio_set_mic_gain(int db)
{
    ESP_RETURN_ON_FALSE(s_mic, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    return esp_codec_dev_set_in_gain(s_mic, (float)db) == ESP_CODEC_DEV_OK ? ESP_OK : ESP_FAIL;
}
