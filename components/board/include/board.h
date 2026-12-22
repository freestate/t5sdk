/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Board support layer of the t5sdk for the M5Stack Tab5.
 *
 * All functions are bounded in time: every I2C access uses
 * CONFIG_TAB5_I2C_XFER_TIMEOUT_MS, and no function waits on hardware
 * without a deadline.
 *
 * The IO expanders are private to this component: rails and reset lines are
 * switched through board_rail_set() / board_reset_line(), generic pins through
 * board_iox_output_write() / board_pwroff_pulse(), reads use board_iox_snapshot().
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#include "esp_err.h"
#include "driver/i2c_master.h"
#include "board_pins.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Internal I2C bus (G31/G32) ---------------------------------------- */

/** Recover the bus if a slave holds SDA low, then create the I2C master bus. */
esp_err_t board_i2c_init(void);
/** Raw bus handle for drivers that need one (esp_codec_dev, esp_video). Transfers made with it
 *  bypass the board_i2c lock and are not serialised against a bus recovery. */
i2c_master_bus_handle_t board_i2c_bus(void);

/** Address-only probe (ACK check) with the configured timeout. */
esp_err_t board_i2c_probe(uint8_t addr);
/** 8-bit register read/write. */
esp_err_t board_i2c_read_reg(uint8_t addr, uint8_t reg, uint8_t *buf, size_t len);
esp_err_t board_i2c_write_reg(uint8_t addr, uint8_t reg, uint8_t val);
/** Burst write: reg followed by len data bytes (max 64). */
esp_err_t board_i2c_write(uint8_t addr, uint8_t reg, const uint8_t *buf, size_t len);
/** 16-bit (big-endian) register-address read, used by the ST712x touch IC. */
esp_err_t board_i2c_read_reg16(uint8_t addr, uint16_t reg, uint8_t *buf, size_t len);
/** Generic bounded transfer for drivers outside the SDK with their own buffer layout: transmit
 *  tx (may be empty), then receive rx when rxlen > 0. Runs under the same mutex as every
 *  board_i2c transaction and recovery (HARDWARE_TRAPS #5). */
esp_err_t board_i2c_xfer(uint8_t addr, const uint8_t *tx, size_t txlen, uint8_t *rx, size_t rxlen,
                         uint32_t timeout_ms);

/** Clock out up to 9 SCL pulses + STOP if SDA is held low. Returns true if the bus is idle afterwards. */
bool board_i2c_bus_recover(gpio_num_t sda, gpio_num_t scl);
/** True if the last bus recovery at init had to clock out a stuck slave. */
bool board_i2c_was_recovered(void);

/*
 * Runtime recovery: a transaction that times out, or fails while SDA/SCL are
 * held low, triggers i2c_master_bus_reset() (9 SCL clocks + STOP + controller
 * reset), at most once per CONFIG_TAB5_I2C_RECOVER_MIN_MS.
 */
/** Failed transactions to `addr` since boot. */
uint32_t board_i2c_errors(uint8_t addr);
/** Runtime bus recoveries since boot. */
uint32_t board_i2c_recoveries(void);
/** Force a bus recovery now (test action). */
esp_err_t board_i2c_recover_now(void);

/* ---- IO expanders ------------------------------------------------------- */

/** Probe both PI4IOE5V6408 expanders and put every output this firmware owns into its
 *  safe boot state (see board_power.c), on whichever expander answers, then enable the RTC's
 *  backup switch-over and supercap charging (board_rtc_init(); a failure is logged, not
 *  returned). Returns ESP_ERR_NOT_FOUND if an expander is missing (tab5_init() treats that as
 *  fatal). */
esp_err_t board_power_init(void);
/** chip 1 = 0x43, chip 2 = 0x44. */
bool board_iox_present(int chip);
/** ID/control register as read at init (bits [7:5] manufacturer, [4:2] FW rev). */
uint8_t board_iox_id(int chip);
/** True if the ID register carries the PI4IOE5V6408 manufacturer code. */
bool board_iox_id_ok(uint8_t id);

