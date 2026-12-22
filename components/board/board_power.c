/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * IO-expander based rails, reset lines and the safe boot state.
 *
 * The expanders keep their registers across a P4 reset (esp_restart, panic,
 * USB reset): without an explicit state, a reboot during playback would leave
 * the speaker amp on, a reboot during live view the camera out of reset, etc.
 * board_power_init() therefore drives every output this firmware owns to a
 * known level. Pins it does not own are never written at boot (PWROFF_PULSE, the
 * charger lines CHG_EN / nCHG_QC_EN, the unassigned E1.P3). PWROFF_PULSE is driven only
 * by an explicit board_pwroff_pulse() call; board_iox_output_write() refuses it and every
 * other pin an API owns (rails, reset lines). It also enables the RTC's backup switch-over and
 * supercap charging (board_rtc_init()), which belong to the same every-boot power state.
 */
#include <string.h>
#include "board.h"
#include "pi4ioe5v6408.h"
#include "esp_log.h"
#include "esp_check.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "board.power";

static pi4ioe_t s_iox[2];        /* [0] = 0x43 (E1), [1] = 0x44 (E2) */

static pi4ioe_t *iox(int chip)
{
    return (chip == 1 || chip == 2) ? &s_iox[chip - 1] : NULL;
}

bool board_iox_present(int chip)
{
    pi4ioe_t *d = iox(chip);
    return d && d->present;
}

uint8_t board_iox_id(int chip)
{
    pi4ioe_t *d = iox(chip);
    return d ? d->id_reg : 0;
}

bool board_iox_id_ok(uint8_t id)
{
    return (id >> 5) == PI4IOE_MFR_ID;
}

esp_err_t board_iox_snapshot(int chip, board_iox_regs_t *r)
{
    memset(r, 0, sizeof(*r));
    pi4ioe_t *d = iox(chip);
    ESP_RETURN_ON_FALSE(d && d->present, ESP_ERR_INVALID_STATE, TAG, "expander %d absent", chip);
    esp_err_t e;
    if ((e = pi4ioe_read(d, PI4IOE_REG_DIR, &r->dir)) != ESP_OK ||
        (e = pi4ioe_read(d, PI4IOE_REG_OUT, &r->out)) != ESP_OK ||
        (e = pi4ioe_read(d, PI4IOE_REG_OUT_HIZ, &r->hiz)) != ESP_OK ||
        (e = pi4ioe_read(d, PI4IOE_REG_PULL_EN, &r->pen)) != ESP_OK ||
        (e = pi4ioe_read(d, PI4IOE_REG_PULL_SEL, &r->psel)) != ESP_OK ||
        (e = pi4ioe_read(d, PI4IOE_REG_IN, &r->in)) != ESP_OK) {
        return e;
    }
    r->ok = true;
    return ESP_OK;
}

static void log_iox_state(int chip)
{
    board_iox_regs_t r;
    if (board_iox_snapshot(chip, &r) == ESP_OK) {
        ESP_LOGI(TAG, "IOX 0x%02X: DIR=%02X OUT=%02X HIZ=%02X PEN=%02X PSEL=%02X IN=%02X",
                 iox(chip)->addr, r.dir, r.out, r.hiz, r.pen, r.psel, r.in);
    }
}

/* ---- rails ------------------------------------------------------------- */

#define MAX_OWNERS 4

static const struct {
    uint8_t chip, pin;
    const char *name;
} k_rail[BOARD_RAIL_N] = {
    [BOARD_RAIL_SPK]   = { 1, IOX1_P_SPK_EN,      "SPK_EN" },
    [BOARD_RAIL_EXT5V] = { 1, IOX1_P_EXT5V_EN,    "EXT5V_EN" },
    [BOARD_RAIL_USB5V] = { 2, IOX2_P_USB5V_EN,    "USB5V_EN" },
    [BOARD_RAIL_WLAN]  = { 2, IOX2_P_WLAN_PWR_EN, "WLAN_PWR_EN" },
};

