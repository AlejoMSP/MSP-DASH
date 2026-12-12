// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// espnow_link.cpp - see espnow_link.h.
#include "simulator.h"
#include "screen_clock.h"
#include "gps_time.h"
#include "button_actions.h"
#include "color_presets.h"
#include "sd_storage.h"
#include "sd_logging.h"
#include "touch_settings.h"   // log_switch_popup (screens 257)
#include "espnow_link.h"
#include "gauge_app.h"
#include "gauge_config.h"
#include <Arduino.h>
#include <Preferences.h>
#include "web_monitor.h"   // the home network's name
#include "serial_log.h"    // RT_LOG
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <string.h>
#include "build_info.h"
#include "lcd_perf.h"

#include "link_packets.h"   // HelloPacket, HELLO_MAGIC, HELLO_MS
#include "config_chunk.h"   // CfgPushPacket/CfgAckPacket: a gauge config pushed from the hub (screens 260)
#include "link_pair.h"      // listen to one hub only
#include "cpu_load.h"       // busy % per core, for the hello's stats
#include "lcd_perf.h"
#include "sd_logging.h"
#include "esp_heap_caps.h"
static_assert(LINK_NAME_LEN == ESPNOW_NAME_LEN, "hello name length must match the board name length");

typedef struct { uint8_t mac[6]; uint32_t ip; uint16_t build; char name[ESPNOW_NAME_LEN + 1]; uint32_t lastMs; bool used; } BoardSlot;
static BoardSlot s_boards[ESPNOW_MAX_BOARDS];
static uint32_t s_lastHelloMs = 0;


static bool s_remote = false;
static bool s_auto = false;              // no role saved (new or reset board): works it out at start (factory setup)
static volatile uint32_t s_hubMs = 0;    // last data packet flagged "from a hub"
static bool s_up = false;
static uint16_t s_seq = 0;
static uint32_t s_ppsWindowMs = 0, s_ppsCount = 0, s_pps = 0;
static uint8_t s_channel = 0;

// written by the receive callback (WiFi task), read in loop()
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static LinkPacket s_rx;
static volatile bool s_rxNew = false;
static volatile uint32_t s_rxCount = 0;
static uint32_t s_lastRxMs = 0;
static bool s_everRx = false, s_rxLive = false;
static uint8_t s_peer[6];

// A config pushed from the hub (config_chunk.h): onRecv only stages the latest chunk packet addressed to this
// screen (one slot, like s_rx above) - a chunk overwritten here before espnow_link_loop() reads it is exactly
// like a chunk lost over the air, which the mask/retry scheme already has to tolerate, so losing one here changes
// nothing about correctness. The actual reassembly, CRC check and apply all happen in espnow_link_loop(), never in
// the radio callback, since applying a config parses JSON and writes flash - too slow to do with interrupts tied up.
static CfgPushPacket s_cfgPkt;
static volatile bool s_cfgPktNew = false;
static CfgRecvState s_cfgRecv;
static uint8_t *s_cfgBuf = NULL;
static uint32_t s_cfgBufCap = 0;   // bytes s_cfgBuf can hold; grown (never shrunk) as bigger configs arrive

static const uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

static volatile uint32_t s_txCount = 0;
static uint32_t s_txSeen = 0;

// Main board: send from its own task, so a slow screen redraw in loop() can't hold packets back (it did: 12/s instead of 50).
static void sendTask(void *) {
  for (;;) {
    LinkPacket p;
    p.magic = PKT_MAGIC; p.seq = s_seq++; p.count = SIG_COUNT; p.has_mask = 0;
    for (int s = 0; s < SIG_COUNT; s++) {
      bool has = s != SIG_NONE && gauge_config_signal_has_data((SignalId)s);
      p.v[s] = has ? gauge_config_signal_value((SignalId)s) : 0.0f;
      if (has) p.has_mask |= 1ull << s;
    }
    if (esp_now_send(BCAST, (const uint8_t *)&p, sizeof(p)) == ESP_OK) s_txCount++;
    vTaskDelay(pdMS_TO_TICKS(ESPNOW_SEND_MS));
  }
}

// Colour preset in use (hub "Color scheme" button); the cell colours themselves are saved with the config.
static int s_colorPreset = -1;
static volatile bool s_colorSavePending = false;

