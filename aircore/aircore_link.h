// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// aircore_link.h - the bits of the hub's ESP-NOW data packet this board reads (RPM and speed). A copy, so this sketch
// builds on its own; tests/host/test_aircore.cpp checks every number here against esp32s3-amoled-bsp-base/.
#pragma once
#include <stdint.h>
#define LINK_PKT_MAGIC 0x4D534431u     // "MSD1", sent 20 times a second by the hub
#define LINK_PKT_V_OFFSET 16           // magic 4 + seq 2 + count 2 + has_mask 8: the float values start here
#define LINK_SIG_RPM 1
#define LINK_SIG_VSS 25                // mph
#define AC_MASK_SIMULATED 1ull         // bit 0: the hub's bench simulator is running
// Copy of the hub <-> aircore packets in esp32s3-amoled-bsp-base/link_packets.h (test_aircore.cpp checks they match).

// ---- stock tach / speedo board (aircore/) <-> hub (Stock gauges page), aircore build 7 / hub 64 ----
// The aircore board sends AcStatus for each of its gauges every half second (and right after a command); the hub's
// page sends AcCmd. Both broadcast; a command names the board's MAC (FF:FF:FF:FF:FF:FF = every board).
#define AC_STATUS_MAGIC 0x4D534153u   // "MSAS"
#define AC_CMD_MAGIC    0x4D534143u   // "MSAC"
#define AC_POINTS 12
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

