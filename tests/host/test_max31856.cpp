// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// The hub's EGT chip (esp32-input/max31856.h): degrees from its bytes (datasheet examples), the settings it gets,
// which faults throw a reading away, and the text the pages show.
// Build: g++ -std=c++17 -I../../esp32-input test_max31856.cpp
#include "max31856.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
static bool near(float a, float b) { return fabsf(a - b) < 0.0001f; }
int main() {
  printf("1. thermocouple degrees (datasheet table)\n");
  CHECK(near(max31856_tc_c(0x64, 0x00, 0x00), 1600), "0x640000 = +1600 C");
  CHECK(near(max31856_tc_c(0x06, 0x4F, 0x00), 100.9375f), "0x064F00 = +100.9375 C");
  CHECK(near(max31856_tc_c(0x00, 0x00, 0x20), 0.0078125f), "0x000020 = +1/128 C");
  CHECK(near(max31856_tc_c(0x00, 0x00, 0x00), 0), "0 = 0 C");
  CHECK(near(max31856_tc_c(0xFF, 0xFF, 0xE0), -0.0078125f), "0xFFFFE0 = -1/128 C");
  CHECK(near(max31856_tc_c(0xF3, 0x80, 0x00), -200), "0xF38000 = -200 C");
  CHECK(near(max31856_tc_c(0x64, 0x00, 0x1F), 1600), "the 5 unused low bits are ignored");
  printf("2. cold junction (the chip's own temperature)\n");
  CHECK(near(max31856_cj_c(0x7D, 0x00), 125), "0x7D00 = +125 C");
  CHECK(near(max31856_cj_c(0x19, 0x00), 25), "0x1900 = +25 C");
  CHECK(near(max31856_cj_c(0x00, 0x04), 0.015625f), "0x0004 = +1/64 C");
  CHECK(near(max31856_cj_c(0xC9, 0x00), -55), "0xC900 = -55 C");
  printf("3. settings\n");
  CHECK(MAX31856_CR0_RUN == 0x90, "CR0: automatic conversions, open check on, 60 Hz filter");
  CHECK((MAX31856_CR1_K & 0x0F) == 0x03, "CR1: K-type");
  CHECK((MAX31856_LTCBH | MAX31856_WRITE) == 0x8C && MAX31856_SR == MAX31856_LTCBH + 3, "write bit, and SR right after the 3 temperature bytes");
  printf("4. faults\n");
  CHECK(!max31856_bad(0), "no fault: good");
  CHECK(max31856_bad(MAX31856_F_OPEN) && max31856_bad(MAX31856_F_OVUV) && max31856_bad(MAX31856_F_TCRANGE) && max31856_bad(MAX31856_F_CJRANGE), "open, short, out of range: thrown away");
  CHECK(!max31856_bad(MAX31856_F_TCHIGH | MAX31856_F_TCLOW | MAX31856_F_CJHIGH | MAX31856_F_CJLOW), "threshold bits alone: kept");
  CHECK(max31856_present(MAX31856_CR1_K) && !max31856_present(0x00) && !max31856_present(0xFF), "chip found only when CR1 reads back");
  CHECK(!strcmp(max31856_fault_text(false, 0), "no MAX31856 found"), "text: no chip");
  CHECK(!strcmp(max31856_fault_text(true, MAX31856_F_OPEN | MAX31856_F_OVUV), "open / not connected"), "text: open wins");
  CHECK(!strcmp(max31856_fault_text(true, MAX31856_F_OVUV), "shorted to 12 V or ground"), "text: short");
  CHECK(!strcmp(max31856_fault_text(true, MAX31856_F_TCRANGE), "out of range"), "text: range");
  CHECK(!strcmp(max31856_fault_text(true, 0), ""), "text: nothing wrong");
  printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
