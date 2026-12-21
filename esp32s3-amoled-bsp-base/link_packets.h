// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// link_packets.h - the ESP-NOW packets shared by the screens and the hub.
// The hub build copies this file from here (see PREREQUISITES.md), so both sides always use the same layout.
#pragma once
#include <stdint.h>
#include <string.h>
#include "gauge_config.h"
#include "custom_slots.h"   // "MSN1" custom slot names (SlotsPacket)

// "MSD1": all signal values, sent 20 times a second by the hub (or a screen set to main)
#define PKT_MAGIC 0x4D534431u
typedef struct __attribute__((packed)) {
  uint32_t magic;
  uint16_t seq;
  uint16_t count;          // SIG_COUNT of the sender; a receiver only reads what both builds know
  uint64_t has_mask;       // bit s = signal s has data (64 bits since the custom slots, build 171)
  float v[SIG_COUNT];
} LinkPacket;
// count's top bit (build 226 / hub 62): set by the hub, so a screen can tell a hub's data from a main screen's.
// Receivers read count & LINK_COUNT_MASK (older screens take min(count, SIG_COUNT), which is still right).
#define LINK_COUNT_FROM_HUB 0x8000u
#define LINK_COUNT_MASK 0x7FFFu
// has_mask has 64 bits, one per signal. Past 64 signals it needs to grow, or signals would silently drop.
static_assert(SIG_COUNT <= 64, "LinkPacket.has_mask holds 64 signals");
static_assert(sizeof(LinkPacket) <= 250, "an ESP-NOW packet is 250 bytes at most");
// Bit 0 of has_mask belongs to SIG_NONE, which never carries data, so it is used as a flag: the hub's bench simulator
// is running and these values are FAKE. The screens show SIMULATED and the main screen does not log them.
#define LINK_MASK_SIMULATED (1ull << SIG_NONE)

// "MSC1": a command from the hub (page next/prev, brightness); target "" = all screens
#define LINK_CMD_MAGIC 0x4D534331u
enum { LINK_CMD_PAGE_NEXT = 1, LINK_CMD_PAGE_PREV = 2, LINK_CMD_BRIGHTNESS = 3,
       LINK_CMD_SELECT = 4,      // the hub's buttons now control `target` ("" = all screens): that screen shows a pop-up
       LINK_CMD_ALERT_ACK = 5,   // hide the full-screen warning (snoozed 30 s, like a tap)
       LINK_CMD_LOG_MARK = 6,    // marker number `value` in the SD log (the logging screen writes it)
       LINK_CMD_GOTO_PAGE = 7,   // show page `value` (1-based) on the target screen(s)
       LINK_CMD_COLOR = 8,       // every gauge to colour preset `value` (color_presets.h), saved
       LINK_CMD_RACE = 9,        // race mode on (value 1: remember the page, force logging) / off (0: back, logging normal)
       LINK_CMD_HINT = 10,       // button held: pop-up "Release: <action>"; value = action << 8 | parameter
       LINK_CMD_SHOW_IP = 11,    // board info on every screen, 15 s (value = the hub's IP, last byte; target = "hub 76 | gauges 12", hub 76 on)
       LINK_CMD_POPUP = 12,      // every screen shows a pop-up; the text is in `target` (not a screen name here)
       LINK_CMD_SHIFT = 13,      // shift light (hub 56): value = level, `target` = the screen names left to right, comma-separated
       LINK_CMD_LOG = 14 };      // screens with an SD card (hub 86 / screens 257): value 0 = Log now on/off, 1 = debug log on/off    // shift light (hub 56): value = level, `target` = the screen names left to right, comma-separated
typedef struct __attribute__((packed)) { uint32_t magic; uint16_t seq; uint8_t cmd; int16_t value; char target[21]; } LinkCmdPacket;

// "MSH1": a screen in remote role says hello every 2 s (its IP, build and name); the hub uses it for the online lights
#define HELLO_MAGIC 0x4D534831u
#define HELLO_MS 2000
#define LINK_NAME_LEN 20
// uptime_s (build 195): seconds since the screen started; lets the hub's Firmware page see that an update restarted it.
// Older screens send the packet without it (the hub reads what arrived; a missing uptime reads 0 = unknown).
// stats (build 220 / hub 58): how the screen is doing, for the hub's Board status page. Older screens send the packet
// without it (stats_ver 0 = none).
typedef struct __attribute__((packed)) {
  uint8_t stats_ver;                 // 1
  uint8_t fps, draw_pct;             // frames sent to the panel last second; share of it LVGL spent drawing
  uint8_t cpu0, cpu1;                // busy % per core (cpu_load.h, an estimate)
  uint16_t heap_kb, heap_min_kb;     // internal RAM free now / lowest ever
  uint16_t heap_big_kb;              // largest free block (fragmentation)
  uint16_t psram_kb;                 // PSRAM free
  int8_t temp_c;                     // chip temperature
  int8_t rssi;                       // Wi-Fi signal, dBm (0 = not on a network)
  uint16_t rx_pps;                   // data packets from the hub per second
  uint16_t rx_age_ds;                // tenths of a second since the last one (0xFFFF = never)
  uint8_t logging;                   // SD logging running
  uint8_t cpu_mhz_4;                 // CPU clock / 4
} HelloStats;
#define HELLO_STATS_VER 1