typedef struct {
    bool ok;
    uint8_t dir, out, hiz, pen, psel, in;
} board_iox_regs_t;

/** Read all pin registers of one expander. */
esp_err_t board_iox_snapshot(int chip, board_iox_regs_t *r);
/** Pin is actively driven (output, not hi-Z). */
static inline bool board_iox_driven(const board_iox_regs_t *r, int p)
{
    return ((r->dir >> p) & 1) && !((r->hiz >> p) & 1);
}
/** Driven output -> its latch; input / hi-Z -> the pin level. */
static inline int board_iox_level(const board_iox_regs_t *r, int p)
{
    return board_iox_driven(r, p) ? (r->out >> p) & 1 : (r->in >> p) & 1;
}
/** Schematic name of an expander pin (chip 1 = 0x43, 2 = 0x44), "?" if unknown. */
const char *board_iox_pin_name(int chip, int pin);
/** Drive one free expander pin as a push-pull output (chip 1 = 0x43, 2 = 0x44; pin 0..7): a
 *  read-modify-write under the per-chip expander lock, so the other pins are not disturbed.
 *  Pin meaning stays with the caller (map charger, antenna, ... lines via the documented
 *  IOX1_P_* / IOX2_P_* constants in board_pins.h). ESP_ERR_NOT_ALLOWED, nothing written, for a
 *  pin an API owns: the rails (board_rail_set()), the reset lines LCD_RST / TP_RST / CAM_RST
 *  (board_reset_line()) and PWROFF_PULSE (board_pwroff_pulse()). */
esp_err_t board_iox_output_write(uint8_t chip, uint8_t pin, bool level);
/** Vendor power-off pulse (M5Tab5-UserDemo bsp_generate_poweroff_signal): PWROFF_PULSE (E2.P4)
 *  via OUT-latch read-modify-write, 3x { set, 100 ms, clear, 100 ms }. The only way the SDK
 *  drives that pin; it is never called implicitly. Not yet verified on hardware. */
esp_err_t board_pwroff_pulse(void);

/* ---- Rails (enables on the expanders), shared by owners ------------------ */

typedef enum {
    BOARD_RAIL_SPK = 0,     /* SPK_EN     0x43 P1, NS4150B speaker amp      */
    BOARD_RAIL_EXT5V,       /* EXT5V_EN   0x43 P2, Grove / M5-Bus 5 V       */
    BOARD_RAIL_USB5V,       /* USB5V_EN   0x44 P3, USB-A VBUS               */
    BOARD_RAIL_WLAN,        /* WLAN_PWR_EN 0x44 P0, ESP32-C6 supply         */
    BOARD_RAIL_N,
} board_rail_t;

/**
 * Request (on) or release (off) a rail for `owner` (a short static string).
 * The rail is physically on while at least one owner holds it. Requests are
 * idempotent per owner. A rail is never switched off while another owner holds it.
 * EXT5V starts on with the owner "board" (safe state). ESP_ERR_NO_MEM if the rail's
 * owner table is full.
 */
esp_err_t board_rail_set(board_rail_t rail, const char *owner, bool on);
/** Number of owners holding the rail. */
int board_rail_users(board_rail_t rail);
const char *board_rail_name(board_rail_t rail);

/* ---- Reset lines -------------------------------------------------------- */

typedef enum {
    BOARD_RST_LCD = 0,      /* LCD_RST 0x43 P4: asserted = driven low, released = input + pull-up */
    BOARD_RST_TP,           /* TP_RST  0x43 P5 */
    BOARD_RST_CAM,          /* CAM_RST 0x43 P6 */
    BOARD_RST_N,
} board_reset_t;

esp_err_t board_reset_line(board_reset_t line, bool asserted);
/** Last state set by this firmware (CAM_RST starts asserted: safe state). */
bool board_reset_asserted(board_reset_t line);

