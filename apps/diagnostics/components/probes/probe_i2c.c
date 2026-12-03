/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Internal I2C bus census (G31 SDA / G32 SCL).
 *
 * Board > I2C bus      : every expected address (ACK check), full scan, unknown devices
 * Each chip's details  : go to the item where the chip does its job
 *                        (Board > Power rails, Audio > ES8388 codec, Camera > SC2356, ...)
 *
 * A missing on-board device is FAIL (camera: WARN, it sits on a connector).
 * An unexpected ID is WARN (device answers but may be a different variant).
 */
#include <stdio.h>
#include <string.h>
#include "probes.h"
#include "post_report.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "probe.i2c";

typedef post_status_t (*id_fn)(uint8_t addr, int it);

/* ---- per-chip identification -------------------------------------------- */

/* PI4IOE5V6408: ID register as read by board_power_init(), [7:5] = 0b101 */
static post_status_t id_pi4ioe(uint8_t addr, int it)
{
    char label[20];
    snprintf(label, sizeof(label), "0x%02X ID", addr);
    const int chip = addr == TAB5_ADDR_IOX1 ? 1 : 2;
    if (!board_iox_present(chip)) {
        post_check(it, POST_WARN, label, "ACK, but init/ID failed");
        return POST_WARN;
    }
    uint8_t v = board_iox_id(chip);
    post_status_t st = board_iox_id_ok(v) ? POST_OK : POST_WARN;
    post_check(it, st, label, "0x%02X (mfr %u, fw %u)", v, v >> 5, (v >> 2) & 7);
    return st;
}

/* INA226: manufacturer 0x5449 ("TI"), die 0x2260 */
static post_status_t id_ina226(uint8_t addr, int it)
{
    (void)addr;
    uint16_t mid, did;
    if (board_ina226_id(&mid, &did) != ESP_OK) {
        post_check(it, POST_WARN, "INA226 ID", "ACK, ID read failed");
        return POST_WARN;
    }
    post_status_t st = (mid == 0x5449 && did == 0x2260) ? POST_OK : POST_WARN;
    post_check(it, st, "INA226 ID", "mfr 0x%04X die 0x%04X", mid, did);
    if (board_ina226_init() != ESP_OK) {
        post_check(it, POST_WARN, "INA226 config", "write failed");
    }
    board_power_reading_t pr;
    if (board_ina226_read(&pr) == ESP_OK) {
        post_fact(it, "Bus voltage", "%d.%03d V", pr.bus_mv / 1000, pr.bus_mv % 1000);
        post_fact(it, "Shunt voltage", "%ld uV", (long)pr.shunt_uv);
        post_fact(it, "Current", "%ld mA (5 mOhm shunt)", (long)pr.current_ma);
    }
    post_fact(it, "Senses", "battery side (2S pack)");
    return st;
}

/* BMI270: CHIP_ID 0x00 = 0x24 */
static post_status_t id_bmi270(uint8_t addr, int it)
{
    uint8_t v;
    if (board_i2c_read_reg(addr, 0x00, &v, 1) != ESP_OK) {
        post_check(it, POST_WARN, "Chip ID", "ACK, read failed");
        return POST_WARN;
    }
    post_status_t st = v == 0x24 ? POST_OK : POST_WARN;
    post_check(it, st, "Chip ID", "0x%02X (expect 0x24)", v);
    return st;
}

/* RX8130CE: time 0x10..0x16 (BCD), flag reg 0x1D bit1 = VLF */
static post_status_t id_rx8130(uint8_t addr, int it)
{
    (void)addr;
    board_rtc_status_t st;
    if (board_rtc_status(&st) != ESP_OK) {
        post_check(it, POST_WARN, "Registers", "ACK, read failed");
        return POST_WARN;
    }
    const uint8_t *t = st.raw;
    post_fact(it, "Raw time", "20%02X-%02X-%02X %02X:%02X:%02X", t[6], t[5] & 0x1F, t[4] & 0x3F, t[2] & 0x3F,
              t[1] & 0x7F, t[0] & 0x7F);
    post_check(it, st.vlf ? POST_WARN : POST_OK, "VLF flag", st.vlf ? "set: backup power was lost" : "clear");
    /* garbage time only means the RTC never had its time; the chip itself works.
     * The time is set via NTP once Wi-Fi over the ESP32-C6 is available. */
    bool valid = st.bcd_valid && !st.vlf;
    post_check(it, valid ? POST_OK : POST_WARN, "Time valid", valid ? "yes" : "no: not set (NTP pending)");
    return valid ? POST_OK : POST_WARN;
}

