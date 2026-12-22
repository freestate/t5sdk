/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Settings (NVS) and internal files at boot. Nothing is ever erased without the user:
 * an unreadable store is reported on the item Core > Storage, and the app asks with a
 * dialog (Cancel keeps the data and the app runs on without it).
 */
#pragma once

/** Early in app_main: storage_nvs_init() and storage_flash_mount(), never erasing or formatting. */
void storage_check_boot(void);
/** Create the Core > Storage item with the state and, if needed, the repair actions. */
void storage_check_report(void);
/** After the first render (UI loop about to run): ask about anything unreadable. */
void storage_check_ask(void);
