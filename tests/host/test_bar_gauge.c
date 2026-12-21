// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
/*
  Headless test for screens 280's bar gauges and smoothing: the REAL gauge_app.c against LVGL 8.4.
      ./test_bar_gauge layout | zones | smooth
  layout: horizontal and vertical bars in every layout, with and without the readout: the bar lies on the round glass and
          inside its cell, the caption sits under it and inside its cell, the readout does not cover the bar.
  zones:  the bar follows the value, is clamped to its range, and turns amber / red inside the warning zones.
  smooth: smooth_ms eases the bar toward a step; 0 jumps at once.
*/
#include "lvgl.h"
#include "gauge_config.h"
#include "gauge_app.h"
#include "gauge_style.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

static PageConfig s_cfg[MAX_PAGES];
static float s_val[SIG_COUNT];
static bool s_has[SIG_COUNT];
PageConfig *gauge_config_get_pages(void) { return s_cfg; }
int gauge_config_cells_for_layout(LayoutType l) { switch (l) { case LAYOUT_1CELL: return 1; case LAYOUT_2UP: return 2; case LAYOUT_3UP: return 3; case LAYOUT_2X2: return 4; default: return 1; } }
float gauge_config_signal_value(SignalId s) { return s_val[s]; }
bool gauge_config_signal_has_data(SignalId s) { return s_has[s]; }
const char *gauge_config_signal_name(SignalId s) { (void)s; return "sig"; }
bool sd_logging_is_active(void) { return false; }
bool sd_logging_debug_on(void) { return false; }
bool sim_is_active(void) { return false; }

static lv_color_t dbuf[466 * 20];
static lv_disp_draw_buf_t draw_buf;
static lv_disp_drv_t disp_drv;
static void flush_cb(lv_disp_drv_t *d, const lv_area_t *a, lv_color_t *p) { (void)a; (void)p; lv_disp_flush_ready(d); }
static int g_pass = 0, g_fail = 0;
#define CHECK(cond, msg) do { if (cond) g_pass++; else { g_fail++; printf("  FAIL: %s  (line %d)\n", msg, __LINE__); } } while (0)
static void run_ms(int ms) { for (int t = 0; t < ms; t += 5) { lv_tick_inc(5); lv_timer_handler(); } }

static lv_obj_t *s_pageScr[8]; static int s_nPage = 0;
static void index_pages(void) {
  lv_disp_t *d = lv_disp_get_default(); s_nPage = 0;
  for (uint32_t i = 0; i < d->screen_cnt; i++) { lv_obj_t *o = d->screens[i]; if (o == lv_layer_top() || o == lv_layer_sys() || lv_obj_get_child_cnt(o) == 0) continue; if (s_nPage < 8) s_pageScr[s_nPage++] = o; }
}
static void mk(CellConfig *c, SignalId sig, int dir, bool val, const char *cap, const char *units) {
  memset(c, 0, sizeof(*c));
  c->enabled = true; c->signal = sig; c->gauge_type = GAUGE_TYPE_BAR; c->bar_dir = dir; c->min_val = 0; c->max_val = 100; c->rest_val = 0;
  strncpy(c->caption, cap, GAUGE_CAPTION_MAXLEN - 1); strncpy(c->units, units, GAUGE_UNITS_MAXLEN - 1);
  c->needle_color = 0x00DCFF; c->tick_color = 0xFFFFFF; c->bg_color = 0;
  c->value_divisor = 1.0f; c->tick_count = 26; c->major_nth = 5; c->refresh_hz = 50; c->show_value = val; c->value_font_size = 48; c->decimals = 0;
  c->tick_font_size = 28; c->history_sec = 30; c->start_deg = 225; c->end_deg = 135;
}
static lv_area_t A(lv_obj_t *o) { lv_area_t a; lv_obj_get_coords(o, &a); return a; }
static bool on_glass(const lv_area_t *a, float r) {
  float xs[2] = { (float)a->x1, (float)a->x2 + 1 }, ys[2] = { (float)a->y1, (float)a->y2 + 1 };
  for (int i = 0; i < 2; i++) for (int j = 0; j < 2; j++) { float dx = xs[i] - 233.0f, dy = ys[j] - 233.0f; if (dx * dx + dy * dy > r * r) return false; }
  return true;
}
static bool inside(const lv_area_t *a, const lv_area_t *c) { return a->x1 >= c->x1 && a->x2 <= c->x2 && a->y1 >= c->y1 && a->y2 <= c->y2; }
static bool overlap(const lv_area_t *a, const lv_area_t *b) { return a->x1 <= b->x2 && b->x1 <= a->x2 && a->y1 <= b->y2 && b->y1 <= a->y2; }
static lv_obj_t *child_of(lv_obj_t *cont, const lv_obj_class_t *cls, int nth) {
  for (uint32_t k = 0; k < lv_obj_get_child_cnt(cont); k++) { lv_obj_t *o = lv_obj_get_child(cont, k); if (lv_obj_check_type(o, cls) && nth-- == 0) return o; }
  return NULL;
}
static bool is_color(lv_obj_t *bar, uint32_t hex) { return lv_obj_get_style_bg_color(bar, LV_PART_INDICATOR).full == lv_color_hex(hex).full; }   // 16-bit colour: compare as the display stores it

