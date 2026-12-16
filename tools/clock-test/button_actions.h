// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// button_actions.h - what the hub's buttons can do (configured on the hub's /buttons page). Shared: the hub runs the
// actions; the screens name them in pop-ups. The hub copies this file.
#pragma once
#include <stdint.h>
enum BtnActionId {
  BA_NONE = 0, BA_NEXT_PAGE, BA_PREV_PAGE, BA_NEXT_GAUGE, BA_GOTO_PAGE, BA_DIM, BA_BRIGHT, BA_COLOR,
  BA_RACE, BA_CLEAR_WARNING, BA_LOG_MARK, BA_SHOW_IP, BA_OLED_NEXT, BA_OUT_TOGGLE, BA_ECU_MAP,
  BA_LOG_TOGGLE, BA_DEBUG_TOGGLE,   // screens 257 / hub 86: the screens with an SD card start or stop logging
  BA_COUNT   // new actions go before BA_COUNT, never in between
};
// Names for the pop-up and the page (index = BtnActionId).
static const char *const BA_NAMES[BA_COUNT] = {
  "Nothing", "Next page", "Previous page", "Next gauge (choose screen)", "Go to page", "Dim all", "Brighten all",
  "Color scheme", "Race mode", "Clear warning", "Log marker", "Board info (IP, build)", "OLED next page", "Toggle output", "ECU map (next)",
  "Logging on/off", "Debug log on/off"
};
typedef struct { uint8_t action; uint8_t param; } BtnBinding;   // param: page number (Go to page / Race mode) or colour preset (255 = cycle)
// Before hub 53 the two page buttons had a 3 x 6 table of bindings (left / right / both, press / held 1-10 s), saved in
// NVS "btncfg". The hub reads it once to set up the new Buttons page (presses only), then no more.
#define BTN_INPUTS 3
#define BTN_LEVELS 6

// Board info by a button sequence (hub 76): Next, Previous, Next, Previous on the page buttons within 3 s shows every
// screen's info (same as a "Board info" button). The pages end where they started. Feed each page press; returns 1
// when the last four make the sequence (then it starts over).
#define BA_SEQ_MS 3000
typedef struct { uint8_t a[4]; uint32_t t[4]; uint8_t n; } BaSeq;
static inline int ba_seq_push(BaSeq *s, int action, uint32_t now) {
  if (action != BA_NEXT_PAGE && action != BA_PREV_PAGE) { s->n = 0; return 0; }
  if (s->n == 4) { for (int i = 0; i < 3; i++) { s->a[i] = s->a[i + 1]; s->t[i] = s->t[i + 1]; } s->n = 3; }
  s->a[s->n] = (uint8_t)action; s->t[s->n] = now; s->n++;
  if (s->n < 4) return 0;
  if (now - s->t[0] > BA_SEQ_MS) return 0;
  if (s->a[0] == BA_NEXT_PAGE && s->a[1] == BA_PREV_PAGE && s->a[2] == BA_NEXT_PAGE && s->a[3] == BA_PREV_PAGE) { s->n = 0; return 1; }
  return 0;
}
