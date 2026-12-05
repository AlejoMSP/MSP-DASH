// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// max31856.h (hub 81) - the MAX31856 thermocouple chip (Adafruit 3263 board) for the EGT: registers, the settings the
// hub writes, and turning its bytes into degrees and a fault text. Pure C: host-tested (tests/host/test_max31856.cpp).
// The SPI wiggling lives in esp32-input.ino (bit-banged, mode 1: clock idles LOW, the chip reads SDI and changes SDO
// so that both are read on the falling edge).
#pragma once
#include <stdint.h>
#include <stdbool.h>

enum {
  MAX31856_CR0 = 0x00, MAX31856_CR1 = 0x01, MAX31856_MASK = 0x02,
  MAX31856_CJTH = 0x0A,                     // cold junction (the chip's own temperature): CJTH, CJTL
  MAX31856_LTCBH = 0x0C,                    // thermocouple: LTCBH, LTCBM, LTCBL, then SR (fault status)
  MAX31856_SR = 0x0F,
  MAX31856_WRITE = 0x80,                    // address | 0x80 = write
};
// CR0: automatic conversions (bit 7), open thermocouple check on (bits 5-4 = 01), 60 Hz mains filter (bit 0 = 0).
#define MAX31856_CR0_RUN 0x90
// CR1: 2 samples averaged (bits 6-4 = 001), K-type thermocouple (bits 3-0 = 0011). A new reading about every 200 ms.
#define MAX31856_CR1_K   0x13
// SR bits
enum {
  MAX31856_F_OPEN = 0x01,     // thermocouple open (not connected, broken wire)
  MAX31856_F_OVUV = 0x02,     // a thermocouple wire touches 12 V or ground (input over or under voltage)
  MAX31856_F_TCLOW = 0x04, MAX31856_F_TCHIGH = 0x08, MAX31856_F_CJLOW = 0x10, MAX31856_F_CJHIGH = 0x20,
  MAX31856_F_TCRANGE = 0x40,  // thermocouple reading outside what a K-type can measure
  MAX31856_F_CJRANGE = 0x80,  // the chip itself outside -55..125 C
};

// LTCBH, LTCBM, LTCBL -> degrees C: 19-bit signed, 1/128 C per step.
static inline float max31856_tc_c(uint8_t h, uint8_t m, uint8_t l) {
  int32_t v = ((int32_t)h << 16) | ((int32_t)m << 8) | l;
  v >>= 5;                                   // 19 bits
  if (v & 0x40000) v -= 0x80000;             // negative
  return v / 128.0f;
}
// CJTH, CJTL -> degrees C: 14-bit signed, 1/64 C per step.
static inline float max31856_cj_c(uint8_t h, uint8_t l) {
  int32_t v = ((int32_t)h << 8) | l;
  v >>= 2;
  if (v & 0x2000) v -= 0x4000;
  return v / 64.0f;
}
// Faults that make the reading useless (the thresholds TCLOW/TCHIGH/CJLOW/CJHIGH are left at their defaults, never hit).
static inline bool max31856_bad(uint8_t sr) { return (sr & (MAX31856_F_OPEN | MAX31856_F_OVUV | MAX31856_F_TCRANGE | MAX31856_F_CJRANGE)) != 0; }
// Is the chip there? CR1 reads back what was written (a missing chip reads all 0s or all 1s).
static inline bool max31856_present(uint8_t cr1) { return cr1 == MAX31856_CR1_K; }
// What is wrong, for the hub's pages ("" = nothing).
static inline const char *max31856_fault_text(bool present, uint8_t sr) {
  if (!present) return "no MAX31856 found";
  if (sr & MAX31856_F_OPEN) return "open / not connected";
  if (sr & MAX31856_F_OVUV) return "shorted to 12 V or ground";
  if (sr & MAX31856_F_TCRANGE) return "out of range";
  if (sr & MAX31856_F_CJRANGE) return "chip too hot or too cold";
  return "";
}