// Commands from the input board; every copy (it sends each 3 times) after the first is ignored by its seq
static volatile uint32_t s_lastCmdSeq = 0xFFFFFFFFu;
static bool handleCmd(const uint8_t *data, int len) {
  if (len < (int)offsetof(LinkCmdPacket, target) || ((const LinkCmdPacket *)data)->magic != LINK_CMD_MAGIC) return false;
  LinkCmdPacket c; memset(&c, 0, sizeof(c)); memcpy(&c, data, len < (int)sizeof(c) ? len : sizeof(c)); c.target[20] = 0;
  if (c.seq == s_lastCmdSeq) return true;
  s_lastCmdSeq = c.seq;
  if (c.cmd == LINK_CMD_POPUP) { gauge_app_popup(c.target); return true; }   // text for every screen (ECU map name)
  if (c.cmd == LINK_CMD_SHIFT) {   // shift light: find this screen in the hub's left-to-right list
    char nm[ESPNOW_NAME_LEN + 1]; espnow_link_name(nm);
    int n = 0, idx = link_shift_index(c.target, nm, &n);
    gauge_app_shift(link_shift_color(c.value, idx, n));
    return true;
  }
  if (c.target[0]) { char nm[ESPNOW_NAME_LEN + 1]; espnow_link_name(nm); if (strcasecmp(nm, c.target)) return true; }
  if (c.cmd == LINK_CMD_PAGE_NEXT) g_page_nav_delta = 1;
  else if (c.cmd == LINK_CMD_PAGE_PREV) g_page_nav_delta = -1;
  else if (c.cmd == LINK_CMD_BRIGHTNESS) { if (c.value != lcd_get_brightness_pct()) lcd_set_brightness_pct(c.value); }
  else if (c.cmd == LINK_CMD_SELECT) gauge_app_popup(c.target[0] ? "Buttons: this screen" : "Buttons: all screens");
  else if (c.cmd == LINK_CMD_ALERT_ACK) g_alert_ack_req = 1;
  else if (c.cmd == LINK_CMD_GOTO_PAGE) { if (c.value >= 1) g_requested_page = c.value - 1; }
  else if (c.cmd == LINK_CMD_COLOR) {
    int p = c.value;
    if (p == COLOR_PRESET_CYCLE) p = (s_colorPreset + 1) % COLOR_PRESET_COUNT;
    if (p >= 0 && p < COLOR_PRESET_COUNT) { s_colorPreset = p; g_color_preset_req = p; s_colorSavePending = true; }
  }
  else if (c.cmd == LINK_CMD_RACE) { g_race_req = c.value ? 1 : 0; sd_logging_force(c.value != 0); }
  else if (c.cmd == LINK_CMD_HINT) {
    int a = (c.value >> 8) & 0xFF, prm = c.value & 0xFF;
    char t[48];
    if (a == BA_GOTO_PAGE || a == BA_RACE) snprintf(t, sizeof t, "Release: %s %d", BA_NAMES[a], prm);
    else if (a == BA_COLOR && prm < COLOR_PRESET_COUNT) snprintf(t, sizeof t, "Release: colors %d", prm + 1);
    else snprintf(t, sizeof t, "Release: %s", a < BA_COUNT ? BA_NAMES[a] : "?");
    gauge_app_popup(t);
  }
  else if (c.cmd == LINK_CMD_SHOW_IP) {   // board info overlay, 15 s: this screen, then the hub and the gauge board
    char nm[ESPNOW_NAME_LEN + 1], body[240], net[40], up[24], extra[24];
    espnow_link_name(nm);
    bool wifi = WiFi.status() == WL_CONNECTED;
    if (wifi) snprintf(net, sizeof net, "%.16s %d dBm", WiFi.SSID().c_str(), (int)WiFi.RSSI()); else snprintf(net, sizeof net, "no Wi-Fi");
    uint32_t s = millis() / 1000;
    if (s >= 3600) snprintf(up, sizeof up, "up %lu h %lu min", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60));
    else snprintf(up, sizeof up, "up %lu min %lu s", (unsigned long)(s / 60), (unsigned long)(s % 60));
    strncpy(extra, c.target, sizeof extra - 1); extra[sizeof extra - 1] = 0;   // "hub 76 | gauges 12" (older hubs: empty)
    snprintf(body, sizeof body, "build %d\n%s\n%s\n%s\n%s%s\n%s",
             FW_BUILD_NUMBER, wifi ? WiFi.localIP().toString().c_str() : "-", net, up,
             espnow_link_is_remote() ? "remote" : "main", espnow_link_hub_heard() ? " | hub heard" : " | no hub",
             extra[0] ? extra : "hub (older build)");
    gauge_app_info_ms(nm, body, 15000);
  }
  else if (c.cmd == LINK_CMD_LOG) log_switch_popup(c.value ? 1 : 0);   // hub button: Log now or the debug log (screens with a card)
  else if (c.cmd == LINK_CMD_LOG_MARK) {
    char t[40];
    if (sd_storage_is_mounted()) snprintf(t, sizeof t, sd_logging_mark(c.value) ? "Marker %d logged" : "Marker %d: not logging", c.value);
    else snprintf(t, sizeof t, "Marker %d", c.value);
    gauge_app_popup(t);
  }
  return true;
}

