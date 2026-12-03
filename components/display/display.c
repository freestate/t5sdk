/*
 * ST7121 MIPI-DSI bring-up (2 lanes, 720x1280 portrait, RGB565 DPI video mode).
 * Timings and init sequence follow the espressif/m5stack_tab5 BSP v1.3.4.
 */
#include <string.h>
#include "display.h"
#include "esp_cache.h"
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
#include "freertos/semphr.h"

static const char *TAG = "display";

#define BL_LEDC_CH     LEDC_CHANNEL_0
#define BL_LEDC_TIMER  LEDC_TIMER_0

static esp_ldo_channel_handle_t s_phy_ldo;
static esp_lcd_dsi_bus_handle_t s_dsi;
static esp_lcd_panel_io_handle_t s_io;
static esp_lcd_panel_handle_t s_panel;
static SemaphoreHandle_t s_vsync;
static display_info_t s_info;
static bool s_up;

static bool on_refresh_done(esp_lcd_panel_handle_t panel, esp_lcd_dpi_panel_event_data_t *edata, void *ctx)
{
    BaseType_t woken = pdFALSE;
    xSemaphoreGiveFromISR(s_vsync, &woken);
    return woken == pdTRUE;
}

const display_info_t *display_info(void)
{
    return s_up ? &s_info : NULL;
}

void display_flip(uint16_t *buf)
{
    xSemaphoreTake(s_vsync, 0);                     /* drop a stale event */
    esp_lcd_panel_draw_bitmap(s_panel, 0, 0, TAB5_LCD_H_RES, TAB5_LCD_V_RES, buf);
    if (xSemaphoreTake(s_vsync, pdMS_TO_TICKS(50)) != pdTRUE) {
        ESP_LOGW(TAG, "no refresh-done event within 50 ms");
    }
}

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

void display_backlight(int pct)
{
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    s_info.backlight_pct = pct;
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

esp_err_t display_init(void)
{
    esp_err_t ret;
    ESP_RETURN_ON_ERROR(backlight_init(), TAG, "backlight");
    display_backlight(0);

    /* 1. MIPI D-PHY supply: LDO_VO3 @ 2.5 V */
    esp_ldo_channel_config_t ldo = { .chan_id = TAB5_DSI_PHY_LDO_CHAN, .voltage_mv = TAB5_DSI_PHY_LDO_MV };
    ESP_GOTO_ON_ERROR(esp_ldo_acquire_channel(&ldo, &s_phy_ldo), err, TAG, "DSI PHY LDO");
    ESP_LOGI(TAG, "DSI PHY powered (LDO%d %d mV)", TAB5_DSI_PHY_LDO_CHAN, TAB5_DSI_PHY_LDO_MV);

    /* 2. DSI bus */
    esp_lcd_dsi_bus_config_t bus = {
        .bus_id = 0,
        .num_data_lanes = TAB5_DSI_LANES,
        .phy_clk_src = MIPI_DSI_PHY_CLK_SRC_DEFAULT,
        .lane_bit_rate_mbps = CONFIG_DISPLAY_LANE_BITRATE_MBPS,
    };
    ESP_GOTO_ON_ERROR(esp_lcd_new_dsi_bus(&bus, &s_dsi), err, TAG, "DSI bus");

    /* 3. DBI command channel */
    esp_lcd_dbi_io_config_t dbi = { .virtual_channel = 0, .lcd_cmd_bits = 8, .lcd_param_bits = 8 };
    ESP_GOTO_ON_ERROR(esp_lcd_new_panel_io_dbi(s_dsi, &dbi, &s_io), err, TAG, "DBI IO");

    /* 4. DPI video panel (ST7121 timings from the BSP) */
    esp_lcd_dpi_panel_config_t dpi = {
        .virtual_channel = 0,
        .dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT,
        .dpi_clock_freq_mhz = CONFIG_DISPLAY_DPI_CLOCK_MHZ,
        .in_color_format = LCD_COLOR_FMT_RGB565,
        .num_fbs = 2,                     /* double buffering: no flashing on redraws */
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

    void *fb0 = NULL, *fb1 = NULL;
    ESP_GOTO_ON_ERROR(esp_lcd_dpi_panel_get_frame_buffer(s_panel, 2, &fb0, &fb1), err, TAG, "get fbs");
    s_vsync = xSemaphoreCreateBinary();
    ESP_GOTO_ON_FALSE(s_vsync, ESP_ERR_NO_MEM, err, TAG, "vsync sem");
    esp_lcd_dpi_panel_event_callbacks_t cbs = { .on_refresh_done = on_refresh_done };
    ESP_GOTO_ON_ERROR(esp_lcd_dpi_panel_register_event_callbacks(s_panel, &cbs, NULL), err, TAG, "dpi callbacks");
    s_info = (display_info_t){
        .fb = { fb0, fb1 }, .num_fbs = 2, .width = TAB5_LCD_H_RES, .height = TAB5_LCD_V_RES,
        .fb_bytes = (size_t)TAB5_LCD_H_RES * TAB5_LCD_V_RES * 2, .lanes = TAB5_DSI_LANES,
        .lane_mbps = CONFIG_DISPLAY_LANE_BITRATE_MBPS, .dpi_mhz = CONFIG_DISPLAY_DPI_CLOCK_MHZ,
    };
    /* black before the backlight comes on (PSRAM holds garbage after reset) */
    for (int i = 0; i < 2; i++) {
        memset(s_info.fb[i], 0, s_info.fb_bytes);
        esp_cache_msync(s_info.fb[i], s_info.fb_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M);
    }
    s_up = true;
    display_backlight(CONFIG_DISPLAY_BACKLIGHT_PERCENT);
    ESP_LOGI(TAG, "display up: %dx%d native, double-buffered (fb %p / %p)",
             TAB5_LCD_H_RES, TAB5_LCD_V_RES, fb0, fb1);
    return ESP_OK;

err:
    cleanup();
    return ret;
}
