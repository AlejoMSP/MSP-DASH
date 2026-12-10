// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// game_data.h (hub) - decodes sim-racing telemetry UDP packets (Forza's "Data Out" and the F1 game series) into the
// same signal set as the ECU. Pure C++, no Arduino/network code: the hub's UDP listeners hand it a raw buffer and
// length; this file never touches a socket. Host-tested (tests/host/test_game_data.cpp) with built sample packets.
//
// Formats recognized, by exact packet size (Forza) or by header (F1):
//   Forza "Sled"            232 bytes  - RPM, G-forces, race-on flag only (no speed/boost/fuel/gear in this format)
//   Forza "Dash" (FM7)      311 bytes  - Sled + speed/boost/fuel/throttle/brake/gear
//   Forza Horizon (FH4/FH5) 324 bytes  - Sled + the same Dash fields, at different offsets (3 extra leading fields)
//   Forza Motorsport (2023) 331 bytes  - the FM7 Dash layout + tire wear / track ordinal (not read here)
//   F1 23 / 24 / 25          29-byte PacketHeader (packetFormat 2023-2025), then whichever packet carries
//                            CarTelemetryData (packetId 6): RPM, speed, throttle, brake, gear, rev lights, engine temp
//
// Byte layouts come from Forza's public "Data Out" documentation and the F1 game UDP telemetry specification
// (community-confirmed field order); offsets have not been checked against a live capture from either game, so
// treat the mapping as best-effort until bench-tested against an Xbox.
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define GAME_FORZA_SLED_BYTES    232
#define GAME_FORZA_DASH_BYTES    311   // Forza Motorsport 7, "Dash" format
#define GAME_FORZA_HORIZON_BYTES 324   // Forza Horizon 4 / 5
#define GAME_FORZA_FM23_BYTES    331   // Forza Motorsport (2023), "Dash" format
#define GAME_F1_HEADER_BYTES     29    // F1 23 / 24 / 25 PacketHeader (older F1 games used a 24-byte header: not matched here)
#define GAME_F1_CAR_TELEMETRY_ID 6
#define GAME_F1_CAR_STRUCT_BYTES 60

typedef enum { GAME_KIND_NONE = 0, GAME_KIND_FORZA, GAME_KIND_F1 } GameKind;

// One decoded packet's worth of signals. Each field has its own "has_*" flag: a packet may be recognized (kind set,
// racing known) without carrying every field (the Sled format, or an F1 packet that is not CarTelemetryData).
typedef struct {
  GameKind kind;
  const char *name;   // "Forza" / "F1 23" / "F1 24" / "F1 25" - a string literal, never freed
  bool racing;        // Forza: IsRaceOn. F1: a valid player car index in a recognized packet.

  bool has_rpm;    float rpm;
  bool has_vss;    float vss_mph;
  bool has_map;    float map_psi;      // Forza's Boost field only; F1 has no manifold pressure / boost telemetry
  bool has_tps;    float tps_pct;
  bool has_brake;  bool brake_on;      // pedal over 5 %
  bool has_fuel;   float fuel_pct;
  bool has_clt;    float clt_f;        // F1's engine temperature only; Forza's Dash formats carry no coolant temp
  bool has_g;      float glat, glong, gvert;   // Forza's Sled/Dash accelerometer only
  bool has_revlim; bool revlim_on;
  bool has_gear;   int gear;           // -1 = R, 0 = N, 1.. = forward gear
} GameSignals;

// ---- little-endian field readers (every format here is little-endian) ----
static inline uint16_t game_rdU16(const uint8_t *d, int o) { return (uint16_t)(d[o] | (d[o + 1] << 8)); }
static inline uint32_t game_rdU32(const uint8_t *d, int o) {
  return (uint32_t)d[o] | ((uint32_t)d[o + 1] << 8) | ((uint32_t)d[o + 2] << 16) | ((uint32_t)d[o + 3] << 24);
}
static inline int32_t game_rdS32(const uint8_t *d, int o) { return (int32_t)game_rdU32(d, o); }
static inline float game_rdF32(const uint8_t *d, int o) {
  uint32_t u = game_rdU32(d, o);
  float f;
  memcpy(&f, &u, 4);
  return f;
}

