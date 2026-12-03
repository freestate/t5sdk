# How to play and record sound

Example: [`examples/audio_loop`](../../examples/audio_loop) — buttons for a test tone, a 3 s
recording and its playback, plus a volume slider.

Playback goes through the ES8388 codec to the built-in speaker (amplifier NS4150B); the two
microphones go through the ES7210. Both share one I2S port. The format is **16-bit mono** at
`audio_sample_rate()` (16 kHz by default, `CONFIG_AUDIO_SAMPLE_RATE`).

## 1. Add the component

- `CMakeLists.txt`: add `${SDK}/audio`.
- `main/CMakeLists.txt`: `PRIV_REQUIRES … audio`.
- No extra `sdkconfig` lines.

## 2. Play and record

```c
ESP_ERROR_CHECK(tab5_init(NULL));
ESP_ERROR_CHECK(audio_init());

audio_speaker_enable(true);    // the speaker amplifier is off after boot: without this, silence
audio_write(samples, n);       // blocks until all n samples are out
audio_speaker_enable(false);

audio_read(buffer, n);         // blocks until n samples are recorded
```

Both calls block for as long as the sound lasts (`n / audio_sample_rate()` seconds). Never call
them from an LVGL event callback — the UI would freeze. Run them in a task of your own and
let the UI send it commands, as the example does:

```c
static void on_button(lv_event_t *e)                 // LVGL task: must not block
{
    cmd_t cmd = (cmd_t)(intptr_t)lv_event_get_user_data(e);
    xQueueSend(s_cmds, &cmd, 0);
}

static void audio_task(void *arg)                    // your task: may block
{
    for (;;) {
        xQueueReceive(s_cmds, &cmd, portMAX_DELAY);
        ...                                          // audio_read / audio_write
        tab5_lvgl_lock(-1);                          // touching LVGL from here needs the lock
        lv_label_set_text(s_status, "done");
        tab5_lvgl_unlock();
    }
}
```

Put long buffers in PSRAM: `heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM)` (3 s at 16 kHz = 96 KB).

## 3. Volume, gain, speaker

- `audio_set_volume(percent)` — hardware volume of the codec; safe to call while another task
  is playing. `audio_volume_db()` tells you the attenuation for a setting.
- `audio_set_mic_gain(db)` — microphone gain (the diagnostics app uses 37 dB).
- `audio_speaker_enable(true / false)` — the speaker amplifier. It is **off after every boot**
  and `audio_write()` does not switch it on. Switch it off while recording, so the speaker
  cannot feed back into the microphones.

The speaker amplifier is off after every boot, even after a reset in the middle of playback
([hardware trap #4](../HARDWARE_TRAPS.md#4-the-io-expanders-keep-their-state-across-a-p4-reset-)).

Not verified yet: the headphone output and its detection pin.
