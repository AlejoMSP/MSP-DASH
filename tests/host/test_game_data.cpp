// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Builds sample packets in every supported format and checks game_data_parse() against them.
// Build: g++ -std=c++17 -I../../esp32-input test_game_data.cpp
#include "game_data.h"
#include <stdio.h>
#include <math.h>
#include <vector>
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)

static void putF32(std::vector<uint8_t> &b, int off, float v) { uint32_t u; memcpy(&u, &v, 4); for (int i = 0; i < 4; i++) b[off + i] = (u >> (8 * i)) & 0xFF; }
static void putU32(std::vector<uint8_t> &b, int off, uint32_t u) { for (int i = 0; i < 4; i++) b[off + i] = (u >> (8 * i)) & 0xFF; }
static void putS32(std::vector<uint8_t> &b, int off, int32_t v) { putU32(b, off, (uint32_t)v); }
static void putU16(std::vector<uint8_t> &b, int off, uint16_t v) { b[off] = v & 0xFF; b[off + 1] = (v >> 8) & 0xFF; }

// A Forza Sled-format packet (or the first 232 bytes shared by every Forza size), with only the fields this
// decoder reads set: IsRaceOn, EngineMaxRpm, CurrentEngineRpm, AccelerationX/Y/Z.
static std::vector<uint8_t> forzaBase(int totalLen, bool raceOn, float maxRpm, float curRpm, float ax, float ay, float az) {
  std::vector<uint8_t> b(totalLen, 0);
  putS32(b, 0, raceOn ? 1 : 0);
  putF32(b, 8, maxRpm);
  putF32(b, 16, curRpm);
  putF32(b, 20, ax);
  putF32(b, 24, ay);
  putF32(b, 28, az);
  return b;
}
// Fills in the Dash-style fields (Speed, Boost, Fuel, Accel, Brake, Gear) at the given base offset (232 for the
// 311/331-byte layouts, 244 for the 324-byte Horizon layout).
static void forzaDashFields(std::vector<uint8_t> &b, int base, float speedMs, float boostPsi, float fuelFrac, uint8_t accel, uint8_t brake, uint8_t gear) {
  putF32(b, base + 12, speedMs);
  putF32(b, base + 40, boostPsi);
  putF32(b, base + 44, fuelFrac);
  b[base + 71] = accel;
  b[base + 72] = brake;
  b[base + 75] = gear;
}

static std::vector<uint8_t> f1Header(uint16_t fmt, uint8_t packetId, uint8_t playerIdx) {
  std::vector<uint8_t> b(GAME_F1_HEADER_BYTES, 0);
  putU16(b, 0, fmt);
  b[2] = fmt - 2000;      // gameYear
  b[3] = 1; b[4] = 0;     // major/minor version
  b[5] = 1;               // packetVersion
  b[6] = packetId;
  // bytes 7-14: sessionUID (left 0), 15-18: sessionTime (left 0), 19-22: frameIdentifier, 23-26: overallFrameIdentifier
  b[27] = playerIdx;
  b[28] = 255;            // secondaryPlayerCarIndex: none
  return b;
}

