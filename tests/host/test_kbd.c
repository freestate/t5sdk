/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host unit test for components/kbd/kbd.c — the pure key-mapping logic
 * (deliver: printable / special-name / modifier-drop / unknown-drop) and the
 * queue read/flush path. No hardware: kbd.c's FreeRTOS/i2c/gpio calls resolve
 * to the functional fakes in tests/host/stubs/; the kbd chip is modelled as a
 * register file the fakes read/write.
 *
 * Testable logic under the hood:
 *   deliver(mod, str, len):
 *     - len==1            -> the printable char is queued
 *     - name in k_names[] -> mapped to its KBD_KEY_* code and queued
 *     - mod != 0          -> a chord: event stream only, with the modifiers
 *     - unknown name      -> dropped
 */
#include "mini_test.h"

#include <stdint.h>
#include <string.h>

#include "esp_err.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

/* ---- gpio fakes --------------------------------------------------------- */
static int gpio_lvl[64];
esp_err_t gpio_config(const gpio_config_t *cfg) { (void)cfg; return ESP_OK; }
esp_err_t gpio_install_isr_service(int flags) { (void)flags; return ESP_OK; }
esp_err_t gpio_isr_handler_add(gpio_num_t n, gpio_isr_t f, void *arg) { (void)n; (void)f; (void)arg; return ESP_OK; }

/* ---- FreeRTOS task fakes: kbd_init() links, the task never runs on host - */
static int caps_calls, internal_calls, caps_ok = 1;
static uint32_t caps_seen;
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, uint32_t depth, void *p, unsigned int prio, TaskHandle_t *h)
{
    (void)fn; (void)name; (void)depth; (void)p; (void)prio;
    internal_calls++;
    if (h) *h = (TaskHandle_t)1;
    return pdPASS;
}
BaseType_t xTaskCreateWithCaps(void (*fn)(void *), const char *name, uint32_t depth, void *p, unsigned int prio,
                               TaskHandle_t *h, uint32_t caps)
{
    (void)fn; (void)name; (void)depth; (void)p; (void)prio;
    caps_calls++;
    caps_seen = caps;
    if (!caps_ok) return 0;
    if (h) *h = (TaskHandle_t)2;
    return pdPASS;
}
void vTaskDelay(TickType_t ticks) { (void)ticks; }
BaseType_t ulTaskNotifyTake(BaseType_t clear, TickType_t wait) { (void)clear; (void)wait; return 0; }
BaseType_t xTaskNotifyGive(TaskHandle_t t) { (void)t; return pdPASS; }
void vTaskNotifyGiveFromISR(TaskHandle_t t, BaseType_t *woken) { (void)t; if (woken) *woken = pdFALSE; }

/* ---- board fake: bus recovery always succeeds --------------------------- */
static int recover_calls, new_bus_calls;
bool board_i2c_bus_recover(gpio_num_t sda, gpio_num_t scl) { (void)sda; (void)scl; recover_calls++; return true; }
int gpio_get_level(gpio_num_t n) { return gpio_lvl[n]; }

/* ---- i2c fakes (kbd chip register model) -------------------------------- */
static uint8_t kbd_regs[0x60];
/* i2c_master_probe result: ESP_OK present, ESP_ERR_NOT_FOUND absent (NACK), ESP_ERR_TIMEOUT stuck bus */
static esp_err_t probe_ret = ESP_OK;
static int probe_calls, reset_calls;
static i2c_master_bus_handle_t reset_bus;
esp_err_t i2c_new_master_bus(const i2c_master_bus_config_t *cfg, i2c_master_bus_handle_t *out) { (void)cfg; new_bus_calls++; *out = (i2c_master_bus_handle_t)1; return ESP_OK; }
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t b, const i2c_device_config_t *c, i2c_master_dev_handle_t *out) { (void)b; (void)c; *out = (i2c_master_dev_handle_t)1; return ESP_OK; }
esp_err_t i2c_master_bus_rm_device(i2c_master_dev_handle_t d) { (void)d; return ESP_OK; }
esp_err_t i2c_master_probe(i2c_master_bus_handle_t b, uint16_t a, int t) { (void)b; (void)a; (void)t; probe_calls++; return probe_ret; }
esp_err_t i2c_master_bus_reset(i2c_master_bus_handle_t b) { reset_calls++; reset_bus = b; return ESP_OK; }
esp_err_t i2c_master_transmit(i2c_master_dev_handle_t d, const uint8_t *tx, size_t len, uint32_t t)
{
    (void)d; (void)t;
    if (len >= 2) kbd_regs[tx[0]] = tx[1]; /* single-byte write: reg,value */
    return ESP_OK;
}
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t d, const uint8_t *tx, size_t tx_len, uint8_t *rx, size_t rx_len, uint32_t t)
{
    (void)d; (void)t;
    for (size_t i = 0; i < rx_len; i++) rx[i] = kbd_regs[tx[0] + i]; /* sequential read */
    return ESP_OK;
}

