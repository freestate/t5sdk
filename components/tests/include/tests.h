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

#ifdef __cplusplus
}
#endif
