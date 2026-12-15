// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#ifndef LCD_CONFIG_H
#define LCD_CONFIG_H
#include "board.h"   // the pins of the board this build is for (board_143.h, board_175.h)

#define EXAMPLE_LCD_H_RES              BOARD_LCD_RES
#define EXAMPLE_LCD_V_RES              BOARD_LCD_RES

#define LCD_BIT_PER_PIXEL              16

#define EXAMPLE_PIN_NUM_LCD_CS            BOARD_LCD_CS
#define EXAMPLE_PIN_NUM_LCD_PCLK          BOARD_LCD_PCLK
#define EXAMPLE_PIN_NUM_LCD_DATA0         BOARD_LCD_D0
#define EXAMPLE_PIN_NUM_LCD_DATA1         BOARD_LCD_D1
#define EXAMPLE_PIN_NUM_LCD_DATA2         BOARD_LCD_D2
#define EXAMPLE_PIN_NUM_LCD_DATA3         BOARD_LCD_D3
#define EXAMPLE_PIN_NUM_LCD_RST           BOARD_LCD_RST
#define EXAMPLE_PIN_NUM_BK_LIGHT          (-1)

// Reduced from /4 to /10 (was ~216KB of DMA-capable RAM for double
// buffering) - WiFi/AsyncWebServer also need DMA-capable memory for
// their own radio/buffer operations, and the two were competing for
// the same limited pool, causing a buf2 allocation assert-failure/
// crash-loop on boot once web_monitor.cpp was added. This smaller
// buffer trades slightly more frequent partial-screen flushes for
// comfortable headroom - matches the buffer fraction our earlier
// v9-based sketches used successfully.
#define EXAMPLE_LVGL_BUF_HEIGHT        (EXAMPLE_LCD_V_RES / 10)
#define EXAMPLE_LVGL_TICK_PERIOD_MS    2                          //Timer time
#define EXAMPLE_LVGL_TASK_MAX_DELAY_MS 500                        //LVGL Indicates the maximum time for a task to run
// Build 271's test (raised this to 50 to cap the flush rate) disproved the "frequency exposes a hardware flaw"
// theory - garbling came back immediately, even flushing much slower. Reverted to 1.
#define EXAMPLE_LVGL_TASK_MIN_DELAY_MS 1                           //LVGL Minimum time to run a task
#define EXAMPLE_LVGL_TASK_STACK_SIZE   (4 * 1024)                 //LVGL runs the task stack
#define EXAMPLE_LVGL_TASK_PRIORITY     2                          //LVGL Running task priority

#define I2C_ADDR_FT3168 0x38
#define EXAMPLE_PIN_NUM_TOUCH_SCL BOARD_TOUCH_SCL
#define EXAMPLE_PIN_NUM_TOUCH_SDA BOARD_TOUCH_SDA

#endif