// Forza Sled fields common to every size: IsRaceOn(i32)@0, EngineMaxRpm(f32)@8, CurrentEngineRpm(f32)@16,
// AccelerationX/Y/Z(f32)@20/24/28. The Dash fields (Speed, Boost, Fuel, Accel, Brake, Gear) start at a fixed
// offset from the end of the Sled block: 232 for the two 311/331-byte "Dash" layouts, 244 for the 324-byte
// Horizon layout (which inserts CarGroup + two Smashable fields before PositionX).
static inline bool game_parse_forza(const uint8_t *d, int len, GameSignals *out) {
  if (len != GAME_FORZA_SLED_BYTES && len != GAME_FORZA_DASH_BYTES &&
      len != GAME_FORZA_HORIZON_BYTES && len != GAME_FORZA_FM23_BYTES) return false;
  out->kind = GAME_KIND_FORZA;
  out->name = "Forza";
  out->racing = game_rdS32(d, 0) != 0;
  float maxRpm = game_rdF32(d, 8), curRpm = game_rdF32(d, 16);
  out->has_rpm = true; out->rpm = curRpm;
  out->has_revlim = true; out->revlim_on = maxRpm > 0.0f && curRpm >= maxRpm * 0.98f;   // within 2% of the redline
  float ax = game_rdF32(d, 20), ay = game_rdF32(d, 24), az = game_rdF32(d, 28);
  out->has_g = true;
  out->glat = ax / 9.80665f; out->gvert = ay / 9.80665f; out->glong = az / 9.80665f;   // m/s^2 -> g
  if (len == GAME_FORZA_SLED_BYTES) return true;   // the Sled format stops here: no speed/boost/fuel/gear fields
  int base = (len == GAME_FORZA_HORIZON_BYTES) ? 244 : 232;
  float speed = game_rdF32(d, base + 12);   // PositionX,Y,Z then Speed
  float boost = game_rdF32(d, base + 40);
  float fuel = game_rdF32(d, base + 44);
  uint8_t accel = d[base + 71];
  uint8_t brake = d[base + 72];
  uint8_t gear = d[base + 75];
  out->has_vss = true; out->vss_mph = speed * 2.23694f;   // m/s -> mph
  out->has_map = true; out->map_psi = boost;              // already psi, 0 = atmosphere, matches the ECU's boost scale
  out->has_fuel = true; out->fuel_pct = fuel * 100.0f;    // fraction of the tank -> %
  out->has_tps = true; out->tps_pct = accel / 255.0f * 100.0f;
  out->has_brake = true; out->brake_on = (brake / 255.0f * 100.0f) > 5.0f;
  out->has_gear = true; out->gear = (gear == 0) ? -1 : (int)gear;   // Forza: 0 = Reverse
  return true;
}

// F1 23/24/25: 29-byte PacketHeader, then (for packetId 6, CarTelemetryData) a 60-byte struct per car, 22 cars.
static inline bool game_parse_f1(const uint8_t *d, int len, GameSignals *out) {
  if (len < GAME_F1_HEADER_BYTES) return false;
  uint16_t fmt = game_rdU16(d, 0);   // m_packetFormat: 2023 / 2024 / 2025
  if (fmt < 2023 || fmt > 2025) return false;
  uint8_t packetId = d[6];
  uint8_t playerIdx = d[27];
  if (playerIdx >= 22) return false;   // 255 = no player car (e.g. a replay): not a live race for us
  out->kind = GAME_KIND_F1;
  out->name = (fmt == 2023) ? "F1 23" : (fmt == 2024) ? "F1 24" : "F1 25";
  out->racing = true;
  if (packetId == GAME_F1_CAR_TELEMETRY_ID) {
    int off = GAME_F1_HEADER_BYTES + playerIdx * GAME_F1_CAR_STRUCT_BYTES;
    if (len >= off + 40) {   // the fields we read run up to m_engineTemperature at +38..+39
      uint16_t speedKph = game_rdU16(d, off + 0);
      float throttle = game_rdF32(d, off + 2);
      float brake = game_rdF32(d, off + 10);
      int8_t gear = (int8_t)d[off + 15];
      uint16_t rpm = game_rdU16(d, off + 16);
      uint8_t revPct = d[off + 19];
      uint16_t engTempC = game_rdU16(d, off + 38);
      out->has_rpm = true; out->rpm = rpm;
      out->has_vss = true; out->vss_mph = speedKph * 0.621371f;
      out->has_tps = true; out->tps_pct = throttle * 100.0f;
      out->has_brake = true; out->brake_on = (brake * 100.0f) > 5.0f;
      out->has_gear = true; out->gear = gear;   // F1: -1 = R, 0 = N, 1-8 = forward, matches our own encoding
      out->has_revlim = true; out->revlim_on = revPct >= 100;
      out->has_clt = true; out->clt_f = engTempC * 9.0f / 5.0f + 32.0f;
    }
  }
  return true;
}

// Tries Forza, then F1. Returns false (out left zeroed, kind NONE) for anything else - the caller drops the packet.
static inline bool game_data_parse(const uint8_t *buf, int len, GameSignals *out) {
  memset(out, 0, sizeof(*out));
  out->kind = GAME_KIND_NONE;
  if (len <= 0) return false;
  if (game_parse_forza(buf, len, out)) return true;
  if (game_parse_f1(buf, len, out)) return true;
  return false;
}
