// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// CST9217 touch frame (Waveshare ESP32-S3-Touch-AMOLED-1.75). Pure C: host-tested (tests/host/test_cst9217.cpp).
// Protocol from SensorLib's TouchDrvCST92xx (MIT, Lewis He, see THIRD_PARTY.md): write the 16-bit read command 0xD000,
// read 15 bytes, then write 0xD000 + 0xAB to acknowledge. Byte 6 must be 0xAB, byte 5 & 0x7F = number of fingers,
// bytes 0-3 = the first finger: id << 4 | state (6 = pressed), x high, y high, x low << 4 | y low.
#include <stdint.h>
#define CST9217_ADDR      0x5A
#define CST9217_READ_CMD  0xD000
#define CST9217_ACK       0xAB
#define CST9217_FRAME     15
// 1 and *x, *y (mirrored when asked, within 0..max) when a finger is down, else 0
static inline int cst9217_parse(const uint8_t *b, int max, int mirrorX, int mirrorY, uint16_t *x, uint16_t *y) {
  if (b[6] != CST9217_ACK) return 0;
  int n = b[5] & 0x7F;
  if (n < 1 || n > 2) return 0;
  if ((b[0] & 0x0F) != 0x06) return 0;   // first finger not pressed (lifted)
  int px = (b[1] << 4) | (b[3] >> 4), py = (b[2] << 4) | (b[3] & 0x0F);
  if (px > max) px = max;
  if (py > max) py = max;
  if (mirrorX) px = max - px;
  if (mirrorY) py = max - py;
  *x = (uint16_t)px; *y = (uint16_t)py;
  return 1;
}
