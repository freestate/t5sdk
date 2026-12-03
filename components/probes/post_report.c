#include <stdio.h>
#include <string.h>
#include "post_report.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

static const char *TAG = "post";

static post_result_t s_res[POST_MAX_RESULTS];
static size_t s_n;
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t s_gen;

uint32_t post_generation(void)
{
    return s_gen;
}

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

int post_add(const char *group, const char *name, post_status_t st, uint32_t dur_ms,
             const char *fmt, ...)
{
    post_result_t r = { .status = st, .duration_ms = dur_ms };
    strlcpy(r.group, group, sizeof(r.group));
    strlcpy(r.name, name, sizeof(r.name));
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(r.detail, sizeof(r.detail), fmt, ap);
        va_end(ap);
    }

    switch (st) {
    case POST_FAIL:
        ESP_LOGE(TAG, "[%-4s] %-8s %-20s %s (%lu ms)", post_status_str(st), r.group, r.name, r.detail, (unsigned long)dur_ms);
        break;
    case POST_WARN:
        ESP_LOGW(TAG, "[%-4s] %-8s %-20s %s (%lu ms)", post_status_str(st), r.group, r.name, r.detail, (unsigned long)dur_ms);
        break;
    default:
        ESP_LOGI(TAG, "[%-4s] %-8s %-20s %s (%lu ms)", post_status_str(st), r.group, r.name, r.detail, (unsigned long)dur_ms);
        break;
    }

    int idx = -1;
    taskENTER_CRITICAL(&s_mux);
    if (s_n < POST_MAX_RESULTS) {
        idx = (int)s_n;
        s_res[s_n++] = r;
        s_gen++;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (idx < 0) {
        ESP_LOGW(TAG, "result table full, '%s' only logged", name);
    }
    return idx;
}

int post_set(int idx, post_status_t st, const char *fmt, ...)
{
    char detail[sizeof(((post_result_t *)0)->detail)] = "";
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(detail, sizeof(detail), fmt, ap);
        va_end(ap);
    }
    int ret = -1;
    post_result_t r;
    taskENTER_CRITICAL(&s_mux);
    if (idx >= 0 && (size_t)idx < s_n) {
        s_res[idx].status = st;
        strlcpy(s_res[idx].detail, detail, sizeof(s_res[idx].detail));
        r = s_res[idx];
        s_gen++;
        ret = 0;
    }
    taskEXIT_CRITICAL(&s_mux);
    if (ret == 0) {
        ESP_LOGI(TAG, "[%-4s] %-8s %-20s %s (updated)", post_status_str(st), r.group, r.name, r.detail);
    }
    return ret;
}

size_t post_count(void)
{
    taskENTER_CRITICAL(&s_mux);
    size_t n = s_n;
    taskEXIT_CRITICAL(&s_mux);
    return n;
}

int post_get(size_t i, post_result_t *out)
{
    int ok = -1;
    taskENTER_CRITICAL(&s_mux);
    if (i < s_n) {
        *out = s_res[i];
        ok = 0;
    }
    taskEXIT_CRITICAL(&s_mux);
    return ok;
}

void post_tally(int *ok, int *warn, int *fail, int *nf)
{
    *ok = *warn = *fail = *nf = 0;
    post_result_t r;
    for (size_t i = 0; post_get(i, &r) == 0; i++) {
        switch (r.status) {
        case POST_OK:         (*ok)++; break;
        case POST_WARN:       (*warn)++; break;
        case POST_FAIL:       (*fail)++; break;
        case POST_NOT_FITTED:
        case POST_SKIPPED:    (*nf)++; break;
        }
    }
}

post_status_t post_overall(void)
{
    int ok, warn, fail, nf;
    post_tally(&ok, &warn, &fail, &nf);
    return fail ? POST_FAIL : warn ? POST_WARN : POST_OK;
}

void post_log_summary(void)
{
    int ok, warn, fail, nf;
    post_tally(&ok, &warn, &fail, &nf);
    ESP_LOGI(TAG, "================ POST SUMMARY ================");
    post_result_t r;
    for (size_t i = 0; post_get(i, &r) == 0; i++) {
        ESP_LOGI(TAG, "%-10s | %-8s | %-20s | %s", post_status_str(r.status), r.group, r.name, r.detail);
    }
    ESP_LOGI(TAG, "----------------------------------------------");
    ESP_LOGI(TAG, "OK %d  WARN %d  FAIL %d  NOT_FITTED/SKIPPED %d  => %s", ok, warn, fail, nf,
             post_status_str(post_overall()));
    ESP_LOGI(TAG, "==============================================");
}
