// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// touch_settings.cpp - see touch_settings.h and touch_input.h.
#include <Arduino.h>
#include <Preferences.h>
#include "touch_settings.h"
#include "board.h"
#include "lcd_perf.h"
#include "gauge_app.h"
#include "espnow_link.h"

static TouchCfg s_cfg;

void touch_settings_load(void) {
  touch_cfg_default(&s_cfg);
  Preferences p; p.begin("touch", true);
  if (p.isKey("cfg") && p.getBytesLength("cfg") == sizeof s_cfg) p.getBytes("cfg", &s_cfg, sizeof s_cfg);
  p.end();
  touch_cfg_clean(&s_cfg);
  g_touch_on = s_cfg.on;
  int r = rotation_saved();
  if (r != ROT_DEFAULT) lcd_set_rotation(r);
}
void touch_settings_get(TouchCfg *out) { *out = s_cfg; }
void touch_settings_set(const TouchCfg *c) {
  s_cfg = *c; touch_cfg_clean(&s_cfg);
  Preferences p; p.begin("touch", false); p.putBytes("cfg", &s_cfg, sizeof s_cfg); p.end();
  g_touch_on = s_cfg.on;
}
int rotation_saved(void) {
  Preferences p; p.begin("disp", true);
  int r = p.isKey("rot") ? p.getUChar("rot", ROT_DEFAULT) : ROT_DEFAULT;
  p.end();
  return r >= 0 && r <= 3 ? r : ROT_DEFAULT;
}
void rotation_set(int rot) {
  Preferences p; p.begin("disp", false);
  if (rot >= 0 && rot <= 3) p.putUChar("rot", (uint8_t)rot); else p.remove("rot");
  p.end();
  lcd_set_rotation(rot_pick(rot, BOARD_LCD_ROTATE));
}

void touch_settings_loop(void) {
  int g = g_touch_gesture;
  if (!g) return;
  g_touch_gesture = 0;
  if (!s_cfg.on || g <= TG_NONE || g >= TG_COUNT) return;
  if (g == TG_TAP && gauge_app_alert_showing()) return;   // that tap dismissed the warning: nothing more
  int a = s_cfg.act[g], prm = s_cfg.param[g];
  if (a == BA_NONE) return;
  if (touch_action_local(a)) {
    if (a == BA_NEXT_PAGE) g_page_nav_delta = 1;
    else if (a == BA_PREV_PAGE) g_page_nav_delta = -1;
    else if (a == BA_GOTO_PAGE) g_requested_page = (prm >= 1 ? prm : 1) - 1;
    else if (a == BA_CLEAR_WARNING) g_alert_ack_req = 1;
    return;
  }
  if (!espnow_link_hub_heard()) { gauge_app_popup("No hub: touch action not sent"); return; }
  espnow_link_send_action(a, prm);
  char t[48]; snprintf(t, sizeof t, "%s", BA_NAMES[a]);
  gauge_app_popup(t);
}
