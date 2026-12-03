/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Tab5 Keyboard driver. Protocol ("string mode", M5Stack M5Tab5-Keyboard-UserDemo, MIT):
 *   REG 0x10 = 2           string mode
 *   INT_STA 0x01 bit 2     characters pending; cleared by writing 0
 *   EVENT_NUM 0x02         number of pending events
 *   CHAR_EVENT_LEN 0x40    length of the next event
 *   CHAR_EVENT_BASE 0x50   [modifier, chars...]
 * Verified on hardware: the keyboard answers at 0x6D and INT (G50) was low
 * while plugged in. INT behaviour on key presses is not verified, so INT only
 * wakes the task early: presence is the ACK on 0x6D, and events are also
 * polled every CONFIG_KBD_POLL_MS while the keyboard is present.
 */
#include <string.h>
#include "kbd.h"
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

static const char *TAG = "kbd";

#define REG_INT_STA     0x01
#define REG_EVENT_NUM   0x02
#define REG_EVENT_LEN   0x40
#define REG_EVENT_BASE  0x50
#define REG_MODE        0x10
#define MODE_STRING     2
#define STA_CHARS       0x04
#define XFER_MS         CONFIG_TAB5_I2C_XFER_TIMEOUT_MS

static i2c_master_bus_handle_t s_bus;
static i2c_master_dev_handle_t s_dev;
static QueueHandle_t s_q;
static TaskHandle_t s_task;
static volatile bool s_present;
static volatile uint32_t s_changes;

bool kbd_ready(void) { return s_task != NULL; }
bool kbd_present(void) { return s_present; }
uint32_t kbd_presence_changes(void) { return s_changes; }
uint8_t kbd_addr(void) { return CONFIG_KBD_I2C_ADDR; }
int kbd_int_level(void) { return gpio_get_level(TAB5_KBD_INT); }

int kbd_read(char *out, int max)
{
    int n = 0;
    if (s_q) {
        while (n < max - 1 && xQueueReceive(s_q, &out[n], 0) == pdTRUE) {
            n++;
        }
    }
    if (max > 0) {
        out[n] = 0;
    }
    return n;
}

void kbd_flush(void)
{
    if (s_q) {
        xQueueReset(s_q);
    }
}

static void IRAM_ATTR int_isr(void *arg)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);   /* only wake the task: no I2C here */
    portYIELD_FROM_ISR(woken);
}

static esp_err_t rd(uint8_t reg, uint8_t *b, size_t n)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, b, n, XFER_MS);
}

static esp_err_t wr(uint8_t reg, uint8_t v)
{
    const uint8_t b[2] = { reg, v };
    return i2c_master_transmit(s_dev, b, 2, XFER_MS);
}

static void set_present(bool p)
{
    if (p == s_present) {
        return;
    }
    if (p) {
        i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = CONFIG_KBD_I2C_ADDR,
                                   .scl_speed_hz = 100000 };
        if (i2c_master_bus_add_device(s_bus, &dc, &s_dev) != ESP_OK) {
            return;
        }
        if (wr(REG_MODE, MODE_STRING) != ESP_OK) {
            i2c_master_bus_rm_device(s_dev);
            s_dev = NULL;
            return;
        }
        wr(REG_INT_STA, 0);
        xQueueReset(s_q);
        ESP_LOGI(TAG, "plugged in @0x%02X, string mode on", CONFIG_KBD_I2C_ADDR);
    } else {
        if (s_dev) {
            i2c_master_bus_rm_device(s_dev);
            s_dev = NULL;
        }
        ESP_LOGI(TAG, "removed");
    }
    s_present = p;
    s_changes++;
}

