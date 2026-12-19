// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// lcd_rotate.h (screens 274): every chunk window is even-aligned with an even width and height, the chunks cover the
// turned area exactly once, and every pixel lands where LVGL 8.4's own sw_rotate put it.
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "lcd_rotate.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { if (fails++ < 20) { printf("FAIL: " __VA_ARGS__); printf("\n"); } } } while (0)

// LVGL 8.4 draw_buf_rotate: where logical (lx, ly) lands on the panel
static void lvglMap(int rot, int W, int H, int lx, int ly, int *px, int *py) {
  if (rot == 3) { *px = W - 1 - ly; *py = lx; }
  else if (rot == 1) { *px = ly; *py = H - 1 - lx; }
  else { *px = W - 1 - lx; *py = H - 1 - ly; }
}

int main() {
  const int W = 466, H = 466, BUF = 466 * 8;
  std::vector<uint16_t> panel(W * H), dst(BUF);
  srand(1);
  int areas = 0;
  for (int rot = 1; rot <= 3; rot++)
    for (int t = 0; t < 3000; t++) {
      // an area as the rounder leaves it: even start, odd end, inside the screen; LVGL strips are at most 46 rows
      int x1 = (rand() % W) & ~1, x2 = x1 + ((rand() % (W - x1)) | 1); if (x2 >= W) x2 = W - 1;
      int y1 = (rand() % H) & ~1, y2 = y1 + ((rand() % 46) | 1); if (y2 >= H) y2 = H - 1;
      if (t == 0) { x1 = 0; x2 = W - 1; y1 = 0; y2 = 45; }          // a full-width strip
      if (t == 1) { x1 = 82; x2 = 381; y1 = 10; y2 = 55; }          // 300 wide: LVGL's own split made 17-row chunks
      int w = x2 - x1 + 1, h = y2 - y1 + 1;
      std::vector<uint16_t> src(w * h);
      for (int i = 0; i < w * h; i++) src[i] = (uint16_t)(i * 2654435761u >> 16);
      std::fill(panel.begin(), panel.end(), 0xDEAD);
      std::vector<int> hit(W * H, 0);
      int n = lcd_rot_rows(w, BUF);
      for (int y = y1; y <= y2; y += n) {
        int rows = y2 - y + 1; if (rows > n) rows = n;
        CHECK(rows * w <= BUF, "chunk bigger than the buffer");
        lcd_win_t o = lcd_rot_chunk(rot, W, H, x1, x2, y1, y, rows, src.data(), dst.data());
        CHECK(!(o.x1 & 1) && !(o.y1 & 1) && (o.x2 & 1) && (o.y2 & 1),
              "rot %d area %d,%d-%d,%d: window %d,%d-%d,%d not even", rot, x1, y1, x2, y2, o.x1, o.y1, o.x2, o.y2);
        CHECK(o.x1 >= 0 && o.y1 >= 0 && o.x2 < W && o.y2 < H, "window off the panel");
        int ww = o.x2 - o.x1 + 1;
        for (int j = o.y1; j <= o.y2; j++)
          for (int i = o.x1; i <= o.x2; i++) { panel[j * W + i] = dst[(j - o.y1) * ww + (i - o.x1)]; hit[j * W + i]++; }
      }
      for (int ly = y1; ly <= y2; ly++)
        for (int lx = x1; lx <= x2; lx++) {
          int px, py; lvglMap(rot, W, H, lx, ly, &px, &py);
          CHECK(panel[py * W + px] == src[(ly - y1) * w + (lx - x1)], "rot %d: pixel %d,%d misplaced", rot, lx, ly);
          CHECK(hit[py * W + px] == 1, "rot %d: pixel %d,%d written %d times", rot, lx, ly, hit[py * W + px]);
        }
      areas++;
    }
  // LVGL's own split for comparison: a 300-wide area gave odd chunks
  CHECK((5120 / 300) % 2 == 1, "the old split example should be odd");
  printf("%s: %d areas, %d failures\n", fails ? "FAILED" : "OK", areas, fails);
  return fails ? 1 : 0;
}
