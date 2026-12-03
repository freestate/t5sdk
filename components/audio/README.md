# audio — ES8388 DAC + ES7210 microphones

One I2S port (MCLK G30, BCLK G27, WS G29, DOUT G26, DIN G28), mono 16-bit,
`CONFIG_AUDIO_SAMPLE_RATE`. Backend: Espressif `esp_codec_dev` (as in the Tab5 BSP).

| Function | Notes |
|---|---|
| `audio_init()` | I2S + both codecs. Idempotent |
| `audio_read(buf, n)`, `audio_write(buf, n)` | Blocking until n samples are transferred |
| `audio_set_volume(pct)`, `audio_set_mic_gain(db)` | Safe to call while another task writes (hardware volume: I2C and I2S paths share no state) |
| `audio_speaker_enable(on)` | SPK_EN rail, owner "audio". Off after boot: switch it on before `audio_write()` or nothing is heard. Keep it off while recording (feedback) |