// The hub's own Wi-Fi network (hub 61 / build 223): while it runs, the hub tells the screens its name and password
// every 10 s, so a screen that does not find the home network joins it and its pages load in the car too.
// Sent in the clear like every ESP-NOW packet: anyone in radio range could read the password.
#define HUBNET_MAGIC 0x4D535731u   // "MSW1"
#define HUBNET_MS 10000
#define HUBNET_CHANNEL 1           // the car channel: the hub's network always runs there away from home
typedef struct __attribute__((packed)) {
  uint32_t magic; char ssid[33]; char pass[65];
  uint8_t apIp[4], apMask[4];   // the hub's own network address and mask (hub 74 on; older hubs send without: 192.168.4.1/24)
} HubNetPacket;
#define HUBNET_MIN_LEN (int)offsetof(HubNetPacket, apIp)   // what an older hub sends
// Network name each board answers to on the home network (mDNS): "msp-dash-" + its name in lower case, letters and
// digits only ("Left" -> msp-dash-left.local, the hub -> msp-dash-hub.local). The build scripts find boards by it.
// Finding the boards on the home network (hub 78 / screens 271): a PC broadcasts "MSPDASH?" to UDP port DISCOVER_PORT;
// every hub and screen answers "MSPDASH <kind> <name> <build>" (kind = hub or screen; its address is the sender's).
// Needs nothing from the router, unlike the .local names.
#define DISCOVER_PORT 47474
#define DISCOVER_ASK "MSPDASH?"
// The Setup app's Live view (hub 95 / screens 278): the PC sends "MSPLIVE?" to the hub's DISCOVER_PORT from the port it
// listens on, again every 2 s; for LIVE_HOLD_MS after each one the hub also sends that port every LinkPacket it sends
// the screens (20 a second, the same bytes, little endian).
#define LIVE_ASK "MSPLIVE?"
#define LIVE_HOLD_MS 5000
static inline int discover_reply(const char *kind, const char *name, int build, char *out, int n) {
  int k = 0; const char *parts[2] = { kind, name };
  const char *p = "MSPDASH "; while (*p && k < n - 1) out[k++] = *p++;
  for (int j = 0; j < 2; j++) {
    for (const char *q = parts[j]; q && *q && k < n - 1; q++) out[k++] = (*q == ' ') ? '_' : *q;
    if (k < n - 1) out[k++] = ' ';
  }
  char b[12]; int bl = 0; unsigned v = build < 0 ? 0u : (unsigned)build;
  do { b[bl++] = (char)('0' + v % 10); v /= 10; } while (v && bl < 11);
  while (bl && k < n - 1) out[k++] = b[--bl];
  out[k] = 0; return k;
}
static inline void mdns_host(const char *name, char out[32]) {
  const char *pre = "msp-dash-"; int n = 0;
  while (*pre) out[n++] = *pre++;
  for (; name && *name && n < 31; name++) {
    char c = *name;
    if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out[n++] = c;
    else if ((c == ' ' || c == '-' || c == '_') && out[n - 1] != '-') out[n++] = '-';
  }
  while (out[n - 1] == '-') n--;
  out[n] = 0;
}
// The screen's address on the hub's network: the hub's network (apIp & apMask) with the last number of the screen's
// home address. Fills ip / gw / mask; returns 0 when it cannot (no home address, network smaller than /24, or the
// number is the hub's own): then the screen asks the hub (DHCP).
static inline int hubnet_addr(const uint8_t apIp[4], const uint8_t apMask[4], int host, uint8_t ip[4], uint8_t gw[4], uint8_t mask[4]) {
  static const uint8_t defIp[4] = { 192, 168, 4, 1 }, defMask[4] = { 255, 255, 255, 0 };
  int none = !(apIp[0] | apIp[1] | apIp[2] | apIp[3]);
  const uint8_t *a = none ? defIp : apIp, *m = none ? defMask : apMask;
  if (host < 2 || host > 254 || m[3] != 0 || host == a[3]) return 0;
  for (int i = 0; i < 4; i++) { gw[i] = a[i]; mask[i] = m[i]; ip[i] = a[i] & m[i]; }
  ip[3] = (uint8_t)host;
  return 1;
}
// The screen's address on the hub's network: 192.168.4.<the last number of its home address>, so Left / Center /
// Right keep their numbers (.201 / .202 / .203). 0 = no home address set: ask the hub (DHCP).
static inline int hubnet_host(const char *homeIp) {
  const char *dot = strrchr(homeIp, '.');
  if (!dot || !dot[1]) return 0;
  int v = 0; for (const char *q = dot + 1; *q; q++) { if (*q < '0' || *q > '9') return 0; v = v * 10 + (*q - '0'); if (v > 255) return 0; }
  return v >= 2 && v <= 254 ? v : 0;
}
typedef struct __attribute__((packed)) { uint32_t magic; uint32_t ip; uint16_t build; char name[LINK_NAME_LEN]; uint32_t uptime_s; HelloStats st; } HelloPacket;