static const char *s_owner[BOARD_RAIL_N][MAX_OWNERS];
static SemaphoreHandle_t s_rail_lock;

const char *board_rail_name(board_rail_t rail)
{
    return rail < BOARD_RAIL_N ? k_rail[rail].name : "?";
}

int board_rail_users(board_rail_t rail)
{
    int n = 0;
    for (int i = 0; rail < BOARD_RAIL_N && i < MAX_OWNERS; i++) {
        n += s_owner[rail][i] != NULL;
    }
    return n;
}

esp_err_t board_rail_set(board_rail_t rail, const char *owner, bool on)
{
    ESP_RETURN_ON_FALSE(rail < BOARD_RAIL_N && owner, ESP_ERR_INVALID_ARG, TAG, "rail %d", rail);
    pi4ioe_t *d = iox(k_rail[rail].chip);
    ESP_RETURN_ON_FALSE(d->present, ESP_ERR_INVALID_STATE, TAG, "%s: expander absent", k_rail[rail].name);
    ESP_RETURN_ON_FALSE(s_rail_lock && xSemaphoreTake(s_rail_lock, pdMS_TO_TICKS(500)) == pdTRUE,
                        ESP_ERR_TIMEOUT, TAG, "rail lock");
    int slot = -1, free_slot = -1;
    for (int i = 0; i < MAX_OWNERS; i++) {
        if (s_owner[rail][i] && !strcmp(s_owner[rail][i], owner)) {
            slot = i;
        } else if (!s_owner[rail][i] && free_slot < 0) {
            free_slot = i;
        }
    }
    esp_err_t e = ESP_OK;
    if (on && slot < 0) {
        if (free_slot < 0) {
            e = ESP_ERR_NO_MEM;
        } else {
            s_owner[rail][free_slot] = owner;
        }
    } else if (!on && slot >= 0) {
        s_owner[rail][slot] = NULL;
    }
    const int users = board_rail_users(rail);
    if (e == ESP_OK) {
        e = pi4ioe_set_output(d, k_rail[rail].pin, users > 0);
    }
    xSemaphoreGive(s_rail_lock);
    ESP_LOGI(TAG, "%s %s by '%s' -> %s (%d owner%s)%s", k_rail[rail].name, on ? "requested" : "released", owner,
             users ? "ON" : "OFF", users, users == 1 ? "" : "s", e == ESP_OK ? "" : " FAILED");
    return e;
}

/* ---- reset lines ------------------------------------------------------- */

static const struct {
    uint8_t pin;
    const char *name;
} k_rst[BOARD_RST_N] = {
    [BOARD_RST_LCD] = { IOX1_P_LCD_RST, "LCD_RST" },
    [BOARD_RST_TP]  = { IOX1_P_TP_RST,  "TP_RST" },
    [BOARD_RST_CAM] = { IOX1_P_CAM_RST, "CAM_RST" },
};

static bool s_rst_asserted[BOARD_RST_N];

bool board_reset_asserted(board_reset_t line)
{
    return line < BOARD_RST_N && s_rst_asserted[line];
}

esp_err_t board_reset_line(board_reset_t line, bool asserted)
{
    ESP_RETURN_ON_FALSE(line < BOARD_RST_N, ESP_ERR_INVALID_ARG, TAG, "reset %d", line);
    pi4ioe_t *x = &s_iox[0];
    ESP_RETURN_ON_FALSE(x->present, ESP_ERR_INVALID_STATE, TAG, "%s: IOX1 (0x43) absent", k_rst[line].name);
    const uint8_t pin = k_rst[line].pin;
    esp_err_t e;
    if (line == BOARD_RST_LCD) {
        if (asserted) {
#if CONFIG_TAB5_LCD_RST_DRIVE_OPEN_DRAIN
            /* open-drain emulation: no pull-up fighting the low driver */
            ESP_RETURN_ON_ERROR(pi4ioe_update_bits(x, PI4IOE_REG_PULL_EN, 1u << pin, 0), TAG, "pen");
#endif
            e = pi4ioe_set_output(x, pin, 0);
        } else {
            e = pi4ioe_set_input_pullup(x, pin);   /* high via resistor, never actively driven */
        }
    } else {
        e = pi4ioe_set_output(x, pin, !asserted);  /* active low */
    }
    if (e == ESP_OK) {
        s_rst_asserted[line] = asserted;
    }
    ESP_LOGI(TAG, "%s (0x43 P%d) %s%s", k_rst[line].name, pin, asserted ? "asserted (low)" : "released",
             e == ESP_OK ? "" : " FAILED");
    return e;
}

