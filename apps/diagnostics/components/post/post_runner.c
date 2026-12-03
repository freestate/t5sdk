/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Deadline-enforced probe runner. A probe that hangs (e.g. on hardware that
 * is not fitted) is abandoned after its timeout; boot always proceeds.
 */
#include <stdatomic.h>
#include <stdbool.h>
#include <stdlib.h>
#include "post_report.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "post.run";

#define PROBE_STACK 6144

typedef struct {
    post_probe_fn fn;
    void *arg;
    SemaphoreHandle_t done;
    atomic_int refs;      /* runner + worker; last one frees */
    atomic_bool abandoned;/* deadline passed: the probe should stop and release what it holds */
    const char *name;
    int64_t t0;
} job_t;

/* running probe workers (task -> job), so a probe can ask whether it was abandoned */
#define MAX_WORKERS 8
static struct {
    TaskHandle_t task;
    job_t *job;
} s_workers[MAX_WORKERS];
static portMUX_TYPE s_wmux = portMUX_INITIALIZER_UNLOCKED;

static void worker_set(TaskHandle_t t, job_t *j)
{
    taskENTER_CRITICAL(&s_wmux);
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (j ? s_workers[i].task == NULL : s_workers[i].task == t) {
            s_workers[i].task = j ? t : NULL;
            s_workers[i].job = j;
            break;
        }
    }
    taskEXIT_CRITICAL(&s_wmux);
}

bool post_probe_cancelled(void)
{
    TaskHandle_t me = xTaskGetCurrentTaskHandle();
    bool c = false;
    taskENTER_CRITICAL(&s_wmux);
    for (int i = 0; i < MAX_WORKERS; i++) {
        if (s_workers[i].task == me) {
            c = atomic_load(&s_workers[i].job->abandoned);
            break;
        }
    }
    taskEXIT_CRITICAL(&s_wmux);
    return c;
}

static void job_release(job_t *j)
{
    if (atomic_fetch_sub(&j->refs, 1) == 1) {
        vSemaphoreDelete(j->done);
        free(j);
    }
}

static void worker(void *p)
{
    job_t *j = p;
    worker_set(xTaskGetCurrentTaskHandle(), j);
    j->fn(j->arg);
    const unsigned used = PROBE_STACK - (unsigned)uxTaskGetStackHighWaterMark(NULL);   /* bytes on ESP-IDF */
    if (atomic_load(&j->abandoned)) {
        ESP_LOGW(TAG, "%s finished late, %lu ms after start (stack %u/%u B)", j->name,
                 (unsigned long)((esp_timer_get_time() - j->t0) / 1000), used, PROBE_STACK);
    } else {
        ESP_LOGI(TAG, "%s: stack %u/%u B", j->name, used, PROBE_STACK);
    }
    worker_set(xTaskGetCurrentTaskHandle(), NULL);
    xSemaphoreGive(j->done);
    job_release(j);
    vTaskDelete(NULL);
}

bool post_run(const char *group, const char *name, post_probe_fn fn, void *arg,
              uint32_t timeout_ms, post_status_t on_timeout)
{
    job_t *j = calloc(1, sizeof(*j));
    SemaphoreHandle_t sem = xSemaphoreCreateBinary();
    if (!j || !sem) {
        free(j);
        if (sem) {
            vSemaphoreDelete(sem);
        }
        post_add(group, name, POST_FAIL, 0, "out of memory starting probe");
        return false;
    }
    j->fn = fn;
    j->arg = arg;
    j->done = sem;
    j->name = name;
    atomic_init(&j->refs, 2);
    atomic_init(&j->abandoned, false);

    ESP_LOGI(TAG, ">>> %s/%s (deadline %lu ms)", group, name, (unsigned long)timeout_ms);
    int64_t t0 = esp_timer_get_time();
    j->t0 = t0;
    if (xTaskCreate(worker, name, PROBE_STACK, j, uxTaskPriorityGet(NULL), NULL) != pdPASS) {
        vSemaphoreDelete(sem);
        free(j);
        post_add(group, name, POST_FAIL, 0, "could not create probe task");
        return false;
    }

    bool ok = xSemaphoreTake(sem, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
    uint32_t dt = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    if (ok) {
        ESP_LOGI(TAG, "<<< %s/%s done in %lu ms", group, name, (unsigned long)dt);
    } else {
        atomic_store(&j->abandoned, true);   /* the probe polls post_probe_cancelled() */
        post_add(group, name, on_timeout, dt, "TIMEOUT after %lu ms, probe abandoned",
                 (unsigned long)timeout_ms);
    }
    job_release(j);
    return ok;
}