/**
 * Reset the ST7121 panel (and its TDDI touch):
 *   LCD_RST and TP_RST asserted for CONFIG_TAB5_LCD_RST_LOW_MS,
 *   then LCD_RST released to INPUT + PULL-UP (never actively driven high),
 *   TP_RST released, followed by CONFIG_TAB5_LCD_RST_SETTLE_MS.
 * ESP_ERR_INVALID_STATE if LCD_RST still reads low afterwards (held low externally).
 */
esp_err_t board_lcd_reset(void);

/* ---- ESP32-C6 co-processor -------------------------------------------- */

/**
 * Power the C6 in the safe order: RESET (G15) low -> WLAN_PWR_EN on -> settle ->
 * SDIO pull-ups. RESET stays low (esp_hosted takes it over). Idempotent.
 */
esp_err_t board_c6_power_on(void);
/** First thing in app_main: stop the SDMMC driver's D3 (G8) high drive into the still unpowered C6. */
void board_c6_early_pins(void);
bool board_c6_powered(void);
/** Release RESET (G15) high: only without esp_hosted, which owns RESET otherwise. */
esp_err_t board_c6_release_reset(void);

/* ---- SDMMC controller (slot 0 microSD, slot 1 ESP32-C6) ------------------ */

/** Hold while initialising or releasing an SDMMC slot (sdmmc_host_init / _init_slot /
 *  _deinit_slot are not thread-safe). Used by net (esp_hosted) and storage. false on timeout. */
bool board_sdmmc_lock(uint32_t timeout_ms);
void board_sdmmc_unlock(void);

/* ---- INA226 power monitor (0x41, battery side, 5 mOhm shunt) ------------ */

typedef struct {
    int bus_mv;             /* bus voltage, mV */
    int32_t shunt_uv;       /* shunt voltage, uV (signed) */
    int32_t current_ma;     /* shunt_uv / R_shunt, mA (signed) */
    int32_t power_mw;       /* bus voltage x current, mW (sign of the current; computed, not the
                               INA226 power register: the calibration register is not used) */
} board_power_reading_t;

/** Configure averaging / conversion time (idempotent). */
esp_err_t board_ina226_init(void);
esp_err_t board_ina226_read(board_power_reading_t *r);
/** Manufacturer (0x5449 "TI") and die ID (0x2260). */
esp_err_t board_ina226_id(uint16_t *mfr, uint16_t *die);

/* ---- RX8130CE RTC (stores UTC) ------------------------------------------ */

typedef struct {
    uint8_t raw[7];         /* 0x10..0x16 BCD: sec min hour wday(one-hot) day month year */
    uint8_t flags;          /* 0x1D */
    bool vlf;               /* voltage-low flag: backup power was lost, time invalid */
    bool bcd_valid;         /* registers hold a plausible datasheet-encoded date and time */
    bool factory_format;    /* the M5Stack factory encoding (month 0..11, BCD weekday): not valid */
} board_rtc_status_t;

/** Enable the backup switch-over and supercap charging: CTRL1 (0x1F) |= INIEN | CHGEN, a
 *  read-modify-write that keeps the other bits and writes only when a bit is missing; a failed
 *  read writes nothing. Never touches the time or VLF. board_power_init() calls it on every boot
 *  (a failure there is logged, not fatal); idempotent. */
esp_err_t board_rtc_init(void);
esp_err_t board_rtc_status(board_rtc_status_t *st);
/** ESP_ERR_INVALID_STATE if the RTC holds no valid time (never set, or VLF set). */
esp_err_t board_rtc_get_utc(struct tm *t);
/** Writes the time, enables INIEN | CHGEN (as board_rtc_init) and clears VLF.
 *  ESP_ERR_INVALID_ARG, nothing written, unless 2000 <= year <= 2099 (tm_year 100..199),
 *  tm_mon 0..11, tm_mday 1..days of that month, tm_hour 0..23, tm_min 0..59, tm_sec 0..59
 *  (no leap second: the RTC cannot hold 60) and tm_wday 0..6. A failed CTRL1 read aborts before
 *  any write. */
esp_err_t board_rtc_set_utc(const struct tm *t);

#ifdef __cplusplus
}
#endif