/* Pull kbd.c in: its statics (s_q, s_present, s_changes, deliver, ...) become
 * directly testable, and its function definitions resolve against the fakes above. */
#include "../../components/kbd/kbd.c"

static void test_deliver_printable(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    deliver(0, (const uint8_t *)"y", 1);
    char buf[16] = { 0 };
    int n = kbd_read(buf, 16);
    TEST_EQ(n, 1);
    TEST_EQ((int)buf[0], (int)'y');
}

static void test_deliver_backspace(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    deliver(0, (const uint8_t *)"backspace", 9);
    char buf[16] = { 0 };
    int n = kbd_read(buf, 16);
    TEST_EQ(n, 1);
    TEST_EQ((int)buf[0], (int)KBD_KEY_BACKSPACE);
}

static void test_deliver_enter_esc_tab(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    deliver(0, (const uint8_t *)"enter", 5);
    deliver(0, (const uint8_t *)"esc", 3);
    deliver(0, (const uint8_t *)"tab", 3);
    char buf[16] = { 0 };
    int n = kbd_read(buf, 16);
    TEST_EQ(n, 3);
    TEST_EQ((int)buf[0], (int)KBD_KEY_ENTER);
    TEST_EQ((int)buf[1], (int)KBD_KEY_ESC);
    TEST_EQ((int)buf[2], (int)KBD_KEY_TAB);
}

static void test_deliver_modifier_not_in_char_stream(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    deliver(1, (const uint8_t *)"c", 1); /* Ctrl+c: a chord, never typed as text */
    char buf[16] = { 0 };
    TEST_EQ(kbd_read(buf, 16), 0);
}

/* one chord -> its press + release on the event stream; *key / *mods of the press */
static int chord(uint8_t mod, const char *s, uint8_t len, char *key, uint8_t *mods)
{
    s_q = xQueueCreate(64, sizeof(char));
    s_evq = xQueueCreate(64, sizeof(kbd_event_t));
    deliver(mod, (const uint8_t *)s, len);
    kbd_event_t ev[4];
    const int n = kbd_read_events(ev, 4);
    char buf[4];
    TEST_EQ(kbd_read(buf, 4), 0);                      /* never in the char stream */
    *key = n ? ev[0].key : 0;
    *mods = n ? ev[0].mods : 0xFF;
    if (n == 2) {
        TEST_TRUE(ev[0].pressed);
        TEST_FALSE(ev[1].pressed);
    }
    s_evq = NULL;
    return n;
}

