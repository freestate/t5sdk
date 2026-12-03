/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Placeholder for a hand-written camera stack (CSI + ISP via ESP-IDF drivers
 * esp_driver_cam / esp_driver_isp, SC202CS register tables). Every call
 * reports ESP_ERR_NOT_SUPPORTED until it is written.
 */
#include "camera.h"

esp_err_t camera_init(void) { return ESP_ERR_NOT_SUPPORTED; }
const char *camera_backend_name(void) { return "native (not implemented)"; }
const char *camera_sensor_name(void) { return "-"; }
uint16_t camera_chip_id(void) { return 0; }
esp_err_t camera_start(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t camera_grab(camera_frame_t *f, int timeout_ms) { (void)f; (void)timeout_ms; return ESP_ERR_NOT_SUPPORTED; }
void camera_release(const camera_frame_t *f) { (void)f; }
esp_err_t camera_stop(void) { return ESP_ERR_NOT_SUPPORTED; }
esp_err_t camera_set_white_balance(float r, float b) { (void)r; (void)b; return ESP_ERR_NOT_SUPPORTED; }
void camera_get_white_balance(float *r, float *b) { *r = *b = 1.0f; }
esp_err_t camera_save_white_balance(void) { return ESP_ERR_NOT_SUPPORTED; }
bool camera_white_balance_calibrated(void) { return false; }
