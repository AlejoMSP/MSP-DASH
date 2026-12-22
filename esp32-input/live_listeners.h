// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// live_listeners.h (hub 100) - who gets the live signal stream (LIVE_ASK, link_packets.h) and until when.
// Up to LIVE_MAX_LISTENERS at once (the PC Setup app's Live tab and the Android tablet app, on the home network or the
// hub's own car network). Each one asks again every 2 s; a listener that stops asking drops out after LIVE_HOLD_MS.
// A new listener when the table is full takes the place of the one closest to running out. Pure C++, no Arduino.
#include <stdint.h>

#define LIVE_MAX_LISTENERS 4

typedef struct { uint32_t ip; uint16_t port; uint32_t until_ms; } LiveListener;

static inline bool live_active(const LiveListener &l, uint32_t now_ms) {
  return l.ip && (int32_t)(l.until_ms - now_ms) > 0;
}

// Records an ask from ip:port at now_ms (renews it if already there). Returns the slot used.
static inline int live_ask(LiveListener *t, uint32_t ip, uint16_t port, uint32_t now_ms, uint32_t hold_ms) {
  int slot = -1;
  for (int i = 0; i < LIVE_MAX_LISTENERS && slot < 0; i++) if (t[i].ip == ip && t[i].port == port) slot = i;
  for (int i = 0; i < LIVE_MAX_LISTENERS && slot < 0; i++) if (!live_active(t[i], now_ms)) slot = i;
  if (slot < 0) {   // full: replace the one that runs out first
    slot = 0;
    for (int i = 1; i < LIVE_MAX_LISTENERS; i++) if ((int32_t)(t[i].until_ms - t[slot].until_ms) < 0) slot = i;
  }
  t[slot].ip = ip; t[slot].port = port; t[slot].until_ms = now_ms + hold_ms;
  return slot;
}

// Number of listeners still asking.
static inline int live_count(const LiveListener *t, uint32_t now_ms) {
  int n = 0;
  for (int i = 0; i < LIVE_MAX_LISTENERS; i++) if (live_active(t[i], now_ms)) n++;
  return n;
}
