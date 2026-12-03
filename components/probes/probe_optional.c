/*
 * Removable hardware (microSD, Tab5 Keyboard, NP-F550 battery): the Tab5 works
 * without any of it. Absence is reported as NOT_FITTED and never fails boot.
 */
#include <stdio.h>
#include "probes.h"
#include "post_report.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include "sd_pwr_ctrl_by_on_chip_ldo.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "probe.opt";
static const char *G = "Removable";

static uint32_t ms_since(int64_t t0)
{
    return (uint32_t)((esp_timer_get_time() - t0) / 1000);
}

/* ---- microSD on SDMMC slot 0 (G39..G44, IOMUX), IO powered by LDO_VO4 ---- */
void probe_sdcard(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    if (!probe_sdmmc_lock(1000)) {
        post_add(G, "microSD", POST_SKIPPED, ms_since(t0), "SDMMC host busy (C6 probe stuck?)");
        return;
    }

    sd_pwr_ctrl_handle_t pwr = NULL;
    sd_pwr_ctrl_ldo_config_t ldo = { .ldo_chan_id = TAB5_SD_PWR_LDO_CHAN };
    esp_err_t e = sd_pwr_ctrl_new_on_chip_ldo(&ldo, &pwr);
    if (e != ESP_OK) {
        post_add(G, "microSD", POST_WARN, ms_since(t0), "LDO%d power: %s", TAB5_SD_PWR_LDO_CHAN, esp_err_to_name(e));
        probe_sdmmc_unlock();
        return;
    }

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;
    host.pwr_ctrl_handle = pwr;

    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.clk = TAB5_SD_CLK;
    slot.cmd = TAB5_SD_CMD;
    slot.d0 = TAB5_SD_D0;
    slot.d1 = TAB5_SD_D1;
    slot.d2 = TAB5_SD_D2;
    slot.d3 = TAB5_SD_D3;
    slot.d4 = slot.d5 = slot.d6 = slot.d7 = GPIO_NUM_NC;
    slot.width = 4;
    slot.flags = SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    e = sdmmc_host_init();
    if (e == ESP_OK || e == ESP_ERR_INVALID_STATE) {
        e = sdmmc_host_init_slot(SDMMC_HOST_SLOT_0, &slot);
    }
    if (e != ESP_OK) {
        post_add(G, "microSD", POST_WARN, ms_since(t0), "host/slot init: %s", esp_err_to_name(e));
    } else {
        sdmmc_card_t card = {0};
        e = sdmmc_card_init(&host, &card);
        if (e == ESP_OK) {
            uint64_t mb = ((uint64_t)card.csd.capacity * card.csd.sector_size) >> 20;
            int it = post_item(G, "microSD");
            post_fact(it, "Card", "'%s' rev %d.%d", card.cid.name, card.cid.revision >> 4, card.cid.revision & 0xF);
            post_fact(it, "Capacity", "%llu MB (%s)", (unsigned long long)mb,
                      card.ocr & (1 << 30) ? "SDHC/SDXC" : "SDSC");
            post_fact(it, "Manufacturer", "ID 0x%02X, OEM 0x%04X", card.cid.mfg_id, card.cid.oem_id);
            post_fact(it, "Made", "%d-%02d", 2000 + card.cid.date / 12, card.cid.date % 12 + 1);
            post_fact(it, "Serial", "%08X", (unsigned)card.cid.serial);
            post_fact(it, "Bus", "SDMMC slot 0, %d-bit @ %d kHz", card.log_bus_width ? 1 << card.log_bus_width : 1,
                      (int)card.max_freq_khz);
            post_fact(it, "Pins", "D0-3 39-42, CLK 43, CMD 44");
            post_fact(it, "IO power", "LDO_VO4");
            post_add(G, "microSD", POST_OK, ms_since(t0), "PRESENT %s %llu MB @%d kHz", card.cid.name,
                     (unsigned long long)mb, (int)card.max_freq_khz);
        } else {
            post_add(G, "microSD", POST_NOT_FITTED, ms_since(t0), "no card (%s)", esp_err_to_name(e));
        }
        sdmmc_host_deinit_slot(SDMMC_HOST_SLOT_0);
    }
#if !CONFIG_ESP_HOSTED_ENABLED
    sdmmc_host_deinit();          /* with Wi-Fi, slot 1 (C6) stays in use: free only slot 0 */
#endif
    sd_pwr_ctrl_del_on_chip_ldo(pwr);
    probe_sdmmc_unlock();
}

