/*
 * IO-expander based power and reset sequencing.
 */
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board.power";

static pi4ioe_t s_iox1;
static pi4ioe_t s_iox2;

pi4ioe_t *board_iox1(void) { return &s_iox1; }
pi4ioe_t *board_iox2(void) { return &s_iox2; }

static void log_iox_state(pi4ioe_t *d)
{
    if (!d->present) {
        return;
    }
    uint8_t dir = 0, out = 0, hiz = 0, pen = 0, psel = 0, in = 0;
    pi4ioe_read(d, PI4IOE_REG_DIR, &dir);
    pi4ioe_read(d, PI4IOE_REG_OUT, &out);
    pi4ioe_read(d, PI4IOE_REG_OUT_HIZ, &hiz);
    pi4ioe_read(d, PI4IOE_REG_PULL_EN, &pen);
    pi4ioe_read(d, PI4IOE_REG_PULL_SEL, &psel);
    pi4ioe_read(d, PI4IOE_REG_IN, &in);
    ESP_LOGI(TAG, "IOX 0x%02X: DIR=%02X OUT=%02X HIZ=%02X PEN=%02X PSEL=%02X IN=%02X",
             d->addr, dir, out, hiz, pen, psel, in);
}

esp_err_t board_power_init(void)
{
    esp_err_t r1 = pi4ioe_init(&s_iox1, TAB5_ADDR_IOX1);
    esp_err_t r2 = pi4ioe_init(&s_iox2, TAB5_ADDR_IOX2);
    log_iox_state(&s_iox1);
    log_iox_state(&s_iox2);
    if (r1 != ESP_OK || r2 != ESP_OK) {
        ESP_LOGE(TAG, "IO expander(s) missing: 0x43=%s 0x44=%s",
                 esp_err_to_name(r1), esp_err_to_name(r2));
        return ESP_ERR_NOT_FOUND;
    }
    return ESP_OK;
}

esp_err_t board_lcd_reset(void)
{
    pi4ioe_t *x = &s_iox1;
    ESP_RETURN_ON_FALSE(x->present, ESP_ERR_INVALID_STATE, TAG, "IOX1 (0x43) absent, cannot reset LCD");

    ESP_LOGI(TAG, "LCD_RST (0x43 P%d) + TP_RST (P%d) -> LOW (%s)", IOX1_P_LCD_RST, IOX1_P_TP_RST,
#if CONFIG_TAB5_LCD_RST_DRIVE_OPEN_DRAIN
             "open-drain"
#else
             "push-pull"
#endif
            );
#if CONFIG_TAB5_LCD_RST_DRIVE_OPEN_DRAIN
    /* open-drain emulation: no pull-up fighting the low driver */
    ESP_RETURN_ON_ERROR(pi4ioe_update_bits(x, PI4IOE_REG_PULL_EN, 1u << IOX1_P_LCD_RST, 0), TAG, "pen");
#endif
    ESP_RETURN_ON_ERROR(pi4ioe_set_output(x, IOX1_P_LCD_RST, 0), TAG, "LCD_RST low");
    ESP_RETURN_ON_ERROR(pi4ioe_set_output(x, IOX1_P_TP_RST, 0), TAG, "TP_RST low");
    vTaskDelay(pdMS_TO_TICKS(CONFIG_TAB5_LCD_RST_LOW_MS));

    /* Release: input + pull-up (high via resistor, never actively driven). */
    ESP_RETURN_ON_ERROR(pi4ioe_set_input_pullup(x, IOX1_P_LCD_RST), TAG, "LCD_RST release");
    ESP_RETURN_ON_ERROR(pi4ioe_set_output(x, IOX1_P_TP_RST, 1), TAG, "TP_RST high");
    ESP_LOGI(TAG, "LCD_RST released (input+pull-up), TP_RST high, settling %d ms",
             CONFIG_TAB5_LCD_RST_SETTLE_MS);
    vTaskDelay(pdMS_TO_TICKS(CONFIG_TAB5_LCD_RST_SETTLE_MS));

    bool lvl = false;
    if (pi4ioe_get_level(x, IOX1_P_LCD_RST, &lvl) == ESP_OK) {
        ESP_LOGI(TAG, "LCD_RST readback: %s", lvl ? "HIGH" : "LOW (held low externally?)");
        if (!lvl) {
            return ESP_ERR_INVALID_STATE;
        }
    }
    log_iox_state(x);
    return ESP_OK;
}

esp_err_t board_wlan_power(bool on)
{
    ESP_RETURN_ON_FALSE(s_iox2.present, ESP_ERR_INVALID_STATE, TAG, "IOX2 (0x44) absent");
    ESP_LOGI(TAG, "WLAN_PWR_EN (0x44 P%d) -> %d", IOX2_P_WLAN_PWR_EN, on);
    return pi4ioe_set_output(&s_iox2, IOX2_P_WLAN_PWR_EN, on);
}

const char *board_iox_pin_name(int chip, int pin)
{
    /* docs/INTERFACE_LIST.md (verified directions on hardware 2026-12-03) */
    static const char *const e1[8] = { "RF_SWITCH", "SPK_EN", "EXT5V_EN", "?", "LCD_RST", "TP_RST", "CAM_RST", "HP_DET" };
    static const char *const e2[8] = { "WLAN_PWR_EN", "?", "?", "USB5V_EN", "PWROFF_PULSE", "nCHG_QC_EN", "CHG_STAT", "CHG_EN" };
    if (pin < 0 || pin > 7) {
        return "?";
    }
    return chip == 1 ? e1[pin] : chip == 2 ? e2[pin] : "?";
}
