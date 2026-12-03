/*
 * Internal I2C bus (G31 SDA / G32 SCL) with bounded transactions.
 */
#include <string.h>
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_rom_sys.h"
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

esp_err_t board_i2c_probe(uint8_t addr)
{
    ESP_RETURN_ON_FALSE(s_bus, ESP_ERR_INVALID_STATE, TAG, "bus not initialised");
    return i2c_master_probe(s_bus, addr, I2C_TIMEOUT_MS);
}

esp_err_t board_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len)
{
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(get_dev(addr, &dev), TAG, "dev 0x%02x", addr);
    return i2c_master_transmit_receive(dev, &reg, 1, buf, len, I2C_TIMEOUT_MS);
}

esp_err_t board_i2c_read_reg16(uint8_t addr, uint16_t reg, uint8_t *buf, size_t len)
{
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(get_dev(addr, &dev), TAG, "dev 0x%02x", addr);
    uint8_t r[2] = { reg >> 8, reg & 0xFF };
    return i2c_master_transmit_receive(dev, r, 2, buf, len, I2C_TIMEOUT_MS);
}

esp_err_t board_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val)
{
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(get_dev(addr, &dev), TAG, "dev 0x%02x", addr);
    uint8_t b[2] = { reg, val };
    return i2c_master_transmit(dev, b, 2, I2C_TIMEOUT_MS);
}

esp_err_t board_i2c_write(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len)
{
    ESP_RETURN_ON_FALSE(len <= 64, ESP_ERR_INVALID_SIZE, TAG, "burst too long");
    i2c_master_dev_handle_t dev;
    ESP_RETURN_ON_ERROR(get_dev(addr, &dev), TAG, "dev 0x%02x", addr);
    uint8_t b[65];
    b[0] = reg;
    memcpy(&b[1], buf, len);
    return i2c_master_transmit(dev, b, len + 1, I2C_TIMEOUT_MS);
}
