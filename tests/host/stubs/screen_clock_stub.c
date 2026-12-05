// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
/* For the C display tests (gauge_app.c against LVGL): the screen's clock never knows the time, so a clock gauge shows
   its "no time yet" text. The real screen_clock.cpp is C++ and needs Arduino's millis(); the C++ tests link that one. */
#include "screen_clock.h"
#include <string.h>
void screen_clock_set(uint32_t utc, int16_t offsetMin) { (void)utc; (void)offsetMin; }
bool screen_clock_now(uint32_t *utc, int16_t *offsetMin) { (void)utc; (void)offsetMin; return false; }
bool screen_clock_text(int fmt, char *out, int len) { (void)fmt; if (len > 0) out[0] = 0; return false; }
