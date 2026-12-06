/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include <stdio.h>
#include <string.h>
#include "post_report.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"

static const char *TAG = "post";

/* ~46 KB: internal RAM so the registry works even if PSRAM is broken */
static post_item_t s_items[POST_MAX_ITEMS];
static size_t s_n;

/* A mutex, not a spinlock: snapshots copy up to 1.5 KB and must not run with
 * interrupts masked. All callers are tasks (no ISR / timer-callback use). */
static portMUX_TYPE s_init_mux = portMUX_INITIALIZER_UNLOCKED;
static SemaphoreHandle_t s_lock;
static StaticSemaphore_t s_lock_buf;

static void lock(void)
{
    if (!s_lock) {
        taskENTER_CRITICAL(&s_init_mux);
        if (!s_lock) {
            s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
        }
        taskEXIT_CRITICAL(&s_init_mux);
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void unlock(void)
{
    xSemaphoreGive(s_lock);
}
static volatile uint32_t s_gen;    /* structure: items, status, summary */
static volatile uint32_t s_fgen;   /* fact values */

const char *post_status_str(post_status_t s)
{
    switch (s) {
    case POST_OK:         return "OK";
    case POST_NOT_FITTED: return "NOT_FITTED";
    case POST_SKIPPED:    return "SKIPPED";
    case POST_WARN:       return "WARN";
    case POST_FAIL:       return "FAIL";
    }
    return "?";
}

int post_status_rank(post_status_t s)
{
    return s == POST_FAIL ? 2 : s == POST_WARN ? 1 : 0;
}

static void log_line(post_status_t st, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void log_line(post_status_t st, const char *fmt, ...)
{
    char buf[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (st == POST_FAIL) {
        ESP_LOGE(TAG, "%s", buf);
    } else if (st == POST_WARN) {
        ESP_LOGW(TAG, "%s", buf);
    } else {
        ESP_LOGI(TAG, "%s", buf);
    }
}

/* ---- items ----------------------------------------------------------------- */

static int find_locked(const char *group, const char *name)
{
    for (size_t i = 0; i < s_n; i++) {
        if (!strcmp(s_items[i].group, group) && !strcmp(s_items[i].name, name)) {
            return (int)i;
        }
    }
    return -1;
}

int post_find(const char *group, const char *name)
{
    lock();
    int i = find_locked(group, name);
    unlock();
    return i;
}

int post_item(const char *group, const char *name)
{
    lock();
    int i = find_locked(group, name);
    if (i < 0 && s_n < POST_MAX_ITEMS) {
        i = (int)s_n++;
        post_item_t *it = &s_items[i];
        memset(it, 0, sizeof(*it));
        strlcpy(it->group, group, sizeof(it->group));
        strlcpy(it->name, name, sizeof(it->name));
        it->status = POST_OK;
        s_gen++;
    }
    unlock();
    if (i < 0) {
        ESP_LOGE(TAG, "item table full, '%s/%s' dropped", group, name);
    }
    return i;
}

int post_add(const char *group, const char *name, post_status_t st, uint32_t dur_ms, const char *fmt, ...)
{
    char sum[72] = "";
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(sum, sizeof(sum), fmt, ap);
        va_end(ap);
    }
    int i = post_item(group, name);
    if (i < 0) {
        log_line(st, "[%-4s] %-8s %-20s %s", post_status_str(st), group, name, sum);
        return -1;
    }
    lock();
    post_item_t *it = &s_items[i];
    /* never hide an earlier failing check */
    if (post_status_rank(st) >= post_status_rank(it->status)) {
        it->status = st;
    }
    strlcpy(it->summary, sum, sizeof(it->summary));
    it->duration_ms += dur_ms;
    st = it->status;
    s_gen++;
    unlock();
    log_line(st, "[%-4s] %-8s %-20s %s (%lu ms)", post_status_str(st), group, name, sum, (unsigned long)dur_ms);
    return i;
}

int post_set(int idx, post_status_t st, const char *fmt, ...)
{
    char sum[72] = "";
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(sum, sizeof(sum), fmt, ap);
        va_end(ap);
    }
    if (idx < 0 || (size_t)idx >= post_count()) {
        return -1;
    }
    lock();
    post_item_t *it = &s_items[idx];
    it->status = st;
    strlcpy(it->summary, sum, sizeof(it->summary));
    s_gen++;
    unlock();
    log_line(st, "[%-4s] %-8s %-20s %s (updated)", post_status_str(st), s_items[idx].group, s_items[idx].name, sum);
    return 0;
}

void post_summary(int idx, const char *fmt, ...)
{
    if (idx < 0 || (size_t)idx >= post_count()) {
        return;
    }
    char sum[72];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(sum, sizeof(sum), fmt, ap);
    va_end(ap);
    lock();
    strlcpy(s_items[idx].summary, sum, sizeof(s_items[idx].summary));
    s_gen++;
    unlock();
}

void post_duration(int idx, uint32_t dur_ms)
{
    if (idx >= 0 && (size_t)idx < post_count()) {
        lock();
        s_items[idx].duration_ms += dur_ms;
        unlock();
    }
}

/* ---- facts ----------------------------------------------------------------- */

/* returns true if the fact was newly added */
static bool fact_put(int idx, int st, const char *label, const char *value, bool *item_changed)
{
    bool added = false;
    *item_changed = false;
    lock();
    post_item_t *it = &s_items[idx];
    int f = -1;
    for (int k = 0; k < it->nfacts; k++) {
        if (!strcmp(it->facts[k].label, label)) {
            f = k;
            break;
        }
    }
    if (f < 0 && it->nfacts < POST_MAX_FACTS) {
        f = it->nfacts++;
        strlcpy(it->facts[f].label, label, sizeof(it->facts[f].label));
        added = true;
    }
    if (f >= 0) {
        if (strcmp(it->facts[f].value, value) || it->facts[f].status != st) {
            strlcpy(it->facts[f].value, value, sizeof(it->facts[f].value));
            it->facts[f].status = (int8_t)st;
            s_fgen++;
        }
        if (added) {
            s_gen++;   /* new row: layout changes */
        }
        if (st != POST_NO_STATUS && post_status_rank((post_status_t)st) > post_status_rank(it->status)) {
            it->status = (post_status_t)st;
            *item_changed = true;
            s_gen++;
        }
    }
    unlock();
    return added;
}

static bool idx_ok(int idx)
{
    return idx >= 0 && (size_t)idx < post_count();
}

void post_fact(int idx, const char *label, const char *fmt, ...)
{
    if (!idx_ok(idx)) {
        return;
    }
    char v[44];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof(v), fmt, ap);
    va_end(ap);
    bool ch;
    if (fact_put(idx, POST_NO_STATUS, label, v, &ch)) {
        ESP_LOGI(TAG, "         %-8s %-20s   %-18s %s", s_items[idx].group, s_items[idx].name, label, v);
    }
}

void post_check(int idx, post_status_t st, const char *label, const char *fmt, ...)
{
    if (!idx_ok(idx)) {
        return;
    }
    char v[44];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof(v), fmt, ap);
    va_end(ap);
    bool ch;
    fact_put(idx, st, label, v, &ch);
    log_line(st, "  [%-4s] %-8s %-20s %-18s %s", post_status_str(st), s_items[idx].group, s_items[idx].name, label, v);
}