// Shift light (LINK_CMD_SHIFT): where is this screen in the hub's left-to-right list ("Left,Center,Right")? -1 = not in it.
// The value is the level: 0 off, 1..n that many screens yellow from the left, n+1 all green, n+2 all red (flashing).
static inline int link_shift_index(const char *list, const char *name, int *count) {
  int idx = -1, n = 0; const char *p = list;
  while (*p) {
    const char *e = p; while (*e && *e != ',') e++;
    size_t len = (size_t)(e - p);
    if (len && strlen(name) == len) {   // same name, any case (the hub's name match is case-blind too)
      size_t k = 0;
      for (; k < len; k++) { char a = p[k], b = name[k]; if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; if (a != b) break; }
      if (k == len) idx = n;
    }
    if (len) n++;
    p = *e ? e + 1 : e;
  }
  if (count) *count = n;
  return idx;
}
// What this screen shows: 0 off, 1 yellow, 2 green, 3 red.
static inline int link_shift_color(int level, int idx, int n) {
  if (level <= 0 || idx < 0 || n < 1) return 0;
  if (level >= n + 2) return 3;
  if (level == n + 1) return 2;
  return idx < level ? 1 : 0;
}

// ---- stock tach / speedo board (aircore/) <-> hub (Stock gauges page), aircore build 7 / hub 64 ----
// The aircore board sends AcStatus for each of its gauges every half second (and right after a command); the hub's
// page sends AcCmd. Both broadcast; a command names the board's MAC (FF:FF:FF:FF:FF:FF = every board).
#define AC_STATUS_MAGIC 0x4D534153u   // "MSAS"
#define AC_CMD_MAGIC    0x4D534143u   // "MSAC"
#define AC_POINTS 12   // = AIRCORE_POINTS (aircore.h)
enum { AC_MODE_LIVE = 0, AC_MODE_SWEEP = 1, AC_MODE_TARGET = 2, AC_MODE_ANGLE = 3 };
enum { AC_OP_LIVE = 1, AC_OP_SWEEP, AC_OP_TARGET, AC_OP_ANGLE, AC_OP_PWM, AC_OP_DECAY, AC_OP_STRENGTH, AC_OP_SLEW,
       AC_OP_RANGE, AC_OP_MARK, AC_OP_MARK_HERE, AC_OP_UNMARK, AC_OP_CLEARMARKS, AC_OP_DEFAULTS, AC_OP_ZERO, AC_OP_SPAN,
       AC_OP_SMOOTH };   // AC_OP_SMOOTH: aircore 12 / hub 70
typedef struct __attribute__((packed)) {
  uint32_t magic;
  uint8_t build, gauge, gauges, sig;         // this gauge's index on the board, how many it has, LINK_SIG_RPM / _VSS
  uint8_t mode, slow, hubHeard, has;          // AC_MODE_*, slow decay, the hub's data heard, the value is live
  uint32_t pwmHz;
  float needle, value, target, sweepS, strength, slew, minV, maxV, zero, span;
  uint8_t npts, ch;
  uint16_t lastSeq;                           // the last command applied (aircore 8)
  float pv[AC_POINTS], pa[AC_POINTS];         // calibration marks: value, coil angle
  uint32_t upS;                               // seconds since the board started (a restart shows as a drop)
  float smoothMs;                             // live value smoothing, ms (aircore 12; older boards: 0 via the hub)
  uint8_t board;                              // AC_BOARD_*: which pin map it runs (aircore 16; older boards: 0)
} AcStatus;
typedef struct __attribute__((packed)) {
  uint32_t magic;
  uint8_t mac[6];                             // the board it is for (all FF: every board)
  uint8_t gauge, op;                          // gauge index on that board, AC_OP_*
  float a, b;
  uint16_t seq, pad;                          // the hub sends each command 3 times; the board applies a seq once
} AcCmd;

