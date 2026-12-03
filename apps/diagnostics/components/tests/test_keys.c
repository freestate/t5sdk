/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Display > On-screen keys: try the soft keyboard and tune its size.
 */
#include <stdio.h>
#include <string.h>
#include "tests.h"
#include "post_report.h"
#include "post_ui.h"

static const char *G = "Display";
static const char *N = "On-screen keys";

static void show_scale(int it)
{
    post_fact_live(it, "Key height", "%d %% (stored)", post_ui_key_scale());
}

static void act_test(int it)
{
    static char text[64];
    text[0] = 0;
    bool ok = post_ui_input("Keyboard test - type anything", text, sizeof(text), false, 300000);
    post_fact_live(it, "Last input", "%s", ok ? (text[0] ? text : "(empty)") : "(cancelled)");
}

static void act_smaller(int it) { post_ui_set_key_scale(post_ui_key_scale() - 10); show_scale(it); }
static void act_larger(int it)  { post_ui_set_key_scale(post_ui_key_scale() + 10); show_scale(it); }

void test_keys_init(void *arg)
{
    (void)arg;
    int it = post_item(G, N);
    post_fact(it, "Layout", "Tab5 Keyboard (QWERTY), reduced");
    post_fact(it, "Landscape", "12 key units per row, 4 rows");
    post_fact(it, "Portrait", "10 key units per row, 5 rows");
    post_fact(it, "Key height", "-");
    show_scale(it);
    post_fact(it, "Last input", "-");
    post_fact(it, "Hardware", "Tab5 Keyboard types into the field");
    post_action_add(it, "Test input", act_test);
    post_action_add_instant(it, "Keys -", act_smaller);
    post_action_add_instant(it, "Keys +", act_larger);
    post_add(G, N, POST_OK, 0, "tap Test input, tune with Keys -/+");
}
