/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "pi4ioe5v6408.h"
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"

static const char *TAG = "board.pi4ioe";

#define LOCK_TIMEOUT pdMS_TO_TICKS(CONFIG_TAB5_I2C_XFER_TIMEOUT_MS * 8)

esp_err_t pi4ioe_init(pi4ioe_t *dev, uint8_t addr)
{
    dev->addr = addr;
    dev->present = false;
    if (!dev->lock) {
        dev->lock = xSemaphoreCreateMutex();
        ESP_RETURN_ON_FALSE(dev->lock, ESP_ERR_NO_MEM, TAG, "no mem");
    }

    esp_err_t ret = board_i2c_probe(addr);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "0x%02X: no ACK (%s)", addr, esp_err_to_name(ret));
        return ESP_ERR_NOT_FOUND;
    }
    ESP_RETURN_ON_ERROR(board_i2c_read_reg(addr, PI4IOE_REG_ID_CTRL, &dev->id_reg, 1),
                        TAG, "0x%02X: ID read failed", addr);
    uint8_t mfr = dev->id_reg >> 5;
    ESP_LOGI(TAG, "0x%02X: ID reg 0x%02X (mfr %u, fw rev %u)", addr, dev->id_reg, mfr,
             (dev->id_reg >> 2) & 0x7);
    if (mfr != PI4IOE_MFR_ID) {
        ESP_LOGW(TAG, "0x%02X: unexpected manufacturer ID %u (want %u)", addr, mfr, PI4IOE_MFR_ID);
        return ESP_ERR_INVALID_RESPONSE;
    }
    dev->present = true;
    return ESP_OK;
}

esp_err_t pi4ioe_read(pi4ioe_t *dev, uint8_t reg, uint8_t *val)
{
    ESP_RETURN_ON_FALSE(dev && dev->present, ESP_ERR_INVALID_STATE, TAG, "expander absent");
    return board_i2c_read_reg(dev->addr, reg, val, 1);
}

esp_err_t pi4ioe_update_bits(pi4ioe_t *dev, uint8_t reg, uint8_t mask, uint8_t val)
{
    ESP_RETURN_ON_FALSE(dev && dev->present, ESP_ERR_INVALID_STATE, TAG, "expander absent");
    if (xSemaphoreTake(dev->lock, LOCK_TIMEOUT) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    uint8_t cur = 0;
    esp_err_t ret = board_i2c_read_reg(dev->addr, reg, &cur, 1);
    if (ret == ESP_OK) {
        uint8_t nv = (cur & ~mask) | (val & mask);
        if (nv != cur) {
            ret = board_i2c_write_reg(dev->addr, reg, nv);
        }
        ESP_LOGD(TAG, "0x%02X reg 0x%02X: 0x%02X -> 0x%02X", dev->addr, reg, cur, nv);
    }
    xSemaphoreGive(dev->lock);
    return ret;
}

esp_err_t pi4ioe_set_output(pi4ioe_t *dev, uint8_t pin, bool level)
{
    const uint8_t m = 1u << pin;
    /* latch first, then enable the driver: no glitch to the opposite level */
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_OUT, m, level ? m : 0), TAG, "out");
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_OUT_HIZ, m, 0), TAG, "hiz");
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_DIR, m, m), TAG, "dir");
    return ESP_OK;
}

esp_err_t pi4ioe_set_input_pullup(pi4ioe_t *dev, uint8_t pin)
{
    const uint8_t m = 1u << pin;
    /* pull-up on before the driver lets go: the line goes low -> high, never floats */
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_PULL_SEL, m, m), TAG, "psel");
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_PULL_EN, m, m), TAG, "pen");
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_DIR, m, 0), TAG, "dir");
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_OUT_HIZ, m, m), TAG, "hiz");
    return ESP_OK;
}

esp_err_t pi4ioe_set_input_floating(pi4ioe_t *dev, uint8_t pin)
{
    const uint8_t m = 1u << pin;
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_DIR, m, 0), TAG, "dir");
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_OUT_HIZ, m, m), TAG, "hiz");
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(dev, PI4IOE_REG_PULL_EN, m, 0), TAG, "pen");
    return ESP_OK;
}

esp_err_t pi4ioe_read_inputs(pi4ioe_t *dev, uint8_t *val)
{
    return pi4ioe_read(dev, PI4IOE_REG_IN, val);
}

esp_err_t pi4ioe_get_level(pi4ioe_t *dev, uint8_t pin, bool *level)
{
    uint8_t v;
    ESP_RETURN_ON_ERROR(pi4ioe_read_inputs(dev, &v), TAG, "in");
    *level = (v >> pin) & 1;
    return ESP_OK;
}
