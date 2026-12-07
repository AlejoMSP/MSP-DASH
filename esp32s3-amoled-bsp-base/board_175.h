// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// Waveshare ESP32-S3-Touch-AMOLED-1.75: 466x466, CO5300 display, CST9217 touch, AXP2101 power chip (left at its own
// defaults: Waveshare's display examples do not set it up). Pins from Waveshare's pin_config.h and HARDWARE_REFERENCE.md
// (github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75). NOT yet tested on a real board.
#define BOARD_LABEL        "Waveshare AMOLED 1.75"
#define BOARD_FW_NAME      "waveshare-esp32-s3-touch-amoled-1.75"   // = FW_BOARD_SCREENS_175 (fw_release.h)
#define BOARD_LCD_RES      466
#define BOARD_LCD_CS       12
#define BOARD_LCD_PCLK     38
#define BOARD_LCD_D0       4
#define BOARD_LCD_D1       5
#define BOARD_LCD_D2       6
#define BOARD_LCD_D3       7
#define BOARD_LCD_RST      39
#define BOARD_LCD_FIXED_ID 0xff       // always a CO5300 (its 6-pixel column offset is handled in lcd_bsp.c)
#define BOARD_LCD_ROTATE   0          // as in Waveshare's examples; change here if the picture sits turned
#define BOARD_TOUCH_CST9217 1
#define BOARD_TOUCH_SDA    15
#define BOARD_TOUCH_SCL    14
#define BOARD_TOUCH_RST    40
#define BOARD_TOUCH_INT    11
#define BOARD_TOUCH_MIRROR_X 1        // Waveshare's examples mirror both axes
#define BOARD_TOUCH_MIRROR_Y 1
#define BOARD_SD_CS        41         // TF card over SPI (D3/CS, CLK, CMD = MOSI, D0 = MISO)
#define BOARD_SD_CLK       2
#define BOARD_SD_MOSI      1
#define BOARD_SD_MISO      3