/* ES8388: no ID register; read CONTROL1 (0x00) to prove the register path works */
static post_status_t id_es8388(uint8_t addr, int it)
{
    uint8_t v;
    if (board_i2c_read_reg(addr, 0x00, &v, 1) != ESP_OK) {
        post_check(it, POST_WARN, "Registers", "ACK, read failed");
        return POST_WARN;
    }
    post_check(it, POST_OK, "Registers", "CONTROL1 = 0x%02X (no ID reg)", v);
    return POST_OK;
}

/* ES7210: CHIP_ID1 0x3D = 0x72, CHIP_ID0 0x3E = 0x10 */
static post_status_t id_es7210(uint8_t addr, int it)
{
    uint8_t a, b;
    if (board_i2c_read_reg(addr, 0x3D, &a, 1) != ESP_OK || board_i2c_read_reg(addr, 0x3E, &b, 1) != ESP_OK) {
        post_check(it, POST_WARN, "Chip ID", "ACK, read failed");
        return POST_WARN;
    }
    post_status_t st = a == 0x72 ? POST_OK : POST_WARN;
    post_check(it, st, "Chip ID", "%02X%02X (expect 72xx)", a, b);
    return st;
}

/* ST712x TDDI touch: 16-bit reg 0x0000 = FW version (1 = ST7121, 3 = ST7123, per M5 BSP) */
static post_status_t id_touch(uint8_t addr, int it)
{
    uint8_t fw;
    if (board_i2c_read_reg16(addr, 0x0000, &fw, 1) != ESP_OK) {
        post_check(it, POST_WARN, "Firmware", "ACK, read failed");
        return POST_WARN;
    }
    const char *v = fw == 1 ? "ST7121" : fw == 3 ? "ST7123" : "unknown";
    post_status_t st = fw == 1 ? POST_OK : POST_WARN;
    post_check(it, st, "Firmware", "%u -> panel %s", fw, v);
    return st;
}

/* SC2356 camera sensor: 16-bit reg 0x3107/0x3108 chip ID = 0xEB52 (seen on hardware) */
static post_status_t id_sc2356(uint8_t addr, int it)
{
    uint8_t id[2];
    if (board_i2c_read_reg16(addr, 0x3107, id, 2) != ESP_OK) {
        post_check(it, POST_WARN, "Chip ID", "ACK, read failed");
        return POST_WARN;
    }
    uint16_t v = (id[0] << 8) | id[1];
    post_status_t st = v == 0xEB52 ? POST_OK : POST_WARN;
    post_check(it, st, "Chip ID", "0x%04X (expect 0xEB52)", v);
    post_fact(it, "Interface", "MIPI-CSI 1-lane (= SC202CS)");
    return st;
}

/* ---- census table ------------------------------------------------------- */

static const struct {
    uint8_t addr;
    const char *chip;
    const char *group, *item;
    id_fn id;
    post_status_t missing;
} k_devs[] = {
    { TAB5_ADDR_IOX1,   "PI4IOE5V6408 #1", "Board",   "IO expanders", id_pi4ioe, POST_FAIL },
    { TAB5_ADDR_IOX2,   "PI4IOE5V6408 #2", "Board",   "IO expanders", id_pi4ioe, POST_FAIL },
    { TAB5_ADDR_INA226, "INA226",          "Board",   "Power rails",  id_ina226, POST_FAIL },
    { TAB5_ADDR_RX8130, "RX8130CE",        "Board",   "RTC",          id_rx8130, POST_FAIL },
    { TAB5_ADDR_TOUCH,  "ST7121 touch",    "Display", "Touch",        id_touch,  POST_FAIL },
    { TAB5_ADDR_BMI270, "BMI270",          "IMU",     "BMI270",       id_bmi270, POST_FAIL },
    { TAB5_ADDR_ES8388, "ES8388",          "Audio",   "ES8388 codec", id_es8388, POST_FAIL },
    { TAB5_ADDR_ES7210, "ES7210",          "Audio",   "ES7210 mics",  id_es7210, POST_FAIL },
    { TAB5_ADDR_CAMERA, "SC2356",          "Camera",  "SC2356",       id_sc2356, POST_WARN },
};
#define N_DEVS (sizeof(k_devs) / sizeof(k_devs[0]))

