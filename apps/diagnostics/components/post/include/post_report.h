/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * POST item registry.
 *
 * Every hardware subsystem is an ITEM inside a GROUP (e.g. Core > PSRAM).
 * An item has
 *   - a status  : worst of its checks (FAIL > WARN > OK; NOT_FITTED / SKIPPED are informational)
 *   - a summary : one line, shown on its tile
 *   - facts     : label/value rows, each optionally with its own status ("check")
 *   - live hook : optional function that refreshes facts while the item is on screen
 *
 * Everything is logged via ESP_LOG* as it is recorded. Thread-safe.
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

#define POST_NO_STATUS   (-1)    /* fact without a status (plain information) */
#define POST_MAX_ITEMS   32
#define POST_MAX_FACTS   20

typedef struct {
    char label[20];
    char value[44];
    int8_t status;               /* post_status_t, or POST_NO_STATUS */
} post_fact_t;

typedef void (*post_live_fn)(int item);
typedef void (*post_action_fn)(int item);

#define POST_MAX_ACTIONS 6
/* Action tasks run below the UI loop (T5SDK_UI_PRIORITY in main), so a busy
 * action can never starve touch handling or drawing. */
#define POST_ACTION_PRIORITY 3

typedef struct {
    char label[16];
    post_action_fn fn;
    bool instant;        /* runs at once in the UI task, also while another action runs */
} post_action_t;

/* One slider per item (e.g. backlight): get/set run in the UI task and must be quick. */
typedef int (*post_slider_get_fn)(void);
typedef void (*post_slider_set_fn)(int value);

typedef struct {
    char label[16];
    int min, max;
    post_slider_get_fn get;      /* NULL = no slider */
    post_slider_set_fn set;
} post_slider_t;

typedef struct {
    char group[12];
    char name[24];
    char summary[72];
    post_status_t status;
    uint32_t duration_ms;
    uint8_t nfacts;
    post_fact_t facts[POST_MAX_FACTS];
    post_live_fn live;
    uint8_t nactions;
    post_action_t actions[POST_MAX_ACTIONS];
    post_slider_t slider;
} post_item_t;

const char *post_status_str(post_status_t s);
/** Severity rank: FAIL 2, WARN 1, everything else 0. */
int post_status_rank(post_status_t s);

/* ---- creating items ------------------------------------------------------ */

/** Find an item by group + name, or -1. */
int post_find(const char *group, const char *name);
/** Find or create an item (new items start as OK with an empty summary). */
int post_item(const char *group, const char *name);
/** Create/update an item with a final status and summary, and log it. Returns the index. */
int post_add(const char *group, const char *name, post_status_t st, uint32_t dur_ms,
             const char *fmt, ...) __attribute__((format(printf, 5, 6)));
/** Replace status + summary of an existing item (e.g. hot-plug). Logs the change. 0 on success. */
int post_set(int idx, post_status_t st, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
/** Set only the summary. */
void post_summary(int idx, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void post_duration(int idx, uint32_t dur_ms);

/* ---- facts ----------------------------------------------------------------- */

/** Add (or update, matched by label) an informational fact. Logged when first added. */
void post_fact(int idx, const char *label, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
/**
 * Add/update a checked fact: it carries its own status, and the item's status
 * becomes the worst of all its checks. Always logged.
 */
void post_check(int idx, post_status_t st, const char *label, const char *fmt, ...)
    __attribute__((format(printf, 4, 5)));
/** Silent fact update for live values (no log). */
void post_fact_live(int idx, const char *label, const char *fmt, ...) __attribute__((format(printf, 3, 4)));

void post_set_live(int idx, post_live_fn fn);
/** Call the item's live hook if it has one. Returns true if it has one. */
bool post_live_run(int idx);

/* ---- actions (buttons on the item screen) --------------------------------- */

/** Add a button to an item. fn runs in a background task when tapped. */
void post_action_add(int idx, const char *label, post_action_fn fn);
/**
 * Add an INSTANT button: fn must be quick (no blocking I/O beyond a few I2C
 * transfers). It runs directly when tapped, even while a normal action runs
 * (e.g. volume during playback).
 */
void post_action_add_instant(int idx, const char *label, post_action_fn fn);
bool post_action_is_instant(int idx, int k);
/** Rename action k (e.g. a toggle: Mount <-> Unmount); redraws only if it changed. */
void post_action_set_label(int idx, int k, const char *label);
/**
 * Give an item a slider (min..max), drawn above its buttons. Dragging calls set()
 * in the UI task for every new value; get() supplies the value to show.
 */
void post_slider_set(int idx, const char *label, int min, int max, post_slider_get_fn get, post_slider_set_fn set);
/** Run instant action k of item idx in the caller's task. */
void post_action_run_instant(int idx, int k);
/** Start action k of item idx. Only one action runs at a time; false if busy/invalid. */
bool post_action_start(int idx, int k);
/** Ask the running action to stop (it polls post_action_cancelled()). */
void post_action_cancel(void);
bool post_action_cancelled(void);
/** True while an action runs; idx and k tell which (may be NULL). */
bool post_action_busy(int *idx, int *k);

/* ---- reading ------------------------------------------------------------- */

/** Incremented when items, statuses, summaries or fact rows are added/changed (full redraw). */
uint32_t post_generation(void);
/** Incremented when any fact VALUE changes (live values: redraw only the changed rows). */
uint32_t post_fact_generation(void);
size_t post_count(void);
/** Snapshot of item i (safe while probes still write). 0 on success. */
int post_get(size_t i, post_item_t *out);
/** Light snapshot for overviews: no fact/action tables. */
typedef struct {
    char group[12];
    char name[24];
    char summary[72];
    post_status_t status;
    uint8_t nfacts, nactions, nchecks, nchecks_ok;
} post_header_t;
int post_get_header(size_t i, post_header_t *out);
/** Worst status across all items. */
post_status_t post_overall(void);
void post_tally(int *ok, int *warn, int *fail, int *nf);
/** Print all items (and their checks) to the serial log. */
void post_log_summary(void);

/* ---- deferred work ----------------------------------------------------------- */

typedef void (*post_defer_fn)(void *arg);
/** Run fn(arg) later in a low-priority worker (e.g. NVS commits from instant actions). False if the queue is full. */
bool post_defer(post_defer_fn fn, void *arg);

/* ---- probe runner with hard deadline ------------------------------------ */

typedef void (*post_probe_fn)(void *arg);

/**
 * Run fn(arg) in its own task and wait at most timeout_ms. On timeout the
 * task is abandoned (it frees itself when/if it finishes), the item
 * group/name gets status on_timeout ("TIMEOUT") and the caller continues.
 * Returns true if the probe completed in time.
 */
bool post_run(const char *group, const char *name, post_probe_fn fn, void *arg,
              uint32_t timeout_ms, post_status_t on_timeout);
/**
 * Inside a probe: true once its deadline passed and the runner moved on. Long
 * probes check it between steps and return early. Resources a hung probe still
 * holds are guarded by locks with timeouts (SDMMC lock, I2C bus lock), so a
 * later probe reports SKIPPED/busy instead of racing it.
 */
bool post_probe_cancelled(void);

#ifdef __cplusplus
}
#endif
