// The OTA guard (esp32s3-amoled-bsp-base/ota_guard.h, used by the hub and the screens): no firmware update while the
// engine runs or the car moves; the simulator's bench data never blocks one.
// Build: g++ -std=c++17 -I../../esp32s3-amoled-bsp-base test_ota_guard.cpp
#include "ota_guard.h"
#include <cstdio>
#include <cstring>

static bool g_sim = false, g_has[SIG_COUNT];
static float g_val[SIG_COUNT];
bool sim_is_active(void) { return g_sim; }
bool gauge_config_signal_has_data(SignalId s) { return g_has[s]; }
float gauge_config_signal_value(SignalId s) { return g_val[s]; }

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
static void reset() { g_sim = false; memset(g_has, 0, sizeof g_has); memset(g_val, 0, sizeof g_val); }
static void set(SignalId s, float v) { g_has[s] = true; g_val[s] = v; }

int main() {
  reset();
  CHECK(ota_refusal() == NULL, "no data at all (bench, car off): allowed");
  set(SIG_RPM, 0); set(SIG_VSS, 0); set(SIG_GPS_SPD, 1.5f);
  CHECK(ota_refusal() == NULL, "key on, engine off, parked GPS wander: allowed");
  set(SIG_RPM, 850);
  CHECK(ota_refusal() && strstr(ota_refusal(), "engine"), "idling: refused, says the engine is running");
  reset(); set(SIG_VSS, 25);
  CHECK(ota_refusal() && strstr(ota_refusal(), "moving"), "speed from the ECU: refused");
  reset(); set(SIG_GPS_SPD, 12);
  CHECK(ota_refusal() && strstr(ota_refusal(), "moving"), "speed from GPS only (no ECU): refused");
  reset(); g_val[SIG_RPM] = 3000;
  CHECK(ota_refusal() == NULL, "a stale RPM value without the has-data flag does not count");
  reset(); g_sim = true; set(SIG_RPM, 6000); set(SIG_VSS, 80);
  CHECK(ota_refusal() == NULL, "simulator running: its fake RPM and speed never block an update");
  printf("%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
