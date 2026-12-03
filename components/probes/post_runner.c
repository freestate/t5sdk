/*
 * Deadline-enforced probe runner. A probe that hangs (e.g. on hardware that
 * is not fitted) is abandoned after its timeout; boot always proceeds.
 */
#include <stdatomic.h>
#include <stdlib.h>
#include "post_report.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

static const char *TAG = "post.run";

typedef struct {
    post_probe_fn fn;
    void *arg;
    SemaphoreHandle_t done;
    atomic_int refs;      /* runner + worker; last one frees */
} job_t;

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
    j->fn(j->arg);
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
    atomic_init(&j->refs, 2);

    ESP_LOGI(TAG, ">>> %s/%s (deadline %lu ms)", group, name, (unsigned long)timeout_ms);
    int64_t t0 = esp_timer_get_time();
    if (xTaskCreate(worker, name, 6144, j, uxTaskPriorityGet(NULL), NULL) != pdPASS) {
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
        post_add(group, name, on_timeout, dt, "TIMEOUT after %lu ms, probe abandoned",
                 (unsigned long)timeout_ms);
    }
    job_release(j);
    return ok;
}
