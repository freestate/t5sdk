/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Tab5 Keyboard driver. Protocol ("string mode", M5Stack M5Tab5-Keyboard-UserDemo, MIT):
 *   REG 0x10 = 2           string mode
 *   INT_STA 0x01 bit 2     characters pending; cleared by writing 0
 *   EVENT_NUM 0x02         number of pending events
 *   CHAR_EVENT_LEN 0x40    length of the next event
 *   CHAR_EVENT_BASE 0x50   [modifier, chars...]
 * Every event is NUL-terminated and the length includes the NUL (verified on
 * hardware: "y" = [79 00], len 2). A printable key is one character; special
 * keys arrive as their lower-case name (verified: "backspace", "del", "esc",
 * "tab", "up"; Enter, Down/Left/Right not seen yet), and the modifier byte is 0 none, 1 Ctrl, 4 Alt, 5 Ctrl+Alt
 * (M5Stack demo ui_page_string.cpp). Alt alone sends no event. Names are mapped
 * to control codes here (see kbd.h); unknown names are dropped and logged, never
 * typed. Every plain key goes to the character queue (kbd_read) and, as press +
 * release, to the event queue (kbd_read_events). Ctrl/Alt chords go to the event
 * queue only, with the modifiers (chord_key()); one that resolves to no key is
 * dropped and logged.
 * Verified on hardware: the keyboard answers at 0x6D and INT (G50) was low
 * while plugged in. INT behaviour on key presses is not verified, so INT only
 * wakes the task early: presence is the ACK on 0x6D, and events are also
 * polled every CONFIG_KBD_POLL_MS while the keyboard is present.
 */
#include <string.h>
#include <strings.h>
#include <stdio.h>
#include "kbd.h"
#include "board.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_check.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

static const char *TAG = "kbd";

#define REG_INT_STA     0x01
#define REG_EVENT_NUM   0x02
#define REG_EVENT_LEN   0x40
#define REG_EVENT_BASE  0x50
#define REG_MODE        0x10
#define MODE_STRING     2
#define STA_CHARS       0x04
#define XFER_MS         CONFIG_TAB5_I2C_XFER_TIMEOUT_MS
#define TASK_STACK      3072
#define TASK_PRIO       3

static i2c_master_bus_handle_t s_bus;
static bool s_own_bus;                   /* false: the caller's bus (kbd_init_on_bus) */
static i2c_master_dev_handle_t s_dev;
static QueueHandle_t s_q;
static QueueHandle_t s_evq;              /* kbd_event_t, press + release per key */
static TaskHandle_t s_task;
static volatile bool s_present;
static volatile uint32_t s_changes;

bool kbd_ready(void) { return s_task != NULL; }
bool kbd_present(void) { return s_present; }
uint32_t kbd_presence_changes(void) { return s_changes; }
uint8_t kbd_addr(void) { return CONFIG_KBD_I2C_ADDR; }
int kbd_int_level(void) { return gpio_get_level(TAB5_KBD_INT); }

int kbd_read(char *out, int max)
{
    int n = 0;
    if (s_q) {
        while (n < max - 1 && xQueueReceive(s_q, &out[n], 0) == pdTRUE) {
            n++;
        }
    }
    if (max > 0) {
        out[n] = 0;
    }
    return n;
}

int kbd_read_events(kbd_event_t *out, int max)
{
    int n = 0;
    if (s_evq) {
        while (n < max && xQueueReceive(s_evq, &out[n], 0) == pdTRUE) {
            n++;
        }
    }
    return n;
}

void kbd_flush(void)
{
    if (s_q) {
        xQueueReset(s_q);
    }
    if (s_evq) {
        xQueueReset(s_evq);
    }
}

/* one key: the character stream (plain keys only) and press + release on the event stream */
static void emit(char key, uint8_t mods)
{
    if (mods == 0 && s_q) {
        xQueueSend(s_q, &key, 0);                /* full queue: drop (nobody is reading) */
    }
    if (s_evq) {
        kbd_event_t ev = { .key = key, .mods = mods, .pressed = true };
        xQueueSend(s_evq, &ev, 0);
        ev.pressed = false;
        xQueueSend(s_evq, &ev, 0);
    }
}

static void IRAM_ATTR int_isr(void *arg)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(s_task, &woken);   /* only wake the task: no I2C here */
    portYIELD_FROM_ISR(woken);
}

static esp_err_t rd(uint8_t reg, uint8_t *b, size_t n)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, b, n, XFER_MS);
}