static void onHello(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  if (custom_slots_on_packet(data, len)) return;   // custom sensor names from the hub
  if (len >= (int)sizeof(TimePacket) && ((const TimePacket *)data)->magic == TIME_MAGIC) {   // the hub's GPS clock
    const TimePacket *tp = (const TimePacket *)data; screen_clock_set(tp->utc, tp->offset_min); return;
  }
  if (handleCmd(data, len)) return;
  if (len < (int)offsetof(HelloPacket, name)) return;
  HelloPacket hb; memset(&hb, 0, sizeof(hb)); memcpy(&hb, data, len < (int)sizeof(hb) ? len : sizeof(hb));
  const HelloPacket *h = &hb;
  if (h->magic != HELLO_MAGIC) return;
  portENTER_CRITICAL(&s_mux);
  int slot = -1, oldest = 0;
  for (int i = 0; i < ESPNOW_MAX_BOARDS; i++) {
    if (s_boards[i].used && !memcmp(s_boards[i].mac, info->src_addr, 6)) { slot = i; break; }
    if (slot < 0 && !s_boards[i].used) slot = i;
  }
  if (slot < 0) {   // full: replace the one heard longest ago
    for (int i = 1; i < ESPNOW_MAX_BOARDS; i++) if (s_boards[i].lastMs < s_boards[oldest].lastMs) oldest = i;
    slot = oldest;
  }
  memcpy(s_boards[slot].mac, info->src_addr, 6);
  s_boards[slot].ip = h->ip; s_boards[slot].build = h->build;
  memcpy(s_boards[slot].name, h->name, ESPNOW_NAME_LEN); s_boards[slot].name[ESPNOW_NAME_LEN] = 0; s_boards[slot].lastMs = millis(); s_boards[slot].used = true;
  portEXIT_CRITICAL(&s_mux);
}

// ---- the hub's own network (HubNetPacket): saved, and joined when the home network is not around ----
static HubNetPacket s_hubNetRx;
static volatile bool s_hubNetNew = false;
static char s_hubSsid[33] = "", s_hubPass[65] = "";
static uint8_t s_hubApIp[4] = { 0 }, s_hubApMask[4] = { 0 };   // the hub's network (0 = older hub: 192.168.4.1/24)
static uint32_t s_hubJoinMs = 0;
static int s_hubJoinTries = 0;
#define HUBNET_RETRY_MS 20000
#define HUBNET_MAX_TRIES 2   // each join attempt busies the radio enough to stutter the gauges; give up after this many
                              // rather than keep trying every 20s for the whole drive. Resets on new hub-network
                              // details, or once this screen is connected to anything again (a fresh "lost it" episode).
