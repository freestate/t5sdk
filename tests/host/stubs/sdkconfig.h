/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * Host stub of sdkconfig.h - values mirror the Kconfig defaults of the
 * components (kbd, imu, systime).
 */
#pragma once

/* kbd (components/kbd/Kconfig, defaults) */
#define CONFIG_KBD_POLL_MS        30
#define CONFIG_KBD_PRESENCE_MS    1000
#define CONFIG_KBD_I2C_ADDR       0x16
#define CONFIG_TAB5_I2C_XFER_TIMEOUT_MS 1000

/* PSRAM present, task stacks allowed there (the Tab5 apps' setting): kbd.c's WithCaps path */
#define CONFIG_SPIRAM 1
#define CONFIG_FREERTOS_TASK_CREATE_ALLOW_EXT_MEM 1

/* imu (components/imu/Kconfig, defaults) */
#define CONFIG_IMU_LOG_ACCEL      0
#define CONFIG_IMU_ORIENT_SETTLE_MS 600

/* systime (components/systime/Kconfig, defaults) */
#define CONFIG_SYSTIME_TZ         "UTC"
#define CONFIG_SYSTIME_NTP_SERVER "pool.ntp.org"

/* net (components/net/Kconfig, defaults) */
#define CONFIG_NET_CONNECT_TIMEOUT_MS 15000
#define CONFIG_NET_RETRY_MAX_MS       60000

/* kbd: INT probe rate limit (components/kbd/Kconfig, default) */
#define CONFIG_KBD_INT_PROBE_MIN_MS 100

/* display (components/display/Kconfig, defaults) */
#define CONFIG_DISPLAY_LANE_BITRATE_MBPS 965
#define CONFIG_DISPLAY_DPI_CLOCK_MHZ     70
#define CONFIG_DISPLAY_BACKLIGHT_PERCENT 80
#define CONFIG_DISPLAY_LANDSCAPE_ROT180  1

/* board (components/board/Kconfig, defaults; CONFIG_TAB5_I2C_XFER_TIMEOUT_MS is above) */
#define CONFIG_TAB5_LCD_RST_LOW_MS    20
#define CONFIG_TAB5_LCD_RST_SETTLE_MS 300
#define CONFIG_TAB5_LCD_RST_DRIVE_PUSH_PULL 1

/* storage (components/storage/Kconfig, defaults; STORAGE_FLASH_FORMAT_BLANK default n: undefined) */
#define CONFIG_STORAGE_FLASH_PARTITION "storage"
#define CONFIG_STORAGE_FLASH_BASE_PATH "/data"