int main(int argc, char **argv) {
  setvbuf(stdout, NULL, _IONBF, 0);
  const char *mode = argc > 1 ? argv[1] : "layout";
  lv_init();
  lv_disp_draw_buf_init(&draw_buf, dbuf, NULL, 466 * 20);
  lv_disp_drv_init(&disp_drv); disp_drv.hor_res = 466; disp_drv.ver_res = 466; disp_drv.flush_cb = flush_cb; disp_drv.draw_buf = &draw_buf;
  lv_disp_drv_register(&disp_drv);
  memset(s_cfg, 0, sizeof(s_cfg));

  if (!strcmp(mode, "layout")) {
    // pages 0-3: horizontal bars (1, 2, 3, 4 cells); pages 4-7: vertical. Odd cells show the readout, even ones do not.
    static const LayoutType L[4] = { LAYOUT_1CELL, LAYOUT_2UP, LAYOUT_3UP, LAYOUT_2X2 };
    for (int p = 0; p < 8; p++) {
      s_cfg[p].enabled = true; s_cfg[p].layout = L[p % 4];
      for (int c = 0; c < p % 4 + 1; c++) mk(&s_cfg[p].cells[c], SIG_OILP, p >= 4, (c + p) % 2 == 0, "OIL", "psi");
    }
    build_gauge_app(); index_pages(); run_ms(200);
    CHECK(s_nPage == 8, "8 pages of bars built");
    int bars = 0;
    for (int p = 0; p < s_nPage; p++) {
      lv_obj_update_layout(s_pageScr[p]);
      for (int c = 0; c < p % 4 + 1; c++) {
        lv_obj_t *cont = lv_obj_get_child(s_pageScr[p], c); lv_area_t cell = A(cont);
        lv_obj_t *bar = child_of(cont, &lv_bar_class, 0);
        char m[200];
        snprintf(m, sizeof(m), "page %d cell %d: has a bar", p, c); CHECK(bar != NULL, m);
        if (!bar) continue;
        bars++;
        lv_area_t b = A(bar);
        int bw = b.x2 - b.x1 + 1, bh = b.y2 - b.y1 + 1;
        snprintf(m, sizeof(m), "page %d cell %d: the bar (%d,%d %dx%d) is on the glass and inside its cell", p, c, b.x1, b.y1, bw, bh); CHECK(on_glass(&b, 233.0f) && inside(&b, &cell), m);
        snprintf(m, sizeof(m), "page %d cell %d: %s bar is %s than it is %s (%dx%d)", p, c, p >= 4 ? "a vertical" : "a horizontal", p >= 4 ? "taller" : "wider", p >= 4 ? "wide" : "tall", bw, bh);
        CHECK(p >= 4 ? bh > bw : bw > bh, m);
        bool val = (c + p) % 2 == 0;
        lv_obj_t *cap = NULL, *num = NULL;
        for (uint32_t k = 0; k < lv_obj_get_child_cnt(cont); k++) {
          lv_obj_t *o = lv_obj_get_child(cont, k);
          if (!lv_obj_check_type(o, &lv_label_class)) continue;
          if (lv_obj_has_flag(o, LV_OBJ_FLAG_USER_1)) cap = o; else if (lv_obj_has_flag(o, LV_OBJ_FLAG_USER_2)) num = o;
        }
        snprintf(m, sizeof(m), "page %d cell %d: a caption \"OIL psi\" (the units ride with it)", p, c); CHECK(cap && !strcmp(lv_label_get_text(cap), "OIL psi"), m);
        if (cap) { lv_area_t ca = A(cap); snprintf(m, sizeof(m), "page %d cell %d: the caption is under the bar, inside its cell", p, c); CHECK(ca.y1 >= b.y2 && inside(&ca, &cell), m); }
        snprintf(m, sizeof(m), "page %d cell %d: readout %s", p, c, val ? "shown" : "not shown"); CHECK(val ? num != NULL : num == NULL, m);
        if (num) { lv_area_t na = A(num); snprintf(m, sizeof(m), "page %d cell %d: the readout does not cover the bar and stays in its cell", p, c); CHECK(!overlap(&na, &b) && inside(&na, &cell), m); }
      }
    }
    CHECK(bars == 20, "found all 20 bars");
  } else if (!strcmp(mode, "zones")) {
    s_cfg[0].enabled = true; s_cfg[0].layout = LAYOUT_1CELL;
    CellConfig *c = &s_cfg[0].cells[0];
    mk(c, SIG_RPM, 0, true, "RPM", ""); c->max_val = 8000; c->high_warn_on = true; c->high_warn = 6500; c->high_crit_on = true; c->high_crit = 7000;
    s_cfg[1].enabled = true; s_cfg[1].layout = LAYOUT_1CELL;
    mk(&s_cfg[1].cells[0], SIG_OILP, 1, true, "OIL", "psi"); s_cfg[1].cells[0].low_crit_on = true; s_cfg[1].cells[0].low_crit = 10;
    build_gauge_app(); index_pages(); run_ms(100);
    lv_obj_t *bar = child_of(lv_obj_get_child(s_pageScr[0], 0), &lv_bar_class, 0), *bar2 = child_of(lv_obj_get_child(s_pageScr[1], 0), &lv_bar_class, 0);
    s_has[SIG_RPM] = true; s_val[SIG_RPM] = 3000; s_has[SIG_OILP] = true; s_val[SIG_OILP] = 50; run_ms(100);
    CHECK(lv_bar_get_value(bar) == 3000, "the bar follows the value (3000)");
    CHECK(is_color(bar, 0x00DCFF), "normal: the needle colour");
    s_val[SIG_RPM] = 6800; run_ms(100);
    CHECK(is_color(bar, 0xFFB020), "6800, inside the warning zone: amber");
    s_val[SIG_RPM] = 7500; run_ms(100);
    CHECK(is_color(bar, 0xFF3030), "7500, inside the critical zone: red");
    s_val[SIG_RPM] = 99999; run_ms(100);
    CHECK(lv_bar_get_value(bar) == 8000, "above the range: clamped to the max");
    s_val[SIG_RPM] = 2000; run_ms(100);
    CHECK(is_color(bar, 0x00DCFF) && lv_bar_get_value(bar) == 2000, "back down: normal colour again");
    CHECK(is_color(bar2, 0x00DCFF), "oil 50 psi: normal");
    s_val[SIG_OILP] = 6; run_ms(100);
    CHECK(is_color(bar2, 0xFF3030) && lv_bar_get_value(bar2) == 6, "oil 6 psi, below low critical: red");
  } else if (!strcmp(mode, "smooth")) {
    s_cfg[0].enabled = true; s_cfg[0].layout = LAYOUT_2UP;
    mk(&s_cfg[0].cells[0], SIG_TPS, 0, false, "RAW", ""); s_cfg[0].cells[0].smooth_ms = 0;
    mk(&s_cfg[0].cells[1], SIG_TPS, 0, false, "SMOOTH", ""); s_cfg[0].cells[1].smooth_ms = 500;
    build_gauge_app(); index_pages(); run_ms(100);
    lv_obj_t *raw = child_of(lv_obj_get_child(s_pageScr[0], 0), &lv_bar_class, 0), *sm = child_of(lv_obj_get_child(s_pageScr[0], 1), &lv_bar_class, 0);
    s_has[SIG_TPS] = true; s_val[SIG_TPS] = 0; run_ms(500);
    CHECK(lv_bar_get_value(raw) == 0 && lv_bar_get_value(sm) == 0, "both start at 0");
    s_val[SIG_TPS] = 100; run_ms(100);
    char m[120];
    snprintf(m, sizeof(m), "100 ms after a step to 100: raw at once (%d), smoothed on its way (%d)", (int)lv_bar_get_value(raw), (int)lv_bar_get_value(sm));
    CHECK(lv_bar_get_value(raw) == 100 && lv_bar_get_value(sm) > 5 && lv_bar_get_value(sm) < 40, m);
    run_ms(3000);
    snprintf(m, sizeof(m), "3 s later the smoothed bar has caught up (%d)", (int)lv_bar_get_value(sm));
    CHECK(lv_bar_get_value(sm) >= 98, m);
  } else { printf("unknown mode %s\n", mode); return 2; }

  printf("%s: %d passed, %d failed\n", mode, g_pass, g_fail);
  return g_fail ? 1 : 0;
}