static void hubNetLoad() {
  Preferences p; p.begin("hubnet", true);
  String a = p.getString("ssid", ""), b = p.getString("pass", "");
  p.end();
  strncpy(s_hubSsid, a.c_str(), sizeof s_hubSsid - 1); strncpy(s_hubPass, b.c_str(), sizeof s_hubPass - 1);
  p.begin("hubnet", true); p.getBytes("apip", s_hubApIp, 4); p.getBytes("apmask", s_hubApMask, 4); p.end();
}
// Not on any network, and the hub has told us its own: try to join it (on its channel only, so ESP-NOW keeps working).
static void hubNetStep(uint32_t now) {
  if (s_hubNetNew) {   // from the receive callback: save it here (no flash writes in the callback)
    HubNetPacket h; portENTER_CRITICAL(&s_mux); h = s_hubNetRx; s_hubNetNew = false; portEXIT_CRITICAL(&s_mux);
    h.ssid[32] = 0; h.pass[64] = 0;
    if (strcmp(h.ssid, s_hubSsid) || strcmp(h.pass, s_hubPass) || memcmp(h.apIp, s_hubApIp, 4) || memcmp(h.apMask, s_hubApMask, 4)) {
      strcpy(s_hubSsid, h.ssid); strcpy(s_hubPass, h.pass); memcpy(s_hubApIp, h.apIp, 4); memcpy(s_hubApMask, h.apMask, 4);
      Preferences p; p.begin("hubnet", false); p.putString("ssid", s_hubSsid); p.putString("pass", s_hubPass);
      p.putBytes("apip", s_hubApIp, 4); p.putBytes("apmask", s_hubApMask, 4); p.end();
      s_hubJoinMs = 0; s_hubJoinTries = 0;   // new details: try now, with a full set of tries
      if (WiFi.status() == WL_CONNECTED && WiFi.SSID() != web_monitor_home_ssid()) WiFi.disconnect(false, false);   // on the hub's old one: rejoin
    }
  }
  if (!s_hubSsid[0]) return;
  if (WiFi.status() == WL_CONNECTED) { s_hubJoinTries = 0; return; }   // connected to something: next time it's lost is a fresh episode
  if (s_hubJoinTries >= HUBNET_MAX_TRIES) return;   // tried enough for this episode; stop busying the radio over it
  if (s_hubJoinMs && now - s_hubJoinMs < HUBNET_RETRY_MS) return;
  s_hubJoinMs = now ? now : 1;
  s_hubJoinTries++;
  Preferences p; p.begin("net", true); String home = p.getString("ip", ""); p.end();
  uint8_t ip[4], gw[4], mask[4];
  bool fixed = hubnet_addr(s_hubApIp, s_hubApMask, hubnet_host(home.c_str()), ip, gw, mask);   // the hub's network, not assumed
  if (fixed) WiFi.config(IPAddress(ip[0], ip[1], ip[2], ip[3]), IPAddress(gw[0], gw[1], gw[2], gw[3]), IPAddress(mask[0], mask[1], mask[2], mask[3]), IPAddress(gw[0], gw[1], gw[2], gw[3]));
  else WiFi.config(IPAddress((uint32_t)0), IPAddress((uint32_t)0), IPAddress((uint32_t)0));   // DHCP from the hub
  WiFi.begin(s_hubSsid, s_hubPass, HUBNET_CHANNEL);
  RT_LOG("Joining the hub's network \"%s\" as %s (try %d/%d)\n", s_hubSsid, fixed ? IPAddress(ip[0], ip[1], ip[2], ip[3]).toString().c_str() : "DHCP", s_hubJoinTries, HUBNET_MAX_TRIES);
}

// ---- the one hub this screen listens to (link_pair.h) ----
static LinkPair s_pair;
static volatile bool s_pairSave = false;   // paired in the radio callback: saved from espnow_link_loop (no flash writes there)
static void pairLoad() {
  Preferences p; p.begin("pair", true);
  s_pair.paired = p.getBytes("hub", s_pair.mac, 6) == 6;
  p.end();
}

static void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  {
    bool isData = len >= (int)offsetof(LinkPacket, v) && ((const LinkPacket *)data)->magic == PKT_MAGIC, pairedNow, ok;
    portENTER_CRITICAL(&s_mux); ok = link_pair_accept(&s_pair, info->src_addr, isData, &pairedNow); portEXIT_CRITICAL(&s_mux);
    if (pairedNow) s_pairSave = true;
    if (!ok) return;   // not our hub (or not paired yet and not a data packet)
  }
  if (handleCmd(data, len)) return;
  if (len >= (int)sizeof(CfgPushPacket) && ((const CfgPushPacket *)data)->magic == CFG_PUSH_MAGIC) {
    const CfgPushPacket *pkt = (const CfgPushPacket *)data;
    char nm[ESPNOW_NAME_LEN + 1]; espnow_link_name(nm);
    char tgt[21]; memcpy(tgt, pkt->target, 21); tgt[20] = 0;
    if (strcasecmp(nm, tgt) == 0) {   // every other screen's copy of the same broadcast chunk is ignored here
      portENTER_CRITICAL(&s_mux);
      memcpy(&s_cfgPkt, pkt, sizeof(s_cfgPkt));
      s_cfgPktNew = true;
      portEXIT_CRITICAL(&s_mux);
    }
    return;
  }
  if (len >= HUBNET_MIN_LEN && ((const HubNetPacket *)data)->magic == HUBNET_MAGIC) {   // the hub's own network
    portENTER_CRITICAL(&s_mux); memset(&s_hubNetRx, 0, sizeof s_hubNetRx);   // an older hub sends no address: stays 0
    memcpy(&s_hubNetRx, data, len < (int)sizeof s_hubNetRx ? len : sizeof s_hubNetRx); s_hubNetNew = true; portEXIT_CRITICAL(&s_mux);
    return;
  }
  if (custom_slots_on_packet(data, len)) return;   // custom sensor names from the hub
  if (len >= (int)sizeof(TimePacket) && ((const TimePacket *)data)->magic == TIME_MAGIC) {
    const TimePacket *tp = (const TimePacket *)data; screen_clock_set(tp->utc, tp->offset_min); return;
  }
  if (len < (int)offsetof(LinkPacket, v) || ((const LinkPacket *)data)->magic != PKT_MAGIC) return;
  portENTER_CRITICAL(&s_mux);
  memset(&s_rx, 0, sizeof(s_rx));
  memcpy(&s_rx, data, len < (int)sizeof(s_rx) ? len : sizeof(s_rx));
  memcpy(s_peer, info->src_addr, 6);
  s_rxNew = true;
  s_rxCount++;
  portEXIT_CRITICAL(&s_mux);
}

