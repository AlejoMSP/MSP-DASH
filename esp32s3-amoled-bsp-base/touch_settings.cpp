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
#include "sd_logging.h"
#include "sd_storage.h"

static TouchCfg s_cfg;

void touch_settings_load(void) {
  touch_cfg_default(&s_cfg);
  Preferences p; p.begin("touch", true);
  if (p.isKey("cfg") && p.getBytesLength("cfg") == sizeof s_cfg) p.getBytes("cfg", &s_cfg, sizeof s_cfg);
  p.end();
  touch_cfg_clean(&s_cfg);
  g_touch_on = s_cfg.on;
  { Preferences d; d.begin("disp", true); g_gps_dot_on = d.getBool("gpsdot", false); d.end(); }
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

void gps_dot_set(bool on) {
  Preferences p; p.begin("disp", false); p.putBool("gpsdot", on); p.end();
  g_gps_dot_on = on;
}
void log_switch_popup(int which) {
  if (!sd_storage_is_mounted()) return;   // only the screens with a card log
  bool on = which ? sd_logging_debug(-1) : sd_logging_manual(-1);
  gauge_app_popup(which ? (on ? "Debug log ON" : "Debug log OFF") : (on ? "Logging ON" : "Logging OFF"));
}

void touch_settings_loop(void) {
  int g = g_touch_gesture;
  if (!g) return;
  g_touch_gesture = 0;
  if (g == TG_LOG_TAPS) { if (sd_storage_is_mounted()) log_switch_popup(0); else gauge_app_popup("No SD card: no logging here"); return; }
  if (g == TG_DEBUG_TAPS) { if (sd_storage_is_mounted()) log_switch_popup(1); else gauge_app_popup("No SD card: no logging here"); return; }
  if (!s_cfg.on || g <= TG_NONE || g >= TG_COUNT) return;
  int a = s_cfg.act[g], prm = s_cfg.param[g];
  if (a == BA_NONE) return;
  if (touch_action_local(a)) {
    if (a == BA_NEXT_PAGE) g_page_nav_delta = 1;
    else if (a == BA_PREV_PAGE) g_page_nav_delta = -1;
    else if (a == BA_GOTO_PAGE) g_requested_page = (prm >= 1 ? prm : 1) - 1;
    else if (a == BA_CLEAR_WARNING) g_alert_ack_req = 1;
    else if (a == BA_LOG_TOGGLE) log_switch_popup(0);
    else if (a == BA_DEBUG_TOGGLE) log_switch_popup(1);
    return;
  }
  if (!espnow_link_hub_heard()) { gauge_app_popup("No hub: touch action not sent"); return; }
  espnow_link_send_action(a, prm);
  char t[48]; snprintf(t, sizeof t, "%s", BA_NAMES[a]);
  gauge_app_popup(t);
}
