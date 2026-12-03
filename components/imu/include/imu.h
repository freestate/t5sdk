/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * BMI270 accelerometer (I2C 0x68 on the internal bus) and screen-orientation
 * detection for the Tab5.
 *
 * Only the accelerometer is used. The BMI270 still needs its 8 KB config
 * image uploaded at init (verified on hardware: without it, data reads 0).
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Soft-reset the BMI270 and start the accelerometer: +-2 g, 100 Hz. */
esp_err_t imu_init(void);
bool imu_ready(void);
/** Acceleration in milli-g, sensor axes. */
esp_err_t imu_read_mg(int16_t mg[3]);

typedef enum {
    IMU_ORIENT_UNKNOWN = 0,   /* lying flat / moving: keep current screen */
    IMU_ORIENT_LANDSCAPE,     /* default landscape (USB-C side down, as verified) */
    IMU_ORIENT_PORTRAIT_CW,   /* screen content rotated 90 deg clockwise */
} imu_orient_t;

/**
 * Sample the accelerometer and return the debounced orientation. Call
 * periodically (~10 Hz). Returns the last stable orientation; *changed is set
 * when it differs from the previous call's result. Never returns UNKNOWN: it starts
 * as LANDSCAPE, and lying flat or moving keeps the last stable orientation.
 */
imu_orient_t imu_orientation_update(bool *changed);
/** Last stable orientation (no sensor access). */
imu_orient_t imu_orientation_current(void);

#ifdef __cplusplus
}
#endif
