// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// touch_input.h - touch as an extra button (screens 254 on), and the screen's turn. Pure C: host-tested
// (tests/host/test_touch_input.cpp).
//   Off by default, per screen (Settings page, NVS "touch"). When on, six gestures (tap, long press, four swipes) each
//   run one of the hub buttons' actions (button_actions.h). Page actions and Clear warning run on the screen itself;
//   the rest go to the hub ("MST1" packet, link_packets.h), which runs them like a button press.
//   The panel's touch points are turned like the picture first (tg_rotate, the same sums LVGL uses), so "swipe left"
//   is left as the driver sees it whatever the rotation.
#include <stdint.h>
#include <stdlib.h>
#include "button_actions.h"

enum { TG_NONE = 0, TG_TAP, TG_LONG, TG_LEFT, TG_RIGHT, TG_UP, TG_DOWN, TG_COUNT };
static const char *const TG_NAMES[TG_COUNT] = { "", "Tap", "Long press", "Swipe left", "Swipe right", "Swipe up", "Swipe down" };
static const char *const TG_KEYS[TG_COUNT] = { "", "tap", "long", "left", "right", "up", "down" };
#define TG_SWIPE_MIN_PX 70    // a swipe moves at least this far
#define TG_TAP_MOVE_PX  30    // a tap or long press moves less than this
#define TG_TAP_MAX_MS   500
#define TG_LONG_MS      800

typedef struct { uint8_t down, fired; int16_t x0, y0, x, y; uint32_t t0; } TgState;

// One touch sample (pressed or not, the point already turned like the picture). Returns the gesture that just ended
// (or the long press, while still held), else TG_NONE.
static inline int tg_feed(TgState *s, int pressed, int x, int y, uint32_t now) {
  if (pressed) {
    if (!s->down) { s->down = 1; s->fired = 0; s->x0 = (int16_t)x; s->y0 = (int16_t)y; s->t0 = now; }
    s->x = (int16_t)x; s->y = (int16_t)y;
    if (!s->fired && now - s->t0 >= TG_LONG_MS && abs(s->x - s->x0) < TG_TAP_MOVE_PX && abs(s->y - s->y0) < TG_TAP_MOVE_PX) {
      s->fired = 1; return TG_LONG;
    }
    return TG_NONE;
  }
  if (!s->down) return TG_NONE;
  s->down = 0;
  if (s->fired) return TG_NONE;
  int dx = s->x - s->x0, dy = s->y - s->y0, ax = abs(dx), ay = abs(dy);
  if (ax >= TG_SWIPE_MIN_PX && ax >= ay) return dx < 0 ? TG_LEFT : TG_RIGHT;
  if (ay >= TG_SWIPE_MIN_PX && ay > ax) return dy < 0 ? TG_UP : TG_DOWN;
  if (ax < TG_TAP_MOVE_PX && ay < TG_TAP_MOVE_PX && now - s->t0 <= TG_TAP_MAX_MS) return TG_TAP;
  return TG_NONE;
}

// A panel point to the picture's point for rotation rot (0 none, 1 = 90, 2 = 180, 3 = 270 degrees), as LVGL does it
// for its own touch input (lv_indev.c), on a square res x res panel.
static inline void tg_rotate(int rot, int res, int *x, int *y) {
  if (rot == 2 || rot == 3) { *x = res - *x - 1; *y = res - *y - 1; }
  if (rot == 1 || rot == 3) { int t = *y; *y = *x; *x = res - t - 1; }
}

// ---- tap zones for logging (screens 257): work even with touch off ----
//   two taps on the top third: Log now on/off; three taps on the bottom third: the debug log on/off.
// Taps are counted here: a single tap is held back TG_MULTI_MS (more may follow) and then given out as TG_TAP, so a
// tap action still works. Fed every touch read (tg_taps_feed with what tg_feed returned, and where the finger went down).
enum { TG_LOG_TAPS = 20, TG_DEBUG_TAPS = 21 };   // not settable: always these
#define TG_MULTI_MS 400
typedef struct { uint8_t n, zone; uint32_t lastMs; } TgTaps;
static inline int tg_zone(int y, int res) { return y < res / 3 ? 1 : y >= res - res / 3 ? 3 : 2; }   // 1 top, 2 middle, 3 bottom
static inline int tg_taps_feed(TgTaps *t, int gesture, int y0, int res, uint32_t now) {
  if (gesture == TG_TAP) {
    int z = tg_zone(y0, res);
    if (t->n && (z != t->zone || now - t->lastMs > TG_MULTI_MS)) t->n = 0;   // a new run of taps
    t->zone = (uint8_t)z; t->n++; t->lastMs = now;
    if (z == 1 && t->n == 2) { t->n = 0; return TG_LOG_TAPS; }
    if (z == 3 && t->n == 3) { t->n = 0; return TG_DEBUG_TAPS; }
    return TG_NONE;   // held back: maybe more taps
  }
  if (t->n && now - t->lastMs > TG_MULTI_MS) {   // the run ended: one tap is a tap; two or more that made nothing are dropped
    int was = t->n; t->n = 0;
    if (was == 1) return TG_TAP;
  }
  return gesture;   // swipes and long presses pass straight through
}

// ---- settings ----
typedef struct { uint8_t on; uint8_t act[TG_COUNT]; uint8_t param[TG_COUNT]; } TouchCfg;
// Off. The actions are what turning it on starts with: swipes change pages, a long press clears a warning.
static inline void touch_cfg_default(TouchCfg *c) {
  for (int i = 0; i < TG_COUNT; i++) { c->act[i] = BA_NONE; c->param[i] = 0; }
  c->on = 0;
  c->act[TG_LEFT] = BA_NEXT_PAGE; c->act[TG_RIGHT] = BA_PREV_PAGE; c->act[TG_LONG] = BA_CLEAR_WARNING;
}
// Every button action but "Next gauge (choose screen)", which moves the hub's buttons between screens.
static inline int touch_action_ok(int a) { return a >= 0 && a < BA_COUNT && a != BA_NEXT_GAUGE; }
// Runs on the screen itself (works with no hub): the page actions and Clear warning. The rest go to the hub.
static inline int touch_action_local(int a) {
  return a == BA_NEXT_PAGE || a == BA_PREV_PAGE || a == BA_GOTO_PAGE || a == BA_CLEAR_WARNING ||
         a == BA_LOG_TOGGLE || a == BA_DEBUG_TOGGLE;   // logging: this screen's own card
}
// A loaded config made safe: unknown actions become Nothing.
static inline void touch_cfg_clean(TouchCfg *c) {
  c->on = c->on ? 1 : 0;
  c->act[TG_NONE] = BA_NONE;
  for (int i = 0; i < TG_COUNT; i++) if (!touch_action_ok(c->act[i])) c->act[i] = BA_NONE;
}

// ---- rotation (NVS "disp" key "rot") ----
#define ROT_DEFAULT 255   // not set: the board's own (board_*.h BOARD_LCD_ROTATE)
static inline int rot_pick(int saved, int boardDefault) { return saved >= 0 && saved <= 3 ? saved : boardDefault; }
static inline int rot_degrees(int rot) { return (rot & 3) * 90; }