void post_fact_live(int idx, const char *label, const char *fmt, ...)
{
    if (!idx_ok(idx)) {
        return;
    }
    char v[44];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof(v), fmt, ap);
    va_end(ap);
    bool ch;
    fact_put(idx, POST_NO_STATUS, label, v, &ch);
}

void post_set_live(int idx, post_live_fn fn)
{
    if (idx_ok(idx)) {
        s_items[idx].live = fn;
    }
}

bool post_live_run(int idx)
{
    if (!idx_ok(idx) || !s_items[idx].live) {
        return false;
    }
    s_items[idx].live(idx);
    return true;
}

/* ---- actions ----------------------------------------------------------------- */

static volatile int s_act_item = -1, s_act_k = -1;
static volatile bool s_act_cancel;

void post_action_cancel(void)
{
    s_act_cancel = true;
}

bool post_action_cancelled(void)
{
    return s_act_cancel;
}

static void action_add(int idx, const char *label, post_action_fn fn, bool instant)
{
    if (!idx_ok(idx)) {
        return;
    }
    lock();
    post_item_t *it = &s_items[idx];
    if (it->nactions < POST_MAX_ACTIONS) {
        strlcpy(it->actions[it->nactions].label, label, sizeof(it->actions[0].label));
        it->actions[it->nactions].fn = fn;
        it->actions[it->nactions].instant = instant;
        it->nactions++;
        s_gen++;
    }
    unlock();
}

