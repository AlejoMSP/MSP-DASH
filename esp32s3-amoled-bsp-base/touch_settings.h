// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// touch_settings.h - this screen's touch settings and its turn (screens 254), saved in NVS; see touch_input.h.
#include "touch_input.h"
void touch_settings_load(void);                 // at start-up, after the display: touch on/off and the saved turn
void touch_settings_get(TouchCfg *out);
void touch_settings_set(const TouchCfg *c);     // saved, used at once
void touch_settings_loop(void);                 // runs a gesture's action (from loop())
int rotation_saved(void);                       // 0-3, or ROT_DEFAULT when not set
void rotation_set(int rot);                     // 0-3 saved and used at once; ROT_DEFAULT = back to the board's own
// Log now (which 0) or the debug log (1) on/off, with a pop-up; nothing on a screen with no SD card. Any task.
void log_switch_popup(int which);
// GPS lock dot on this screen (NVS disp "gpsdot"), loaded by touch_settings_load
void gps_dot_set(bool on);
