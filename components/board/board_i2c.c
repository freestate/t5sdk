/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Internal I2C bus (G31 SDA / G32 SCL) with bounded transactions.
 */
#include <string.h>
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "board.i2c";

#define I2C_TIMEOUT_MS   CONFIG_TAB5_I2C_XFER_TIMEOUT_MS
#define MAX_DEVS         16

static i2c_master_bus_handle_t s_bus;
static bool s_recovered;

bool board_i2c_was_recovered(void)
{
    return s_recovered;
}
static SemaphoreHandle_t s_dev_lock;
static SemaphoreHandle_t s_xfer;         /* serialises transactions and recoveries (see below) */
static uint16_t s_err[128];              /* failed transactions per 7-bit address */
static uint32_t s_recoveries;
static int64_t s_last_recover_us;
static struct {
    uint8_t addr;
    i2c_master_dev_handle_t dev;
} s_devs[MAX_DEVS];

bool board_i2c_bus_recover(gpio_num_t sda, gpio_num_t scl)
{
    /* Bit-bang SDA/SCL as open-drain with pull-ups to free a stuck slave. */
    gpio_config_t cfg = {
        .pin_bit_mask = BIT64(sda) | BIT64(scl),
        .mode = GPIO_MODE_INPUT_OUTPUT_OD,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    gpio_set_level(sda, 1);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(10);

    int sda_lvl = gpio_get_level(sda);
    int scl_lvl = gpio_get_level(scl);
    if (sda_lvl && scl_lvl) {
        ESP_LOGD(TAG, "bus idle (SDA=%d SCL=%d)", sda_lvl, scl_lvl);
        gpio_reset_pin(sda);
        gpio_reset_pin(scl);
        return true;
    }

    ESP_LOGW(TAG, "bus not idle (SDA=%d SCL=%d), clocking out stuck slave", sda_lvl, scl_lvl);
    if (sda == TAB5_I2C_SDA) {
        s_recovered = true;
    }
    for (int i = 0; i < 9 && !gpio_get_level(sda); i++) {
        gpio_set_level(scl, 0);
        esp_rom_delay_us(5);
        gpio_set_level(scl, 1);
        esp_rom_delay_us(5);
    }
    /* STOP condition: SDA low -> high while SCL high */
    gpio_set_level(sda, 0);
    esp_rom_delay_us(5);
    gpio_set_level(scl, 1);
    esp_rom_delay_us(5);
    gpio_set_level(sda, 1);
    esp_rom_delay_us(5);

    bool idle = gpio_get_level(sda) && gpio_get_level(scl);
    ESP_LOGI(TAG, "bus recovery %s (SDA=%d SCL=%d)", idle ? "succeeded" : "FAILED",
             gpio_get_level(sda), gpio_get_level(scl));
    gpio_reset_pin(sda);
    gpio_reset_pin(scl);
    return idle;
}

esp_err_t board_i2c_init(void)
{
    if (s_bus) {
        return ESP_OK;
    }
    if (!s_dev_lock) {
        s_dev_lock = xSemaphoreCreateMutex();
        ESP_RETURN_ON_FALSE(s_dev_lock, ESP_ERR_NO_MEM, TAG, "no mem");
    }
    if (!s_xfer) {
        s_xfer = xSemaphoreCreateMutex();
        ESP_RETURN_ON_FALSE(s_xfer, ESP_ERR_NO_MEM, TAG, "no mem");
    }

    if (!board_i2c_bus_recover(TAB5_I2C_SDA, TAB5_I2C_SCL)) {
        ESP_LOGE(TAG, "SDA/SCL stuck low after recovery attempt");
        /* Continue anyway: probes will fail with timeouts, not hang. */
    }

    i2c_master_bus_config_t cfg = {
        .i2c_port = TAB5_I2C_PORT,
        .sda_io_num = TAB5_I2C_SDA,
        .scl_io_num = TAB5_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &s_bus), TAG, "i2c_new_master_bus failed");
    ESP_LOGI(TAG, "I2C%d up: SDA=G%d SCL=G%d @ %d Hz, xfer timeout %d ms", TAB5_I2C_PORT,
             TAB5_I2C_SDA, TAB5_I2C_SCL, CONFIG_TAB5_I2C_FREQ_HZ, I2C_TIMEOUT_MS);
    return ESP_OK;
}