// Writes the received values exactly the way the CAN decoder would.
static void applyPacket(const LinkPacket *p) {
  if (p->has_mask & LINK_MASK_SIMULATED) sim_note_remote();   // the hub's simulator is running: show SIMULATED, do not log
  if (p->count & LINK_COUNT_FROM_HUB) s_hubMs = millis();
  int cnt = p->count & LINK_COUNT_MASK;
  int n = cnt < SIG_COUNT ? cnt : SIG_COUNT;
  #define PUT(sig, var, has) if (sig < n && (p->has_mask >> sig & 1ull)) { var = p->v[sig]; has = true; gauge_config_mark_signal_active((SignalId)(sig)); }
  PUT(SIG_RPM, g_rpm, g_rpm_has_data)
  PUT(SIG_CLT, g_clt_f, g_clt_has_data)
  PUT(SIG_MAP, g_boost_psi, g_boost_has_data)
  PUT(SIG_AFR, g_afr, g_afr_has_data)
  PUT(SIG_OILP, g_oilp_psi, g_oilp_has_data)
  PUT(SIG_OILT, g_oilt_f, g_oilt_has_data)
  PUT(SIG_FUELP, g_fuelp_psi, g_fuelp_has_data)
  PUT(SIG_FLEX, g_flex_pct, g_flex_has_data)
  PUT(SIG_TPS, g_tps, g_tps_has_data)
  PUT(SIG_BATTV, g_battv, g_battv_has_data)
  PUT(SIG_EGT, g_egt_f, g_egt_has_data)
  PUT(SIG_IAT, g_iat_f, g_iat_has_data)
  PUT(SIG_AMBT, g_ambt_f, g_ambt_has_data)
  PUT(SIG_HUM, g_hum_pct, g_hum_has_data)
  PUT(SIG_FUEL, g_fuel_pct, g_fuel_has_data)
  PUT(SIG_VSS, g_vss_mph, g_vss_has_data)
  PUT(SIG_GPS_SPD, g_gps_mph, g_gps_has_data)
  PUT(SIG_GPS_SATS, g_gps_sats, g_sats_has_data)
  PUT(SIG_GPS_FIX, g_gps_fix, g_fix_has_data)
  PUT(SIG_GEAR, g_gear, g_gear_has_data)
  for (int k = 0; k < 4; k++) PUT(SIG_GLAT + k, g_imu_val[k], g_imu_has[k])
  #undef PUT
  uint16_t bits = 0, seen = 0;
  for (int i = 0; i < SIG_FLAG_COUNT && SIG_FIRST_FLAG + i < n; i++) {
    int s = SIG_FIRST_FLAG + i;
    if (!(p->has_mask >> s & 1ull)) continue;
    seen |= (uint16_t)(1u << i);
    if (p->v[s] > 0.5f) bits |= (uint16_t)(1u << i);
    gauge_config_mark_signal_active((SignalId)s);
  }
  g_flag_bits = bits;
  g_flag_seen = seen;
  for (int i = 0; i < CUSTOM_SLOTS; i++) {   // the custom slots (the hub's /custom page)
    int s = SIG_C1 + i;
    if (s >= n || !(p->has_mask >> s & 1ull)) continue;
    g_custom_val[i] = p->v[s]; g_custom_has[i] = true;
    gauge_config_mark_signal_active((SignalId)s);
  }
}

static void clearAll(void) {   // back to "--", as when CAN has gone quiet
  g_rpm_has_data = g_clt_has_data = g_boost_has_data = g_afr_has_data = g_oilp_has_data = false;
  g_oilt_has_data = g_fuelp_has_data = g_flex_has_data = g_tps_has_data = g_battv_has_data = false;
  g_egt_has_data = g_iat_has_data = g_ambt_has_data = g_hum_has_data = g_fuel_has_data = g_vss_has_data = g_gps_has_data = g_sats_has_data = g_fix_has_data = false;
  g_gear_has_data = false;
  for (int i = 0; i < CUSTOM_SLOTS; i++) g_custom_has[i] = false;
  g_flag_seen = 0;
}

