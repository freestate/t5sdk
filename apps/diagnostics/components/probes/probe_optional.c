/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Removable hardware (microSD, Tab5 Keyboard, NP-F550 battery): the Tab5 works
 * without any of it. Absence is reported as NOT_FITTED and never fails boot.
 */
#include <stdio.h>
#include "probes.h"
#include "post_report.h"
#include "board.h"
#include "kbd.h"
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

/* ---- Tab5 Keyboard: driver in components/kbd, this only reports it ------ */
static int s_kbd_idx = -1;      /* result slot in the POST registry */
static uint32_t s_kbd_seen;     /* kbd_presence_changes() last reported */

static void kbd_report(uint32_t dur)
{
    const bool present = kbd_present();
    const int int_lvl = kbd_int_level();
    if (s_kbd_idx < 0) {
        s_kbd_idx = present
            ? post_add(G, "Keyboard", POST_OK, dur, "PRESENT @0x%02X on G0/G1, INT G50=%d", kbd_addr(), int_lvl)
            : post_add(G, "Keyboard", POST_NOT_FITTED, dur, "no keyboard @0x%02X on G0/G1, INT G50=%d", kbd_addr(),
                       int_lvl);
    } else if (present) {
        post_set(s_kbd_idx, POST_OK, "PRESENT @0x%02X on G0/G1, INT G50=%d (hot-plug)", kbd_addr(), int_lvl);
    } else {
        post_set(s_kbd_idx, POST_NOT_FITTED, "removed; INT G50=%d", int_lvl);
    }
    post_fact(s_kbd_idx, "Present", "%s", present ? "yes" : "no");
    post_fact(s_kbd_idx, "I2C address", "0x%02X (A164)", kbd_addr());
    post_fact(s_kbd_idx, "INT (G50)", "%s", int_lvl ? "HIGH" : "LOW");
    post_fact(s_kbd_idx, "Bus", "I2C1, SDA G0, SCL G1");
    post_fact(s_kbd_idx, "Hot-plug", "kbd task, ACK check every 1 s");
}

void probe_keyboard(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();
    esp_err_t e = kbd_init();
    if (e != ESP_OK) {
        s_kbd_idx = post_add(G, "Keyboard", e == ESP_ERR_INVALID_STATE ? POST_NOT_FITTED : POST_WARN, ms_since(t0),
                             "keyboard bus: %s", esp_err_to_name(e));
        return;
    }
    /* give the task its first presence check */
    for (int i = 0; i < 20 && kbd_presence_changes() == 0 && !kbd_present(); i++) {
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    s_kbd_seen = kbd_presence_changes();
    kbd_report(ms_since(t0));
}

bool probe_keyboard_poll(void)
{
    if (s_kbd_idx < 0 || !kbd_ready() || kbd_presence_changes() == s_kbd_seen) {
        return false;
    }
    s_kbd_seen = kbd_presence_changes();
    kbd_report(0);
    return true;
}

/* ---- Battery / charger: INA226 (0x41) + charge lines on 0x44 ------------- */
void probe_battery(void *arg)
{
    (void)arg;
    int64_t t0 = esp_timer_get_time();

    int vbus_mv = -1;
    board_power_reading_t pr = {0};
    board_ina226_init();
    if (board_ina226_read(&pr) == ESP_OK) {
        vbus_mv = pr.bus_mv;
    }

    char chg[40] = "charge lines n/a";
    board_iox_regs_t x2;
    bool x2ok = board_iox_snapshot(2, &x2) == ESP_OK;
    if (x2ok) {
        /* CHG_STAT is an input -> IN register; CHG_EN / nCHG_QC_EN are outputs -> OUT latch */
        snprintf(chg, sizeof(chg), "CHG_STAT=%d CHG_EN=%d nQC=%d", (x2.in >> IOX2_P_CHG_STAT) & 1,
                 (x2.out >> IOX2_P_CHG_EN) & 1, (x2.out >> IOX2_P_NCHG_QC_EN) & 1);
    }
    ESP_LOGI(TAG, "INA226 Vbus=%d mV shunt=%ld uV current=%ld mA; %s", vbus_mv, (long)pr.shunt_uv,
             (long)pr.current_ma, chg);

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
        post_fact(it, "Shunt", "%ld uV", (long)pr.shunt_uv);
        post_fact(it, "Current", "%ld mA (sign unverified)", (long)pr.current_ma);
    }
    if (x2ok) {
        const uint8_t in = x2.in, out = x2.out;
        post_fact(it, "CHG_STAT (E2.P6)", "%s (meaning unmapped)", (in >> IOX2_P_CHG_STAT) & 1 ? "HIGH" : "LOW");
        post_fact(it, "CHG_EN (E2.P7)", "%s", (out >> IOX2_P_CHG_EN) & 1 ? "charging enabled" : "charging disabled");
        post_fact(it, "nCHG_QC_EN (E2.P5)", "%s", (out >> IOX2_P_NCHG_QC_EN) & 1 ? "QC off" : "QC on (active low)");
        post_fact(it, "Charger", "IP2326");
    }

    if (vbus_mv < 0 && !x2ok) {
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