void post_action_add(int idx, const char *label, post_action_fn fn)
{
    action_add(idx, label, fn, false);
}

void post_action_add_instant(int idx, const char *label, post_action_fn fn)
{
    action_add(idx, label, fn, true);
}

void post_action_set_label(int idx, int k, const char *label)
{
    if (!idx_ok(idx) || !label) {
        return;
    }
    lock();
    post_item_t *it = &s_items[idx];
    if (k >= 0 && k < it->nactions && strcmp(it->actions[k].label, label)) {
        strlcpy(it->actions[k].label, label, sizeof(it->actions[0].label));
        s_gen++;
    }
    unlock();
}

void post_slider_set(int idx, const char *label, int min, int max, post_slider_get_fn get, post_slider_set_fn set)
{
    if (!idx_ok(idx) || !get || !set || max <= min) {
        return;
    }
    lock();
    post_slider_t *s = &s_items[idx].slider;
    strlcpy(s->label, label, sizeof(s->label));
    s->min = min;
    s->max = max;
    s->get = get;
    s->set = set;
    s_gen++;
    unlock();
}

bool post_action_is_instant(int idx, int k)
{
    return idx_ok(idx) && k >= 0 && k < s_items[idx].nactions && s_items[idx].actions[k].instant;
}

void post_action_run_instant(int idx, int k)
{
    if (post_action_is_instant(idx, k)) {
        s_items[idx].actions[k].fn(idx);
    }
}

bool post_action_busy(int *idx, int *k)
{
    if (idx) {
        *idx = s_act_item;
    }
    if (k) {
        *k = s_act_k;
    }
    return s_act_item >= 0;
}

static void action_task(void *arg)
{
    (void)arg;
    int idx = s_act_item, k = s_act_k;
    ESP_LOGI(TAG, "action start: %s/%s [%s]", s_items[idx].group, s_items[idx].name, s_items[idx].actions[k].label);
    s_items[idx].actions[k].fn(idx);
    ESP_LOGI(TAG, "action done:  %s/%s [%s] (stack %u/8192 B)", s_items[idx].group, s_items[idx].name,
             s_items[idx].actions[k].label, 8192 - (unsigned)uxTaskGetStackHighWaterMark(NULL));
    lock();
    s_act_item = s_act_k = -1;
    s_gen++;                     /* buttons change look */
    unlock();
    vTaskDelete(NULL);
}

bool post_action_start(int idx, int k)
{
    if (!idx_ok(idx) || k < 0 || k >= s_items[idx].nactions || s_items[idx].actions[k].instant) {
        return false;
    }
    lock();
    bool busy = s_act_item >= 0;
    if (!busy) {
        s_act_cancel = false;
        s_act_item = idx;
        s_act_k = k;
        s_gen++;
    }
    unlock();
    if (busy) {
        return false;
    }
    if (xTaskCreate(action_task, "post_action", 8192, NULL, POST_ACTION_PRIORITY, NULL) != pdPASS) {
        s_act_item = s_act_k = -1;
        return false;
    }
    return true;
}

/* ---- reading --------------------------------------------------------------- */

uint32_t post_generation(void)
{
    return s_gen;
}

uint32_t post_fact_generation(void)
{
    return s_fgen;
}

size_t post_count(void)
{
    lock();
    size_t n = s_n;
    unlock();
    return n;
}

