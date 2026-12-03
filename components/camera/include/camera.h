/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Camera abstraction for the Tab5: SC202CS sensor (I2C 0x36, chip ID 0xEB52;
 * M5Stack calls it SC2356) on MIPI-CSI, processed by the ESP32-P4 ISP into
 * RGB565 frames. CAM_RST is 0x43 E1.P6.
 *
 * Backend chosen in menuconfig (Tab5 camera). Callers only use this header.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const uint16_t *pixels;   /* RGB565, row-major, width x height */
    int width, height;
    int index;                /* backend buffer index, pass back to camera_release */
} camera_frame_t;

/** Sensor detect + video pipeline. Idempotent. */
esp_err_t camera_init(void);
const char *camera_backend_name(void);
/** Sensor name and chip ID as reported by the driver (valid after camera_init). */
const char *camera_sensor_name(void);
uint16_t camera_chip_id(void);

esp_err_t camera_start(void);
/** Blocks until the next frame (or timeout). Must be followed by camera_release. */
esp_err_t camera_grab(camera_frame_t *f, int timeout_ms);
void camera_release(const camera_frame_t *f);
esp_err_t camera_stop(void);

/** Manual white balance (AWB is off in the Tab5 tuning). Gains are clamped to 0.25..3.99 and
 *  applied at once after camera_init(); before it, ESP_ERR_INVALID_STATE (the values are kept). */
esp_err_t camera_set_white_balance(float red_gain, float blue_gain);
void camera_get_white_balance(float *red_gain, float *blue_gain);
/** Store the current gains in NVS (namespace "camera"); camera_init() loads them.
 *  The app must have called nvs_flash_init(). */
esp_err_t camera_save_white_balance(void);
/** True if the gains came from a stored calibration (not the Kconfig defaults). */
bool camera_white_balance_calibrated(void);

#ifdef __cplusplus
}
#endif