static esp_err_t wr(uint8_t reg, uint8_t v)
{
    const uint8_t b[2] = { reg, v };
    return i2c_master_transmit(s_dev, b, 2, XFER_MS);
}

static void set_present(bool p)
{
    if (p == s_present) {
        return;
    }
    if (p) {
        i2c_device_config_t dc = { .dev_addr_length = I2C_ADDR_BIT_LEN_7, .device_address = CONFIG_KBD_I2C_ADDR,
                                   .scl_speed_hz = 100000 };
        if (i2c_master_bus_add_device(s_bus, &dc, &s_dev) != ESP_OK) {
            return;
        }
        if (wr(REG_MODE, MODE_STRING) != ESP_OK) {
            i2c_master_bus_rm_device(s_dev);
            s_dev = NULL;
            return;
        }
        wr(REG_INT_STA, 0);
        xQueueReset(s_q);
        if (s_evq) {
            xQueueReset(s_evq);
        }
        ESP_LOGI(TAG, "plugged in @0x%02X, string mode on", CONFIG_KBD_I2C_ADDR);
    } else {
        if (s_dev) {
            i2c_master_bus_rm_device(s_dev);
            s_dev = NULL;
        }
        ESP_LOGI(TAG, "removed");
    }
    s_present = p;
    s_changes++;
}

/* special-key names (string mode) -> codes delivered by kbd_read(); case-insensitive */
static const struct {
    const char *name;
    char code;
} k_names[] = {
    { "BACKSPACE", KBD_KEY_BACKSPACE }, { "BKSP", KBD_KEY_BACKSPACE }, { "BACK", KBD_KEY_BACKSPACE },
    { "DEL", KBD_KEY_DEL }, { "DELETE", KBD_KEY_DEL },
    { "ESC", KBD_KEY_ESC }, { "ESCAPE", KBD_KEY_ESC },
    { "ENTER", KBD_KEY_ENTER }, { "RETURN", KBD_KEY_ENTER },
    { "TAB", KBD_KEY_TAB },
    { "UP", KBD_KEY_UP }, { "DOWN", KBD_KEY_DOWN }, { "LEFT", KBD_KEY_LEFT }, { "RIGHT", KBD_KEY_RIGHT },
};

static char name_key(const char *name)
{
    for (size_t i = 0; i < sizeof(k_names) / sizeof(k_names[0]); i++) {
        if (!strcasecmp(name, k_names[i].name)) {
            return k_names[i].code;
        }
    }
    return 0;
}

/* The key of a Ctrl / Alt chord, 0 if none. Seen on hardware (DeckOS, Tab5 Keyboard,
 * 2026-12-08): Ctrl+S / Ctrl+Z arrive with mod 0x01 and TWO characters, the first one printable
 * (len 2 without the NUL inside it); resolved as below, Ctrl+S / Ctrl+Z then worked. Accepted:
 *   one character  - a letter (case folded: the chord is the key, not the text), a control byte
 *                    0x01..0x1A (Ctrl+letter in ASCII) back to its letter, the KBD_KEY_* bytes
 *                    as themselves, or any other printable character;
 *   a key name     - "left", "enter", ... (Ctrl+Left);
 *   two characters - the caret form "^S", or a letter followed by a stray byte. */
static char chord_key(const char *name, size_t n)
{
    unsigned char c = (unsigned char)name[0];
    if (n == 1) {
        if (c == '\n') {
            return KBD_KEY_ENTER;
        }
        if (c == KBD_KEY_BACKSPACE || c == KBD_KEY_TAB || c == KBD_KEY_ENTER || c == KBD_KEY_ESC ||
            c == KBD_KEY_DEL) {
            return (char)c;
        }
        if (c >= 0x01 && c <= 0x1A) {
            c = (unsigned char)('a' + c - 1);
        }
    } else {
        const char k = name_key(name);
        if (k) {
            return k;
        }
        if (n != 2) {
            return 0;
        }
        if (c == '^') {
            c = (unsigned char)name[1];
        }
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))) {
            return 0;
        }
    }
    if (c >= 'A' && c <= 'Z') {
        c = (unsigned char)(c - 'A' + 'a');
    }
    return (c >= 0x20 && c <= 0x7E) ? (char)c : 0;
}

