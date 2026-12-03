/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
#pragma once
/** Poll the development console (~50 Hz from the main loop). No-op unless CONFIG_T5SDK_DEBUG_CONSOLE. */
void debug_console_poll(void);