i2c_master_bus_handle_t board_i2c_bus(void)
{
    return s_bus;
}

static esp_err_t get_dev(uint8_t addr, i2c_master_dev_handle_t *out)
{
    ESP_RETURN_ON_FALSE(s_bus, ESP_ERR_INVALID_STATE, TAG, "bus not initialised");
    if (xSemaphoreTake(s_dev_lock, pdMS_TO_TICKS(I2C_TIMEOUT_MS * 4)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t ret = ESP_ERR_NO_MEM;
    for (int i = 0; i < MAX_DEVS; i++) {
        if (s_devs[i].dev && s_devs[i].addr == addr) {
            *out = s_devs[i].dev;
            ret = ESP_OK;
            goto done;
        }
    }
    for (int i = 0; i < MAX_DEVS; i++) {
        if (!s_devs[i].dev) {
            i2c_device_config_t dcfg = {
                .dev_addr_length = I2C_ADDR_BIT_LEN_7,
                .device_address = addr,
                /* the ST712x touch IC is only specified for 100 kHz (M5 BSP) */
                .scl_speed_hz = addr == TAB5_ADDR_TOUCH ? 100000 : CONFIG_TAB5_I2C_FREQ_HZ,
            };
            ret = i2c_master_bus_add_device(s_bus, &dcfg, &s_devs[i].dev);
            if (ret == ESP_OK) {
                s_devs[i].addr = addr;
                *out = s_devs[i].dev;
            }
            goto done;
        }
    }
done:
    xSemaphoreGive(s_dev_lock);
    return ret;
}

uint32_t board_i2c_errors(uint8_t addr)
{
    return addr < 128 ? s_err[addr] : 0;
}

uint32_t board_i2c_recoveries(void)
{
    return s_recoveries;
}

/*
 * Every board_i2c transaction and every recovery runs under s_xfer:
 * i2c_master_bus_reset() takes no driver lock, and resetting the controller
 * while another task's transfer is in flight corrupts the driver's ISR state
 * (seen on hardware: store fault in i2c_isr_receive_handler). Users that
 * bypass board_i2c (esp_codec_dev, esp_video SCCB) are not covered; they
 * only talk during test actions, and a recovery needs a failing bus anyway.
 */
#define XFER_BEGIN()                                                                           \
    do {                                                                                       \
        ESP_RETURN_ON_FALSE(s_bus && s_xfer, ESP_ERR_INVALID_STATE, TAG, "bus not initialised"); \
        if (xSemaphoreTake(s_xfer, pdMS_TO_TICKS(I2C_TIMEOUT_MS * 4)) != pdTRUE) {             \
            return ESP_ERR_TIMEOUT;                                                            \
        }                                                                                      \
    } while (0)
#define XFER_END(expr)                                                                         \
    do {                                                                                       \
        esp_err_t _e = (expr);                                                                 \
        xSemaphoreGive(s_xfer);                                                                \
        return _e;                                                                             \
    } while (0)

static esp_err_t recover_locked(void)
{
    esp_err_t e = i2c_master_bus_reset(s_bus);   /* 9 SCL clocks + STOP + controller FSM reset */
    s_recoveries++;
    s_last_recover_us = esp_timer_get_time();
    ESP_LOGW(TAG, "bus recovery #%lu: %s (SDA=%d SCL=%d)", (unsigned long)s_recoveries, esp_err_to_name(e),
             gpio_get_level(TAB5_I2C_SDA), gpio_get_level(TAB5_I2C_SCL));
    return e;
}

esp_err_t board_i2c_recover_now(void)
{
    XFER_BEGIN();
    XFER_END(recover_locked());
}

/*
 * Book-keeping for every register transaction (called with s_xfer held). A
 * NACK (device absent / busy) is only counted; a timeout, or any failure while
 * a line is held low, means the bus itself is stuck -> rate-limited recovery.
 */
static esp_err_t track(uint8_t addr, esp_err_t e)
{
    if (e == ESP_OK) {
        return e;
    }
    if (addr < 128 && s_err[addr] < UINT16_MAX) {
        s_err[addr]++;
    }
    bool stuck = !gpio_get_level(TAB5_I2C_SDA) || !gpio_get_level(TAB5_I2C_SCL);
    if (e == ESP_ERR_TIMEOUT || stuck) {
        int64_t now = esp_timer_get_time();
        if (now - s_last_recover_us >= (int64_t)CONFIG_TAB5_I2C_RECOVER_MIN_MS * 1000) {
            ESP_LOGW(TAG, "0x%02X: %s%s -> recovering bus", addr, esp_err_to_name(e), stuck ? ", line held low" : "");
            recover_locked();
        }
    }
    return e;
}

esp_err_t board_i2c_probe(uint8_t addr)
{
    XFER_BEGIN();
    esp_err_t e = i2c_master_probe(s_bus, addr, I2C_TIMEOUT_MS);
    XFER_END(e == ESP_ERR_TIMEOUT ? track(addr, e) : e);     /* "no ACK" is a normal probe result */
}

esp_err_t board_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len)
{
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(get_dev(addr, &dev), TAG, "dev 0x%02x", addr);
    XFER_BEGIN();
    XFER_END(track(addr, i2c_master_transmit_receive(dev, &reg, 1, buf, len, I2C_TIMEOUT_MS)));
}

esp_err_t board_i2c_read_reg16(uint8_t addr, uint16_t reg, uint8_t *buf, size_t len)
{
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(get_dev(addr, &dev), TAG, "dev 0x%02x", addr);
    uint8_t r[2] = { reg >> 8, reg & 0xFF };
    XFER_BEGIN();
    XFER_END(track(addr, i2c_master_transmit_receive(dev, r, 2, buf, len, I2C_TIMEOUT_MS)));
}

esp_err_t board_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val)
{
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(get_dev(addr, &dev), TAG, "dev 0x%02x", addr);
    uint8_t b[2] = { reg, val };
    XFER_BEGIN();
    XFER_END(track(addr, i2c_master_transmit(dev, b, 2, I2C_TIMEOUT_MS)));
}