static void deliver(uint8_t mod, const uint8_t *str, uint8_t len)
{
    char name[16];
    memcpy(name, str, len);
    name[len] = 0;
    char hex[3 * 16 + 1] = "";
    for (int i = 0; i < len; i++) {
        snprintf(hex + 3 * i, 4, "%02X ", str[i]);
    }
    ESP_LOGD(TAG, "event: mod 0x%02X len %u [%s] \"%s\"", mod, len, hex, name);
    const size_t n = strnlen(name, len);         /* the length includes the terminating NUL */
    if (mod != 0) {                              /* Ctrl / Alt chord: event stream only */
        const char key = n ? chord_key(name, n) : 0;
        if (!key) {
            ESP_LOGI(TAG, "ignored: mod 0x%02X \"%s\"", mod, name);
            return;
        }
        ESP_LOGD(TAG, "chord mod 0x%02X -> key 0x%02X", mod, (uint8_t)key);
        emit(key, mod & (KBD_MOD_CTRL | KBD_MOD_ALT));
        return;
    }
    if (n == 0) {
        return;
    }
    if (n == 1) {                                /* printable character (Shift is applied by the keyboard) */
        emit(name[0], 0);
        return;
    }
    const char k = name_key(name);
    if (k) {
        ESP_LOGD(TAG, "key \"%s\" -> 0x%02X", name, (uint8_t)k);
        emit(k, 0);
        return;
    }
    ESP_LOGI(TAG, "ignored: unknown key \"%s\"", name);
}

static void read_events(void)
{
    uint8_t sta = 0, cnt = 0;
    if (rd(REG_INT_STA, &sta, 1) != ESP_OK || !(sta & STA_CHARS)) {
        return;
    }
    if (rd(REG_EVENT_NUM, &cnt, 1) == ESP_OK) {
        for (int e = 0; e < cnt && e < 16; e++) {
            uint8_t len = 0, buf[16];
            if (rd(REG_EVENT_LEN, &len, 1) != ESP_OK || len == 0 || len > 15 || rd(REG_EVENT_BASE, buf, len + 1) != ESP_OK) {
                break;
            }
            deliver(buf[0], &buf[1], len);
        }
    }
    wr(REG_INT_STA, 0);
}

/* Presence-check state, owned by the kbd task (statics so the host tests can drive presence_tick). */
static int64_t s_next_presence;          /* next scheduled check (esp_timer µs) */
static int64_t s_next_int_probe;         /* earliest INT-triggered check while absent */
static int s_backoff_ms;                 /* extra delay after a probe timeout (stuck bus) */
static bool s_timeout_reported;          /* caller's bus: timeout logged for this episode */

/* One presence decision. woke: the task was woken by an INT edge. Probes when the scheduled check
 * is due, or on an INT edge while absent - unless backing off after a timeout, or less than
 * CONFIG_KBD_INT_PROBE_MIN_MS after the previous probe (F3-16: a chattering INT on a half-plugged
 * connector must not turn into back-to-back probes that keep this prio-3 task busy). */
static void presence_tick(bool woke)
{
    const int64_t now = esp_timer_get_time();
    const bool int_probe = woke && !s_present && s_backoff_ms == 0 && now >= s_next_int_probe;
    if (now < s_next_presence && !int_probe) {
        return;
    }
    /* presence = ACK on the fixed address (one probe, ~0.1 ms on its own bus).
     * INT is only a wake-up hint: its behaviour on key events is unverified. */
    const esp_err_t e = i2c_master_probe(s_bus, CONFIG_KBD_I2C_ADDR, XFER_MS);
    s_next_int_probe = now + (int64_t)CONFIG_KBD_INT_PROBE_MIN_MS * 1000;
    if (e == ESP_ERR_TIMEOUT) {                  /* stuck bus (half-plugged connector?) */
        s_backoff_ms = 4000;
        if (s_own_bus) {
            ESP_LOGW(TAG, "bus timeout, resetting; next check in %d ms", CONFIG_KBD_PRESENCE_MS + s_backoff_ms);
            i2c_master_bus_reset(s_bus);
        } else if (!s_timeout_reported) {
            /* F3-7: the caller's bus may carry other devices and tasks, and i2c_master_bus_reset takes
             * no driver lock (HARDWARE_TRAPS #5): never reset it, only back off. Recovery is the
             * owner's job. Logged once per stuck episode. */
            ESP_LOGW(TAG, "bus timeout on the caller's bus: not resetting it; checking every %d ms",
                     CONFIG_KBD_PRESENCE_MS + s_backoff_ms);
            s_timeout_reported = true;
        }
    } else {
        s_backoff_ms = 0;
        s_timeout_reported = false;
    }
    s_next_presence = now + (int64_t)(CONFIG_KBD_PRESENCE_MS + s_backoff_ms) * 1000;
    set_present(e == ESP_OK);
}

