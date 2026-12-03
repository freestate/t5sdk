/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Board state snapshot, taken at the end of boot (after the C6 probe), so the
 * tables show the final pin states:
 *   Board > IO expanders : pin table P0..P7 of both PI4IOE5V6408
 *   Board > Power rails  : rail enables (EXT5V, USB5V, WLAN) + INA226 summary
 *   Audio > ES8388 codec : HP_DET, SPK_EN
 *   Camera > SC2356      : CAM_RST
 * Read-only: nothing is driven here.
 */
#include <stdio.h>
#include <string.h>
#include "probes.h"
#include "post_report.h"
#include "board.h"

typedef board_iox_regs_t iox_regs_t;

static iox_regs_t read_iox(int chip)
{
    iox_regs_t r;
    board_iox_snapshot(chip, &r);      /* r.ok = false if absent / unreadable */
    return r;
}

#define level(r, p) board_iox_level((r), (p))

static void pin_table(int it, int chip, const iox_regs_t *r)
{
    for (int p = 0; p < 8; p++) {
        char label[20];
        snprintf(label, sizeof(label), "E%d.P%d %s", chip, p, board_iox_pin_name(chip, p));
        bool driven = board_iox_driven(r, p);
        const char *pull = !((r->pen >> p) & 1) ? "" : ((r->psel >> p) & 1) ? ", pull-up" : ", pull-down";
        post_fact(it, label, "%s %s%s", driven ? "out" : "in ", level(r, p) ? "HIGH" : "LOW", driven ? "" : pull);
    }
}

/* live: re-read both expanders and update the pin table + rail enables (no summaries) */
void probe_board_live_pins(int it)
{
    iox_regs_t e1 = read_iox(1);
    iox_regs_t e2 = read_iox(2);
    if (e1.ok) {
        pin_table(it, 1, &e1);
    }
    if (e2.ok) {
        pin_table(it, 2, &e2);
    }
}

void probe_board_live_power(int it)
{
    iox_regs_t e1 = read_iox(1);
    iox_regs_t e2 = read_iox(2);
    board_power_reading_t pr;
    if (board_ina226_read(&pr) == ESP_OK) {
        post_fact_live(it, "Bus voltage", "%d.%03d V", pr.bus_mv / 1000, pr.bus_mv % 1000);
        post_fact_live(it, "Shunt voltage", "%ld uV", (long)pr.shunt_uv);
        post_fact_live(it, "Current", "%ld mA (5 mOhm shunt)", (long)pr.current_ma);
    }
    if (e1.ok) {
        post_fact_live(it, "EXT5V_EN (E1.P2)", "%s (Grove/M5-Bus 5 V)", level(&e1, IOX1_P_EXT5V_EN) ? "on" : "off");
    }
    if (e2.ok) {
        post_fact_live(it, "USB5V_EN (E2.P3)", "%s (USB-A VBUS)", level(&e2, IOX2_P_USB5V_EN) ? "on" : "off");
        post_fact_live(it, "WLAN_PWR (E2.P0)", "%s (ESP32-C6)", level(&e2, IOX2_P_WLAN_PWR_EN) ? "on" : "off");
    }
}

void probe_board_state(void *arg)
{
    (void)arg;
    iox_regs_t e1 = read_iox(1);
    iox_regs_t e2 = read_iox(2);

    int iox = post_item("Board", "IO expanders");
    if (e1.ok) {
        pin_table(iox, 1, &e1);
    }
    if (e2.ok) {
        pin_table(iox, 2, &e2);
    }
    post_summary(iox, "0x43 %s, 0x44 %s, 16 pins", e1.ok ? "ok" : "MISSING", e2.ok ? "ok" : "MISSING");

    int pwr = post_item("Board", "Power rails");
    if (e1.ok) {
        post_fact(pwr, "EXT5V_EN (E1.P2)", "%s (Grove/M5-Bus 5 V)", level(&e1, IOX1_P_EXT5V_EN) ? "on" : "off");
    }
    if (e2.ok) {
        post_fact(pwr, "USB5V_EN (E2.P3)", "%s (USB-A VBUS)", level(&e2, IOX2_P_USB5V_EN) ? "on" : "off");
        post_fact(pwr, "WLAN_PWR (E2.P0)", "%s (ESP32-C6)", level(&e2, IOX2_P_WLAN_PWR_EN) ? "on" : "off");
    }
    board_power_reading_t pr;
    if (board_ina226_read(&pr) == ESP_OK) {
        post_summary(pwr, "Vbus %d.%02d V, EXT5V %s, USB5V %s", pr.bus_mv / 1000, (pr.bus_mv % 1000) / 10,
                     e1.ok && level(&e1, IOX1_P_EXT5V_EN) ? "on" : "off",
                     e2.ok && level(&e2, IOX2_P_USB5V_EN) ? "on" : "off");
    }
    for (int r = 0; r < BOARD_RAIL_N; r++) {
        char label[20];
        snprintf(label, sizeof(label), "%.11s owners", board_rail_name(r));
        post_fact(pwr, label, "%d", board_rail_users(r));
    }

    int codec = post_find("Audio", "ES8388 codec");
    if (codec >= 0 && e1.ok) {
        post_fact(codec, "HP_DET (E1.P7)", "%s (polarity unverified)", level(&e1, IOX1_P_HP_DET) ? "HIGH" : "LOW");
        post_fact(codec, "SPK_EN (E1.P1)", "%s (NS4150B amp)", level(&e1, IOX1_P_SPK_EN) ? "on" : "off");
        post_fact(codec, "I2S pins", "MCLK30 SCLK27 LRCK29 DO26 DI28");
        post_summary(codec, "@0x10, amp %s, playback not tested", level(&e1, IOX1_P_SPK_EN) ? "on" : "off");
    }
    int mics = post_find("Audio", "ES7210 mics");
    if (mics >= 0) {
        post_summary(mics, "@0x40, capture not tested");
    }
    int cam = post_find("Camera", "SC2356");
    if (cam >= 0 && e1.ok) {
        post_fact(cam, "CAM_RST (E1.P6)", "%s", level(&e1, IOX1_P_CAM_RST) ? "HIGH (released)" : "LOW (in reset)");
        post_summary(cam, "@0x36, CSI capture not tested");
    }
    int rtc = post_find("Board", "RTC");
    if (rtc >= 0) {
        post_summary(rtc, "RX8130CE @0x32");
    }
}