int post_get(size_t i, post_item_t *out)
{
    int ok = -1;
    lock();
    if (i < s_n) {
        *out = s_items[i];
        ok = 0;
    }
    unlock();
    return ok;
}

void post_tally(int *ok, int *warn, int *fail, int *nf)
{
    *ok = *warn = *fail = *nf = 0;
    lock();
    for (size_t i = 0; i < s_n; i++) {
        switch (s_items[i].status) {
        case POST_OK:         (*ok)++; break;
        case POST_WARN:       (*warn)++; break;
        case POST_FAIL:       (*fail)++; break;
        case POST_NOT_FITTED:
        case POST_SKIPPED:    (*nf)++; break;
        }
    }
    unlock();
}

int post_get_header(size_t i, post_header_t *out)
{
    int ok = -1;
    lock();
    if (i < s_n) {
        const post_item_t *it = &s_items[i];
        strlcpy(out->group, it->group, sizeof(out->group));
        strlcpy(out->name, it->name, sizeof(out->name));
        strlcpy(out->summary, it->summary, sizeof(out->summary));
        out->status = it->status;
        out->nfacts = it->nfacts;
        out->nactions = it->nactions;
        out->nchecks = out->nchecks_ok = 0;
        for (int f = 0; f < it->nfacts; f++) {
            if (it->facts[f].status != POST_NO_STATUS) {
                out->nchecks++;
                out->nchecks_ok += post_status_rank((post_status_t)it->facts[f].status) == 0;
            }
        }
        ok = 0;
    }
    unlock();
    return ok;
}

/* ---- deferred work (e.g. NVS commits off the UI task) ----------------------- */

typedef struct {
    post_defer_fn fn;
    void *arg;
} defer_t;

static QueueHandle_t s_defer_q;

static void defer_task(void *p)
{
    defer_t d;
    for (;;) {
        if (xQueueReceive(s_defer_q, &d, portMAX_DELAY) == pdTRUE) {
            d.fn(d.arg);
        }
    }
}

bool post_defer(post_defer_fn fn, void *arg)
{
    if (!s_defer_q) {
        lock();
        if (!s_defer_q) {
            QueueHandle_t q = xQueueCreate(8, sizeof(defer_t));
            if (q && xTaskCreate(defer_task, "post_defer", 3072, NULL, 2, NULL) == pdPASS) {
                s_defer_q = q;
            } else if (q) {
                vQueueDelete(q);
            }
        }
        unlock();
    }
    const defer_t d = { fn, arg };
    return s_defer_q && xQueueSend(s_defer_q, &d, 0) == pdTRUE;
}

post_status_t post_overall(void)
{
    int ok, warn, fail, nf;
    post_tally(&ok, &warn, &fail, &nf);
    return fail ? POST_FAIL : warn ? POST_WARN : POST_OK;
}

void post_log_summary(void)
{
    static post_item_t it;   /* 1.4 KB: keep off the stack */
    int ok, warn, fail, nf;
    post_tally(&ok, &warn, &fail, &nf);
    ESP_LOGI(TAG, "================ POST SUMMARY ================");
    for (size_t i = 0; post_get(i, &it) == 0; i++) {
        ESP_LOGI(TAG, "%-10s | %-8s | %-16s | %s", post_status_str(it.status), it.group, it.name, it.summary);
        for (int k = 0; k < it.nfacts; k++) {
            if (it.facts[k].status != POST_NO_STATUS && it.facts[k].status != POST_OK) {
                ESP_LOGI(TAG, "%-10s |          |   %-14s | %s", post_status_str((post_status_t)it.facts[k].status),
                         it.facts[k].label, it.facts[k].value);
            }
        }
    }
    ESP_LOGI(TAG, "----------------------------------------------");
    ESP_LOGI(TAG, "items: OK %d  WARN %d  FAIL %d  NOT_FITTED/SKIPPED %d  => %s", ok, warn, fail, nf,
             post_status_str(post_overall()));
    ESP_LOGI(TAG, "==============================================");
}