/* ---- Tab5 Keyboard: I2C on G0 (SDA) / G1 (SCL), INT on G50 ---------------
 * Verified on hardware: the A164 keyboard answers at 0x6D and holds INT low.
 * The bus stays installed after the boot probe so probe_keyboard_poll() can
 * detect hot-plug / unplug cheaply.
 */
static i2c_master_bus_handle_t s_kbd_bus;
static int s_kbd_idx = -1;      /* result slot in the POST registry */
static int s_kbd_addr = -1;     /* last address that answered */
static volatile bool s_kbd_ready;
static bool s_kbd_present;      /* last reported presence */

static int kbd_find(void)
{
    if (CONFIG_POST_KBD_I2C_ADDR) {
        return i2c_master_probe(s_kbd_bus, CONFIG_POST_KBD_I2C_ADDR, CONFIG_TAB5_I2C_XFER_TIMEOUT_MS) == ESP_OK
               ? CONFIG_POST_KBD_I2C_ADDR : -1;
    }
    /* fast path: the address that answered before */
    if (s_kbd_addr >= 0 && i2c_master_probe(s_kbd_bus, s_kbd_addr, CONFIG_TAB5_I2C_XFER_TIMEOUT_MS) == ESP_OK) {
        return s_kbd_addr;
    }
    for (uint8_t a = 0x08; a < 0x78; a++) {
        if (i2c_master_probe(s_kbd_bus, a, CONFIG_TAB5_I2C_XFER_TIMEOUT_MS) == ESP_OK) {
            return a;
        }
    }
    return -1;
}

static void kbd_report(int found, uint32_t dur)
{
    int int_lvl = gpio_get_level(TAB5_KBD_INT);
    post_status_t st = found >= 0 ? POST_OK : POST_NOT_FITTED;
    if (s_kbd_idx < 0) {
        s_kbd_idx = found >= 0
            ? post_add(G, "Keyboard", st, dur, "PRESENT @0x%02X on G0/G1, INT G50=%d", found, int_lvl)
            : post_add(G, "Keyboard", st, dur, "no I2C responder on G0/G1, INT G50=%d", int_lvl);
    } else if (found >= 0) {
        post_set(s_kbd_idx, st, "PRESENT @0x%02X on G0/G1, INT G50=%d (hot-plug)", found, int_lvl);
    } else {
        post_set(s_kbd_idx, st, "removed; INT G50=%d", int_lvl);
    }
    if (found >= 0) {
        s_kbd_addr = found;
    }
    s_kbd_present = found >= 0;
    post_fact(s_kbd_idx, "Present", "%s", found >= 0 ? "yes" : "no");
    if (found >= 0) {
        post_fact(s_kbd_idx, "I2C address", "0x%02X (A164 = 0x6D)", found);
    }
    post_fact(s_kbd_idx, "INT (G50)", "%s", int_lvl ? "HIGH (no keyboard)" : "LOW (keyboard holds it)");
    post_fact(s_kbd_idx, "Bus", "I2C1, SDA G0, SCL G1");
    post_fact(s_kbd_idx, "Hot-plug", "polled every 1 s");
}