static void test_chords_on_the_event_stream(void)
{
    char k;
    uint8_t m;
    TEST_EQ(chord(KBD_MOD_CTRL, "s", 2, &k, &m), 2);   /* Ctrl+S, one character */
    TEST_EQ((int)k, (int)'s');
    TEST_EQ((int)m, KBD_MOD_CTRL);
    TEST_EQ(chord(KBD_MOD_CTRL, "Z", 2, &k, &m), 2);   /* case folded */
    TEST_EQ((int)k, (int)'z');
    TEST_EQ(chord(KBD_MOD_CTRL, "\x13", 2, &k, &m), 2);/* ASCII Ctrl+S control byte */
    TEST_EQ((int)k, (int)'s');
    TEST_EQ(chord(KBD_MOD_CTRL, "^S", 3, &k, &m), 2);  /* caret form */
    TEST_EQ((int)k, (int)'s');
    const uint8_t stray[2] = { 'z', 0x7F };            /* letter + stray byte, the NUL outside len */
    TEST_EQ(chord(KBD_MOD_CTRL, (const char *)stray, 2, &k, &m), 2);
    TEST_EQ((int)k, (int)'z');
    TEST_EQ(chord(KBD_MOD_ALT, "x", 2, &k, &m), 2);    /* Alt+X */
    TEST_EQ((int)k, (int)'x');
    TEST_EQ((int)m, KBD_MOD_ALT);
    TEST_EQ(chord(KBD_MOD_CTRL | KBD_MOD_ALT, "left", 5, &k, &m), 2);   /* a named key */
    TEST_EQ((int)k, (int)KBD_KEY_LEFT);
    TEST_EQ((int)m, KBD_MOD_CTRL | KBD_MOD_ALT);
    TEST_EQ(chord(KBD_MOD_CTRL, "\b", 2, &k, &m), 2);  /* a KBD_KEY_* byte stays itself */
    TEST_EQ((int)k, (int)KBD_KEY_BACKSPACE);
    TEST_EQ(chord(KBD_MOD_CTRL, "fnx", 4, &k, &m), 0); /* unresolvable: dropped (logged) */
    TEST_EQ(chord(KBD_MOD_CTRL, "", 1, &k, &m), 0);    /* empty */
    TEST_EQ(chord(KBD_MOD_CTRL, "^1", 3, &k, &m), 0);  /* caret + non-letter */
}

static void test_deliver_unknown_dropped(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    deliver(0, (const uint8_t *)"notakey", 7);
    char buf[16] = { 0 };
    TEST_EQ(kbd_read(buf, 16), 0);
}

static void test_flush(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    deliver(0, (const uint8_t *)"a", 1);
    deliver(0, (const uint8_t *)"b", 1);
    kbd_flush();
    char buf[16] = { 0 };
    TEST_EQ(kbd_read(buf, 16), 0);
}

static void test_read_preserves_order(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    deliver(0, (const uint8_t *)"h", 1);
    deliver(0, (const uint8_t *)"i", 1);
    char buf[16] = { 0 };
    int n = kbd_read(buf, 16);
    TEST_EQ(n, 2);
    TEST_EQ((int)buf[0], (int)'h');
    TEST_EQ((int)buf[1], (int)'i');
}

static void test_read_respects_max(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    deliver(0, (const uint8_t *)"a", 1);
    deliver(0, (const uint8_t *)"b", 1);
    /* max counts the NUL terminator (kbd.h): room for one key; the rest stays queued */
    char buf[2] = { 'x', 'x' };
    int n = kbd_read(buf, 2);
    TEST_EQ(n, 1);
    TEST_EQ((int)buf[0], (int)'a');
    TEST_EQ((int)buf[1], 0);
    n = kbd_read(buf, 2);
    TEST_EQ(n, 1);
    TEST_EQ((int)buf[0], (int)'b');
}

/* event stream (kbd_read_events): press + release per key, alongside the character stream */
static void test_events_alongside_chars(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    s_evq = xQueueCreate(64, sizeof(kbd_event_t));
    deliver(0, (const uint8_t *)"Y", 2);
    deliver(0, (const uint8_t *)"enter", 6);
    kbd_event_t ev[8];
    int n = kbd_read_events(ev, 8);
    TEST_EQ(n, 4);
    TEST_EQ((int)ev[0].key, (int)'Y');                 /* Shift applied by the keyboard */
    TEST_TRUE(ev[0].pressed);
    TEST_EQ((int)ev[0].mods, 0);
    TEST_EQ((int)ev[1].key, (int)'Y');
    TEST_FALSE(ev[1].pressed);
    TEST_EQ((int)ev[2].key, (int)KBD_KEY_ENTER);
    TEST_TRUE(ev[2].pressed);
    TEST_FALSE(ev[3].pressed);
    char buf[16] = { 0 };
    TEST_EQ(kbd_read(buf, 16), 2);                     /* the character stream is unchanged */
    TEST_EQ((int)buf[0], (int)'Y');
    TEST_EQ((int)buf[1], (int)KBD_KEY_ENTER);
    deliver(0, (const uint8_t *)"a", 2);
    kbd_flush();                                       /* flush drops both streams */
    TEST_EQ(kbd_read_events(ev, 8), 0);
    TEST_EQ(kbd_read(buf, 16), 0);
    deliver(0, (const uint8_t *)"a", 2);
    TEST_EQ(kbd_read_events(ev, 1), 1);                /* max is honoured; the rest stays queued */
    TEST_EQ(kbd_read_events(ev, 8), 1);
    TEST_FALSE(ev[0].pressed);
    s_evq = NULL;
}

