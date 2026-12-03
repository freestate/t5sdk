/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#include "post_ui.h"

static const post_ui_t *volatile s_ui;

void post_ui_register(const post_ui_t *ui) { s_ui = ui; }
bool post_ui_available(void) { return s_ui != NULL; }

int post_ui_choose(const char *title, const char *const *items, const char *const *detail, int n,
                   uint32_t timeout_ms)
{
    const post_ui_t *u = s_ui;
    return u && u->choose ? u->choose(title, items, detail, n, timeout_ms) : -1;
}

bool post_ui_input(const char *title, char *buf, size_t len, bool secret, uint32_t timeout_ms)
{
    const post_ui_t *u = s_ui;
    return u && u->input ? u->input(title, buf, len, secret, timeout_ms) : false;
}

void post_ui_exclusive(bool on)
{
    const post_ui_t *u = s_ui;
    if (u && u->exclusive) {
        u->exclusive(on);
    }
}

void post_ui_show_frame(const uint16_t *rgb565, int w, int h, const char *caption)
{
    const post_ui_t *u = s_ui;
    if (u && u->show_frame) {
        u->show_frame(rgb565, w, h, caption);
    }
}

void post_ui_buttons(const char *const *labels, int n)
{
    const post_ui_t *u = s_ui;
    if (u && u->buttons) {
        u->buttons(labels, n);
    }
}

int post_ui_button_poll(void)
{
    const post_ui_t *u = s_ui;
    return u && u->button_poll ? u->button_poll() : -1;
}

int post_ui_key_scale(void)
{
    const post_ui_t *u = s_ui;
    return u && u->key_scale ? u->key_scale() : -1;
}

void post_ui_set_key_scale(int percent)
{
    const post_ui_t *u = s_ui;
    if (u && u->set_key_scale) {
        u->set_key_scale(percent);
    }
}
