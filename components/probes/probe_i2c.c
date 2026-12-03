/*
 * Internal I2C bus census (G31 SDA / G32 SCL).
 *
 * Every on-board device must ACK (else FAIL). Where the chip has an ID
 * register it is checked; an unexpected ID is a WARN (device answers, but
 * may be a different variant).
 */
#include <stdio.h>
#include "probes.h"
#include "post_report.h"
#include "board.h"
#include "esp_log.h"
#include "esp_timer.h"

static const char *TAG = "probe.i2c";
static const char *G = "I2C";

int g_probe_touch_fw = -1;

typedef post_status_t (*id_fn)(uint8_t addr, char *detail, size_t n);

/* PI4IOE5V6408: REG 0x01 [7:5] = 0b101 */
static post_status_t id_pi4ioe(uint8_t addr, char *d, size_t n)
{
    uint8_t v;
    if (board_i2c_read_reg(addr, PI4IOE_REG_ID_CTRL, &v, 1) != ESP_OK) {
        snprintf(d, n, "ACK, ID read failed");
        return POST_WARN;
    }
    snprintf(d, n, "ID 0x%02X mfr %u fw %u", v, v >> 5, (v >> 2) & 7);
    return (v >> 5) == PI4IOE_MFR_ID ? POST_OK : POST_WARN;
}

/* INA226: manufacturer 0xFE = 0x5449 ("TI"), die 0xFF = 0x2260; bus V 0x02 LSB 1.25 mV */
static post_status_t id_ina226(uint8_t addr, char *d, size_t n)
{
    uint8_t m[2], die[2], vb[2];
    if (board_i2c_read_reg(addr, 0xFE, m, 2) != ESP_OK || board_i2c_read_reg(addr, 0xFF, die, 2) != ESP_OK) {
        snprintf(d, n, "ACK, ID read failed");
        return POST_WARN;
    }
    uint16_t mid = (m[0] << 8) | m[1], did = (die[0] << 8) | die[1];
    int mv = -1;
    if (board_i2c_read_reg(addr, 0x02, vb, 2) == ESP_OK) {
        mv = (((vb[0] << 8) | vb[1]) * 125) / 100;
    }
    snprintf(d, n, "mfr 0x%04X die 0x%04X, Vbus %d mV", mid, did, mv);
    return (mid == 0x5449 && did == 0x2260) ? POST_OK : POST_WARN;
}

/* BMI270: CHIP_ID 0x00 = 0x24 */
static post_status_t id_bmi270(uint8_t addr, char *d, size_t n)
{
    uint8_t v;
    if (board_i2c_read_reg(addr, 0x00, &v, 1) != ESP_OK) {
        snprintf(d, n, "ACK, CHIP_ID read failed");
        return POST_WARN;
    }
    snprintf(d, n, "CHIP_ID 0x%02X%s", v, v == 0x24 ? "" : " (want 0x24)");
    return v == 0x24 ? POST_OK : POST_WARN;
}

/* RX8130CE: time 0x10..0x16 (BCD), flag reg 0x1D bit1 = VLF (oscillator stopped / power lost) */
static post_status_t id_rx8130(uint8_t addr, char *d, size_t n)
{
    uint8_t t[7], flag;
    if (board_i2c_read_reg(addr, 0x10, t, 7) != ESP_OK || board_i2c_read_reg(addr, 0x1D, &flag, 1) != ESP_OK) {
        snprintf(d, n, "ACK, register read failed");
        return POST_WARN;
    }
    bool vlf = flag & 0x02;
    /* BCD sanity: every nibble must be 0-9, month 1-12, day 1-31 */
    bool bcd_ok = true;
    for (int i = 0; i < 7; i++) {
        if ((t[i] & 0x0F) > 9 || (t[i] >> 4) > 9) {
            bcd_ok = false;
        }
    }
    uint8_t mon = t[5] & 0x1F, day = t[4] & 0x3F;
    if (mon < 0x01 || mon > 0x12 || day < 0x01 || day > 0x31) {
        bcd_ok = false;
    }
    snprintf(d, n, "20%02X-%02X-%02X %02X:%02X:%02X%s", t[6], t[5] & 0x1F, t[4] & 0x3F,
             t[2] & 0x3F, t[1] & 0x7F, t[0] & 0x7F, vlf ? " VLF" : bcd_ok ? "" : " (not set)");
    /* VLF / garbage time only mean the RTC lost or never had its time; the chip itself works.
     * The time will be set via NTP once Wi-Fi over the ESP32-C6 is available. */
    return (vlf || !bcd_ok) ? POST_WARN : POST_OK;
}

/* ES8388: no ID register; read CONTROL1 (0x00) to prove the register path works */
static post_status_t id_es8388(uint8_t addr, char *d, size_t n)
{
    uint8_t v;
    if (board_i2c_read_reg(addr, 0x00, &v, 1) != ESP_OK) {
        snprintf(d, n, "ACK, reg read failed");
        return POST_WARN;
    }
    snprintf(d, n, "CONTROL1=0x%02X", v);
    return POST_OK;
}

