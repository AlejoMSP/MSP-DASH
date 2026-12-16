// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// A stand-in for the real gauge_app.c, for the tearing control test: nothing but a big clock, updated once a
// second, on an otherwise completely bare board (no WiFi, no CAN, no SD, no web server, no gauge dashboard at
// all). If this tears too, the tearing has nothing to do with the gauge cluster's own code - it's the display
// driver and the panel itself. If it never tears, the gauge app's own rendering is at least part of the story.
#include "lvgl.h"
#include "gauge_app.h"
#include <stdio.h>

static lv_obj_t *s_label = NULL;
static uint32_t s_seconds = 0;

static void clock_timer_cb(lv_timer_t *t) {
  (void)t;
  s_seconds++;
  uint32_t h = (s_seconds / 3600) % 24, m = (s_seconds / 60) % 60, s = s_seconds % 60;
  char buf[16];
  snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", (unsigned long)h, (unsigned long)m, (unsigned long)s);
  lv_label_set_text(s_label, buf);
}

void build_gauge_app(void) {
  lv_obj_t *scr = lv_scr_act();
  lv_obj_set_style_bg_color(scr, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

  s_label = lv_label_create(scr);
  lv_obj_set_style_text_color(s_label, lv_color_hex(0xFFFFFF), 0);
  lv_obj_set_style_text_font(s_label, &lv_font_montserrat_48, 0);
  lv_label_set_text(s_label, "00:00:00");
  lv_obj_center(s_label);

  lv_timer_create(clock_timer_cb, 1000, NULL);   // once a second - about as light a redraw workload as exists
}

int gauge_app_alert_showing(void) { return 0; }
