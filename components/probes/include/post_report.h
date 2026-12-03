/*
 * POST result registry: every probe outcome is logged via ESP_LOG* and kept
 * for the status screen.
 */
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    POST_OK = 0,
    POST_NOT_FITTED,   /* optional hardware absent: informational, never fails boot */
    POST_SKIPPED,      /* dependency missing, probe not run */
    POST_WARN,
    POST_FAIL,
} post_status_t;

typedef struct {
    char group[12];
    char name[24];
    char detail[72];
    post_status_t status;
    uint32_t duration_ms;
} post_result_t;

#define POST_MAX_RESULTS 40

const char *post_status_str(post_status_t s);

/** Record (and log) a result. Thread-safe. Returns the stored index or -1. */
int post_add(const char *group, const char *name, post_status_t st, uint32_t dur_ms,
             const char *fmt, ...) __attribute__((format(printf, 5, 6)));

/** Update an existing result in place (e.g. hot-plug). Logs the change. Returns 0 on success. */
int post_set(int idx, post_status_t st, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
/** Incremented on every post_add/post_set: lets the UI detect changes cheaply. */
uint32_t post_generation(void);

size_t post_count(void);
/** Copy result i into *out (snapshot, safe while late probes still write). */
int post_get(size_t i, post_result_t *out);
/** Worst status across all results (NOT_FITTED / SKIPPED count as OK). */
post_status_t post_overall(void);
void post_tally(int *ok, int *warn, int *fail, int *nf);
/** Print the full result table to the serial log. */
void post_log_summary(void);

/* ---- probe runner with hard deadline ------------------------------------ */

typedef void (*post_probe_fn)(void *arg);

/**
 * Run fn(arg) in its own task and wait at most timeout_ms. On timeout the
 * task is abandoned (it frees itself when/if it finishes), a result
 * "<name>: TIMEOUT" with status on_timeout is recorded and the caller
 * continues. Returns true if the probe completed in time.
 */
bool post_run(const char *group, const char *name, post_probe_fn fn, void *arg,
              uint32_t timeout_ms, post_status_t on_timeout);

#ifdef __cplusplus
}
#endif
