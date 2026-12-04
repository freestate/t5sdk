/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * INA226 power monitor (I2C 0x41). On the Tab5 it sits on the battery side
 * (Vbus = 2S pack voltage, 8.3 V when full; verified 2026-12-03) with a
 * 5 mOhm shunt (M5Tab5-UserDemo: shunt_ohms = 0.005).
 * Current is computed from the shunt voltage, so no calibration register is needed.
 */
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"

static const char *TAG = "board.ina226";

#define REG_CONFIG   0x00
#define REG_SHUNT    0x01   /* signed, 2.5 uV / LSB */
#define REG_BUS      0x02   /* 1.25 mV / LSB */
#define REG_MFR_ID   0xFE
#define REG_DIE_ID   0xFF
#define SHUNT_MOHM   5

/* AVG=16 (010), VBUSCT=1.1 ms (100), VSHCT=1.1 ms (100), MODE=shunt+bus continuous (111) */
#define CONFIG_VALUE ((0x4 << 12) | (0x2 << 9) | (0x4 << 6) | (0x4 << 3) | 0x7)

static esp_err_t rd16(uint8_t reg, uint16_t *v)
{
    uint8_t b[2];
    ESP_RETURN_ON_ERROR(board_i2c_read_reg(TAB5_ADDR_INA226, reg, b, 2), TAG, "reg 0x%02X", reg);
    *v = (uint16_t)((b[0] << 8) | b[1]);
    return ESP_OK;
}

esp_err_t board_ina226_id(uint16_t *mfr, uint16_t *die)
{
    ESP_RETURN_ON_ERROR(rd16(REG_MFR_ID, mfr), TAG, "mfr");
    return rd16(REG_DIE_ID, die);
}

esp_err_t board_ina226_init(void)
{
    uint16_t cur = 0;
    ESP_RETURN_ON_ERROR(rd16(REG_CONFIG, &cur), TAG, "config read");
    if (cur == CONFIG_VALUE) {
        return ESP_OK;
    }
    const uint8_t b[2] = { CONFIG_VALUE >> 8, CONFIG_VALUE & 0xFF };
    ESP_RETURN_ON_ERROR(board_i2c_write(TAB5_ADDR_INA226, REG_CONFIG, b, 2), TAG, "config write");
    ESP_LOGI(TAG, "configured: CONFIG 0x%04X -> 0x%04X (avg 16, 1.1 ms, continuous)", cur, CONFIG_VALUE);
    return ESP_OK;
}

esp_err_t board_ina226_read(board_power_reading_t *r)
{
    uint16_t vb, sh;
    ESP_RETURN_ON_ERROR(rd16(REG_BUS, &vb), TAG, "bus");
    ESP_RETURN_ON_ERROR(rd16(REG_SHUNT, &sh), TAG, "shunt");
    r->bus_mv = (vb * 125) / 100;
    r->shunt_uv = ((int16_t)sh * 25L) / 10;
    r->current_ma = r->shunt_uv / SHUNT_MOHM;          /* uV / mOhm = mA */
    /* mV x uA / 1e6 = mW, from the unrounded shunt value (uV / mOhm = mA -> x1000 = uA) */
    r->power_mw = (int32_t)(((int64_t)r->bus_mv * r->shunt_uv * 1000 / SHUNT_MOHM) / 1000000);
    return ESP_OK;
}
