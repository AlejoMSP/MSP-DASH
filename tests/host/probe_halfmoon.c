// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
/*
  Prints where the REAL gauge_app.c (on the real LVGL 8.4) puts each half-moon dial in 2-Up pages, as JSON, for
  test_halfmoon_preview.js: the web editor's preview must size and place half moons the same way (screens 276).
      ./probe_halfmoon > cases.json
*/
#include "lvgl.h"
#include "gauge_config.h"
#include "gauge_app.h"
#include "gauge_style.h"
#include <stdio.h>
#include <string.h>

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
static void run_ms(int ms) { for (int t = 0; t < ms; t += 5) { lv_tick_inc(5); lv_timer_handler(); } }

static void mk(CellConfig *c, GaugeType t) {
  memset(c, 0, sizeof(*c));
  c->enabled = true; c->signal = SIG_AFR; c->gauge_type = t; c->min_val = 10; c->max_val = 20; c->rest_val = 10;
  strcpy(c->caption, "AFR"); c->needle_color = 0x00AAFF; c->tick_color = 0xFFFFFF; c->bg_color = 0;
  c->value_divisor = 1.0f; c->tick_count = 26; c->major_nth = 5; c->refresh_hz = 20; c->value_font_size = 28; c->decimals = 1;
  c->tick_font_size = -1; c->caption_font_size = 20; c->needle_w = 6;
  c->start_deg = t == GAUGE_TYPE_HALFMOON ? 270 : 225; c->end_deg = t == GAUGE_TYPE_HALFMOON ? 90 : 135; c->history_sec = 30;
}

// one 2-Up page: cell 0 and cell 1 types, caption size, readout on/off, units, vertical alignment, dial start/end
typedef struct { GaugeType t0, t1; int cap, val, showValue, valign, s0, e0, s1, e1; const char *units; } Case;

int main(void) {
  lv_init();
  lv_disp_draw_buf_init(&draw_buf, dbuf, NULL, 466 * 20);
  lv_disp_drv_init(&disp_drv); disp_drv.hor_res = 466; disp_drv.ver_res = 466; disp_drv.flush_cb = flush_cb; disp_drv.draw_buf = &draw_buf;
  lv_disp_drv_register(&disp_drv);
  static Case cases[64]; int n = 0;
  const int caps[] = { 14, 20, 28, 36, 48 }, vals[] = { 28, 48, 64 };
  for (int ci = 0; ci < 5; ci++) for (int sv = 0; sv < 2; sv++) for (int va = 0; va < 3; va++) {
    if (n >= 64) break;
    Case k = { GAUGE_TYPE_HALFMOON, (ci + va) % 2 ? GAUGE_TYPE_NUMBER : GAUGE_TYPE_HALFMOON, caps[ci], vals[(ci + va) % 3], sv, va,
               270, 90, (ci % 2) ? 90 : 270, (ci % 2) ? 270 : 90, (ci + sv) % 2 ? "psi" : "" };
    if (va == 2 && sv) { k.t0 = GAUGE_TYPE_NUMBER; k.t1 = GAUGE_TYPE_HALFMOON; k.s1 = 90; k.e1 = 270; }   // a bowl under a number
    cases[n++] = k;
  }
  printf("[\n");
  for (int base = 0; base < n; base += MAX_PAGES) {
    memset(s_cfg, 0, sizeof s_cfg);
    int np = n - base < MAX_PAGES ? n - base : MAX_PAGES;
    for (int p = 0; p < np; p++) {
      Case *k = &cases[base + p];
      s_cfg[p].enabled = true; s_cfg[p].layout = LAYOUT_2UP;
      for (int c = 0; c < 2; c++) {
        CellConfig *cc = &s_cfg[p].cells[c];
        mk(cc, c ? k->t1 : k->t0);
        cc->caption_font_size = k->cap; cc->value_font_size = k->val; cc->show_value = k->showValue; cc->v_align = k->valign;
        strncpy(cc->units, k->units, sizeof cc->units - 1);
        if (cc->gauge_type == GAUGE_TYPE_HALFMOON) { cc->start_deg = c ? k->s1 : k->s0; cc->end_deg = c ? k->e1 : k->e0; }
      }
    }
    build_gauge_app(); run_ms(200);
    lv_disp_t *d = lv_disp_get_default();
    lv_obj_t *scrs[64]; int ns = 0;   // every build adds its pages: this build's are the last np
    for (uint32_t i = 0; i < d->screen_cnt; i++) { lv_obj_t *o = d->screens[i];
      if (o == lv_layer_top() || o == lv_layer_sys() || lv_obj_get_child_cnt(o) == 0) continue; if (ns < 64) scrs[ns++] = o; }
    int p = 0;
    for (int i = ns - np; i < ns && p < np; i++) {
      lv_obj_t *scr = scrs[i];
      lv_obj_update_layout(scr);
      for (int c = 0; c < 2; c++) {
        CellConfig *cc = &s_cfg[p].cells[c];
        lv_obj_t *cont = lv_obj_get_child(scr, c), *m = lv_obj_get_child(cont, 0);
        lv_area_t a, ca; lv_obj_get_coords(cont, &ca);
        if (cc->gauge_type != GAUGE_TYPE_HALFMOON || !lv_obj_check_type(m, &lv_meter_class)) continue;
        lv_obj_get_coords(m, &a);
        printf("%s{\"cell\":%d,\"cells\":[", (base + p || c) ? ",\n" : "", c);
        for (int k = 0; k < 2; k++) { CellConfig *q = &s_cfg[p].cells[k];
          printf("%s{\"gauge_type\":%d,\"caption\":\"%s\",\"caption_font_size\":%d,\"value_font_size\":%d,\"show_value\":%s,\"units\":\"%s\",\"v_align\":%d,\"start_deg\":%d,\"end_deg\":%d}",
                 k ? "," : "", q->gauge_type, q->caption, (int)q->caption_font_size, (int)q->value_font_size, q->show_value ? "true" : "false", q->units, (int)q->v_align, (int)q->start_deg, (int)q->end_deg); }
        printf("],\"cellX\":%d,\"cellY\":%d,\"size\":%d,\"cx\":%.1f,\"cy\":%.1f}", ca.x1, ca.y1, a.x2 - a.x1 + 1, (a.x1 + a.x2 + 1) / 2.0f - ca.x1, (a.y1 + a.y2 + 1) / 2.0f - ca.y1);
      }
      p++;
    }
  }
  printf("\n]\n");
  return 0;
}
