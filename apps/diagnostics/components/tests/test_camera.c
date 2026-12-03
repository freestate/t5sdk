/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Camera > SC2356 (M5Stack name; 2 MP 1600x1200; Espressif driver: SC202CS, PID 0xEB52)
 *
 * Boot (no streaming): CAM_RST released, esp_video / sensor detected, chip ID read.
 * Button:
 *   [Live view]  full-screen camera feed (fits any orientation) with a control
 *                bar: Warmer / Cooler / - Green / + Green / Done. Colour changes
 *                apply live and are saved on exit (also stops after 5 min).
 *   [White bal.] automatic calibration on white paper; [Warmer]/[Cooler] nudges.
 */
#include <math.h>
#include <stdio.h>
#include "tests.h"
#include "post_report.h"
#include "camera.h"
#include "board.h"
#include "post_ui.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

static const char *TAG = "test.camera";
static const char *G = "Camera";
static const char *N = "SC2356";            /* item created by the I2C census */

#define LIVE_MAX_US  (5LL * 60 * 1000 * 1000)
#define WB_MAX_US    (60LL * 1000 * 1000)   /* calibration gives up after 60 s */

static void act_live(int it)
{
    enum { B_WARM, B_COOL, B_GMINUS, B_GPLUS, B_DONE, B_N };
    static const char *const btn[B_N] = { "Warmer", "Cooler", "- Green", "+ Green", "Done" };
    esp_err_t e = camera_start();
    if (e != ESP_OK) {
        post_fact_live(it, "Live view", "start failed: %s", esp_err_to_name(e));
        return;
    }
    post_ui_exclusive(true);
    post_ui_buttons(btn, B_N);
    float gr0, gb0;
    camera_get_white_balance(&gr0, &gb0);
    int64_t t0 = esp_timer_get_time(), t_fps = t0;
    int frames = 0, total = 0, errors = 0;
    int64_t show_us = 0;
    float fps = 0;
    char cap[96];
    bool done = false;
    while (!done && !post_action_cancelled() && esp_timer_get_time() - t0 < LIVE_MAX_US) {
        /* colour controls act immediately on the ISP */
        int k = post_ui_button_poll();
        if (k >= 0) {
            float gr, gb;
            camera_get_white_balance(&gr, &gb);
            switch (k) {
            case B_WARM:   camera_set_white_balance(gr * 1.015f, gb * 0.97f); break;
            case B_COOL:   camera_set_white_balance(gr * 0.985f, gb * 1.03f); break;
            case B_GMINUS: camera_set_white_balance(gr * 1.03f, gb * 1.03f); break;   /* R+B up = less green */
            case B_GPLUS:  camera_set_white_balance(gr * 0.97f, gb * 0.97f); break;   /* R+B down = more green */
            case B_DONE:   done = true; break;
            }
        }
        camera_frame_t f;
        e = camera_grab(&f, 1000);
        if (e != ESP_OK) {
            if (++errors > 5) {
                ESP_LOGW(TAG, "too many frame errors (%s), stopping", esp_err_to_name(e));
                break;
            }
            continue;
        }
        frames++;
        total++;
        int64_t t_show = esp_timer_get_time();
        float gr, gb;
        camera_get_white_balance(&gr, &gb);
        snprintf(cap, sizeof(cap), "%.1f fps   WB red %.2f  blue %.2f", fps, gr, gb);
        post_ui_show_frame(f.pixels, f.width, f.height, cap);
        camera_release(&f);
        int64_t now = esp_timer_get_time();
        show_us += now - t_show;
        if (now - t_fps >= 1000000) {
            fps = frames * 1e6f / (float)(now - t_fps);
            ESP_LOGI(TAG, "live: %.1f fps, display %lld ms/frame", fps, show_us / 1000 / frames);
            frames = 0;
            show_us = 0;
            t_fps = now;
        }
    }
    camera_stop();
    post_ui_exclusive(false);

    /* keep the colour settings: save whenever they changed */
    float gr, gb;
    camera_get_white_balance(&gr, &gb);
    if (gr != gr0 || gb != gb0) {
        esp_err_t se = camera_save_white_balance();
        post_fact_live(it, "White balance", "set in live view: R %.2f B %.2f%s", gr, gb,
                       se == ESP_OK ? ", saved" : ", NOT saved");
        ESP_LOGI(TAG, "WB from live view: R %.3f B %.3f (%s)", gr, gb, se == ESP_OK ? "saved" : "save failed");
    }
    float secs = (esp_timer_get_time() - t0) / 1e6f;
    post_fact_live(it, "Live view", "%d frames in %.0f s (%.1f fps avg)", total, secs, secs > 0 ? total / secs : 0);
    ESP_LOGI(TAG, "live view: %d frames in %.1f s, %d errors", total, secs, errors);
}

