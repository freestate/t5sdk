/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Gravity-based orientation with debounce.
 *
 * The accelerometer reads about +1000 mg on the axis that points UP. Which
 * sensor axis is "up" in each screen orientation is a property of how the
 * BMI270 is mounted on the Tab5 PCB; see the UP_* constants below.
 */
#include <stdlib.h>
#include "imu.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"

static const char *TAG = "imu.orient";

/* Sensor axis (0=X 1=Y 2=Z) and sign that reads +1 g when the screen is upright.
 * Measured on hardware 2026-12-03: landscape upright X=+994 Y=-2 Z=-75 mg,
 * lying face-up Z=-930 mg (sensor +Z points out of the back).
 * Portrait measured 2026-12-03: Tab5 turned 90 deg counter-clockwise from
 * landscape -> X=+3 Y=-917 Z=-379 mg, so -Y is up (content rotated 90 deg CW). */
#define UP_LANDSCAPE_AXIS    0
#define UP_LANDSCAPE_SIGN    (+1)
#define UP_PORTRAIT_CW_AXIS  1
#define UP_PORTRAIT_CW_SIGN  (-1)

#define TILT_MIN_MG          600   /* in-plane gravity needed to decide */

static imu_orient_t s_stable = IMU_ORIENT_LANDSCAPE;
static imu_orient_t s_candidate = IMU_ORIENT_UNKNOWN;
static int64_t s_candidate_since;

static imu_orient_t classify(const int16_t mg[3])
{
    int l = UP_LANDSCAPE_SIGN * mg[UP_LANDSCAPE_AXIS];
    int p = UP_PORTRAIT_CW_SIGN * mg[UP_PORTRAIT_CW_AXIS];
    if (l >= TILT_MIN_MG && l > abs(p)) {
        return IMU_ORIENT_LANDSCAPE;
    }
    if (p >= TILT_MIN_MG && p > abs(l)) {
        return IMU_ORIENT_PORTRAIT_CW;
    }
    return IMU_ORIENT_UNKNOWN;   /* flat, upside-down variants, or in motion */
}

imu_orient_t imu_orientation_update(bool *changed)
{
    *changed = false;
    int16_t mg[3];
    if (imu_read_mg(mg) != ESP_OK) {
        return s_stable;
    }
    int64_t now = esp_timer_get_time();
#if CONFIG_IMU_LOG_ACCEL
    static int64_t last_log;
    if (now - last_log > 500000) {
        last_log = now;
        ESP_LOGI(TAG, "accel mg: X=%5d Y=%5d Z=%5d", mg[0], mg[1], mg[2]);
    }
#endif
    imu_orient_t c = classify(mg);
    if (c != s_candidate) {
        s_candidate = c;
        s_candidate_since = now;
        return s_stable;
    }
    if (c != IMU_ORIENT_UNKNOWN && c != s_stable &&
        now - s_candidate_since >= (int64_t)CONFIG_IMU_ORIENT_SETTLE_MS * 1000) {
        ESP_LOGI(TAG, "orientation -> %s (X=%d Y=%d Z=%d mg)",
                 c == IMU_ORIENT_LANDSCAPE ? "LANDSCAPE" : "PORTRAIT_CW", mg[0], mg[1], mg[2]);
        s_stable = c;
        *changed = true;
    }
    return s_stable;
}

imu_orient_t imu_orientation_current(void)
{
    return s_stable;
}
