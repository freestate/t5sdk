#include "touch.h"
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"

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

bool touch_ready(void) { return s_ready; }

void touch_get_resolution(uint16_t *max_x, uint16_t *max_y)
{
    *max_x = s_max_x;
    *max_y = s_max_y;
}

esp_err_t touch_init(void)
{
    uint8_t fw = 0, res[4] = {0};
    ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_FW_VERSION, &fw, 1), TAG, "fw");
    ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_MAX_X_H, res, 4), TAG, "res");
    ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_MAX_TOUCHES, &s_slots, 1), TAG, "slots");
    s_max_x = (res[0] << 8) | res[1];
    s_max_y = (res[2] << 8) | res[3];
    if (s_slots == 0 || s_slots > MAX_SLOTS) {
        s_slots = MAX_SLOTS;
    }
    ESP_LOGI(TAG, "ST712x touch: FW %u, %ux%u, %u slots", fw, s_max_x, s_max_y, s_slots);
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
    uint8_t r[MAX_SLOTS * REPORT_LEN];
    ESP_RETURN_ON_ERROR(board_i2c_read_reg16(TAB5_ADDR_TOUCH, REG_REPORT_0, r, s_slots * REPORT_LEN), TAG, "report");
    for (int i = 0; i < s_slots; i++) {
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