/* ES7210: CHIP_ID1 0x3D = 0x72, CHIP_ID0 0x3E = 0x10 */
static post_status_t id_es7210(uint8_t addr, char *d, size_t n)
{
    uint8_t a, b;
    if (board_i2c_read_reg(addr, 0x3D, &a, 1) != ESP_OK || board_i2c_read_reg(addr, 0x3E, &b, 1) != ESP_OK) {
        snprintf(d, n, "ACK, ID read failed");
        return POST_WARN;
    }
    snprintf(d, n, "CHIP_ID %02X%02X%s", a, b, (a == 0x72) ? "" : " (want 72xx)");
    return a == 0x72 ? POST_OK : POST_WARN;
}

/* ST712x TDDI touch: 16-bit reg 0x0000 = FW version (1 = ST7121, 3 = ST7123, per M5 BSP) */
static post_status_t id_touch(uint8_t addr, char *d, size_t n)
{
    uint8_t fw;
    if (board_i2c_read_reg16(addr, 0x0000, &fw, 1) != ESP_OK) {
        snprintf(d, n, "ACK, FW read failed");
        return POST_WARN;
    }
    g_probe_touch_fw = fw;
    const char *v = fw == 1 ? "ST7121" : fw == 3 ? "ST7123" : "unknown";
    snprintf(d, n, "FW %u -> panel %s", fw, v);
    return fw == 1 ? POST_OK : POST_WARN;
}

static const struct {
    uint8_t addr;
    const char *name;
    id_fn id;
} k_devs[] = {
    { TAB5_ADDR_IOX1,   "PI4IOE5V6408 #1", id_pi4ioe },
    { TAB5_ADDR_IOX2,   "PI4IOE5V6408 #2", id_pi4ioe },
    { TAB5_ADDR_INA226, "INA226",          id_ina226 },
    { TAB5_ADDR_BMI270, "BMI270",          id_bmi270 },
    { TAB5_ADDR_RX8130, "RX8130CE",        id_rx8130 },
    { TAB5_ADDR_ES8388, "ES8388",          id_es8388 },
    { TAB5_ADDR_ES7210, "ES7210",          id_es7210 },
    { TAB5_ADDR_TOUCH,  "ST7121 touch",    id_touch  },
};

static void scan_log(void)
{
    /* full scan for the log only: reveals unexpected devices / address shifts */
    char line[200];
    int len = snprintf(line, sizeof(line), "bus scan:");
    for (uint8_t a = 0x08; a < 0x78; a++) {
        if (board_i2c_probe(a) == ESP_OK && len < (int)sizeof(line) - 6) {
            len += snprintf(line + len, sizeof(line) - len, " %02X", a);
        }
    }
    ESP_LOGI(TAG, "%s", line);
}

static bool is_known(uint8_t a);

static void dump_unknown(void)
{
    for (uint8_t a = 0x08; a < 0x78; a++) {
        if (is_known(a) || board_i2c_probe(a) != ESP_OK) {
            continue;
        }
        uint8_t r[16] = {0};
        esp_err_t e = board_i2c_read_reg(a, 0x00, r, sizeof(r));
        uint8_t id16[2] = {0};
        esp_err_t e16 = board_i2c_read_reg16(a, 0x3107, id16, 2);   /* SmartSens/OmniVision chip-ID regs */
        ESP_LOGW(TAG, "unlisted device 0x%02X: reg8[0..15] %s %02X %02X %02X %02X %02X %02X %02X %02X | reg16 0x3107: %s %02X%02X",
                 a, e == ESP_OK ? "=" : esp_err_to_name(e), r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7],
                 e16 == ESP_OK ? "=" : esp_err_to_name(e16), id16[0], id16[1]);
    }
}

void probe_i2c(void *arg)
{
    (void)arg;
    if (!board_i2c_bus()) {
        post_add(G, "Bus G31/G32", POST_FAIL, 0, "bus not initialised");
        return;
    }
    int64_t t0;
    post_add(G, "Bus G31/G32", POST_OK, 0, "SDA G31 SCL G32 @ %d kHz", CONFIG_TAB5_I2C_FREQ_HZ / 1000);

    for (size_t i = 0; i < sizeof(k_devs) / sizeof(k_devs[0]); i++) {
        t0 = esp_timer_get_time();
        char detail[72] = "";
        post_status_t st;
        esp_err_t e = board_i2c_probe(k_devs[i].addr);
        if (e != ESP_OK) {
            snprintf(detail, sizeof(detail), "0x%02X no ACK (%s)", k_devs[i].addr, esp_err_to_name(e));
            st = POST_FAIL;
        } else {
            char id[64] = "";
            st = k_devs[i].id(k_devs[i].addr, id, sizeof(id));
            snprintf(detail, sizeof(detail), "0x%02X %s", k_devs[i].addr, id);
        }
        post_add(G, k_devs[i].name, st, (uint32_t)((esp_timer_get_time() - t0) / 1000), "%s", detail);
    }
    /* last: a full scan on a sick bus can take long; it must not delay the census */
    scan_log();
    dump_unknown();
}

static bool is_known(uint8_t a)
{
    for (size_t i = 0; i < sizeof(k_devs) / sizeof(k_devs[0]); i++) {
        if (k_devs[i].addr == a) {
            return true;
        }
    }
    return false;
}
