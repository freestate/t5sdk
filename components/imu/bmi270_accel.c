/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "imu.h"
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "bmi270_config.h"

static const char *TAG = "imu";

#define REG_CHIP_ID       0x00
#define REG_ERR           0x02
#define REG_STATUS        0x03
#define REG_ACC_X_LSB     0x0C
#define REG_INTERNAL_STAT 0x21
#define REG_INIT_CTRL     0x59
#define REG_INIT_ADDR_0   0x5B
#define REG_INIT_DATA     0x5E
#define REG_ACC_CONF      0x40
#define REG_ACC_RANGE     0x41
#define REG_PWR_CONF      0x7C
#define REG_PWR_CTRL      0x7D
#define REG_CMD           0x7E

#define BMI270_CHIP_ID    0x24
#define LSB_PER_G         16384   /* +-2 g range */

static bool s_ready;

bool imu_ready(void)
{
    return s_ready;
}

esp_err_t imu_init(void)
{
    const uint8_t a = TAB5_ADDR_BMI270;
    uint8_t id = 0;
    ESP_RETURN_ON_ERROR(board_i2c_read_reg(a, REG_CHIP_ID, &id, 1), TAG, "chip id read");
    ESP_RETURN_ON_FALSE(id == BMI270_CHIP_ID, ESP_ERR_INVALID_RESPONSE, TAG, "chip id 0x%02X", id);

    ESP_RETURN_ON_ERROR(board_i2c_write_reg(a, REG_CMD, 0xB6), TAG, "softreset");
    vTaskDelay(pdMS_TO_TICKS(5));
    /* after softreset the first access may be ignored: dummy read */
    board_i2c_read_reg(a, REG_CHIP_ID, &id, 1);

    ESP_RETURN_ON_ERROR(board_i2c_write_reg(a, REG_PWR_CONF, 0x00), TAG, "adv power save off");
    vTaskDelay(pdMS_TO_TICKS(2));

    /* Upload the 8 KB config image (mandatory: without it all data reads 0). */
    ESP_RETURN_ON_ERROR(board_i2c_write_reg(a, REG_INIT_CTRL, 0x00), TAG, "init ctrl 0");
    const size_t sz = sizeof(bmi270_config_file);
    for (size_t i = 0; i < sz; i += 32) {
        uint8_t addr[2] = { (uint8_t)((i / 2) & 0x0F), (uint8_t)((i / 2) >> 4) };
        ESP_RETURN_ON_ERROR(board_i2c_write(a, REG_INIT_ADDR_0, addr, 2), TAG, "init addr");
        ESP_RETURN_ON_ERROR(board_i2c_write(a, REG_INIT_DATA, &bmi270_config_file[i], 32), TAG,
                            "config chunk @%u", (unsigned)i);
    }
    ESP_RETURN_ON_ERROR(board_i2c_write_reg(a, REG_INIT_CTRL, 0x01), TAG, "init ctrl 1");
    uint8_t ist = 0;
    for (int tries = 0; tries < 15; tries++) {   /* datasheet: <= 20 ms; bounded at ~150 ms */
        vTaskDelay(pdMS_TO_TICKS(10));
        if (board_i2c_read_reg(a, REG_INTERNAL_STAT, &ist, 1) == ESP_OK && (ist & 0x0F) == 0x01) {
            break;
        }
    }
    ESP_RETURN_ON_FALSE((ist & 0x0F) == 0x01, ESP_ERR_TIMEOUT, TAG,
                        "config load failed, INTERNAL_STATUS=0x%02X", ist);
    ESP_LOGI(TAG, "config image loaded (%u bytes), INTERNAL_STATUS=0x%02X", (unsigned)sz, ist);
    ESP_RETURN_ON_ERROR(board_i2c_write_reg(a, REG_ACC_CONF, 0xA8), TAG, "acc conf"); /* 100 Hz, avg4, perf */
    ESP_RETURN_ON_ERROR(board_i2c_write_reg(a, REG_ACC_RANGE, 0x00), TAG, "acc range");/* +-2 g */
    ESP_RETURN_ON_ERROR(board_i2c_write_reg(a, REG_PWR_CTRL, 0x04), TAG, "acc enable");
    vTaskDelay(pdMS_TO_TICKS(30));

    uint8_t st = 0, err = 0;
    board_i2c_read_reg(a, REG_STATUS, &st, 1);
    board_i2c_read_reg(a, REG_ERR, &err, 1);
    board_i2c_read_reg(a, REG_INTERNAL_STAT, &ist, 1);
    ESP_LOGI(TAG, "BMI270 accel on: STATUS=0x%02X ERR=0x%02X INTERNAL_STATUS=0x%02X", st, err, ist);
    s_ready = true;
    return ESP_OK;
}

esp_err_t imu_read_mg(int16_t mg[3])
{
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    uint8_t b[6];
    ESP_RETURN_ON_ERROR(board_i2c_read_reg(TAB5_ADDR_BMI270, REG_ACC_X_LSB, b, 6), TAG, "acc read");
    for (int i = 0; i < 3; i++) {
        int16_t raw = (int16_t)(b[2 * i] | (b[2 * i + 1] << 8));
        mg[i] = (int16_t)((int32_t)raw * 1000 / LSB_PER_G);
    }
    return ESP_OK;
}