esp_err_t board_i2c_write(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len)
{
    ESP_RETURN_ON_FALSE(len <= 64, ESP_ERR_INVALID_SIZE, TAG, "burst too long");
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(get_dev(addr, &dev), TAG, "dev 0x%02x", addr);
    uint8_t b[65];
    b[0] = reg;
    memcpy(&b[1], buf, len);
    XFER_BEGIN();
    XFER_END(track(addr, i2c_master_transmit(dev, b, len + 1, I2C_TIMEOUT_MS)));
}

/*
 * Generic bounded transfer for drivers outside the SDK that keep their own
 * device handles (for example a firmware's own touch, RTC or keyboard
 * transport), and for any code that would otherwise bypass the SDK on this
 * bus but must not collide with a recovery. It shares the s_xfer mutex with
 * every board_i2c transaction and recovery (upstream
 * HARDWARE_TRAPS #5): i2c_master_bus_reset() takes no driver lock, and a
 * recovery while such a transfer is in flight corrupts the driver's ISR state.
 */
esp_err_t board_i2c_xfer(uint8_t addr, const uint8_t *tx, size_t txlen, uint8_t *rx, size_t rxlen, uint32_t timeout_ms)
{
    ESP_RETURN_ON_FALSE(txlen > 0 || rxlen > 0, ESP_ERR_INVALID_ARG, TAG, "empty transfer");
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(get_dev(addr, &dev), TAG, "dev 0x%02x", addr);
    XFER_BEGIN();
    esp_err_t e;
    if (txlen > 0 && rxlen > 0) {
        e = track(addr, i2c_master_transmit_receive(dev, tx, txlen, rx, rxlen, timeout_ms));
    } else if (txlen > 0) {
        e = track(addr, i2c_master_transmit(dev, tx, txlen, timeout_ms));
    } else {
        e = track(addr, i2c_master_receive(dev, rx, rxlen, timeout_ms));
    }
    XFER_END(e);
}