void probe_keyboard(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();

    gpio_config_t intc = {
        .pin_bit_mask = BIT64(TAB5_KBD_INT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&intc);

    if (!board_i2c_bus_recover(TAB5_KBD_SDA, TAB5_KBD_SCL)) {
        s_kbd_idx = post_add(G, "Keyboard", POST_NOT_FITTED, ms_since(t0),
                             "G0/G1 not idle (stuck low), INT=%d", gpio_get_level(TAB5_KBD_INT));
        return;   /* no hot-plug polling on a stuck bus */
    }

    i2c_master_bus_config_t cfg = {
        .i2c_port = TAB5_KBD_I2C_PORT,
        .sda_io_num = TAB5_KBD_SDA,
        .scl_io_num = TAB5_KBD_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true,
    };
    esp_err_t e = i2c_new_master_bus(&cfg, &s_kbd_bus);
    if (e != ESP_OK) {
        s_kbd_idx = post_add(G, "Keyboard", POST_WARN, ms_since(t0), "I2C%d init: %s",
                             TAB5_KBD_I2C_PORT, esp_err_to_name(e));
        return;
    }
    kbd_report(kbd_find(), ms_since(t0));
    s_kbd_ready = true;
}

bool probe_keyboard_poll(void)
{
    if (!s_kbd_ready) {
        return false;
    }
    bool was = s_kbd_present;
    int found = kbd_find();
    bool now = found >= 0;
    if (now == was) {
        return false;
    }
    ESP_LOGI(TAG, "keyboard %s", now ? "plugged in" : "removed");
    kbd_report(found, 0);
    return true;
}

/*
 * Text input from the A164 keyboard: "string mode" (M5Stack protocol, see
 * M5Tab5-Keyboard-UserDemo, MIT): REG 0x10 = 2, INT_STA (0x01) bit2 = chars
 * pending, EVENT_NUM (0x02), per event CHAR_EVENT_LEN (0x40) and
 * CHAR_EVENT_BASE (0x50) = [modifier, chars...], INT_STA cleared by writing 0.
 */
static i2c_master_dev_handle_t s_kbd_dev;
static bool s_kbd_string_mode;

static esp_err_t kbd_rd(uint8_t reg, uint8_t *b, size_t n)
{
    return i2c_master_transmit_receive(s_kbd_dev, &reg, 1, b, n, CONFIG_TAB5_I2C_XFER_TIMEOUT_MS);
}

static esp_err_t kbd_wr(uint8_t reg, uint8_t v)
{
    uint8_t b[2] = { reg, v };
    return i2c_master_transmit(s_kbd_dev, b, 2, CONFIG_TAB5_I2C_XFER_TIMEOUT_MS);
}

int probe_keyboard_read_chars(char *out, int max)
{
    if (!s_kbd_ready || !s_kbd_present || max <= 1) {
        s_kbd_string_mode = false;   /* re-arm after a re-plug */
        return 0;
    }
    if (!s_kbd_dev) {
        i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = s_kbd_addr,
                                   .scl_speed_hz = 100000 };
        if (i2c_master_bus_add_device(s_kbd_bus, &dc, &s_kbd_dev) != ESP_OK) {
            return 0;
        }
    }
    if (!s_kbd_string_mode) {
        if (kbd_wr(0x10, 2) != ESP_OK) {
            return 0;
        }
        kbd_wr(0x01, 0);
        s_kbd_string_mode = true;
        ESP_LOGI(TAG, "keyboard: string mode on");
    }
    uint8_t sta = 0, cnt = 0;
    if (kbd_rd(0x01, &sta, 1) != ESP_OK || !(sta & 0x04)) {
        return 0;
    }
    int n = 0;
    if (kbd_rd(0x02, &cnt, 1) == ESP_OK) {
        for (int e = 0; e < cnt && e < 16; e++) {
            uint8_t len = 0, buf[16];
            if (kbd_rd(0x40, &len, 1) != ESP_OK || len == 0 || len > 15 || kbd_rd(0x50, buf, len + 1) != ESP_OK) {
                break;
            }
            ESP_LOGI(TAG, "keyboard: mod 0x%02X len %u first 0x%02X", buf[0], len, buf[1]);   /* for key mapping */
            for (int i = 1; i <= len && n < max - 1; i++) {
                out[n++] = (char)buf[i];
            }
        }
    }
    kbd_wr(0x01, 0);
    out[n] = 0;
    return n;
}