/* mean of the central half of the frame, normalised 0..1 per channel */
static void centre_mean(const camera_frame_t *f, float *r, float *g, float *b)
{
    uint32_t sr = 0, sg = 0, sb = 0, n = 0;
    for (int y = f->height / 4; y < f->height * 3 / 4; y += 4) {
        const uint16_t *row = f->pixels + y * f->width;
        for (int x = f->width / 4; x < f->width * 3 / 4; x += 4) {
            uint16_t p = row[x];
            sr += p >> 11; sg += (p >> 5) & 0x3F; sb += p & 0x1F; n++;
        }
    }
    *r = sr / (31.0f * n);
    *g = sg / (63.0f * n);
    *b = sb / (31.0f * n);
}

/*
 * One-shot white balance: aim at a white/grey surface under the room light.
 * Damped loop on the ISP red/blue gains until R and B match G in the centre,
 * then store the gains (NVS) for every later live view.
 */
static void act_wb(int it)
{
    if (camera_start() != ESP_OK) {
        post_fact_live(it, "White balance", "start failed");
        return;
    }
    post_ui_exclusive(true);
    const float warm = 1.0f - CONFIG_CAMERA_WB_WARMTH_PCT / 100.0f;
    float gr, gb, r = 0, g = 0, b = 0, ar = 0, ag = 0, ab = 0;
    camera_get_white_balance(&gr, &gb);
    bool done = false;
    int avg_n = 0, settle = 4, step = 0, fails = 0;
    bool timed_out = false;
    char cap[96];
    const int64_t t_end = esp_timer_get_time() + WB_MAX_US;
    while (step < 40 && !post_action_cancelled()) {
        if (esp_timer_get_time() > t_end) {
            timed_out = true;            /* no usable frames (dark / no white target) */
            break;
        }
        camera_frame_t f;
        if (camera_grab(&f, 1000) != ESP_OK) {
            if (++fails > 10) {          /* camera not delivering: give up */
                timed_out = true;
                break;
            }
            continue;
        }
        fails = 0;
        centre_mean(&f, &r, &g, &b);
        snprintf(cap, sizeof(cap), "WB: fill centre with WHITE paper  R%.3f G%.3f B%.3f", r, g, b);
        post_ui_show_frame(f.pixels, f.width, f.height, cap);
        camera_release(&f);
        if (settle > 0) {               /* let ISP + AE settle after a change */
            settle--;
            continue;
        }
        if (g < 0.15f || g > 0.95f || r < 0.01f || b < 0.01f) {
            continue;                   /* too dark / clipped: aim better, wait for AE */
        }
        ar += r; ag += g; ab += b;      /* average 3 frames per measurement */
        if (++avg_n < 3) {
            continue;
        }
        r = ar / 3; g = ag / 3; b = ab / 3;
        ar = ag = ab = 0;
        avg_n = 0;
        const float tb = g * warm;      /* targets: R = G, B slightly below G */
        if (step >= 2 && fabsf(r - g) < 0.008f && fabsf(b - tb) < 0.008f) {
            done = true;
            break;
        }
        /* output is gamma-encoded: correct with exponent > 1, damped, clamped */
        float kr = powf(g / r, 1.5f), kb = powf(tb / b, 1.5f);
        kr = kr < 0.85f ? 0.85f : kr > 1.18f ? 1.18f : kr;
        kb = kb < 0.85f ? 0.85f : kb > 1.18f ? 1.18f : kb;
        camera_set_white_balance(gr * kr, gb * kb);
        camera_get_white_balance(&gr, &gb);   /* clamped values */
        settle = 4;
        step++;
    }
    camera_stop();
    post_ui_exclusive(false);
    if (post_action_cancelled()) {
        post_fact_live(it, "White balance", "cancelled, R %.2f B %.2f not saved", gr, gb);
        return;
    }
    if (timed_out && step == 0) {
        post_fact_live(it, "White balance", "no usable image (dark?), R %.2f B %.2f kept", gr, gb);
        ESP_LOGW(TAG, "WB: no usable frames within the deadline, nothing changed");
        return;
    }
    esp_err_t e = camera_save_white_balance();
    post_fact_live(it, "White balance", "%s R %.2f B %.2f%s", done ? "calibrated" : "best effort", gr, gb,
                   e == ESP_OK ? ", saved" : ", NOT saved");
    ESP_LOGI(TAG, "WB %s after %d steps: gains R %.3f B %.3f, centre R%.3f G%.3f B%.3f (target B %.3f)",
             done ? "converged" : "stopped", step, gr, gb, r, g, b, g * warm);
}

