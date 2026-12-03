/*
 * Audio > Record & play
 *
 * Boot (silent): audio_init() = I2S + ES8388 + ES7210 configured.
 * Buttons:
 *   [Record 5 s] ES7210 mics -> PSRAM buffer, live level meter (dBFS)
 *   [Play]       buffer -> ES8388 -> speaker amp (SPK_EN on only while playing)
 *   [Tone 1 kHz] 1 s sine at -6 dBFS (checks the output path without the mics)
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "tests.h"
#include "post_report.h"
#include "audio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

static const char *TAG = "test.audio";
static const char *G = "Audio";
static const char *N = "Record & play";

#define REC_SECONDS  5
#define CHUNK_MS     100

static int16_t *s_buf;          /* REC_SECONDS of mono 16-bit, in PSRAM */
static size_t s_len;            /* recorded samples */

static float dbfs(double rms)
{
    return rms < 1.0 ? -96.0f : (float)(20.0 * log10(rms / 32768.0));
}

static void meter(char *out, size_t n, float db)
{
    /* 20 cells from -60 dBFS to 0 dBFS */
    int cells = (int)((db + 60.0f) / 3.0f);
    cells = cells < 0 ? 0 : cells > 20 ? 20 : cells;
    char bar[21];
    for (int i = 0; i < 20; i++) {
        bar[i] = i < cells ? '#' : '.';
    }
    bar[20] = 0;
    snprintf(out, n, "%s %5.1f dB", bar, db);
}

static void act_record(int it)
{
    const int sr = audio_sample_rate(), chunk = sr * CHUNK_MS / 1000, total = sr * REC_SECONDS;
    audio_speaker_enable(false);        /* no feedback while recording */
    s_len = 0;
    int peak = 0;
    double sumsq = 0;
    for (int done = 0; done < total; done += chunk) {
        int16_t *p = s_buf + done;
        if (audio_read(p, chunk) != ESP_OK) {
            post_fact_live(it, "State", "record FAILED (I2S read)");
            return;
        }
        double cs = 0;
        int cpk = 0;
        for (int i = 0; i < chunk; i++) {
            int v = p[i] < 0 ? -p[i] : p[i];
            cpk = v > cpk ? v : cpk;
            cs += (double)p[i] * p[i];
        }
        peak = cpk > peak ? cpk : peak;
        sumsq += cs;
        s_len = done + chunk;
        char m[40];
        meter(m, sizeof(m), dbfs(sqrt(cs / chunk)));
        post_fact_live(it, "Mic level", "%s", m);
        post_fact_live(it, "State", "recording %.1f / %d s", (double)s_len / sr, REC_SECONDS);
    }
    float rms_db = dbfs(sqrt(sumsq / s_len)), pk_db = dbfs(peak);
    post_fact_live(it, "State", "recorded %d s - tap Play", REC_SECONDS);
    post_fact_live(it, "Recording", "%.1f s, peak %.1f dBFS, RMS %.1f dBFS", (double)s_len / sr, pk_db, rms_db);
    post_fact_live(it, "Mic level", "-");
    ESP_LOGI(TAG, "recorded %u samples, peak %.1f dBFS, rms %.1f dBFS", (unsigned)s_len, pk_db, rms_db);
}

static void act_play(int it)
{
    if (s_len == 0) {
        post_fact_live(it, "State", "nothing recorded yet");
        return;
    }
    const int sr = audio_sample_rate(), chunk = sr * CHUNK_MS / 1000;
    audio_speaker_enable(true);
    for (size_t done = 0; done < s_len; done += chunk) {
        size_t n = s_len - done < (size_t)chunk ? s_len - done : (size_t)chunk;
        if (audio_write(s_buf + done, n) != ESP_OK) {
            post_fact_live(it, "State", "play FAILED (I2S write)");
            break;
        }
        post_fact_live(it, "State", "playing %.1f / %.1f s", (double)(done + n) / sr, (double)s_len / sr);
    }
    audio_speaker_enable(false);
    post_fact_live(it, "State", "played - record again or play");
}

static void act_tone(int it)
{
    const int sr = audio_sample_rate(), chunk = sr * CHUNK_MS / 1000;
    int16_t *t = heap_caps_malloc(chunk * sizeof(int16_t), MALLOC_CAP_DEFAULT);
    if (!t) {
        return;
    }
    audio_speaker_enable(true);
    post_fact_live(it, "State", "tone 1 kHz, -6 dBFS, 1 s");
    for (int c = 0; c < 1000 / CHUNK_MS; c++) {
        for (int i = 0; i < chunk; i++) {
            int n = c * chunk + i;
            t[i] = (int16_t)(16384.0f * sinf(2.0f * (float)M_PI * 1000.0f * n / sr));
        }
        audio_write(t, chunk);
    }
    audio_speaker_enable(false);
    free(t);
    post_fact_live(it, "State", "tone done");
}

void test_audio_init(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    int it = post_item(G, N);
    post_fact(it, "Backend", "%s", audio_backend_name());
    esp_err_t e = audio_init();
    post_check(it, e == ESP_OK ? POST_OK : POST_FAIL, "Codec init", "%s",
               e == ESP_OK ? "I2S + ES8388 + ES7210 ready" : esp_err_to_name(e));
    if (e != ESP_OK) {
        post_add(G, N, POST_FAIL, (uint32_t)((esp_timer_get_time() - t0) / 1000), "audio init failed");
        return;
    }
    s_buf = heap_caps_malloc(audio_sample_rate() * REC_SECONDS * sizeof(int16_t), MALLOC_CAP_SPIRAM);
    post_check(it, s_buf ? POST_OK : POST_FAIL, "Record buffer", "%d s in PSRAM (%d KB)", REC_SECONDS,
               audio_sample_rate() * REC_SECONDS * 2 / 1024);
    post_fact(it, "Format", "%d Hz, mono, 16-bit, I2S std", audio_sample_rate());
    post_fact(it, "Volume / gain", "%d %% / mic %d dB", CONFIG_AUDIO_VOLUME, CONFIG_AUDIO_MIC_GAIN_DB);
    post_fact(it, "State", "idle - tap Record");
    post_fact(it, "Mic level", "-");
    post_fact(it, "Recording", "none");
    if (s_buf) {
        post_action_add(it, "Record 5 s", act_record);
        post_action_add(it, "Play", act_play);
        post_action_add(it, "Tone 1 kHz", act_tone);
    }
    post_add(G, N, s_buf ? POST_OK : POST_FAIL, (uint32_t)((esp_timer_get_time() - t0) / 1000),
             "ready: record, then play back");
}
