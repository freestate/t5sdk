/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Interactive hardware tests (buttons on item screens). Each init function is
 * a POST probe (run via post_run): it checks the hardware silently at boot and
 * registers the item's action buttons.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void test_audio_init(void *arg);    /* Audio > Record & play */
void test_camera_init(void *arg);   /* Camera > Live view */
void test_wifi_init(void *arg);     /* ESP32-C6 > Wi-Fi */
void test_keys_init(void *arg);     /* Display > On-screen keys */

#ifdef __cplusplus
}
#endif