// Sends this screen's current config-transfer status back to the hub. Broadcast, like every other packet here;
// the hub matches it by name the same way it already matches HelloPacket.
static void cfgSendAck(uint8_t status) {
  CfgAckPacket a = {};
  a.magic = CFG_ACK_MAGIC;
  char nm[ESPNOW_NAME_LEN + 1]; espnow_link_name(nm); memcpy(a.name, nm, ESPNOW_NAME_LEN);
  a.crc32 = s_cfgRecv.crc32;
  a.chunkTotal = s_cfgRecv.chunkTotal;
  a.status = status;
  memcpy(a.mask, s_cfgRecv.mask, sizeof(a.mask));
  esp_now_send(BCAST, (const uint8_t *)&a, sizeof(a));
}

// Runs in espnow_link_loop() (normal task context), never in the radio callback: a new transfer's first chunk can
// mean allocating a PSRAM buffer, and a finished one means parsing JSON and writing flash - both too slow for a
// callback with interrupts tied up, and heap_caps_malloc itself should never run inside the portENTER_CRITICAL
// sections this file otherwise uses to hand data from the radio callback to here.
static void cfgChunkProcess(const CfgPushPacket *pkt) {
  int r = cfg_recv_begin(&s_cfgRecv, pkt);
  if (r == -1) {   // a different, still-incomplete transfer was in progress: the newest push wins
    cfg_recv_reset(&s_cfgRecv);
    r = cfg_recv_begin(&s_cfgRecv, pkt);
  }
  if (r == 0) { cfgSendAck(CFG_ACK_TOO_BIG); return; }   // past this file's chunk cap: never starts collecting

  if (s_cfgBufCap < s_cfgRecv.totalLen) {
    uint8_t *nb = (uint8_t *)heap_caps_malloc(s_cfgRecv.totalLen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!nb) nb = (uint8_t *)malloc(s_cfgRecv.totalLen);   // PSRAM absent/exhausted: internal RAM rather than fail outright
    if (!nb) { cfgSendAck(CFG_ACK_TOO_BIG); return; }      // genuinely out of memory: closest status this packet has
    if (s_cfgBuf) free(s_cfgBuf);
    s_cfgBuf = nb; s_cfgBufCap = s_cfgRecv.totalLen;
  }

  bool done = cfg_recv_apply(&s_cfgRecv, s_cfgBuf, pkt);
  if (!done) { cfgSendAck(CFG_ACK_RECEIVING); return; }   // progress ack: lets the hub resend just what is missing

  if (!cfg_recv_verify(&s_cfgRecv, s_cfgBuf)) { cfgSendAck(CFG_ACK_BAD_CRC); return; }
  char err[96];
  bool ok = web_monitor_apply_config_json((const char *)s_cfgBuf, s_cfgRecv.totalLen, err, sizeof(err));
  if (ok) RT_LOG("Config pushed from the hub applied (%u bytes)\n", (unsigned)s_cfgRecv.totalLen);
  else RT_LOG("Config pushed from the hub rejected: %s\n", err);
  cfgSendAck(ok ? CFG_ACK_APPLIED : CFG_ACK_REJECTED);
}

void espnow_link_init(void) {
  espnow_link_is_remote();   // loads the role
  cpu_load_begin();          // idle counters per core (hello stats)
  hubNetLoad();              // the hub's own network, if it has told us
  pairLoad();                // the hub this screen listens to, if paired
  if (WiFi.status() != WL_CONNECTED) {
    // No network (in the car): stop the WiFi search, which hops channels and would break ESP-NOW, and park on one channel.
    WiFi.setAutoReconnect(false);
    WiFi.disconnect(false, false);
    esp_wifi_set_promiscuous(true);
    esp_wifi_set_channel(ESPNOW_CAR_CHANNEL, WIFI_SECOND_CHAN_NONE);
    esp_wifi_set_promiscuous(false);
  }
  wifi_second_chan_t sc; esp_wifi_get_channel(&s_channel, &sc);

  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW init FAILED"); return; }
  esp_now_peer_info_t peer = {};   // both roles send broadcasts: main its values, remote its hello
  memcpy(peer.peer_addr, BCAST, 6);
  peer.channel = 0;                // whatever channel the radio is on
  peer.ifidx = WIFI_IF_STA;
  peer.encrypt = false;
  esp_now_add_peer(&peer);
  if (s_remote) {
    esp_now_register_recv_cb(onRecv);
  } else {
    esp_now_register_recv_cb(onHello);
    xTaskCreatePinnedToCore(sendTask, "espnow_tx", 4096, NULL, 2, NULL, 0);
  }
  s_up = true;
  Serial.printf("ESP-NOW up: %s board, channel %u\n", s_remote ? "remote" : "main", s_channel);
}

