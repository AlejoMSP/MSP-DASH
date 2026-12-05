// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// A screen listens to one hub only (screens build 247 on). ESP-NOW here is broadcast and unencrypted, so without this
// any nearby sender could drive the gauges, send commands, or hand the screen another network to join.
//
// The first board whose DATA packet (LinkPacket) a screen hears becomes its hub; the screen saves that MAC (NVS "pair",
// kept out of settings backups) and from then on ignores every packet from any other MAC: data, commands, the hub's
// network details, time, custom sensor names. Until it is paired it acts on nothing but the data packet that pairs it.
// "Unpair" on the screen's Settings page, or a factory reset, forgets the hub; the next one heard is taken.
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

typedef struct { uint8_t mac[6]; bool paired; } LinkPair;

// true = act on this packet. isData: it is a data packet (the only kind that can pair an unpaired screen).
// *paired_now is set when this packet made the pairing (the caller saves the MAC outside the radio callback).
static inline bool link_pair_accept(LinkPair *p, const uint8_t src[6], bool isData, bool *paired_now) {
  *paired_now = false;
  if (p->paired) return memcmp(p->mac, src, 6) == 0;
  if (!isData) return false;
  memcpy(p->mac, src, 6); p->paired = true; *paired_now = true;
  return true;
}