static void kbd_task(void *arg)
{
    for (;;) {
        /* wake on INT edges, or poll: fast while present, slow otherwise */
        const uint32_t woke = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(s_present ? CONFIG_KBD_POLL_MS : CONFIG_KBD_PRESENCE_MS));
        presence_tick(woke != 0);
        if (s_present) {
            read_events();
        } else if (woke) {
            /* absent and woken by INT: sleep out the probe window, so a chattering INT costs at most
             * one wake-up (and one probe) per CONFIG_KBD_INT_PROBE_MIN_MS; edges meanwhile stay
             * pending and wake the next round at once */
            vTaskDelay(pdMS_TO_TICKS(CONFIG_KBD_INT_PROBE_MIN_MS));
        }
    }
}

esp_err_t kbd_init(void)
{
    return kbd_init_on_bus(NULL);
}

esp_err_t kbd_init_on_bus(i2c_master_bus_handle_t bus)
{
    if (s_task) {
        return (bus == NULL || bus == s_bus) ? ESP_OK : ESP_ERR_INVALID_STATE;
    }
    gpio_config_t intc = {
        .pin_bit_mask = BIT64(TAB5_KBD_INT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&intc), TAG, "INT G%d", TAB5_KBD_INT);
    if (bus) {                                    /* the caller's bus wins: no own bus, no recovery, no reset */
        s_bus = bus;
        s_own_bus = false;
    } else {
        ESP_RETURN_ON_FALSE(board_i2c_bus_recover(TAB5_KBD_SDA, TAB5_KBD_SCL), ESP_ERR_INVALID_STATE, TAG,
                            "G%d/G%d stuck low", TAB5_KBD_SDA, TAB5_KBD_SCL);
        i2c_master_bus_config_t cfg = {
            .i2c_port = TAB5_KBD_I2C_PORT,
            .sda_io_num = TAB5_KBD_SDA,
            .scl_io_num = TAB5_KBD_SCL,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        ESP_RETURN_ON_ERROR(i2c_new_master_bus(&cfg, &s_bus), TAG, "I2C%d", TAB5_KBD_I2C_PORT);
        s_own_bus = true;
    }
    s_q = xQueueCreate(64, sizeof(char));
    ESP_RETURN_ON_FALSE(s_q, ESP_ERR_NO_MEM, TAG, "queue");
    s_evq = xQueueCreate(64, sizeof(kbd_event_t));   /* 32 keys, press + release each */
    ESP_RETURN_ON_FALSE(s_evq, ESP_ERR_NO_MEM, TAG, "event queue");
    /* The stack goes to PSRAM when the config allows it (CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM,
     * IDF freertos/Kconfig, default y with SPIRAM): the task never runs with the cache disabled
     * (I2C, queues, log only). xTaskCreateWithCaps keeps the TCB internal, so the INT ISR's notify
     * is unaffected. Internal RAM stays the fallback (no PSRAM, or PSRAM full). */
    bool created = false;
#if CONFIG_SPIRAM && CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM
    created = xTaskCreateWithCaps(kbd_task, "kbd", TASK_STACK, NULL, TASK_PRIO, &s_task,
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS;
    if (!created) {
        ESP_LOGW(TAG, "no PSRAM for the task stack: internal RAM");
    }
#endif
    if (!created) {
        created = xTaskCreate(kbd_task, "kbd", TASK_STACK, NULL, TASK_PRIO, &s_task) == pdPASS;
    }
    ESP_RETURN_ON_FALSE(created, ESP_ERR_NO_MEM, TAG, "task");
    esp_err_t e = gpio_install_isr_service(0);
    ESP_RETURN_ON_FALSE(e == ESP_OK || e == ESP_ERR_INVALID_STATE, e, TAG, "isr service");
    ESP_RETURN_ON_ERROR(gpio_isr_handler_add(TAB5_KBD_INT, int_isr, NULL), TAG, "isr");
    xTaskNotifyGive(s_task);                      /* first presence check right away */
    if (s_own_bus) {
        ESP_LOGI(TAG, "ready: I2C%d G%d/G%d, INT G%d, addr 0x%02X", TAB5_KBD_I2C_PORT, TAB5_KBD_SDA, TAB5_KBD_SCL,
                 TAB5_KBD_INT, CONFIG_KBD_I2C_ADDR);
    } else {
        ESP_LOGI(TAG, "ready: caller's bus, INT G%d, addr 0x%02X", TAB5_KBD_INT, CONFIG_KBD_I2C_ADDR);
    }
    return ESP_OK;
}
