// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// lcd_rotate.h - the picture's turn, done in flush_cb (screens 274). Pure C, no LVGL: tested on the PC (tests/host).
// LVGL 8.4's own sw_rotate cuts an area into chunks of 5120 / width rows, often an odd number, and sends them without
// the rounder, so the SH8601 / CO5300 got odd start columns and widths and drew them garbled. Here a chunk is always an
// even number of rows, so with an even-aligned area (the rounder) and an even panel size every window is even.
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct { int x1, y1, x2, y2; } lcd_win_t;   // inclusive, panel coordinates

// Rows of the area per chunk for a buffer of buf_px pixels: even, at least 2.
static inline int lcd_rot_rows(int area_w, int buf_px) {
  int n = (buf_px / area_w) & ~1;
  return n < 2 ? 2 : n;
}
// Turn logical rows y..y+rows-1 of the area (ax1..ax2 wide, starting at row ay1; src is the whole area, row-major)
// into dst, and return the panel window it covers. rot: 1 = 90, 2 = 180, 3 = 270 (LVGL's LV_DISP_ROT_*); W, H panel size.
static inline lcd_win_t lcd_rot_chunk(int rot, int W, int H, int ax1, int ax2, int ay1, int y, int rows,
                                      const uint16_t *src, uint16_t *dst) {
  const int w = ax2 - ax1 + 1;
  const uint16_t *row = src + (y - ay1) * w;
  lcd_win_t o;
  if (rot == 3) {          // panel (W-1-ly, lx)
    for (int r = 0; r < rows; r++, row += w)
      for (int c = 0; c < w; c++) dst[c * rows + (rows - 1 - r)] = row[c];
    o.x1 = W - y - rows; o.x2 = W - 1 - y; o.y1 = ax1; o.y2 = ax2;
  } else if (rot == 1) {   // panel (ly, H-1-lx)
    for (int r = 0; r < rows; r++, row += w)
      for (int c = 0; c < w; c++) dst[(w - 1 - c) * rows + r] = row[c];
    o.x1 = y; o.x2 = y + rows - 1; o.y1 = H - 1 - ax2; o.y2 = H - 1 - ax1;
  } else {                 // 180: panel (W-1-lx, H-1-ly)
    for (int r = 0; r < rows; r++, row += w)
      for (int c = 0; c < w; c++) dst[(rows - 1 - r) * w + (w - 1 - c)] = row[c];
    o.x1 = W - 1 - ax2; o.x2 = W - 1 - ax1; o.y1 = H - y - rows; o.y2 = H - 1 - y;
  }
  return o;
}
#ifdef __cplusplus
}
#endif
