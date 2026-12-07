// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// The hub's own Wi-Fi network settings (esp32-input/hub_wifi.h). Build: g++ -std=c++17 -I../../esp32-input test_hub_wifi.cpp
#include "hub_wifi.h"
#include <stdio.h>
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
int main() {
  ApCfg c; ap_defaults(&c);
  CHECK(ap_valid(&c) && c.mode == AP_WHEN_AWAY && !strcmp(c.ssid, "MSP-DASH") && !strcmp(c.pass, "mspdash123"), "defaults: on when away, MSP-DASH, valid");
  CHECK(ap_should_start(&c, 0) && !ap_should_start(&c, 1), "when away: on without the home network, off with it");
  c.mode = AP_ALWAYS; CHECK(ap_should_start(&c, 0) && ap_should_start(&c, 1), "always: on both ways");
  c.mode = AP_OFF; CHECK(!ap_should_start(&c, 0) && !ap_should_start(&c, 1), "off: never");
  ApCfg b; ap_defaults(&b); strcpy(b.pass, "short"); CHECK(!ap_valid(&b), "a 5-character password: refused");
  ap_defaults(&b); b.ssid[0] = 0; CHECK(!ap_valid(&b), "no name: refused");
  ap_defaults(&b); b.mode = 7; CHECK(!ap_valid(&b), "an unknown mode: refused");
  CHECK(ap_text_ok("Miata Dash", 1, 32) && !ap_text_ok("tab\there", 1, 32), "plain characters only");
  CHECK(sizeof(ApCfg) == 100, "saved size: 100 bytes");
  // the home network (hub 82): saved wins, else wifi_config.h, the example's placeholder counts as none
  const char *ss, *pw;
  CHECK(home_pick("Garage", "pw123456", "House", "x", &ss, &pw) == HOME_SAVED && !strcmp(ss, "Garage") && !strcmp(pw, "pw123456"), "saved network wins over wifi_config.h");
  CHECK(home_pick("", "", "House", "secret12", &ss, &pw) == HOME_BUILT && !strcmp(ss, "House") && !strcmp(pw, "secret12"), "nothing saved: wifi_config.h");
  CHECK(home_pick("", "", "YOUR_SSID_HERE", "YOUR_PASSWORD_HERE", &ss, &pw) == HOME_NONE && !ss[0] && !pw[0], "release build (example file), nothing saved: none");
  CHECK(home_pick("Garage", "", "", "", &ss, &pw) == HOME_SAVED && !pw[0], "a saved open network (no password)");
  CHECK(home_pick(nullptr, nullptr, "", "", &ss, &pw) == HOME_NONE, "nothing at all: none");
  CHECK(!strcmp(HOME_SRC_NAMES[HOME_BUILT], "wifi_config.h"), "source names for the Setup page");
  printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