static bool is_known(uint8_t a)
{
    for (size_t i = 0; i < N_DEVS; i++) {
        if (k_devs[i].addr == a) {
            return true;
        }
    }
    return false;
}

void probe_i2c(void *arg)
{
    (void)arg;
    int bus = post_item("Board", "I2C bus");
    if (!board_i2c_bus()) {
        post_add("Board", "I2C bus", POST_FAIL, 0, "bus not initialised");
        return;
    }
    int64_t t_bus = esp_timer_get_time();
    post_fact(bus, "Pins", "SDA G%d, SCL G%d", TAB5_I2C_SDA, TAB5_I2C_SCL);
    post_fact(bus, "Clock", "%d kHz (touch 100 kHz)", CONFIG_TAB5_I2C_FREQ_HZ / 1000);
    post_fact(bus, "Recovery", "%s", board_i2c_was_recovered() ? "needed at boot (SDA stuck)" : "not needed");

    int ok = 0, missing = 0;
    for (size_t i = 0; i < N_DEVS; i++) {
        int64_t t0 = esp_timer_get_time();
        int it = post_item(k_devs[i].group, k_devs[i].item);
        char label[20];
        snprintf(label, sizeof(label), "0x%02X %s", k_devs[i].addr, k_devs[i].chip);
        if (k_devs[i].addr == TAB5_ADDR_CAMERA && board_reset_asserted(BOARD_RST_CAM)) {
            /* sensor held in reset (safe state) until camera init releases it */
            post_fact(bus, label, "in reset (checked by camera init)");
            post_summary(it, "%s @0x%02X, in reset", k_devs[i].chip, k_devs[i].addr);
            continue;
        }
        esp_err_t e = board_i2c_probe(k_devs[i].addr);
        if (e != ESP_OK) {
            post_check(bus, k_devs[i].missing, label, "no ACK (%s)", esp_err_to_name(e));
            snprintf(label, sizeof(label), "I2C 0x%02X", k_devs[i].addr);
            post_check(it, k_devs[i].missing, label, "no ACK: %s missing", k_devs[i].chip);
            missing++;
        } else {
            post_check(bus, POST_OK, label, "ACK");
            snprintf(label, sizeof(label), "I2C 0x%02X", k_devs[i].addr);
            post_check(it, POST_OK, label, "ACK (%s)", k_devs[i].chip);
            k_devs[i].id(k_devs[i].addr, it);
            ok++;
        }
        post_summary(it, "%s @0x%02X%s", k_devs[i].chip, k_devs[i].addr, e == ESP_OK ? "" : " MISSING");
        post_duration(it, (uint32_t)((esp_timer_get_time() - t0) / 1000));
    }

    /* full scan: reveals unexpected devices / address shifts */
    char line[44];
    int len = 0;
    line[0] = 0;
    for (uint8_t a = 0x08; a < 0x78; a++) {
        if (board_i2c_probe(a) != ESP_OK) {
            continue;
        }
        if (len < (int)sizeof(line) - 4) {
            len += snprintf(line + len, sizeof(line) - len, "%s%02X", len ? " " : "", a);
        }
        if (!is_known(a)) {
            uint8_t r[4] = {0};
            board_i2c_read_reg(a, 0x00, r, sizeof(r));
            char ul[20];
            snprintf(ul, sizeof(ul), "0x%02X unknown", a);
            post_fact(bus, ul, "regs %02X %02X %02X %02X (PMS150G?)", r[0], r[1], r[2], r[3]);
        }
    }
    post_fact(bus, "Scan", "%s", line);
    ESP_LOGI(TAG, "bus scan: %s", line);
    post_add("Board", "I2C bus", POST_OK, (uint32_t)((esp_timer_get_time() - t_bus) / 1000),
             "%d/%d expected devices answer%s", ok, ok + missing,
             board_reset_asserted(BOARD_RST_CAM) ? " (camera in reset)" : "");
}