esp_err_t board_lcd_reset(void)
{
    ESP_RETURN_ON_FALSE(s_iox[0].present, ESP_ERR_INVALID_STATE, TAG, "IOX1 (0x43) absent, cannot reset LCD");
    ESP_RETURN_ON_ERROR(board_reset_line(BOARD_RST_LCD, true), TAG, "LCD_RST low");
    ESP_RETURN_ON_ERROR(board_reset_line(BOARD_RST_TP, true), TAG, "TP_RST low");
    vTaskDelay(pdMS_TO_TICKS(CONFIG_TAB5_LCD_RST_LOW_MS));
    ESP_RETURN_ON_ERROR(board_reset_line(BOARD_RST_LCD, false), TAG, "LCD_RST release");
    ESP_RETURN_ON_ERROR(board_reset_line(BOARD_RST_TP, false), TAG, "TP_RST release");
    ESP_LOGI(TAG, "panel reset done, settling %d ms", CONFIG_TAB5_LCD_RST_SETTLE_MS);
    vTaskDelay(pdMS_TO_TICKS(CONFIG_TAB5_LCD_RST_SETTLE_MS));

    bool lvl = false;
    if (pi4ioe_get_level(&s_iox[0], IOX1_P_LCD_RST, &lvl) == ESP_OK) {
        ESP_LOGI(TAG, "LCD_RST readback: %s", lvl ? "HIGH" : "LOW (held low externally?)");
        if (!lvl) {
            return ESP_ERR_INVALID_STATE;
        }
    }
    log_iox_state(1);
    return ESP_OK;
}

/* ---- init + safe state --------------------------------------------------- */

/*
 * Safe boot state, applied on every boot (cold or warm). Levels follow
 * M5Stack's reference init (M5Tab5-UserDemo, m5tab5_extio_pi4ioe5v6408.cpp)
 * except WLAN_PWR_EN / CAM_RST, which their owners switch on later.
 *   E1.P0 RF_SWITCH  out LOW  internal antenna
 *   E1.P1 SPK_EN     out LOW  amp off (audio requests it while playing)
 *   E1.P2 EXT5V_EN   out HIGH Grove / M5-Bus 5 V on (M5 default, owner "board")
 *   E1.P6 CAM_RST    out LOW  sensor in reset (camera_init releases it)
 *   E2.P0 WLAN_PWR_EN out LOW C6 off (the C6 power-up sequence switches it on)
 *   E2.P3 USB5V_EN   out LOW  USB-A VBUS off
 * LCD_RST / TP_RST are handled by board_lcd_reset() right after this.
 */
static const struct {
    uint8_t chip;        /* 1 = E1 (0x43), 2 = E2 (0x44) */
    uint8_t pin;
    uint8_t level;
    const char *what;    /* for the log */
} k_safe[] = {
    { 1, IOX1_P_RF_SWITCH,   0, "internal antenna" },
    { 1, IOX1_P_SPK_EN,      0, "SPK off" },
    { 1, IOX1_P_CAM_RST,     0, "CAM in reset" },
    { 1, IOX1_P_EXT5V_EN,    1, "EXT5V on" },
    { 2, IOX2_P_WLAN_PWR_EN, 0, "WLAN off" },
    { 2, IOX2_P_USB5V_EN,    0, "USB5V off" },
};

/*
 * Every rule is attempted; each failed write and each pin skipped because its
 * expander is absent gets its own log line. Returns the first write error.
 */
