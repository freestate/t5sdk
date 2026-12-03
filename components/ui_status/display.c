/*
 * ST7121 MIPI-DSI bring-up (2 lanes, 720x1280 portrait, RGB565 DPI video mode).
 * Timings and init sequence follow the espressif/m5stack_tab5 BSP v1.3.4.
 */
#include "ui_status.h"
#include "gfx.h"
#include "st7121_init.h"
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_ldo_regulator.h"
#include "esp_lcd_mipi_dsi.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_commands.h"
#include "driver/ledc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ui.display";

#define BL_LEDC_CH     LEDC_CHANNEL_0
#define BL_LEDC_TIMER  LEDC_TIMER_0

static esp_ldo_channel_handle_t s_phy_ldo;
static esp_lcd_dsi_bus_handle_t s_dsi;
static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;

static esp_err_t backlight_init(void)
{
    const ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .timer_num = BL_LEDC_TIMER,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    const ledc_channel_config_t c = {
        .gpio_num = TAB5_LCD_BACKLIGHT,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = BL_LEDC_CH,
        .timer_sel = BL_LEDC_TIMER,
        .duty = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&t), TAG, "ledc timer");
    return ledc_channel_config(&c);
}

static void backlight_set(int pct)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, BL_LEDC_CH, (1023 * pct) / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, BL_LEDC_CH);
    ESP_LOGI(TAG, "backlight G%d -> %d%%", TAB5_LCD_BACKLIGHT, pct);
}

static void cleanup(void)
{
    if (s_panel) { esp_lcd_panel_del(s_panel); s_panel = NULL; }
    if (s_io)    { esp_lcd_panel_io_del(s_io); s_io = NULL; }
    if (s_dsi)   { esp_lcd_del_dsi_bus(s_dsi); s_dsi = NULL; }
    if (s_phy_ldo) { esp_ldo_release_channel(s_phy_ldo); s_phy_ldo = NULL; }
}

esp_err_t ui_display_init(void)
{
    esp_err_t ret;
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");
    backlight_set(0);

    /* 1. MIPI D-PHY supply: LDO_VO3 @ 2.5 V */
    esp_ldo_channel_config_t ldo = { .chan_id = TAB5_DSI_PHY_LDO_CHAN, .voltage_mv = TAB5_DSI_PHY_LDO_MV };
    ESP_GOTO_ON_ERROR(esp_ldo_acquire_channel(&ldo, &s_phy_ldo), err, TAG, "DSI PHY LDO");
    ESP_LOGI(TAG, "DSI PHY powered (LDO%d %d mV)", TAB5_DSI_PHY_LDO_CHAN, TAB5_DSI_PHY_LDO_MV);

    /* 2. DSI bus */
    esp_lcd_dsi_bus_config_t bus = {
        .bus_id = 0,
        .num_data_lanes = TAB5_DSI_LANES,
        .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
        .lane_bit_rate_mbps = CONFIG_UI_LANE_BITRATE_MBPS,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_new_dsi_bus(&bus, &s_dsi), err, TAG, "DSI bus");

    /* 3. DBI command channel */
    esp_lcd_dbi_io_config_t dbi = { .virtual_channel = 0, .lcd_cmd_bits = 8, .lcd_param_bits = 8 };
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_dbi(s_dsi, &dbi, &s_io), err, TAG, "DBI IO");

    /* 4. DPI video panel (ST7121 timings from the BSP) */
    esp_lcd_dpi_panel_config_t dpi = {
        .virtual_channel = 0,
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = CONFIG_UI_DPI_CLOCK_MHZ,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 1,
        .video_timing = {
            .h_size = TAB5_LCD_H_RES,
            .v_size = TAB5_LCD_V_RES,
            .hsync_back_porch = 40,
            .hsync_pulse_width = 2,
            .hsync_front_porch = 40,
            .vsync_back_porch = 24,
            .vsync_pulse_width = 20,
            .vsync_front_porch = 200,
        },
    };
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_dpi(s_dsi, &dpi, &s_panel), err, TAG, "DPI panel");

    /* 5. Software reset (hardware reset was done via IOX1 LCD_RST) + vendor init */
    ESP_GOTO_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, LCD_CMD_SWRESET, NULL, 0), err, TAG, "SWRESET");
    vTaskDelay(pdMS_TO_TICKS(120));
    const size_t n = sizeof(disp_init_data_st7121) / sizeof(disp_init_data_st7121[0]);
    for (size_t i = 0; i < n; i++) {
        const st7121_init_cmd_t *c = &disp_init_data_st7121[i];
        ESP_GOTO_ON_ERROR(esp_lcd_panel_io_tx_param(s_io, c->cmd, c->data, c->data_bytes), err, TAG,
                          "init cmd #%u (0x%02X)", (unsigned)i, c->cmd);
        vTaskDelay(pdMS_TO_TICKS(c->delay_ms + 5));
    }
    ESP_LOGI(TAG, "ST7121 init sequence sent (%u commands)", (unsigned)n);

    /* 6. start DPI video stream */
    ESP_GOTO_ON_ERROR(esp_lcd_panel_init(s_panel), err, TAG, "DPI start");

    void *fb = NULL;
    ESP_GOTO_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(s_panel, 1, &fb), err, TAG, "get fb");
    gfx_bind(fb, TAB5_LCD_H_RES, TAB5_LCD_V_RES);
    gfx_fill_rect(0, 0, gfx_w(), gfx_h(), 0);
    gfx_flush();

    backlight_set(CONFIG_UI_BACKLIGHT_PERCENT);
    ESP_LOGI(TAG, "display up: %dx%d native, rendering 1280x720 landscape, fb %p",
             TAB5_LCD_H_RES, TAB5_LCD_V_RES, fb);
    return ESP_OK;

err:
    cleanup();
    return ret;
}