/* ---- Battery / charger: INA226 (0x41) + charge lines on 0x44 ------------- */
void probe_battery(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();

    int vbus_mv = -1;
    long shunt_uv = 0;
    uint8_t b[2];
    if (board_i2c_read_reg(TAB5_ADDR_INA226, 0x02, b, 2) == ESP_OK) {
        vbus_mv = (((b[0] << 8) | b[1]) * 125) / 100;   /* LSB 1.25 mV */
    }
    if (board_i2c_read_reg(TAB5_ADDR_INA226, 0x01, b, 2) == ESP_OK) {
        shunt_uv = ((int16_t)((b[0] << 8) | b[1]) * 25L) / 10;  /* LSB 2.5 uV */
    }

    char chg[40] = "charge lines n/a";
    pi4ioe_t *x2 = board_iox2();
    if (x2->present) {
        uint8_t in = 0, out = 0, dir = 0;
        pi4ioe_read(x2, PI4IOE_REG_IN, &in);
        pi4ioe_read(x2, PI4IOE_REG_OUT, &out);
        pi4ioe_read(x2, PI4IOE_REG_DIR, &dir);
        ESP_LOGI(TAG, "IOX2 IN=%02X OUT=%02X DIR=%02X", in, out, dir);
        /* CHG_STAT is an input -> IN register; CHG_EN / nCHG_QC_EN are outputs -> OUT latch */
        snprintf(chg, sizeof(chg), "CHG_STAT=%d CHG_EN=%d nQC=%d",
                 (in >> IOX2_P_CHG_STAT) & 1, (out >> IOX2_P_CHG_EN) & 1, (out >> IOX2_P_NCHG_QC_EN) & 1);
    }
    ESP_LOGI(TAG, "INA226 Vbus=%d mV shunt=%ld uV; %s", vbus_mv, shunt_uv, chg);

    int it = post_item(G, "Battery");
    post_fact(it, "Pack", "NP-F550, 2S Li-ion 7.4 V nominal");
    if (vbus_mv >= 0) {
        post_fact(it, "Voltage", "%d.%03d V (INA226)", vbus_mv / 1000, vbus_mv % 1000);
        /* rough linear estimate between ~6.0 V (cut-off) and 8.4 V (full); not a fuel gauge */
        int pct = (vbus_mv - 6000) * 100 / (8400 - 6000);
        pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
        if (vbus_mv >= CONFIG_POST_BATT_PRESENT_MV) {
            post_fact(it, "Charge (est.)", "~%d %% (voltage only, under load)", pct);
        }
        post_fact(it, "Shunt", "%ld uV", shunt_uv);
    }
    if (x2->present) {
        uint8_t in = 0, out = 0;
        pi4ioe_read(x2, PI4IOE_REG_IN, &in);
        pi4ioe_read(x2, PI4IOE_REG_OUT, &out);
        post_fact(it, "CHG_STAT (E2.P6)", "%s (meaning unmapped)", (in >> IOX2_P_CHG_STAT) & 1 ? "HIGH" : "LOW");
        post_fact(it, "CHG_EN (E2.P7)", "%s", (out >> IOX2_P_CHG_EN) & 1 ? "charging enabled" : "charging disabled");
        post_fact(it, "nCHG_QC_EN (E2.P5)", "%s", (out >> IOX2_P_NCHG_QC_EN) & 1 ? "QC off" : "QC on (active low)");
        post_fact(it, "Charger", "IP2326");
    }

    if (vbus_mv < 0 && !x2->present) {
        post_add(G, "Battery", POST_SKIPPED, ms_since(t0), "INA226 and 0x44 unavailable");
    } else if (vbus_mv < 0) {
        post_add(G, "Battery", POST_WARN, ms_since(t0), "INA226 unreadable; %s", chg);
    } else if (vbus_mv >= CONFIG_POST_BATT_PRESENT_MV) {
        post_add(G, "Battery", POST_OK, ms_since(t0), "PRESENT %d.%02d V, NP-F550", vbus_mv / 1000,
                 (vbus_mv % 1000) / 10);
    } else {
        post_add(G, "Battery", POST_NOT_FITTED, ms_since(t0), "no pack (Vbus %d mV)", vbus_mv);
    }
}