static esp_err_t apply_safe_state(void)
{
    esp_err_t first = ESP_OK;
    int set = 0, failed = 0, skipped = 0;
    for (size_t i = 0; i < sizeof(k_safe) / sizeof(k_safe[0]); i++) {
        pi4ioe_t *d = iox(k_safe[i].chip);
        const char *pin = board_iox_pin_name(k_safe[i].chip, k_safe[i].pin);
        if (!d->present) {
            ESP_LOGW(TAG, "safe state: E%d.P%d %s not set (expander 0x%02X absent): %s NOT guaranteed",
                     k_safe[i].chip, k_safe[i].pin, pin, k_safe[i].chip == 1 ? TAB5_ADDR_IOX1 : TAB5_ADDR_IOX2,
                     k_safe[i].what);
            skipped++;
            continue;
        }
        esp_err_t e = pi4ioe_set_output(d, k_safe[i].pin, k_safe[i].level);
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "safe state: E%d.P%d %s -> %s failed: %s (%s NOT guaranteed)", k_safe[i].chip,
                     k_safe[i].pin, pin, k_safe[i].level ? "HIGH" : "LOW", esp_err_to_name(e), k_safe[i].what);
            if (first == ESP_OK) {
                first = e;
            }
            failed++;
        } else {
            set++;
        }
    }
    /* bookkeeping as before: the state the owners will see */
    if (s_iox[0].present) {
        s_rst_asserted[BOARD_RST_CAM] = true;
        s_owner[BOARD_RAIL_EXT5V][0] = "board";
    }
    if (failed == 0 && skipped == 0) {
        ESP_LOGI(TAG, "safe state: SPK off, CAM in reset, WLAN off, USB5V off, EXT5V on, internal antenna");
    } else {
        ESP_LOGW(TAG, "safe state: %d of %d outputs set, %d failed, %d skipped",
                 set, (int)(sizeof(k_safe) / sizeof(k_safe[0])), failed, skipped);
    }
    return first;
}

esp_err_t board_power_init(void)
{
    if (!s_rail_lock) {
        s_rail_lock = xSemaphoreCreateMutex();
        ESP_RETURN_ON_FALSE(s_rail_lock, ESP_ERR_NO_MEM, TAG, "no mem");
    }
    esp_err_t r1 = pi4ioe_init(&s_iox[0], TAB5_ADDR_IOX1);
    esp_err_t r2 = pi4ioe_init(&s_iox[1], TAB5_ADDR_IOX2);
    ESP_LOGI(TAG, "state found at boot:");
    log_iox_state(1);
    log_iox_state(2);
    esp_err_t s = apply_safe_state();
    log_iox_state(1);
    log_iox_state(2);
    /* RTC backup switch-over + supercap charging (board_rtc.c): part of the known power state on
     * every boot, not only after a time was set; every app passes through here. Not fatal: the
     * board runs without it, the RTC then just loses the time at power-off. */
    esp_err_t rtc = board_rtc_init();
    if (rtc != ESP_OK) {
        ESP_LOGW(TAG, "RTC switch-over / supercap charging not enabled: %s", esp_err_to_name(rtc));
    }
    if (r1 != ESP_OK || r2 != ESP_OK) {
        ESP_LOGE(TAG, "IO expander(s) missing: 0x43=%s 0x44=%s",
                 esp_err_to_name(r1), esp_err_to_name(r2));
        return ESP_ERR_NOT_FOUND;
    }
    return s;
}

const char *board_iox_pin_name(int chip, int pin)
{
    /* documentation/HARDWARE.md (verified directions on hardware 2026-12-03) */
    static const char *const e1[8] = { "RF_SWITCH", "SPK_EN", "EXT5V_EN", "?", "LCD_RST", "TP_RST", "CAM_RST", "HP_DET" };
    static const char *const e2[8] = { "WLAN_PWR_EN", "?", "?", "USB5V_EN", "PWROFF_PULSE", "nCHG_QC_EN", "CHG_STAT", "CHG_EN" };
    if (pin < 0 || pin > 7) {
        return "?";
    }
    return chip == 1 ? e1[pin] : chip == 2 ? e2[pin] : "?";
}

