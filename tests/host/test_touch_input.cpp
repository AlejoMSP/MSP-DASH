// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Touch gestures, their settings and the picture's turn (esp32s3-amoled-bsp-base/touch_input.h).
// Build: g++ -std=c++17 -I../../esp32s3-amoled-bsp-base test_touch_input.cpp
#include <stdio.h>
#include <string.h>
#include "touch_input.h"
#include "link_packets.h"
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
// a finger from (x0, y0) to (x1, y1) over ms, sampled every 30 ms as LVGL reads it; returns every gesture seen
static int stroke(int x0, int y0, int x1, int y1, uint32_t ms, int *out = nullptr) {
  TgState s = {}; int got = TG_NONE, n = 0;
  for (uint32_t t = 0; t <= ms; t += 30) {
    int x = x0 + (int)((long)(x1 - x0) * t / (ms ? ms : 1)), y = y0 + (int)((long)(y1 - y0) * t / (ms ? ms : 1));
    int g = tg_feed(&s, 1, x, y, 1000 + t); if (g) { got = g; n++; }
  }
  int g = tg_feed(&s, 0, x1, y1, 1000 + ms + 30); if (g) { got = g; n++; }
  if (out) *out = n;
  return got;
}
int main() {
  CHECK(stroke(233, 233, 236, 231, 120) == TG_TAP, "a short touch that does not move: tap");
  CHECK(stroke(300, 233, 100, 240, 250) == TG_LEFT && stroke(100, 233, 300, 220, 250) == TG_RIGHT, "swipes left and right");
  CHECK(stroke(233, 350, 240, 100, 250) == TG_UP && stroke(233, 100, 220, 350, 250) == TG_DOWN, "swipes up and down");
  int n = 0;
  CHECK(stroke(233, 233, 235, 236, 1500, &n) == TG_LONG && n == 1, "held still: one long press (not a tap when let go)");
  CHECK(stroke(233, 233, 278, 250, 120) == TG_NONE, "a drag too short for a swipe: nothing");
  CHECK(stroke(233, 233, 233, 233, 650) == TG_NONE, "held a little too long for a tap, too short for a long press: nothing");
  CHECK(stroke(300, 300, 240, 120, 250) == TG_UP, "mostly up: up");
  { TgState s = {}; CHECK(tg_feed(&s, 0, 10, 10, 5) == TG_NONE, "no finger: nothing"); }
  // the turn: the same as LVGL's own touch rotation
  int x = 10, y = 20; tg_rotate(0, 466, &x, &y); CHECK(x == 10 && y == 20, "0: unchanged");
  x = 10; y = 20; tg_rotate(2, 466, &x, &y); CHECK(x == 455 && y == 445, "180: both flipped");
  x = 10; y = 20; tg_rotate(1, 466, &x, &y); CHECK(x == 445 && y == 10, "90");
  x = 10; y = 20; tg_rotate(3, 466, &x, &y); CHECK(x == 20 && y == 455, "270");
  // a swipe on a panel turned 180 degrees: the finger's left is the panel's right
  { TgState s = {}; int g = 0; for (int t = 0, px = 100; t <= 240; t += 30, px += 25) { int a = px, b = 233; tg_rotate(2, 466, &a, &b); g |= tg_feed(&s, 1, a, b, t); }
    int a = 300, b = 233; tg_rotate(2, 466, &a, &b); g = tg_feed(&s, 0, a, b, 300);
    CHECK(g == TG_LEFT, "turned 180: a panel swipe to the right reads as left on the picture"); }
  // settings
  TouchCfg c; touch_cfg_default(&c);
  CHECK(!c.on, "touch off by default");
  CHECK(c.act[TG_LEFT] == BA_NEXT_PAGE && c.act[TG_RIGHT] == BA_PREV_PAGE && c.act[TG_LONG] == BA_CLEAR_WARNING && c.act[TG_TAP] == BA_NONE,
        "what turning it on starts with");
  CHECK(!touch_action_ok(BA_NEXT_GAUGE) && touch_action_ok(BA_DIM) && touch_action_ok(BA_NONE) && !touch_action_ok(BA_COUNT) && !touch_action_ok(-1),
        "every action but Next gauge (the hub's own button thing)");
  CHECK(touch_action_local(BA_NEXT_PAGE) && touch_action_local(BA_GOTO_PAGE) && touch_action_local(BA_CLEAR_WARNING) && !touch_action_local(BA_DIM) && !touch_action_local(BA_RACE),
        "page actions and Clear warning on the screen; the rest to the hub");
  c.on = 7; c.act[TG_TAP] = 200; c.act[TG_UP] = BA_NEXT_GAUGE; c.act[TG_NONE] = BA_DIM; touch_cfg_clean(&c);
  CHECK(c.on == 1 && c.act[TG_TAP] == BA_NONE && c.act[TG_UP] == BA_NONE && c.act[TG_NONE] == BA_NONE && c.act[TG_LEFT] == BA_NEXT_PAGE, "a bad saved config made safe");
  CHECK(!strcmp(TG_KEYS[TG_LONG], "long") && !strcmp(TG_NAMES[TG_DOWN], "Swipe down"), "names for the Settings page");
  // rotation setting
  CHECK(rot_pick(ROT_DEFAULT, 3) == 3 && rot_pick(0, 3) == 0 && rot_pick(2, 0) == 2 && rot_pick(9, 1) == 1, "saved turn wins, else the board's");
  CHECK(rot_degrees(1) == 90 && rot_degrees(3) == 270, "degrees");
  CHECK(sizeof(TouchActPacket) == 8 && TOUCH_MAGIC != HELLO_MAGIC && TOUCH_MAGIC != PKT_MAGIC && TOUCH_MAGIC != LINK_CMD_MAGIC, "MST1 packet: 8 bytes, its own magic");
  // tap zones for logging (screens 257)
  { TgTaps t = {}; uint32_t now = 1000; int top = 50, mid = 233, bot = 420;
    CHECK(tg_zone(top, 466) == 1 && tg_zone(mid, 466) == 2 && tg_zone(bot, 466) == 3, "thirds: top, middle, bottom");
    CHECK(tg_taps_feed(&t, TG_TAP, top, 466, now) == TG_NONE, "first tap on top: held back");
    CHECK(tg_taps_feed(&t, TG_TAP, top, 466, now + 250) == TG_LOG_TAPS, "second within 0.4 s: logging on/off");
    CHECK(tg_taps_feed(&t, TG_NONE, 0, 466, now + 1000) == TG_NONE, "nothing left over afterwards");
    now = 5000;
    tg_taps_feed(&t, TG_TAP, bot, 466, now); tg_taps_feed(&t, TG_TAP, bot, 466, now + 200);
    CHECK(tg_taps_feed(&t, TG_TAP, bot, 466, now + 400) == TG_DEBUG_TAPS, "three taps on the bottom: the debug log");
    now = 9000;
    CHECK(tg_taps_feed(&t, TG_TAP, mid, 466, now) == TG_NONE && tg_taps_feed(&t, TG_NONE, 0, 466, now + 200) == TG_NONE,
          "a single tap waits ...");
    CHECK(tg_taps_feed(&t, TG_NONE, 0, 466, now + 450) == TG_TAP, "... then is a tap (its action still runs)");
    now = 12000;
    tg_taps_feed(&t, TG_TAP, top, 466, now);
    CHECK(tg_taps_feed(&t, TG_TAP, top, 466, now + 600) == TG_NONE, "two taps too far apart: no logging switch");
    tg_taps_feed(&t, TG_NONE, 0, 466, now + 1100);
    now = 15000;
    tg_taps_feed(&t, TG_TAP, bot, 466, now); tg_taps_feed(&t, TG_TAP, bot, 466, now + 200);
    CHECK(tg_taps_feed(&t, TG_NONE, 0, 466, now + 700) == TG_NONE, "two taps on the bottom (needs three): nothing, and no stray tap");
    now = 20000;
    tg_taps_feed(&t, TG_TAP, top, 466, now);
    CHECK(tg_taps_feed(&t, TG_TAP, bot, 466, now + 150) == TG_NONE, "top then bottom: not two taps in one place");
    CHECK(tg_taps_feed(&t, TG_LEFT, 0, 466, now + 200) == TG_LEFT, "a swipe passes straight through");
    CHECK(touch_action_local(BA_LOG_TOGGLE) && touch_action_local(BA_DEBUG_TOGGLE) && touch_action_ok(BA_LOG_TOGGLE), "logging actions: this screen's own"); }
  printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
