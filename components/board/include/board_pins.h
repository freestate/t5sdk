/*
 * SPDX-FileCopyrightText: 2026 Akisa
 * SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0
 */
/*
 * M5Stack Tab5 pin and address map (ESP32-P4 side).
 *
 * Sources: M5Stack Tab5 schematic and the espressif/m5stack_tab5 BSP v1.3.4
 * (bsp/m5stack_tab5.h, bsp_feature_en.c). Entries marked [UD] are taken from
 * the M5Tab5-UserDemo conventions and are not exposed by the BSP.
 */
#pragma once

#include "driver/gpio.h"

/* ---- Internal I2C (system bus) ------------------------------------------ */
#define TAB5_I2C_PORT            0
#define TAB5_I2C_SDA             GPIO_NUM_31
#define TAB5_I2C_SCL             GPIO_NUM_32

/* ---- I2C 7-bit addresses ------------------------------------------------ */
#define TAB5_ADDR_IOX1           0x43  /* PI4IOE5V6408 #1 (ADDR low)          */
#define TAB5_ADDR_IOX2           0x44  /* PI4IOE5V6408 #2 (ADDR high)         */
#define TAB5_ADDR_INA226         0x41  /* battery / power monitor             */
#define TAB5_ADDR_BMI270         0x68  /* IMU                                 */
#define TAB5_ADDR_RX8130         0x32  /* RTC                                 */
#define TAB5_ADDR_ES8388         0x10  /* audio codec (DAC/ADC)               */
#define TAB5_ADDR_ES7210         0x40  /* 4-ch mic ADC                        */
#define TAB5_ADDR_TOUCH          0x55  /* ST7121/ST7123 TDDI touch            */
#define TAB5_ADDR_CAMERA         0x36  /* SC2356 camera sensor (SCCB)         */

/* ---- PI4IOE5V6408 #1 (0x43) pins ---------------------------------------- */
#define IOX1_P_RF_SWITCH         0     /* antenna select, LOW = internal    */
#define IOX1_P_SPK_EN            1
#define IOX1_P_EXT5V_EN          2     /* [UD] */
#define IOX1_P_LCD_RST           4     /* "E1.P4", BSP name: BSP_LCD_EN       */
#define IOX1_P_TP_RST            5     /* BSP name: BSP_TOUCH_EN              */
#define IOX1_P_CAM_RST           6
#define IOX1_P_HP_DET            7     /* [UD] input */

/* ---- PI4IOE5V6408 #2 (0x44) pins ---------------------------------------- */
#define IOX2_P_WLAN_PWR_EN       0     /* "E2.P0", BSP name: BSP_WIFI_EN      */
#define IOX2_P_USB5V_EN          3
#define IOX2_P_PWROFF_PULSE      4     /* [UD] driven only by board_pwroff_pulse() */
#define IOX2_P_NCHG_QC_EN        5     /* [UD] */
#define IOX2_P_CHG_STAT          6     /* [UD] input */
#define IOX2_P_CHG_EN            7     /* [UD] */

/* ---- Display ------------------------------------------------------------ */
#define TAB5_LCD_BACKLIGHT       GPIO_NUM_22
#define TAB5_LCD_TOUCH_INT       GPIO_NUM_23
#define TAB5_LCD_H_RES           720   /* native panel orientation: portrait  */
#define TAB5_LCD_V_RES           1280
#define TAB5_DSI_LANES           2
#define TAB5_DSI_PHY_LDO_CHAN    3     /* LDO_VO3 -> VDD_MIPI_DPHY            */
#define TAB5_DSI_PHY_LDO_MV      2500

/* ---- ESP32-C6 (Wi-Fi/BT co-processor) via SDIO, SDMMC slot 1 ------------ */
#define TAB5_C6_SDIO_CLK         GPIO_NUM_12
#define TAB5_C6_SDIO_CMD         GPIO_NUM_13
#define TAB5_C6_SDIO_D0          GPIO_NUM_11
#define TAB5_C6_SDIO_D1          GPIO_NUM_10
#define TAB5_C6_SDIO_D2          GPIO_NUM_9
#define TAB5_C6_SDIO_D3          GPIO_NUM_8
#define TAB5_C6_RESET            GPIO_NUM_15
#define TAB5_C6_IO2              GPIO_NUM_14

/* ---- microSD, SDMMC slot 0 (IOMUX pins) --------------------------------- */
#define TAB5_SD_D0               GPIO_NUM_39
#define TAB5_SD_D1               GPIO_NUM_40
#define TAB5_SD_D2               GPIO_NUM_41
#define TAB5_SD_D3               GPIO_NUM_42
#define TAB5_SD_CLK              GPIO_NUM_43
#define TAB5_SD_CMD              GPIO_NUM_44
#define TAB5_SD_PWR_LDO_CHAN     4     /* LDO_VO4 powers the SD IO domain     */

/* ---- Tab5 Keyboard (expansion) ------------------------------------------ */
#define TAB5_KBD_I2C_PORT        1
#define TAB5_KBD_SDA             GPIO_NUM_0
#define TAB5_KBD_SCL             GPIO_NUM_1
#define TAB5_KBD_INT             GPIO_NUM_50