/* ---- generic pin writes (drivers outside the SDK) ---------------------- */

/*
 * The API that owns an expander pin, or NULL for a free one. Derived from the rail and reset
 * tables above, so a pin added there is guarded here too; PWROFF_PULSE belongs to
 * board_pwroff_pulse().
 */
static const char *pin_owner_api(uint8_t chip, uint8_t pin)
{
    for (int r = 0; r < BOARD_RAIL_N; r++) {
        if (k_rail[r].chip == chip && k_rail[r].pin == pin) {
            return "board_rail_set()";
        }
    }
    for (int l = 0; chip == 1 && l < BOARD_RST_N; l++) {   /* reset lines: all on E1 (0x43) */
        if (k_rst[l].pin == pin) {
            return "board_reset_line()";
        }
    }
    if (chip == 2 && pin == IOX2_P_PWROFF_PULSE) {
        return "board_pwroff_pulse()";
    }
    return NULL;
}

esp_err_t board_iox_output_write(uint8_t chip, uint8_t pin, bool level)
{
    ESP_RETURN_ON_FALSE((chip == 1 || chip == 2) && pin <= 7, ESP_ERR_INVALID_ARG, TAG, "E%d.P%d", chip, pin);
    const char *owner = pin_owner_api(chip, pin);
    if (owner) {
        ESP_LOGE(TAG, "E%d.P%d %s is owned: use %s", chip, pin, board_iox_pin_name(chip, pin), owner);
        return ESP_ERR_NOT_ALLOWED;
    }
    pi4ioe_t *d = &s_iox[chip - 1];
    ESP_RETURN_ON_FALSE(d->present, ESP_ERR_INVALID_STATE, TAG, "E%d (0x%02X) absent", chip,
                        chip == 1 ? TAB5_ADDR_IOX1 : TAB5_ADDR_IOX2);
    esp_err_t e = pi4ioe_set_output(d, pin, level);
    ESP_LOGI(TAG, "E%d.P%d %s -> %s%s", chip, pin, board_iox_pin_name(chip, pin), level ? "HIGH" : "LOW",
             e == ESP_OK ? "" : " FAILED");
    return e;
}

/*
 * Vendor power-off sequence (M5Tab5-UserDemo bsp_generate_poweroff_signal):
 * read-modify-write the OUT latch of E2.P4 with pi4ioe_update_bits, 3x
 * { set PWROFF_PULSE, wait 100 ms, clear it, wait 100 ms }, so the other 7
 * bits of the register are never disturbed. Writes the OUT latch only; the
 * pin's meaning stays with the caller.
 */
esp_err_t board_pwroff_pulse(void)
{
    pi4ioe_t *d = &s_iox[1];
    ESP_RETURN_ON_FALSE(d->present, ESP_ERR_INVALID_STATE, TAG, "IOX2 (0x44) absent");
    const uint8_t m = 1u << IOX2_P_PWROFF_PULSE;
    esp_err_t e;
    for (int i = 0; i < 3; i++) {
        if ((e = pi4ioe_update_bits(d, PI4IOE_REG_OUT, m, m)) != ESP_OK) {
            ESP_LOGE(TAG, "PWROFF_PULSE: set %d/3 FAILED: %s", i + 1, esp_err_to_name(e));
            return e;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
        if ((e = pi4ioe_update_bits(d, PI4IOE_REG_OUT, m, 0)) != ESP_OK) {
            ESP_LOGE(TAG, "PWROFF_PULSE: clear %d/3 FAILED: %s", i + 1, esp_err_to_name(e));
            return e;
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    ESP_LOGI(TAG, "PWROFF_PULSE sent: E2.P%d %s, 3 cycles x 100 ms per phase",
             IOX2_P_PWROFF_PULSE, board_iox_pin_name(2, IOX2_P_PWROFF_PULSE));
    return ESP_OK;
}
