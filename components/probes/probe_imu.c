/*
 * IMU self-test: start the BMI270 accelerometer and check that the measured
 * gravity vector has a plausible magnitude (device at rest: ~1000 mg).
 */
#include <math.h>
#include "probes.h"
#include "post_report.h"
#include "imu.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *G = "IMU";

void probe_imu(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    esp_err_t e = imu_init();
    if (e != ESP_OK) {
        post_add(G, "BMI270 accel", POST_FAIL, (uint32_t)((esp_timer_get_time() - t0) / 1000),
                 "init: %s", esp_err_to_name(e));
        return;
    }
    /* the first output after power-up is 0 / settling: give the filter 50 ms
     * (5 samples at 100 Hz) before averaging */
    vTaskDelay(pdMS_TO_TICKS(50));
    /* average 8 samples (100 Hz ODR) */
    int32_t sum[3] = {0};
    int n = 0;
    for (int i = 0; i < 8; i++) {
        int16_t mg[3];
        if (imu_read_mg(mg) == ESP_OK) {
            sum[0] += mg[0]; sum[1] += mg[1]; sum[2] += mg[2];
            n++;
        }
        vTaskDelay(pdMS_TO_TICKS(12));
    }
    uint32_t dt = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    if (n == 0) {
        post_add(G, "BMI270 accel", POST_FAIL, dt, "no samples");
        return;
    }
    int x = sum[0] / n, y = sum[1] / n, z = sum[2] / n;
    int mag = (int)sqrtf((float)x * x + (float)y * y + (float)z * z);
    /* at rest |g| = 1000 mg; allow +-20% (hand-held, tolerances) */
    post_status_t st = (mag > 800 && mag < 1200) ? POST_OK : (mag == 0 ? POST_FAIL : POST_WARN);
    post_add(G, "BMI270 accel", st, dt, "|g|=%d mg (X%d Y%d Z%d)", mag, x, y, z);
}
