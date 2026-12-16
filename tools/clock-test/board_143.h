// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// Waveshare ESP32-S3-Touch-AMOLED-1.43: 466x466, SH8601 or CO5300 display (read at start-up), FT3168 touch.
#define BOARD_LABEL        "Waveshare AMOLED 1.43"
#define BOARD_FW_NAME      "waveshare-esp32-s3-touch-amoled-1.43"   // = FW_BOARD_SCREENS_143 (fw_release.h)
#define BOARD_LCD_RES      466
#define BOARD_LCD_CS       9
#define BOARD_LCD_PCLK     10
#define BOARD_LCD_D0       11
#define BOARD_LCD_D1       12
#define BOARD_LCD_D2       13
#define BOARD_LCD_D3       14
#define BOARD_LCD_RST      21
#define BOARD_LCD_FIXED_ID 0          // 0: read the display chip at start-up (SH8601 0x86, CO5300 0xff)
#define BOARD_LCD_ROTATE   3          // LVGL software rotation: 0 none, 1 = 90, 2 = 180, 3 = 270 degrees
#define BOARD_TOUCH_FT3168 1
#define BOARD_TOUCH_SDA    47
#define BOARD_TOUCH_SCL    48
#define BOARD_TOUCH_RST    (-1)
#define BOARD_SD_CS        38         // TF card over SPI
#define BOARD_SD_CLK       41
#define BOARD_SD_MOSI      39
#define BOARD_SD_MISO      40