int main() {
  GameSignals g;

  printf("Forza Sled (232 bytes): RPM, G-forces and race-on only, no speed/boost/fuel/gear\n");
  auto sled = forzaBase(GAME_FORZA_SLED_BYTES, true, 7000.0f, 6900.0f, 4.9f, -9.8f, 19.6f);
  CHECK(game_data_parse(sled.data(), (int)sled.size(), &g), "recognized as a Forza packet");
  CHECK(g.kind == GAME_KIND_FORZA && g.racing, "Forza, race on");
  CHECK(g.has_rpm && fabsf(g.rpm - 6900.0f) < 0.01f, "RPM read");
  CHECK(g.has_revlim && g.revlim_on, "6900 of 7000 max is within 2%: rev limiter shown active");
  CHECK(g.has_g && fabsf(g.glat - 0.5f) < 0.01f && fabsf(g.gvert + 1.0f) < 0.01f && fabsf(g.glong - 2.0f) < 0.01f, "accelerometer m/s^2 converted to g");
  CHECK(!g.has_vss && !g.has_map && !g.has_fuel && !g.has_tps && !g.has_brake && !g.has_gear, "the Sled format carries none of these");

  printf("\nForza Dash (FM7, 311 bytes): adds speed/boost/fuel/throttle/brake/gear\n");
  auto dash = forzaBase(GAME_FORZA_DASH_BYTES, true, 7000.0f, 3000.0f, 0, 0, 0);
  forzaDashFields(dash, 232, 44.704f /* 100 mph */, 12.3f, 0.5f, 255, 0, 4);
  CHECK(game_data_parse(dash.data(), (int)dash.size(), &g), "recognized");
  CHECK(g.has_vss && fabsf(g.vss_mph - 100.0f) < 0.1f, "44.704 m/s = 100 mph");
  CHECK(g.has_map && fabsf(g.map_psi - 12.3f) < 0.01f, "boost psi passed straight through");
  CHECK(g.has_fuel && fabsf(g.fuel_pct - 50.0f) < 0.01f, "half a tank = 50%");
  CHECK(g.has_tps && fabsf(g.tps_pct - 100.0f) < 0.01f, "full throttle byte (255) = 100%");
  CHECK(g.has_brake && !g.brake_on, "no brake byte: not pressed");
  CHECK(g.has_gear && g.gear == 4, "4th gear");
  CHECK(!g.revlim_on, "3000 of 7000 max: nowhere near the limiter");

  printf("\nForza Dash: brake over 5%% sets the flag; gear 0 is Reverse\n");
  auto dash2 = forzaBase(GAME_FORZA_DASH_BYTES, true, 7000.0f, 900.0f, 0, 0, 0);
  forzaDashFields(dash2, 232, 0, -8.0f, 0.1f, 0, 40, 0);
  CHECK(game_data_parse(dash2.data(), (int)dash2.size(), &g), "recognized");
  CHECK(g.has_brake && g.brake_on, "40/255 = 15.7%, over the 5% threshold");
  CHECK(g.has_gear && g.gear == -1, "gear byte 0 = Reverse (-1)");
  CHECK(g.has_map && g.map_psi < 0, "vacuum (off throttle) shows as negative boost");

  printf("\nForza Horizon (324 bytes): same Dash fields, offset by the extra leading fields\n");
  auto horizon = forzaBase(GAME_FORZA_HORIZON_BYTES, true, 9000.0f, 5000.0f, 0, 0, 0);
  forzaDashFields(horizon, 244, 22.352f /* 50 mph */, 0.0f, 0.75f, 128, 10, 6);
  CHECK(game_data_parse(horizon.data(), (int)horizon.size(), &g), "recognized");
  CHECK(g.kind == GAME_KIND_FORZA, "still Forza");
  CHECK(g.has_vss && fabsf(g.vss_mph - 50.0f) < 0.1f, "22.352 m/s = 50 mph, read at the Horizon offset");
  CHECK(g.has_gear && g.gear == 6, "6th gear, read at the Horizon offset");

  printf("\nForza Motorsport 2023 (331 bytes): the FM7 Dash layout, same offsets as 311\n");
  auto fm23 = forzaBase(GAME_FORZA_FM23_BYTES, true, 8500.0f, 2000.0f, 0, 0, 0);
  forzaDashFields(fm23, 232, 10.0f, 5.0f, 0.9f, 64, 0, 2);
  CHECK(game_data_parse(fm23.data(), (int)fm23.size(), &g), "recognized");
  CHECK(g.has_gear && g.gear == 2 && g.has_fuel && fabsf(g.fuel_pct - 90.0f) < 0.01f, "331-byte Dash reads at the same offsets as 311");

  printf("\nSizes that are not a known Forza length, and not an F1 header, are ignored\n");
  std::vector<uint8_t> junk(233, 0);
  CHECK(!game_data_parse(junk.data(), (int)junk.size(), &g) && g.kind == GAME_KIND_NONE, "233 bytes: not a Forza size, not an F1 header");

  printf("\nF1 24 CarTelemetryData (packetId 6): RPM/speed/throttle/brake/gear/rev lights/engine temp for the player's car\n");
  {
    const int playerIdx = 3;
    auto pkt = f1Header(2024, GAME_F1_CAR_TELEMETRY_ID, playerIdx);
    pkt.resize(GAME_F1_HEADER_BYTES + 22 * GAME_F1_CAR_STRUCT_BYTES + 3, 0);
    int off = GAME_F1_HEADER_BYTES + playerIdx * GAME_F1_CAR_STRUCT_BYTES;
    putU16(pkt, off + 0, 250);           // speed 250 km/h
    putF32(pkt, off + 2, 0.8f);          // throttle 80%
    putF32(pkt, off + 10, 0.0f);         // brake off
    pkt[off + 15] = (uint8_t)(int8_t)5;  // gear 5
    putU16(pkt, off + 16, 11500);        // RPM
    pkt[off + 19] = 100;                 // rev lights 100%
    putU16(pkt, off + 38, 105);          // engine temp 105 C
    CHECK(game_data_parse(pkt.data(), (int)pkt.size(), &g), "recognized as an F1 packet");
    CHECK(g.kind == GAME_KIND_F1 && g.racing && strcmp(g.name, "F1 24") == 0, "F1 24, player car valid");
    CHECK(g.has_rpm && g.rpm == 11500, "RPM");
    CHECK(g.has_vss && fabsf(g.vss_mph - 155.343f) < 0.01f, "250 km/h = 155.3 mph");
    CHECK(g.has_tps && fabsf(g.tps_pct - 80.0f) < 0.01f, "throttle 80%");
    CHECK(g.has_brake && !g.brake_on, "brake not pressed");
    CHECK(g.has_gear && g.gear == 5, "5th gear");
    CHECK(g.has_revlim && g.revlim_on, "rev lights at 100%: limiter shown active");
    CHECK(g.has_clt && fabsf(g.clt_f - 221.0f) < 0.01f, "105 C = 221 F");
  }

  printf("\nF1 23 / F1 25: the same 29-byte header with a different packetFormat\n");
  {
    auto p23 = f1Header(2023, 1 /* Session, not CarTelemetry */, 0);
    CHECK(game_data_parse(p23.data(), (int)p23.size(), &g) && strcmp(g.name, "F1 23") == 0, "F1 23 recognized");
    CHECK(!g.has_rpm && !g.has_vss, "a Session packet (not CarTelemetryData): header recognized, no signals decoded");
    auto p25 = f1Header(2025, 1, 0);
    CHECK(game_data_parse(p25.data(), (int)p25.size(), &g) && strcmp(g.name, "F1 25") == 0, "F1 25 recognized");
  }

  printf("\nAn F1 packet with no valid player car (255 = a replay/spectator) is not treated as racing\n");
  {
    auto p = f1Header(2024, GAME_F1_CAR_TELEMETRY_ID, 255);
    CHECK(!game_data_parse(p.data(), (int)p.size(), &g), "player index 255: not accepted");
  }

  printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
