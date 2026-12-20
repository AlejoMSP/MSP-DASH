// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// A screen listens to one hub only (esp32s3-amoled-bsp-base/link_pair.h), and an empty OTA_PASSWORD asks for none.
// Build: g++ -std=c++17 -I../../esp32s3-amoled-bsp-base test_link_pair.cpp
#include "link_pair.h"
#include "ota_guard.h"   // OTA_PASSWORD not defined here: the "no password set" case
#include <cstdio>

bool sim_is_active(void) { return false; }
bool gauge_config_signal_has_data(SignalId) { return false; }
float gauge_config_signal_value(SignalId) { return 0; }

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)

int main() {
  const uint8_t HUB[6] = { 0x24, 0x6F, 0x28, 0x01, 0x02, 0x03 }, OTHER[6] = { 0x24, 0x6F, 0x28, 0x01, 0x02, 0x04 },
                NEWHUB[6] = { 0x30, 0xAE, 0xA4, 0x09, 0x08, 0x07 };
  LinkPair p = {}; bool now = false;

  printf("1. not paired yet\n");
  CHECK(!link_pair_accept(&p, OTHER, false, &now) && !now && !p.paired, "a command / network details / time before any data: ignored, no pairing");
  CHECK(link_pair_accept(&p, HUB, true, &now) && now && p.paired, "the first data packet pairs the screen and is used");
  CHECK(!memcmp(p.mac, HUB, 6), "and its sender's MAC is the one kept");

  printf("2. paired\n");
  CHECK(link_pair_accept(&p, HUB, true, &now) && !now, "more data from the hub: used, not a new pairing");
  CHECK(link_pair_accept(&p, HUB, false, &now) && !now, "a command or the network details from the hub: used");
  CHECK(!link_pair_accept(&p, OTHER, true, &now) && !now, "data from another board (one byte different): ignored");
  CHECK(!link_pair_accept(&p, OTHER, false, &now), "a command from another board: ignored");
  CHECK(!memcmp(p.mac, HUB, 6), "the paired hub did not change");

  printf("3. unpaired (Settings page or factory reset), then a new hub\n");
  p.paired = false;
  CHECK(!link_pair_accept(&p, NEWHUB, false, &now), "the new hub's command before its data: ignored");
  CHECK(link_pair_accept(&p, NEWHUB, true, &now) && now, "its first data packet pairs it");
  CHECK(!link_pair_accept(&p, HUB, true, &now), "the old hub is now ignored");

  printf("4. saved pairing loaded at start (as pairLoad does)\n");
  LinkPair q = {}; memcpy(q.mac, HUB, 6); q.paired = true;
  CHECK(!link_pair_accept(&q, OTHER, true, &now) && !now, "a stranger's data right after a restart: ignored");
  CHECK(link_pair_accept(&q, HUB, true, &now) && !now, "the saved hub: used");

  printf("5. no OTA_PASSWORD set in wifi_config.h\n");
  CHECK(ota_password_ok("") && ota_password_ok(NULL) && ota_password_ok("anything"), "no password asked, as before");
  printf("6. a build without one, on a board that remembered one (hub 96 / screens 279)\n");
  ota_set_saved_password("kept pw");
  CHECK(ota_password_ok("kept pw"), "the remembered password: accepted");
  CHECK(!ota_password_ok("") && !ota_password_ok(NULL) && !ota_password_ok("other"), "anything else: refused");
  ota_set_saved_password("");
  CHECK(ota_password_ok("anything"), "nothing remembered: no password asked");

  printf("%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
