// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// The hub's live stream listener table (esp32-input/live_listeners.h). Build: g++ -std=c++17 -I../../esp32-input test_live_listeners.cpp
#include "live_listeners.h"
#include <stdio.h>
#include <string.h>
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
int main() {
  LiveListener t[LIVE_MAX_LISTENERS]; memset(t, 0, sizeof t);
  printf("1. two apps at once (PC and tablet)\n");
  live_ask(t, 0x0A00A8C0, 5000, 1000, 5000);
  live_ask(t, 0x0204A8C0, 6000, 1100, 5000);
  CHECK(live_count(t, 1200) == 2, "both listen");
  printf("2. asking again renews, does not add\n");
  live_ask(t, 0x0A00A8C0, 5000, 3000, 5000);
  CHECK(live_count(t, 3000) == 2, "still two");
  CHECK(live_count(t, 6500) == 1, "the one that stopped asking dropped out, the renewed one stays");
  CHECK(live_count(t, 8500) == 0, "nobody after both stop");
  printf("3. a full table: the oldest is replaced\n");
  memset(t, 0, sizeof t);
  for (int i = 0; i < LIVE_MAX_LISTENERS; i++) live_ask(t, 100 + i, 1, 1000 + i * 10, 5000);
  int s = live_ask(t, 999, 1, 1100, 5000);
  CHECK(s == 0 && t[0].ip == 999, "the first (closest to running out) gave its place");
  CHECK(live_count(t, 1100) == LIVE_MAX_LISTENERS, "still full");
  printf("4. millis() wrapping\n");
  memset(t, 0, sizeof t);
  live_ask(t, 1, 1, 0xFFFFF000u, 5000);
  CHECK(live_count(t, 0x00000100u) == 1, "still active across the wrap");
  printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