/* kbd_init_on_bus: the caller's bus wins, no own bus, no recovery; kbd_init() keeps its own bus */
static void test_init_on_callers_bus(void)
{
    i2c_master_bus_handle_t mine = (i2c_master_bus_handle_t)0x42;
    s_task = NULL;
    recover_calls = new_bus_calls = 0;
    TEST_EQ((int)kbd_init_on_bus(mine), (int)ESP_OK);
    TEST_TRUE(s_bus == mine);
    TEST_FALSE(s_own_bus);
    TEST_EQ(new_bus_calls, 0);
    TEST_EQ(recover_calls, 0);
    TEST_EQ((int)kbd_init_on_bus(mine), (int)ESP_OK);                 /* idempotent, same bus */
    TEST_EQ((int)kbd_init(), (int)ESP_OK);                            /* NULL: whatever runs */
    TEST_EQ((int)kbd_init_on_bus((i2c_master_bus_handle_t)0x43), (int)ESP_ERR_INVALID_STATE);
    s_task = NULL;                                                     /* own bus, as before */
    TEST_EQ((int)kbd_init(), (int)ESP_OK);
    TEST_TRUE(s_own_bus);
    TEST_EQ(new_bus_calls, 1);
    TEST_EQ(recover_calls, 1);
    s_task = NULL;
    s_evq = NULL;
}

