/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Minimal dependency-free test harness for the host unit tests.
 * Each test binary defines test_*(void) functions and a main() that calls them,
 * then returns non-zero if any TEST_* failed. No framework to fetch — the tests
 * only need a C compiler and the stubs in tests/host/stubs/.
 */
#pragma once

#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>

static int g_pass = 0;
static int g_fail = 0;

static void t_check(int line, bool ok, const char *expr)
{
    if (ok) {
        g_pass++;
    } else {
        g_fail++;
        printf("  FAIL line %d: %s\n", line, expr);
    }
}

#define TEST_EQ(a, b)   do { long _a = (long)(a), _b = (long)(b); t_check(__LINE__, _a == _b, #a " == " #b); } while (0)
#define TEST_NE(a, b)   do { long _a = (long)(a), _b = (long)(b); t_check(__LINE__, _a != _b, #a " != " #b); } while (0)
#define TEST_TRUE(x)    t_check(__LINE__, (bool)(x), #x)
#define TEST_FALSE(x)   t_check(__LINE__, !(bool)(x), "!(" #x ")")
#define SUITE(name)     printf("== %s ==\n", name)
#define TALLY(name)     do { printf("== %s: %d passed, %d failed ==\n", name, g_pass, g_fail); return g_fail ? 1 : 0; } while (0)
