// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Prints the screens' factory gauge pages (gauge_config.cpp applyDefaults) as gauges.json. The PC app keeps a copy
// (installer/MSP-DASH-Setup/web/gauges-default.json, with each signal's template scale): its cluster mock-up builds new gauges from these cells.
// run_all.sh checks that the copy is current.
#include "Arduino.h"
#include "gauge_config.h"
#include "gauge_config_json.h"
#include "gauge_style.h"
#include <ArduinoJson.h>
#include <cstdio>
#include <string>
#include <cstdlib>
#include "Preferences.h"
#include "FFat.h"
#include "gauge_app.h"
// the board stand-ins, as test_gauge_config.cpp has them
uint32_t g_fake_millis = 0;
uint32_t millis() { return g_fake_millis; }
void delay(uint32_t) {}
SerialClass Serial;
bool g_ffat_mounts = true;
FFatClass FFat;
void *heap_caps_malloc(size_t n, int) { return malloc(n); }
void *heap_caps_realloc(void *p, size_t n, int) { return realloc(p, n); }
void heap_caps_free(void *p) { free(p); }
volatile float g_afr, g_clt_f, g_oilp_psi, g_oilt_f, g_fuelp_psi, g_flex_pct, g_boost_psi, g_rpm, g_tps, g_battv, g_egt_f, g_iat_f, g_ambt_f, g_hum_pct, g_fuel_pct, g_vss_mph, g_gps_mph, g_gps_sats, g_gps_fix, g_gear;
volatile float g_imu_val[4]; volatile bool g_imu_has[4];
volatile bool g_afr_has_data, g_clt_has_data, g_oilp_has_data, g_oilt_has_data, g_fuelp_has_data,
              g_flex_has_data, g_boost_has_data, g_rpm_has_data, g_tps_has_data, g_battv_has_data, g_egt_has_data, g_iat_has_data, g_ambt_has_data, g_hum_has_data, g_fuel_has_data, g_vss_has_data, g_gps_has_data, g_sats_has_data, g_fix_has_data, g_gear_has_data;
volatile int g_requested_page = -1;
volatile int g_page_nav_delta = 0;
volatile uint16_t g_flag_bits = 0, g_flag_seen = 0;

int main() {
  gauge_config_init();   // no saved file here: the factory pages
  JsonDocument doc;
  gauge_config_pages_to_json(gauge_config_get_pages(), doc);
  JsonDocument all;
  all["pages"] = doc.as<JsonArray>();
  JsonObject t = all["templates"].to<JsonObject>();   // each signal's template scale and warning (gauge_style.h)
  for (int sig = 1; sig < SIG_COUNT; sig++) {
    int32_t mn, mx; float lvl; bool above;
    if (!gauge_signal_default_range(sig, &mn, &mx)) continue;
    JsonObject o = t[std::to_string(sig)].to<JsonObject>();
    o["min"] = mn; o["max"] = mx;
    if (gauge_signal_default_warning(sig, &lvl, &above)) { o["warn"] = lvl; o["above"] = above; }
  }
  JsonObject dial = all["dial"].to<JsonObject>();     // start / end angles: full dial, half moon
  for (int half = 0; half < 2; half++) { int32_t a, b; gauge_dial_defaults(half, &a, &b); JsonArray d = dial[half ? "half" : "full"].to<JsonArray>(); d.add(a); d.add(b); }
  std::string out; serializeJson(all, out);
  printf("%s\n", out.c_str());
  return 0;
}
