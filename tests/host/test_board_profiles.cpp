// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Screen board profiles (board_143.h, board_175.h) and the CST9217 touch frame (cst9217.h).
// Build: g++ -std=c++17 -I../../esp32s3-amoled-bsp-base test_board_profiles.cpp
#include <stdio.h>
#include <string.h>
#include "fw_release.h"
#include "cst9217.h"
namespace b143 {
#include "board_143.h"
static const char *name = BOARD_FW_NAME; static const int res = BOARD_LCD_RES, sdcs = BOARD_SD_CS, rot = BOARD_LCD_ROTATE, id = BOARD_LCD_FIXED_ID;
static const int pins[] = { BOARD_LCD_CS, BOARD_LCD_PCLK, BOARD_LCD_D0, BOARD_LCD_D1, BOARD_LCD_D2, BOARD_LCD_D3, BOARD_LCD_RST, BOARD_TOUCH_SDA, BOARD_TOUCH_SCL, BOARD_SD_CS, BOARD_SD_CLK, BOARD_SD_MOSI, BOARD_SD_MISO };
}
#undef BOARD_LABEL
#undef BOARD_FW_NAME
#undef BOARD_LCD_RES
#undef BOARD_LCD_CS
#undef BOARD_LCD_PCLK
#undef BOARD_LCD_D0
#undef BOARD_LCD_D1
#undef BOARD_LCD_D2
#undef BOARD_LCD_D3
#undef BOARD_LCD_RST
#undef BOARD_LCD_FIXED_ID
#undef BOARD_LCD_ROTATE
#undef BOARD_TOUCH_SDA
#undef BOARD_TOUCH_SCL
#undef BOARD_TOUCH_RST
#undef BOARD_SD_CS
#undef BOARD_SD_CLK
#undef BOARD_SD_MOSI
#undef BOARD_SD_MISO
namespace b175 {
#include "board_175.h"
static const char *name = BOARD_FW_NAME; static const int res = BOARD_LCD_RES, rot = BOARD_LCD_ROTATE, id = BOARD_LCD_FIXED_ID;
static const int pins[] = { BOARD_LCD_CS, BOARD_LCD_PCLK, BOARD_LCD_D0, BOARD_LCD_D1, BOARD_LCD_D2, BOARD_LCD_D3, BOARD_LCD_RST, BOARD_TOUCH_SDA, BOARD_TOUCH_SCL, BOARD_TOUCH_RST, BOARD_TOUCH_INT, BOARD_SD_CS, BOARD_SD_CLK, BOARD_SD_MOSI, BOARD_SD_MISO };
}
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
template <size_t N> static bool unique(const int (&p)[N]) { for (size_t i = 0; i < N; i++) for (size_t j = i + 1; j < N; j++) if (p[i] == p[j]) return false; return true; }
int main() {
  CHECK(!strcmp(b143::name, FW_BOARD_SCREENS_143) && !strcmp(b175::name, FW_BOARD_SCREENS_175), "each profile's name is the one the release lists");
  CHECK(b143::res == 466 && b175::res == 466, "both 466 x 466: the gauge layouts carry over");
  CHECK(unique(b143::pins) && unique(b175::pins), "no pin used twice in a profile");
  CHECK(b143::id == 0 && b175::id == 0xff, "1.43 reads its display chip, 1.75 is always a CO5300");
  CHECK(b143::rot == 3 && b175::rot == 0, "1.43 turned 270 degrees as before, 1.75 as in Waveshare's examples");
  CHECK(b143::sdcs == 38, "1.43 SD card pins unchanged");
  // CST9217 frames
  uint8_t f[CST9217_FRAME] = {0};
  uint16_t x = 0, y = 0;
  f[0] = 0x06; f[1] = 0x0E; f[2] = 0x07; f[3] = 0x9A; f[5] = 1; f[6] = CST9217_ACK;   // x = 0xE9 = 233, y = 0x7A = 122
  CHECK(cst9217_parse(f, 466, 0, 0, &x, &y) == 1, "a press: decoded");
  x = y = 0; cst9217_parse(f, 466, 0, 0, &x, &y);
  CHECK(x == 233 && y == 122, "x and y from the 12-bit halves");
  CHECK(cst9217_parse(f, 466, 1, 1, &x, &y) && x == 466 - 233 && y == 466 - 122, "mirrored both ways");
  f[6] = 0; CHECK(!cst9217_parse(f, 466, 0, 0, &x, &y), "no acknowledge byte: no touch");
  f[6] = CST9217_ACK; f[5] = 0; CHECK(!cst9217_parse(f, 466, 0, 0, &x, &y), "no fingers: no touch");
  f[5] = 1; f[0] = 0x00; CHECK(!cst9217_parse(f, 466, 0, 0, &x, &y), "finger lifted (state 0): no touch");
  f[0] = 0x06; f[1] = 0xFF; f[3] = 0xFA; CHECK(cst9217_parse(f, 466, 0, 0, &x, &y) && x == 466, "beyond the glass: held at the edge");
  printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
