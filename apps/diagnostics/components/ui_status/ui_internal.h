/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Shared between status_screen.c (inspector) and ui_dialog.c (modal dialogs +
 * on-screen keyboard). Private to the ui_status component.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "gfx.h"

#define C_BG       RGB565(0x10, 0x14, 0x1C)
#define C_HDR      RGB565(0x1C, 0x2A, 0x44)
#define C_TILE     RGB565(0x22, 0x2A, 0x38)
#define C_TILE_ON  RGB565(0x3A, 0x48, 0x62)
#define C_ROW      RGB565(0x1A, 0x20, 0x2C)
#define C_TEXT     RGB565(0xF0, 0xF0, 0xF0)
#define C_DIM      RGB565(0x9A, 0xA4, 0xB4)
#define C_OK       RGB565(0x2E, 0xB8, 0x5C)
#define C_WARN     RGB565(0xF2, 0xB1, 0x1F)
#define C_FAIL     RGB565(0xE5, 0x3E, 0x3E)
#define C_NF       RGB565(0x5A, 0x64, 0x74)
#define C_BLACK    RGB565(0, 0, 0)
#define C_KEY      RGB565(0x2A, 0x32, 0x42)
#define C_KEY_FN   RGB565(0x1C, 0x2A, 0x44)
#define C_ACCENT   RGB565(0x3B, 0x82, 0xF6)

/* recursive lock held by every drawing entry point */
void ui_draw_lock(void);
void ui_draw_unlock(void);

void ui_badge(int x, int y, int w, int h, int s, uint16_t bg, uint16_t fg, const char *txt);
void ui_frame(int x, int y, int w, int h, int t, uint16_t c);
/* full redraw of whatever is on top (inspector or dialog), double-buffered */
void ui_redraw(void);

/* ---- ui_dialog.c -------------------------------------------------------- */
bool ui_dialog_active(void);
void ui_dialog_draw(void);                       /* inside a frame, whole screen */
void ui_dialog_touch(bool pressed, int x, int y); /* logical coordinates */
void ui_dialog_tick(void);                        /* ~50 Hz from the main loop */
