/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Development console on the USB-Serial-JTAG port (CONFIG_TM5OS_DEBUG_CONSOLE).
 * Polls the RX FIFO directly (no driver, so the log output path is untouched).
 *
 *   items            list items with their actions
 *   show <item>      print an item's facts
 *   act <item> <k>   start action k of item (instant actions run at once)
 *   tap <x> <y>      press + release at native panel coordinates
 *   rot l|p          landscape / portrait (until the IMU sees a turn)
 *   tasks            all tasks with priority and minimum free stack
 *   bench            time a footer update and a full render
 *   cancel           ask the running action to stop
 *   netdrop          force a Wi-Fi disconnect (tests auto-reconnect)
 *   restart          esp_restart()
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sdkconfig.h"
#include "debug_console.h"

#if CONFIG_TM5OS_DEBUG_CONSOLE
#include "post_report.h"
#include "ui_status.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_wifi.h"
#include "hal/usb_serial_jtag_ll.h"

static const char *TAG = "console";
static char s_line[64];
static int s_len;
static int s_tap_x = -1, s_tap_y = -1;

static void run(char *cmd)
{
    char *argv[4] = {0};
    int argc = 0;
    for (char *t = strtok(cmd, " \t"); t && argc < 4; t = strtok(NULL, " \t")) {
        argv[argc++] = t;
    }
    if (!argc) {
        return;
    }
    if (!strcmp(argv[0], "items")) {
        static post_item_t it;
        for (size_t i = 0; post_get(i, &it) == 0; i++) {
            char acts[96] = "";
            int n = 0;
            for (int k = 0; k < it.nactions; k++) {
                n += snprintf(acts + n, sizeof(acts) - n, " [%d:%s%s]", k, it.actions[k].label,
                              it.actions[k].instant ? "*" : "");
                if (n >= (int)sizeof(acts)) {
                    break;
                }
            }
            ESP_LOGI(TAG, "%2u %-10s %-16s %-10s%s", (unsigned)i, it.group, it.name, post_status_str(it.status), acts);
        }
    } else if (!strcmp(argv[0], "show") && argc == 2) {
        static post_item_t it;
        if (post_get(atoi(argv[1]), &it) == 0) {
            ESP_LOGI(TAG, "%s / %s: %s - %s", it.group, it.name, post_status_str(it.status), it.summary);
            for (int f = 0; f < it.nfacts; f++) {
                ESP_LOGI(TAG, "  %-20s %s", it.facts[f].label, it.facts[f].value);
            }
        }
    } else if (!strcmp(argv[0], "act") && argc == 3) {
        int i = atoi(argv[1]), k = atoi(argv[2]);
        if (post_action_is_instant(i, k)) {
            post_action_run_instant(i, k);
            ESP_LOGI(TAG, "instant action %d/%d done", i, k);
        } else {
            ESP_LOGI(TAG, "action %d/%d: %s", i, k, post_action_start(i, k) ? "started" : "REFUSED (busy/invalid)");
        }
    } else if (!strcmp(argv[0], "tap") && argc == 3) {
        s_tap_x = atoi(argv[1]);
        s_tap_y = atoi(argv[2]);
        ui_status_touch(true, s_tap_x, s_tap_y);
        ESP_LOGI(TAG, "tap %d,%d", s_tap_x, s_tap_y);
    } else if (!strcmp(argv[0], "netdrop")) {
        ESP_LOGW(TAG, "forcing a Wi-Fi disconnect: %s", esp_err_to_name(esp_wifi_disconnect()));
    } else if (!strcmp(argv[0], "bench")) {
        int64_t t0 = esp_timer_get_time();
        for (int i = 0; i < 20; i++) {
            ui_status_tick();             /* footer redraw + flush (partial update) */
        }
        int64_t t1 = esp_timer_get_time();
        for (int i = 0; i < 5; i++) {
            ui_status_render();           /* full redraw, double-buffered */
        }
        int64_t t2 = esp_timer_get_time();
        ESP_LOGI(TAG, "bench: footer update %lld us, full render %lld us", (t1 - t0) / 20, (t2 - t1) / 5);
    } else if (!strcmp(argv[0], "rot") && argc == 2) {
        ui_status_set_portrait(argv[1][0] == 'p');   /* autorotate overrides it on the next turn */
        ESP_LOGI(TAG, "rotation: %s", argv[1][0] == 'p' ? "portrait" : "landscape");
    } else if (!strcmp(argv[0], "tasks")) {
        static TaskStatus_t st[40];
        UBaseType_t n = uxTaskGetSystemState(st, 40, NULL);
        for (UBaseType_t i = 0; i < n; i++) {
            ESP_LOGI(TAG, "task %-16s prio %2u  free stack %5u B", st[i].pcTaskName, (unsigned)st[i].uxCurrentPriority,
                     (unsigned)st[i].usStackHighWaterMark);
        }
    } else if (!strcmp(argv[0], "cancel")) {
        post_action_cancel();
        ESP_LOGI(TAG, "cancel requested");
    } else if (!strcmp(argv[0], "restart")) {
        ESP_LOGW(TAG, "restart requested");
        esp_restart();
    } else {
        ESP_LOGW(TAG, "commands: items | show <item> | act <item> <k> | rot l|p | tasks | bench | cancel | netdrop | tap <x> <y> | restart");
    }
}

void debug_console_poll(void)
{
    if (s_tap_x >= 0) {                 /* release one poll (~20 ms) after the press */
        ui_status_touch(false, s_tap_x, s_tap_y);
        s_tap_x = -1;
    }
    uint8_t b[32];
    while (usb_serial_jtag_ll_rxfifo_data_available()) {
        int n = usb_serial_jtag_ll_read_rxfifo(b, sizeof(b));
        for (int i = 0; i < n; i++) {
            if (b[i] == '\n' || b[i] == '\r') {
                s_line[s_len] = 0;
                if (s_len) {
                    run(s_line);
                }
                s_len = 0;
            } else if (s_len < (int)sizeof(s_line) - 1) {
                s_line[s_len++] = (char)b[i];
            }
        }
    }
}
#else
void debug_console_poll(void) {}
#endif