void espnow_link_loop(void) {
  if (s_pairSave) {   // paired in the radio callback: save it here
    s_pairSave = false;
    uint8_t m[6]; portENTER_CRITICAL(&s_mux); memcpy(m, s_pair.mac, 6); portEXIT_CRITICAL(&s_mux);
    Preferences p; p.begin("pair", false); p.putBytes("hub", m, 6); p.end();
    Serial.printf("Paired with hub %02X:%02X:%02X:%02X:%02X:%02X\n", m[0], m[1], m[2], m[3], m[4], m[5]);
  }
  if (s_colorSavePending && s_colorPreset >= 0) {   // outside the radio callback: write the new colours to the config
    s_colorSavePending = false;
    const ColorPreset *cp = &COLOR_PRESETS_C[s_colorPreset];
    PageConfig *pg = gauge_config_get_pages();
    for (int p = 0; p < MAX_PAGES; p++) for (int k = 0; k < MAX_CELLS_PER_PAGE; k++) {
      CellConfig *cc = &pg[p].cells[k];
      cc->needle_color = cp->needle; cc->tick_color = cp->tick; cc->bg_color = cp->bg;
    }
    gauge_config_save();
  }
  if (!s_up) return;
  custom_slots_loop();
  if (s_cfgPktNew) {
    CfgPushPacket pkt;
    portENTER_CRITICAL(&s_mux);
    pkt = s_cfgPkt; s_cfgPktNew = false;
    portEXIT_CRITICAL(&s_mux);
    cfgChunkProcess(&pkt);
  }
  uint32_t now = millis();
  if (now - s_ppsWindowMs >= 1000) {
    if (s_remote) { s_pps = s_rxCount - s_ppsCount; s_ppsCount = s_rxCount; }
    else { uint32_t t = s_txCount; s_pps = t - s_txSeen; s_txSeen = t; }
    s_ppsWindowMs = now;
  }

  if (!s_remote) return;   // sending runs in sendTask()
  hubNetStep(now);

  if (now - s_lastHelloMs >= HELLO_MS) {
    s_lastHelloMs = now;
    HelloPacket h = { HELLO_MAGIC, (uint32_t)WiFi.localIP(), (uint16_t)FW_BUILD_NUMBER, {0}, millis() / 1000 + 1 };   // + 1: 0 means "unknown"
    char nm[ESPNOW_NAME_LEN + 1]; espnow_link_name(nm); memcpy(h.name, nm, ESPNOW_NAME_LEN);
    HelloStats &st = h.st; uint8_t cpu[2]; cpu_load_pct(cpu);   // how this screen is doing (hub's Board status page)
    st.stats_ver = HELLO_STATS_VER; st.fps = (uint8_t)(lcd_perf_fps() > 255 ? 255 : lcd_perf_fps()); st.draw_pct = (uint8_t)lcd_perf_busy_pct();
    st.cpu0 = cpu[0]; st.cpu1 = cpu[1];
    st.heap_kb = heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024; st.heap_min_kb = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024;
    st.heap_big_kb = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024; st.psram_kb = ESP.getFreePsram() / 1024;
    st.temp_c = (int8_t)temperatureRead(); st.rssi = WiFi.status() == WL_CONNECTED ? (int8_t)WiFi.RSSI() : 0;
    st.rx_pps = (uint16_t)(s_pps > 65535 ? 65535 : s_pps);
    { uint32_t a = (now - s_lastRxMs) / 100; st.rx_age_ds = s_everRx ? (uint16_t)(a > 65534 ? 65534 : a) : 0xFFFF; }
    st.logging = sd_logging_is_active(); st.cpu_mhz_4 = getCpuFrequencyMhz() / 4;
    esp_now_send(BCAST, (const uint8_t *)&h, sizeof(h));
  }

  if (s_rxNew) {
    LinkPacket p;
    portENTER_CRITICAL(&s_mux);
    p = s_rx; s_rxNew = false;
    portEXIT_CRITICAL(&s_mux);
    applyPacket(&p);
    s_lastRxMs = now; s_everRx = true; s_rxLive = true;
  } else if (s_rxLive && now - s_lastRxMs > ESPNOW_TIMEOUT_MS) {
    clearAll();
    s_rxLive = false;
  }
}