static void read_events(void)
{
    uint8_t sta = 0, cnt = 0;
    if (rd(REG_INT_STA, &sta, 1) != ESP_OK || !(sta & STA_CHARS)) {
        return;
    }
    if (rd(REG_EVENT_NUM, &cnt, 1) == ESP_OK) {
        for (int e = 0; e < cnt && e < 16; e++) {
            uint8_t len = 0, buf[16];
            if (rd(REG_EVENT_LEN, &len, 1) != ESP_OK || len == 0 || len > 15 || rd(REG_EVENT_BASE, buf, len + 1) != ESP_OK) {
                break;
            }
            ESP_LOGI(TAG, "event: mod 0x%02X len %u first 0x%02X", buf[0], len, buf[1]);   /* key mapping */
            for (int i = 1; i <= len; i++) {
                char c = (char)buf[i];
                xQueueSend(s_q, &c, 0);          /* full queue: drop (nobody is reading) */
            }
        }
    }
    wr(REG_INT_STA, 0);
}

static void kbd_task(void *arg)
{
    int64_t next_presence = 0;
    int backoff_ms = 0;
    for (;;) {
        /* wake on INT edges, or poll: fast while present, slow otherwise */
        uint32_t woke = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s_present ? CONFIG_KBD_POLL_MS : CONFIG_KBD_PRESENCE_MS));
        int64_t now = esp_timer_get_time();
        /* scheduled check, or an INT edge while absent (plug-in) outside a back-off */
        if (now >= next_presence || (woke && !s_present && backoff_ms == 0)) {
            /* presence = ACK on the fixed address (one probe, ~0.1 ms on its own bus).
             * INT is only a wake-up hint: its behaviour on key events is unverified. */
            esp_err_t e = i2c_master_probe(s_bus, CONFIG_KBD_I2C_ADDR, XFER_MS);
            if (e == ESP_ERR_TIMEOUT) {              /* stuck bus (half-plugged connector?) */
                ESP_LOGW(TAG, "bus timeout, resetting; next check in %d ms", CONFIG_KBD_PRESENCE_MS + 4000);
                i2c_master_bus_reset(s_bus);
                backoff_ms = 4000;
            } else {
                backoff_ms = 0;
            }
            next_presence = now + (int64_t)(CONFIG_KBD_PRESENCE_MS + backoff_ms) * 1000;
            set_present(e == ESP_OK);
        }
        if (s_present) {
            read_events();
        }
    }
}

esp_err_t kbd_init(void)
{
    if (s_task) {
        return ESP_OK;
    }
    gpio_config_t intc = {
        .pin_bit_mask = BIT64(TAB5_KBD_INT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&intc), TAG, "INT G%d", TAB5_KBD_INT);
    ESP_RETURN_ON_FALSE(board_i2c_bus_recover(TAB5_KBD_SDA, TAB5_KBD_SCL), ESP_ERR_INVALID_STATE, TAG,
                        "G%d/G%d stuck low", TAB5_KBD_SDA, TAB5_KBD_SCL);
    i2c_master_bus_config_t cfg = {
        .i2c_port = TAB5_KBD_I2C_PORT,
        .sda_io_num = TAB5_KBD_SDA,
        .scl_io_num = TAB5_KBD_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &s_bus), TAG, "I2C%d", TAB5_KBD_I2C_PORT);
    s_q = xQueueCreate(64, sizeof(char));
    ESP_RETURN_ON_FALSE(s_q, ESP_ERR_NO_MEM, TAG, "queue");
    ESP_RETURN_ON_FALSE(xTaskCreate(kbd_task, "kbd", 3072, NULL, 3, &s_task) == pdPASS, ESP_ERR_NO_MEM, TAG, "task");
    esp_err_t e = gpio_install_isr_service(0);
    ESP_RETURN_ON_FALSE(e == ESP_OK || e == ESP_ERR_INVALID_STATE, e, TAG, "isr service");
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(TAB5_KBD_INT, int_isr, NULL), TAG, "isr");
    xTaskNotifyGive(s_task);                      /* first presence check right away */
    ESP_LOGI(TAG, "ready: I2C%d G%d/G%d, INT G%d, addr 0x%02X", TAB5_KBD_I2C_PORT, TAB5_KBD_SDA, TAB5_KBD_SCL,
             TAB5_KBD_INT, CONFIG_KBD_I2C_ADDR);
    return ESP_OK;
}