// ---- which gauge board a firmware file is for (aircore 16 / hub 99) ----
// Each aircore build carries the text "MSPAC-BOARD=<name>;" (name: devkitc, s3, zero) and reports its own board in
// AcStatus.board. The hub (and the board itself) scan an update file for that text and refuse one for another board:
// the S3 Super Mini and the S3-Zero take the same chip but drive the coils on different pins.
enum { AC_BRD_UNKNOWN = 0, AC_BRD_DEVKITC = 1, AC_BRD_S3 = 2, AC_BRD_ZERO = 3, AC_BRD_ESP8266 = 4 };
#define AC_BOARD_MARK "MSPAC-BOARD="
static inline const char *ac_board_name(int b) {   // the MSP-DASH app's names (its Hardware page keys)
  return b == AC_BRD_DEVKITC ? "devkitc" : b == AC_BRD_S3 ? "s3" : b == AC_BRD_ZERO ? "zero" : b == AC_BRD_ESP8266 ? "esp8266" : "";
}
static inline const char *ac_board_label(int b) {
  return b == AC_BRD_DEVKITC ? "ESP32 DevKitC" : b == AC_BRD_S3 ? "ESP32-S3 Super Mini" : b == AC_BRD_ZERO ? "Waveshare ESP32-S3-Zero" : b == AC_BRD_ESP8266 ? "ESP8266" : "unknown";
}
// Finds the first "MSPAC-BOARD=<name>;" in a file fed in pieces of any size. found: AC_BOARD_* (0 = not yet).
typedef struct { uint8_t m, vn, found; char v[12]; } AcBoardScan;
static inline void ac_board_scan(AcBoardScan *s, const uint8_t *d, unsigned n) {
  static const char mark[] = AC_BOARD_MARK;
  const unsigned ml = sizeof mark - 1;
  for (unsigned i = 0; i < n && !s->found; i++) {
    char c = (char)d[i];
    if (s->m < ml) { s->m = c == mark[s->m] ? s->m + 1 : c == mark[0] ? 1 : 0; s->vn = 0; continue; }
    if (c == ';') {
      s->v[s->vn] = 0;
      for (int b = AC_BRD_DEVKITC; b <= AC_BRD_ESP8266; b++) {
        const char *nm = ac_board_name(b); unsigned k = 0;
        while (nm[k] && nm[k] == s->v[k]) k++;
        if (!nm[k] && !s->v[k]) { s->found = (uint8_t)b; break; }
      }
      s->m = 0; s->vn = 0;
    } else if (c >= 'a' && c <= 'z' || c >= '0' && c <= '9') {
      if (s->vn < sizeof s->v - 1) s->v[s->vn++] = c; else { s->m = 0; s->vn = 0; }
    } else { s->m = c == mark[0] ? 1 : 0; s->vn = 0; }
  }
}


// ---- gauge board firmware update through the hub (hub 77 / aircore 13) ----
// The hub takes the .bin over HTTP and passes it on over ESP-NOW in 200-byte pieces, one at a time: each is confirmed
// (AcOtaAck.next = the next offset the board wants) before the next goes. The board checks the image at the end and
// only then restarts into it; anything else leaves the old firmware running. Not on the ESP8266 build.
#define AC_OTA_MAGIC     0x4D53414Fu   // "MSAO" hub -> board
#define AC_OTA_ACK_MAGIC 0x4D53414Bu   // "MSAK" board -> hub
enum { AC_OTA_BEGIN = 1, AC_OTA_DATA = 2, AC_OTA_END = 3, AC_OTA_ABORT = 4 };
#define AC_OTA_CHUNK 200
typedef struct __attribute__((packed)) {
  uint32_t magic; uint8_t mac[6]; uint8_t op, pad;
  uint32_t offset;   // DATA: where this piece goes
  uint32_t total;    // END: the image size (BEGIN: 0 = not known yet)
  uint16_t len; uint8_t data[AC_OTA_CHUNK];
} AcOta;
typedef struct __attribute__((packed)) {
  uint32_t magic; uint8_t op, ok;    // the op this answers, 1 = done
  uint32_t next;                     // the next offset the board wants
  char msg[32];                      // why not (ok = 0), or progress
} AcOtaAck;


// "MST1" (screens 254 / hub 83): a screen's touch gesture asks the hub to run a button action (touch_input.h); the
// hub runs it like one of its own buttons. Only actions that are not the screen's own (pages, clear warning). Sent 3
// times; the hub skips repeats of the same seq from the same screen.
#define TOUCH_MAGIC 0x4D535431u
typedef struct __attribute__((packed)) { uint32_t magic; uint16_t seq; uint8_t action; uint8_t param; } TouchActPacket;
