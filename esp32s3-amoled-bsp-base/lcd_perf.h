// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// lcd_perf.h - display performance numbers, measured in the LVGL task (lcd_bsp.c), updated once a second.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
uint32_t lcd_perf_fps(void);        // frames sent to the panel in the last second
uint32_t lcd_perf_busy_pct(void);   // share of the last second LVGL spent drawing (lv_timer_handler), 0-100
uint32_t lcd_odd_areas(void);       // screen areas sent not even-aligned since start-up (screens 274): should stay 0
void lcd_perf_overlay(bool on);     // small "fps / busy" label in the top corner of the screen
bool lcd_perf_overlay_on(void);
void lcd_set_brightness_pct(int pct);  // 5-100 %; applied by the LVGL task between frames (it shares the SPI bus)
int lcd_get_brightness_pct(void);
// The picture's turn (screens 254): 0 none, 1 = 90, 2 = 180, 3 = 270 degrees; applied by the LVGL task, touch turns with it
void lcd_set_rotation(int rot);
int lcd_get_rotation(void);
// Touch gestures (touch_input.h): read only while g_touch_on; the last one waits in g_touch_gesture (TG_*) for loop()
extern volatile int g_touch_on;
extern volatile int g_touch_gesture;
#ifdef __cplusplus
}
#endif