/* fine tuning by eye: 3 % per tap, saved immediately */
static void wb_nudge(int it, float kr, float kb, const char *what)
{
    float gr, gb;
    camera_get_white_balance(&gr, &gb);
    camera_set_white_balance(gr * kr, gb * kb);
    camera_get_white_balance(&gr, &gb);
    esp_err_t e = camera_save_white_balance();
    post_fact_live(it, "White balance", "%s: R %.2f B %.2f%s", what, gr, gb, e == ESP_OK ? ", saved" : "");
    ESP_LOGI(TAG, "WB %s: R %.3f B %.3f", what, gr, gb);
}

static void act_warmer(int it) { wb_nudge(it, 1.015f, 0.97f, "warmer"); }
static void act_cooler(int it) { wb_nudge(it, 0.985f, 1.03f, "cooler"); }

void test_camera_init(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    int it = post_item(G, N);
    post_fact(it, "Backend", "%s", camera_backend_name());
    esp_err_t e = camera_init();
    post_check(it, e == ESP_OK ? POST_OK : POST_FAIL, "Pipeline", "%s",
               e == ESP_OK ? "sensor detected, CSI + ISP ready" : esp_err_to_name(e));
    if (e != ESP_OK) {
        post_add(G, N, POST_FAIL, (uint32_t)((esp_timer_get_time() - t0) / 1000), "camera init failed");
        return;
    }
    /* the I2C census ran while CAM_RST was asserted: check the sensor's ACK here */
    esp_err_t ack = board_i2c_probe(TAB5_ADDR_CAMERA);
    post_check(it, ack == ESP_OK ? POST_OK : POST_WARN, "I2C 0x36", "%s",
               ack == ESP_OK ? "ACK after CAM_RST release" : esp_err_to_name(ack));
    post_check(it, camera_chip_id() == 0xEB52 ? POST_OK : POST_WARN, "Chip ID", "0x%04X (expect 0xEB52)",
               camera_chip_id());
    post_fact(it, "Sensor", "%s (PID 0x%04X)", camera_sensor_name(), camera_chip_id());
    post_fact(it, "Sensor spec", "2 MP, 1600x1200 max (M5Stack)");
    post_fact(it, "Mode", "MIPI 1-lane RAW8 -> ISP -> RGB565");
    post_fact(it, "IPA tuning", "Tab5: AE on, AWB off, manual WB");
    post_fact(it, "Live format", "%dx%d RGB565", CONFIG_CAMERA_WIDTH, CONFIG_CAMERA_HEIGHT);
    post_fact(it, "Live view", "tap the button");
    float wr, wb;
    camera_get_white_balance(&wr, &wb);
    post_fact(it, "White balance", "R %.2f B %.2f (%s)", wr, wb,
              camera_white_balance_calibrated() ? "calibrated" : "defaults, tap White bal.");
    post_action_add(it, "Live view", act_live);
    post_action_add(it, "White bal.", act_wb);
    post_action_add(it, "Warmer", act_warmer);
    post_action_add(it, "Cooler", act_cooler);
    post_add(G, N, POST_OK, (uint32_t)((esp_timer_get_time() - t0) / 1000), "SC202CS ready, tap for live view");
}
