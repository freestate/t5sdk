/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Interaction interface between test actions and whatever UI shows them.
 *
 * Tests (components/tests) call only these functions; the UI (ui_status)
 * registers its implementation once with post_ui_register(). Without a UI
 * (headless build, or before the display is up) every call returns a safe
 * "cancelled / nothing shown" result, so tests never depend on a screen.
 *
 * All functions are called from ACTION tasks and may block up to their timeout.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    /* modal list: index of the chosen entry, -1 on cancel / timeout (detail may be NULL) */
    int (*choose)(const char *title, const char *const *items, const char *const *detail, int n,
                  uint32_t timeout_ms);
    /* text entry; buf holds the initial text and receives the result; true on OK */
    bool (*input)(const char *title, char *buf, size_t len, bool secret, uint32_t timeout_ms);
    /* full-screen view owned by the action (on) / given back (off) */
    void (*exclusive)(bool on);
    /* show an RGB565 frame, scaled to fit, with an optional caption (exclusive view only) */
    void (*show_frame)(const uint16_t *rgb565, int w, int h, const char *caption);
    /* control buttons along the bottom of the exclusive view (n = 0 removes them) */
    void (*buttons)(const char *const *labels, int n);
    /* index of the button tapped since the last call, or -1 */
    int (*button_poll)(void);
    /* on-screen keyboard key size in % (UI setting, used by the keyboard test) */
    int (*key_scale)(void);
    void (*set_key_scale)(int percent);
} post_ui_t;

/** Register the UI implementation (the struct must stay valid). NULL unregisters. */
void post_ui_register(const post_ui_t *ui);
bool post_ui_available(void);

int post_ui_choose(const char *title, const char *const *items, const char *const *detail, int n,
                   uint32_t timeout_ms);
bool post_ui_input(const char *title, char *buf, size_t len, bool secret, uint32_t timeout_ms);
void post_ui_exclusive(bool on);
void post_ui_show_frame(const uint16_t *rgb565, int w, int h, const char *caption);
void post_ui_buttons(const char *const *labels, int n);
int post_ui_button_poll(void);
/** -1 if the UI has no on-screen keyboard. */
int post_ui_key_scale(void);
void post_ui_set_key_scale(int percent);

#ifdef __cplusplus
}
#endif