/* the task stack: PSRAM through xTaskCreateWithCaps, internal xTaskCreate as the fallback */
static void test_task_stack_psram_then_internal(void)
{
    s_task = NULL;
    caps_calls = internal_calls = 0;
    caps_ok = 1;
    TEST_EQ((int)kbd_init_on_bus((i2c_master_bus_handle_t)0x42), (int)ESP_OK);
    TEST_EQ(caps_calls, 1);
    TEST_EQ(internal_calls, 0);
    TEST_TRUE(caps_seen == (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    TEST_TRUE(s_task == (TaskHandle_t)2);
    s_task = NULL;                                   /* PSRAM refused: internal stack */
    caps_calls = internal_calls = 0;
    caps_ok = 0;
    TEST_EQ((int)kbd_init_on_bus((i2c_master_bus_handle_t)0x42), (int)ESP_OK);
    TEST_EQ(caps_calls, 1);
    TEST_EQ(internal_calls, 1);
    TEST_TRUE(s_task == (TaskHandle_t)1);
    caps_ok = 1;
    s_task = NULL;
    s_evq = NULL;
}

static void test_presence(void)
{
    s_q = xQueueCreate(64, sizeof(char));
    s_present = false;
    s_changes = 0;
    s_dev = NULL;
    s_bus = (i2c_master_bus_handle_t)1;
    set_present(true);
    TEST_TRUE(kbd_present());
    TEST_EQ(kbd_presence_changes(), 1);
    set_present(false);
    TEST_FALSE(kbd_present());
    TEST_EQ(kbd_presence_changes(), 2);
}

/* fresh presence state: absent, nothing scheduled, the clock at 10 s */
static void presence_reset(i2c_master_bus_handle_t bus, bool own)
{
    s_q = xQueueCreate(64, sizeof(char));
    s_evq = NULL;
    s_bus = bus;
    s_own_bus = own;
    s_dev = NULL;
    s_present = false;
    s_next_presence = 0;
    s_next_int_probe = 0;
    s_backoff_ms = 0;
    s_timeout_reported = false;
    probe_calls = reset_calls = 0;
    reset_bus = NULL;
    host_set_now_us(10 * 1000000LL);
}

/* F3-7 / T-14: a probe timeout never resets a bus the caller passed in (HARDWARE_TRAPS #5:
 * i2c_master_bus_reset takes no driver lock), but backs off as before */
static void test_callers_bus_never_reset(void)
{
    i2c_master_bus_handle_t theirs = (i2c_master_bus_handle_t)0x42;
    s_task = NULL;
    TEST_EQ((int)kbd_init_on_bus(theirs), (int)ESP_OK);
    presence_reset(theirs, s_own_bus);
    TEST_FALSE(s_own_bus);
    probe_ret = ESP_ERR_TIMEOUT;
    presence_tick(false);                                   /* first check: times out */
    TEST_EQ(probe_calls, 1);
    TEST_EQ(reset_calls, 0);
    TEST_EQ(s_backoff_ms, 4000);
    TEST_FALSE(kbd_present());
    host_advance_us(CONFIG_KBD_PRESENCE_MS * 1000LL);       /* still backing off */
    presence_tick(false);
    presence_tick(true);                                    /* an INT edge does not cut it short */
    TEST_EQ(probe_calls, 1);
    host_advance_us(4000 * 1000LL);
    presence_tick(false);                                   /* next check: times out again */
    TEST_EQ(probe_calls, 2);
    TEST_EQ(reset_calls, 0);
    probe_ret = ESP_OK;                                     /* bus free again: plugged in */
    host_advance_us((CONFIG_KBD_PRESENCE_MS + 4000) * 1000LL);
    presence_tick(false);
    TEST_EQ(probe_calls, 3);
    TEST_EQ(s_backoff_ms, 0);
    TEST_TRUE(kbd_present());
    TEST_EQ(reset_calls, 0);
    s_task = NULL;
    s_evq = NULL;
}

/* the driver's own bus still recovers with a reset on a probe timeout */
static void test_own_bus_still_recovers(void)
{
    presence_reset((i2c_master_bus_handle_t)1, true);
    probe_ret = ESP_ERR_TIMEOUT;
    presence_tick(false);
    TEST_EQ(probe_calls, 1);
    TEST_EQ(reset_calls, 1);
    TEST_TRUE(reset_bus == (i2c_master_bus_handle_t)1);
    TEST_EQ(s_backoff_ms, 4000);
    host_advance_us((CONFIG_KBD_PRESENCE_MS + 4000) * 1000LL);
    presence_tick(false);
    TEST_EQ(reset_calls, 2);
    probe_ret = ESP_OK;
}

/* F3-16 / T-14: a chattering INT while absent probes at most once per CONFIG_KBD_INT_PROBE_MIN_MS */
static void test_int_burst_rate_limited(void)
{
    presence_reset((i2c_master_bus_handle_t)1, true);
    probe_ret = ESP_ERR_NOT_FOUND;                          /* absent, bus healthy */
    presence_tick(false);                                   /* the scheduled check */
    TEST_EQ(probe_calls, 1);
    TEST_EQ(s_backoff_ms, 0);
    for (int i = 0; i < 200; i++) {                         /* 200 edges, one every 0.5 ms */
        host_advance_us(500);
        presence_tick(true);
    }
    /* 100 ms of chatter: one INT probe per window after the scheduled one */
    TEST_EQ(probe_calls, 1 + 100 / CONFIG_KBD_INT_PROBE_MIN_MS);
    TEST_EQ(reset_calls, 0);
    const int before = probe_calls;
    host_advance_us(CONFIG_KBD_INT_PROBE_MIN_MS * 1000LL);  /* quiet window, then a plug-in edge */
    probe_ret = ESP_OK;
    presence_tick(true);
    TEST_EQ(probe_calls, before + 1);
    TEST_TRUE(kbd_present());
    for (int i = 0; i < 10; i++) {                          /* present: INT edges do not probe */
        host_advance_us(500);
        presence_tick(true);
    }
    TEST_EQ(probe_calls, before + 1);
    s_present = false;
}

int main(void)
{
    SUITE("test_kbd");
    test_deliver_printable();
    test_deliver_backspace();
    test_deliver_enter_esc_tab();
    test_deliver_modifier_not_in_char_stream();
    test_chords_on_the_event_stream();
    test_deliver_unknown_dropped();
    test_flush();
    test_read_preserves_order();
    test_read_respects_max();
    test_events_alongside_chars();
    test_init_on_callers_bus();
    test_task_stack_psram_then_internal();
    test_presence();
    test_callers_bus_never_reset();
    test_own_bus_still_recovers();
    test_int_burst_rate_limited();
    TALLY("test_kbd");
}
