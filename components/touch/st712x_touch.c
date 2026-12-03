#include "touch.h"
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "driver/gpio.h"

static const char *TAG = "touch";

#define REG_FW_VERSION    0x0000
#define REG_MAX_X_H       0x0005   /* 0x05..0x08: max X (H,L), max Y (H,L) */
#define REG_MAX_TOUCHES   0x0009
#define REG_ADV_INFO      0x0010   /* bit3: report contains coordinates */
#define REG_REPORT_0      0x0014   /* 7 bytes per point */
#define REPORT_LEN        7
#define MAX_SLOTS         10

static bool s_ready;
static touch_point_t s_last;
static uint16_t s_max_x, s_max_y;
static uint8_t s_slots;
static uint8_t s_fw;

bool touch_ready(void) { return s_ready; }
int touch_fw_version(void) { return s_ready ? s_fw : -1; }
int touch_int_level(void) { return gpio_get_level(TAB5_LCD_TOUCH_INT); }

void touch_get_resolution(uint16_t *max_x, uint16_t *max_y)
{
    *max_x = s_max_x;
    *max_y = s_max_y;
}

esp_err_t touch_init(void)
{
    uint8_t res[4] = {0};
    ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_FW_VERSION, &s_fw, 1), TAG, "fw");
    ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_MAX_X_H, res, 4), TAG, "res");
    ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_MAX_TOUCHES, &s_slots, 1), TAG, "slots");
    s_max_x = (res[0] << 8) | res[1];
    s_max_y = (res[2] << 8) | res[3];
    if (s_slots == 0 || s_slots > MAX_SLOTS) {
        s_slots = MAX_SLOTS;
    }
    gpio_config_t intc = { .pin_bit_mask = BIT64(TAB5_LCD_TOUCH_INT), .mode = GPIO_MODE_INPUT,
                           .pull_up_en = GPIO_PULLUP_ENABLE };
    gpio_config(&intc);                       /* TP_INT: read-only for now (behaviour unverified) */
    ESP_LOGI(TAG, "ST712x touch: FW %u, %ux%u, %u slots, TP_INT G%d=%d", s_fw, s_max_x, s_max_y, s_slots,
             TAB5_LCD_TOUCH_INT, gpio_get_level(TAB5_LCD_TOUCH_INT));
    s_ready = true;
    return ESP_OK;
}

touch_point_t touch_last(void)
{
    return s_last;
}

static esp_err_t touch_read_raw(touch_point_t *p);

esp_err_t touch_read(touch_point_t *p)
{
    esp_err_t e = touch_read_raw(p);
    if (e == ESP_OK) {
        if (p->pressed) {
            s_last = *p;
        } else {
            s_last.pressed = false;
        }
    }
    return e;
}

static esp_err_t touch_read_raw(touch_point_t *p)
{
    p->pressed = false;
    ESP_RETURN_ON_FALSE(s_ready, ESP_ERR_INVALID_STATE, TAG, "not initialised");
    uint8_t adv = 0;
    ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_ADV_INFO, &adv, 1), TAG, "adv");
    if (!(adv & 0x08)) {
        return ESP_OK;
    }
    /* slot 0 first (7 bytes): the usual single finger. Only if it is empty
     * read the remaining slots (a finger that landed while another was lifted). */
    uint8_t r[MAX_SLOTS * REPORT_LEN];
    ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_REPORT_0, r, REPORT_LEN), TAG, "report");
    int n = 1;
    if (!(r[0] & 0x80) && s_slots > 1) {
        ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_REPORT_0 + REPORT_LEN, r + REPORT_LEN,
                                                 (s_slots - 1) * REPORT_LEN), TAG, "report");
        n = s_slots;
    }
    for (int i = 0; i < n; i++) {
        const uint8_t *e = &r[i * REPORT_LEN];
        if (e[0] & 0x80) {   /* valid */
            p->pressed = true;
            p->x = ((e[0] & 0x3F) << 8) | e[1];
            p->y = (e[2] << 8) | e[3];
            return ESP_OK;
        }
    }
    return ESP_OK;
}