// No role saved = automatic: listen as a remote; becomes main only if its own CAN bus has traffic and nobody sends data.
bool espnow_link_is_remote(void) {
  static bool loaded = false;
  if (!loaded) {
    Preferences pr; pr.begin("link", true);
    s_auto = !pr.isKey("remote");
    s_remote = s_auto ? true : pr.getBool("remote", false);
    pr.end(); loaded = true;
  }
  return s_remote;
}
bool espnow_link_is_auto(void) { espnow_link_is_remote(); return s_auto; }
bool espnow_link_any_rx(void) { return s_everRx; }
bool espnow_link_hub_heard(void) { return s_hubMs && millis() - s_hubMs < 5000; }
void espnow_link_send_action(int action, int param) {   // "MST1", 3 times (ESP-NOW broadcasts can drop); the hub skips repeats
  static uint16_t seq = 0;
  TouchActPacket p = { TOUCH_MAGIC, ++seq, (uint8_t)action, (uint8_t)param };
  for (int i = 0; i < 3; i++) { esp_now_send(BCAST, (const uint8_t *)&p, sizeof p); delay(4); }
}

void espnow_link_set_remote(bool remote) {
  Preferences pr;
  pr.begin("link", false);
  pr.putBool("remote", remote);
  pr.end();
}
void espnow_link_set_auto(void) { Preferences pr; pr.begin("link", false); pr.remove("remote"); pr.end(); }

// Automatic role, decided: nothing from other boards but CAN on this one. Switch to main without a restart.
void espnow_link_become_main(void) {
  if (!s_remote) return;
  s_remote = false;
  if (!s_up) return;
  esp_now_register_recv_cb(onHello);
  xTaskCreatePinnedToCore(sendTask, "espnow_tx", 4096, NULL, 2, NULL, 0);
  Serial.println("Automatic role: CAN heard and no other board: this screen is MAIN");
}

uint32_t espnow_link_pps(void) { return s_pps; }
int32_t espnow_link_last_ms(void) { return s_everRx ? (int32_t)(millis() - s_lastRxMs) : -1; }
uint8_t espnow_link_channel(void) { return s_channel; }
bool espnow_link_paired_mac(char out[18]) {
  LinkPair p; portENTER_CRITICAL(&s_mux); p = s_pair; portEXIT_CRITICAL(&s_mux);
  if (!p.paired) { strcpy(out, "--"); return false; }
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", p.mac[0], p.mac[1], p.mac[2], p.mac[3], p.mac[4], p.mac[5]);
  return true;
}

void espnow_link_unpair(void) {
  portENTER_CRITICAL(&s_mux); s_pair.paired = false; s_pairSave = false; portEXIT_CRITICAL(&s_mux);
  Preferences p; p.begin("pair", false); p.remove("hub"); p.end();
  Serial.println("Unpaired: the next hub heard becomes this screen's hub");
}

void espnow_link_peer_mac(char out[18]) {
  if (!s_everRx) { strcpy(out, "--"); return; }
  snprintf(out, 18, "%02X:%02X:%02X:%02X:%02X:%02X", s_peer[0], s_peer[1], s_peer[2], s_peer[3], s_peer[4], s_peer[5]);
}

int espnow_link_boards(LinkBoard out[ESPNOW_MAX_BOARDS]) {
  BoardSlot b[ESPNOW_MAX_BOARDS];
  portENTER_CRITICAL(&s_mux);
  memcpy(b, s_boards, sizeof(b));
  portEXIT_CRITICAL(&s_mux);
  int n = 0; uint32_t now = millis();
  for (int i = 0; i < ESPNOW_MAX_BOARDS; i++) {
    if (!b[i].used) continue;
    LinkBoard &o = out[n++];
    snprintf(o.mac, sizeof(o.mac), "%02X:%02X:%02X:%02X:%02X:%02X", b[i].mac[0], b[i].mac[1], b[i].mac[2], b[i].mac[3], b[i].mac[4], b[i].mac[5]);
    snprintf(o.ip, sizeof(o.ip), "%u.%u.%u.%u", (unsigned)(b[i].ip & 0xFF), (unsigned)(b[i].ip >> 8 & 0xFF), (unsigned)(b[i].ip >> 16 & 0xFF), (unsigned)(b[i].ip >> 24));
    memcpy(o.name, b[i].name, sizeof(o.name));
    o.build = b[i].build; o.age_ms = (int32_t)(now - b[i].lastMs);
  }
  return n;
}

void espnow_link_name(char out[ESPNOW_NAME_LEN + 1]) {
  Preferences pr; pr.begin("link", true);
  String n = pr.getString("name", "");
  pr.end();
  if (!n.length()) n = espnow_link_is_remote() ? "Remote" : "Main";
  strncpy(out, n.c_str(), ESPNOW_NAME_LEN); out[ESPNOW_NAME_LEN] = 0;
}

void espnow_link_set_name(const char *name) {
  char t[ESPNOW_NAME_LEN + 1]; strncpy(t, name ? name : "", ESPNOW_NAME_LEN); t[ESPNOW_NAME_LEN] = 0;
  Preferences pr; pr.begin("link", false); pr.putString("name", t); pr.end();
}
