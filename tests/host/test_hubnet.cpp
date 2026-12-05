// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#include <string.h>
// The screens joining the hub's own network: their address on it, the packet, and that every board agrees on the
// car channel. Build: g++ -std=c++17 -I../../esp32s3-amoled-bsp-base test_hubnet.cpp
#include "link_packets.h"
#include <stdio.h>
#include <fstream>
#include <sstream>
#include <regex>
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
static std::string slurp(const char *p) { std::ifstream f(p); std::stringstream s; s << f.rdbuf(); return s.str(); }
static int defined(const std::string &src, const char *name) { std::smatch m; std::regex r(std::string("#define ") + name + "\\s+(\\d+)"); return std::regex_search(src, m, r) ? std::stoi(m[1]) : -1; }
int main() {
  CHECK(hubnet_host("192.168.55.201") == 201 && hubnet_host("192.168.55.203") == 203, "keeps the last number: .201 / .203");
  CHECK(hubnet_host("") == 0 && hubnet_host("garbage") == 0 && hubnet_host("10.0.0.") == 0, "no home address: 0 (DHCP from the hub)");
  CHECK(hubnet_host("192.168.55.1") == 0 && hubnet_host("192.168.55.255") == 0 && hubnet_host("192.168.55.300") == 0, ".1 (the hub), .255, out of range: 0");
  CHECK(sizeof(HubNetPacket) == 110 && sizeof(HubNetPacket) <= 250, "packet fits one ESP-NOW frame (102 + the hub's address and mask)");
  int hub = defined(slurp("../../esp32-input/esp32-input.ino"), "CAR_CHANNEL"), scr = defined(slurp("../../esp32s3-amoled-bsp-base/espnow_link.h"), "ESPNOW_CAR_CHANNEL");
  CHECK(hub == HUBNET_CHANNEL && scr == HUBNET_CHANNEL, "hub, screens and the hub's network all on the same car channel");
  CHECK((SIG_COUNT & LINK_COUNT_FROM_HUB) == 0 && ((SIG_COUNT | LINK_COUNT_FROM_HUB) & LINK_COUNT_MASK) == SIG_COUNT, "the hub flag sits above any signal count and masks off cleanly");
    { uint8_t ip[4], gw[4], mk[4]; const uint8_t z[4] = { 0 }, a[4] = { 10, 0, 7, 1 }, m24[4] = { 255, 255, 255, 0 }, m25[4] = { 255, 255, 255, 128 };
    CHECK(hubnet_addr(z, z, 201, ip, gw, mk) && ip[0] == 192 && ip[2] == 4 && ip[3] == 201 && gw[3] == 1, "older hub (no address sent): 192.168.4.201, gateway .1");
    CHECK(hubnet_addr(a, m24, 202, ip, gw, mk) && ip[0] == 10 && ip[1] == 0 && ip[2] == 7 && ip[3] == 202 && gw[2] == 7 && gw[3] == 1 && mk[3] == 0, "hub on 10.0.7.1/24: screen 10.0.7.202, gateway 10.0.7.1");
    CHECK(!hubnet_addr(a, m25, 202, ip, gw, mk), "a network smaller than /24: DHCP");
    CHECK(!hubnet_addr(a, m24, 1, ip, gw, mk) && !hubnet_addr(a, m24, 0, ip, gw, mk), "the hub's own number or none: DHCP");
    CHECK(HUBNET_MIN_LEN == 4 + 33 + 65 && sizeof(HubNetPacket) == HUBNET_MIN_LEN + 8, "packet: older hubs' size accepted, 8 bytes of address added"); }
  { char h[32];
    mdns_host("Left", h); CHECK(!strcmp(h, "msp-dash-left"), "Left -> msp-dash-left");
    mdns_host("hub", h); CHECK(!strcmp(h, "msp-dash-hub"), "the hub -> msp-dash-hub");
    mdns_host("Rear Left!", h); CHECK(!strcmp(h, "msp-dash-rear-left"), "spaces become one dash, other signs dropped");
    mdns_host("", h); CHECK(!strcmp(h, "msp-dash"), "no name: msp-dash");
    mdns_host("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789", h); CHECK(strlen(h) <= 31, "fits 31 characters"); }
  { char r[64];
    discover_reply("screen", "Left", 271, r, sizeof r); CHECK(!strcmp(r, "MSPDASH screen Left 271"), "broadcast answer: MSPDASH screen Left 271");
    discover_reply("hub", "hub", 78, r, sizeof r); CHECK(!strcmp(r, "MSPDASH hub hub 78"), "the hub's answer");
    discover_reply("screen", "Rear Left", 5, r, sizeof r); CHECK(!strcmp(r, "MSPDASH screen Rear_Left 5"), "a space in a name becomes _ (one word per field)");
    char t[12]; discover_reply("screen", "Left", 271, t, sizeof t); CHECK(strlen(t) == 11, "cut to the buffer, still ended");
    CHECK(DISCOVER_PORT == 47474 && !strcmp(DISCOVER_ASK, "MSPDASH?"), "port and question as the scripts use them"); }
printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
