// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Prints the hub's tables as JSON for the PC app (installer/MSP-DASH-Setup/web/hub-tables.json): how the hub stores its
// inputs, outputs, buttons, custom sensor slots and pin map in NVS (struct sizes and field offsets), the analog presets,
// the fixed functions and what every GPIO can do, and the signal names. The app's Hub pages edit the pulled backup with
// these, offline. Built from the hub's own headers, so the copy cannot drift: check_app_copies.sh fails when it is stale.
#include <cstdio>
#include <cstddef>
#include <cmath>
#include <string>
#include "hub_inputs.h"
#include "hub_buttons.h"
#include "custom_slots.h"
#include "Arduino.h"
#include "gauge_config.h"
#include "Preferences.h"
#include "FFat.h"
#include "gauge_app.h"
// the board stand-ins, as dump_default_pages.cpp has them (gauge_config.cpp gives the signal names)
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


static std::string js(const char *s) {
  std::string o = "\"";
  for (; *s; s++) { if (*s == '"' || *s == '\\') o += '\\'; o += *s; }
  return o + "\"";
}
static std::string num(double v) { char b[32]; snprintf(b, sizeof b, "%.9g", v); return b; }
// one field: "name":[offset,"type",count]
#define F(S, f, t, n) printf("%s%s:[%u,\"%s\",%d]", first ? "" : ",", js(#f).c_str(), (unsigned)offsetof(S, f), t, n), first = false
#define FN(S, f, path, t, n) printf("%s%s:[%u,\"%s\",%d]", first ? "" : ",", js(path).c_str(), (unsigned)(offsetof(S, f)), t, n), first = false

int main() {
  bool first;
  printf("{\"input\":{\"size\":%u,\"count\":%d,\"version\":%d,\"fields\":{", (unsigned)sizeof(HubInput), HUB_INPUTS, HUB_INPUTS_VERSION);
  first = true;
  F(HubInput, type, "u8", 1); F(HubInput, pin, "u8", 1); F(HubInput, contact, "u8", 1); F(HubInput, slot, "u8", 1);
  F(HubInput, act_press, "u8", 1); F(HubInput, prm_press, "u8", 1); F(HubInput, act_hold, "u8", 1); F(HubInput, prm_hold, "u8", 1);
  F(HubInput, preset, "u8", 1); F(HubInput, mult, "f32", 1); F(HubInput, v1, "f32", 1); F(HubInput, val1, "f32", 1);
  F(HubInput, v2, "f32", 1); F(HubInput, val2, "f32", 1); F(HubInput, pullup, "f32", 1); F(HubInput, name, "str", (int)sizeof(((HubInput *)0)->name));
  printf("}},\n\"output\":{\"size\":%u,\"count\":%d,\"version\":%d,\"fields\":{", (unsigned)sizeof(HubOutput), HUB_OUTPUTS, HUB_OUTPUTS_VERSION);
  first = true;
  F(HubOutput, type, "u8", 1); F(HubOutput, pin, "u8", 1); F(HubOutput, active_low, "u8", 1); F(HubOutput, blink, "u8", 1);
  F(HubOutput, sig, "u8", 1); F(HubOutput, cond, "u8", 1); F(HubOutput, input, "u8", 1); F(HubOutput, level, "f32", 1);
  F(HubOutput, hyst, "f32", 1); F(HubOutput, name, "str", (int)sizeof(((HubOutput *)0)->name));
  printf("}},\n\"button\":{\"size\":%u,\"count\":%d,\"version\":%d,\"fields\":{", (unsigned)sizeof(HubButton), HUB_BUTTONS, HUB_BUTTONS_VERSION);
  first = true;
  F(HubButton, kind, "u8", 1); F(HubButton, pin, "u8", 1); F(HubButton, name, "str", (int)sizeof(((HubButton *)0)->name));
  printf("}},\n\"slot\":{\"size\":%u,\"count\":%d,\"fields\":{", (unsigned)sizeof(CustomSlotConfig), CUSTOM_SLOTS);
  first = true;
  FN(CustomSlotConfig, info.name, "name", "str", CUSTOM_NAME_LEN); FN(CustomSlotConfig, info.unit, "unit", "str", CUSTOM_UNIT_LEN);
  FN(CustomSlotConfig, info.decimals, "dec", "u8", 1); FN(CustomSlotConfig, info.min, "min", "f32", 1); FN(CustomSlotConfig, info.max, "max", "f32", 1);
  FN(CustomSlotConfig, src, "src", "u8", 1); FN(CustomSlotConfig, can.id, "id", "u32", 1); FN(CustomSlotConfig, can.start, "start", "u8", 1);
  FN(CustomSlotConfig, can.bits, "bits", "u8", 1); FN(CustomSlotConfig, can.bit, "bit", "u8", 1); FN(CustomSlotConfig, can.big_endian, "be", "u8", 1);
  FN(CustomSlotConfig, can.is_signed, "sgn", "u8", 1); FN(CustomSlotConfig, can.scale, "scale", "f32", 1); FN(CustomSlotConfig, can.offset, "offset", "f32", 1);
  printf("}},\n\"pins\":{\"count\":%d,\"old\":%d,\"pre81\":%d,\"mcpBase\":%d,\"adsBase\":%d,\"roles\":[", PR_COUNT, PIN_MAP_OLD_COUNT, PIN_MAP_PRE81_COUNT, PIN_MCP_BASE, PIN_ADS_BASE);
  for (int r = 0; r < PR_COUNT; r++) {
    const HubPinRoleInfo &i = HUB_PIN_ROLES[r];
    printf("%s{\"key\":%s,\"name\":%s,\"def\":%d,\"need\":%d,\"term\":%s}", r ? "," : "", js(i.key).c_str(), js(i.name).c_str(), i.def, i.need, js(i.term).c_str());
  }
  printf("],\"gpios\":[");
  const int list[] = GPIO_LIST; first = true;
  for (int g : list) { printf("%s{\"g\":%d,\"caps\":%d,\"note\":%s}", first ? "" : ",", g, gpio_caps(g), js(gpio_note(g)).c_str()); first = false; }
  printf("]},\n\"presets\":[");
  for (int k = 0; k < PRE_COUNT; k++) {
    const InputPreset &p = INPUT_PRESETS[k];
    printf("%s{\"name\":%s,\"unit\":%s,\"dec\":%d,\"min\":%s,\"max\":%s,\"ntc\":%s}", k ? "," : "", js(p.name).c_str(), js(p.unit).c_str(), p.dec,
           num(p.min).c_str(), num(p.max).c_str(), p.r0 > 0 ? "true" : "false");
  }
  printf("],\n\"signals\":{");
  first = true;
  for (int s = 1; s < SIG_COUNT; s++) {
    if (gauge_signal_is_custom(s) || s == SIG_CLOCK) continue;
    printf("%s\"%d\":%s", first ? "" : ",", s, js(gauge_config_signal_name((SignalId)s)).c_str()); first = false;
  }
  printf("},\"c1\":%d}\n", SIG_C1);
  return 0;
}
