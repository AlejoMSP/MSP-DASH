// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Tests the REAL sd_logging.cpp: the start conditions (key on / running / moving / a sensor level), the stop delay,
// a new file per session, NO rows while the simulator runs, and the settings checks and storage.
#include <vector>
#include <sys/stat.h>
#include <dirent.h>
#include "Arduino.h"
#include "Preferences.h"
#include "sd_logging.h"
#include "sd_storage.h"
#include "gauge_config.h"
#include "simulator.h"
#include "screen_clock.h"
#include "gps_time.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <cmath>
#include <cstring>
#include <iterator>

uint32_t g_fake_millis = 0;
uint32_t millis() { return g_fake_millis; }
void delay(uint32_t) {}
SerialClass Serial;
static bool g_simActive = false, g_mounted = true;
static float g_val[SIG_COUNT]; static bool g_has[SIG_COUNT];
extern "C" {
bool sim_is_active(void) { return g_simActive; }
bool sd_storage_is_mounted(void) { return g_mounted; }
static bool g_logIat = false;   // ticked mid-session in section 10
bool gauge_config_is_log_enabled(SignalId s) { return s == SIG_RPM || s == SIG_CLT || (g_logIat && s == SIG_IAT); }
bool gauge_config_signal_has_data(SignalId s) { return s > 0 && s < SIG_COUNT && g_has[s]; }
float gauge_config_signal_value(SignalId s) { return (s > 0 && s < SIG_COUNT) ? g_val[s] : 0; }
const char *gauge_config_signal_name(SignalId s) { return s == SIG_RPM ? "RPM" : s == SIG_CLT ? "CLT" : s == SIG_IAT ? "IAT" : "x"; }
}

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
static std::string P(int n) { return std::string(SD_MOUNT_POINT) + "/log_" + std::to_string(n) + ".csv"; }
static bool exists(const std::string &p) { std::ifstream f(p); return f.good(); }
static int rows(const std::string &p) { std::ifstream f(p); std::string l; int n = 0; while (std::getline(f, l)) n++; return n; }
static void tick(uint32_t ms) { for (uint32_t t = 0; t < ms; t += 50) { g_fake_millis += 50; sd_logging_loop(); } }
static void set(SignalId s, float v) { g_val[s] = v; g_has[s] = true; }
static void lose(SignalId s) { g_has[s] = false; }
static uint8_t g_fmt = LOG_FORMAT_CSV;   // the format trig() saves (sections 1-9 check CSV files)
static void trig(uint8_t mode, uint16_t stop, uint8_t sig = SIG_TPS, bool above = true, float level = 90) {
  SdLogTrigger t = { mode, sig, above, level, stop, g_fmt }; CHECK(sd_logging_set_trigger(&t), "trigger accepted");
}
// newest file in the log folder whose name starts with prefix and ends with ext ("" if none)
static std::string newest(const char *prefix, const char *ext) {
  std::string best; time_t bt = 0;
  if (DIR *d = opendir(SD_MOUNT_POINT)) {
    while (dirent *e = readdir(d)) {
      std::string n = e->d_name;
      if (n.rfind(prefix, 0) != 0 || n.size() < strlen(ext) || n.compare(n.size() - strlen(ext), strlen(ext), ext)) continue;
      std::string full = std::string(SD_MOUNT_POINT) + "/" + n; struct stat st; stat(full.c_str(), &st);
      if (best.empty() || st.st_mtime >= bt) { best = full; bt = st.st_mtime; }
    }
    closedir(d);
  }
  return best;
}
static void wipe(const char *prefix) { if (DIR *d = opendir(SD_MOUNT_POINT)) { std::vector<std::string> v; while (dirent *e = readdir(d)) if (std::string(e->d_name).rfind(prefix, 0) == 0) v.push_back(std::string(SD_MOUNT_POINT) + "/" + e->d_name); closedir(d); for (auto &f : v) remove(f.c_str()); } }
static void clean() { for (int i = 1; i < 30; i++) remove(P(i).c_str()); }

int main() {
  clean(); Preferences::wipeAll();
  sd_logging_init();
  { SdLogTrigger t; sd_logging_get_trigger(&t);
    CHECK(t.mode == LOG_START_RUNNING && t.stop_delay_s == 10, "default: start when the engine runs, keep 10 s after");
    CHECK(t.format == LOG_FORMAT_MLG, "default format: MegaLogViewer (.mlg)");
    t.format = LOG_FORMAT_CSV; CHECK(sd_logging_set_trigger(&t), "CSV chosen for sections 1-9"); }

  printf("1. engine running: no file at all until it starts\n");
  set(SIG_CLT, 190); set(SIG_RPM, 0); tick(3000);
  CHECK(!exists(P(1)) && !sd_logging_is_active(), "key on, engine off: no file is made (no more empty logs)");
  set(SIG_RPM, 3000); tick(1100);
  CHECK(exists(P(1)) && rows(P(1)) >= 3 && sd_logging_is_active(), "RPM above 400: log_1.csv with a header and rows every 500 ms");
  CHECK(std::string(sd_logging_status_text()).find("log_1.csv") != std::string::npos, "status names the file");

  { std::ifstream f(P(1)); std::string h; std::getline(f, h);
    CHECK(h == "millis,time,RPM,CLT,marker", "header: millis, time, the channels, marker"); }
  CHECK(sd_logging_mark(3), "a marker while logging is accepted");
  tick(600);
  { std::ifstream f(P(1)); std::string l, last; int marked = 0; while (std::getline(f, l)) { last = l; if (l.size() > 2 && l.substr(l.size() - 2) == ",3") marked++; }
    CHECK(marked == 1, "marker 3 lands in exactly one row's marker column"); }
  CHECK(!sd_logging_mark(0) && !sd_logging_mark(-1), "marker numbers must be 1 or more");
  printf("2. the stop delay keeps one file across a short stop\n");
  set(SIG_RPM, 0); tick(5000);
  CHECK(sd_logging_is_active() && !exists(P(2)), "5 s after the engine stops it is still logging into log_1");
  CHECK(std::string(sd_logging_status_text()).find("stops in") != std::string::npos, "the status counts down to the stop");
  set(SIG_RPM, 2500); tick(1000);
  CHECK(!exists(P(2)), "the engine restarts within 10 s: same file");
  set(SIG_RPM, 0); tick(10100);
  CHECK(!sd_logging_is_active(), "10 s after it stops: logging ends");
  int r1 = rows(P(1)); tick(2000);
  CHECK(rows(P(1)) == r1, "no rows after it ended");
  set(SIG_RPM, 3000); tick(600);
  CHECK(exists(P(2)), "the next start opens a NEW file: log_2.csv");

  printf("3. the simulator: never logs, closes the file at once\n");
  int r2 = rows(P(2));
  g_simActive = true; tick(3000);
  CHECK(rows(P(2)) == r2 && !sd_logging_is_active(), "no rows while the simulator runs, even with RPM high");
  CHECK(std::string(sd_logging_status_text()).find("simulator") != std::string::npos, "status says why");
  g_simActive = false; tick(600);
  CHECK(exists(P(3)) && rows(P(2)) == r2, "after the simulator: real data goes in a NEW file (log_3), never next to fake rows");

  printf("4. key on\n");
  trig(LOG_START_KEY_ON, 0); clean(); lose(SIG_RPM); tick(1000);
  CHECK(!sd_logging_is_active(), "no ECU data: not logging");
  set(SIG_RPM, 0); tick(600);
  CHECK(sd_logging_is_active() && exists(P(4)), "ECU sends data (RPM 0, engine off): logging");
  lose(SIG_RPM); tick(100);
  CHECK(!sd_logging_is_active(), "stop delay 0: ends as soon as the ECU goes quiet");

  printf("5. moving\n");
  trig(LOG_START_MOVING, 0); set(SIG_RPM, 3000);
  set(SIG_VSS, 0); tick(1000);
  CHECK(!sd_logging_is_active(), "engine running but standing still: not logging");
  set(SIG_VSS, 1.5f); tick(500); CHECK(!sd_logging_is_active(), "1.5 mph (creeping): not yet");
  set(SIG_VSS, 15); tick(600); CHECK(sd_logging_is_active(), "15 mph: logging");
  lose(SIG_VSS); tick(100); CHECK(!sd_logging_is_active(), "no speed data: not logging");

  printf("6. a sensor level, like throttle above 90 %%\n");
  trig(LOG_START_SIGNAL, 0, SIG_TPS, true, 90);
  set(SIG_TPS, 50); tick(1000); CHECK(!sd_logging_is_active(), "throttle 50: not logging");
  set(SIG_TPS, 95); tick(600); CHECK(sd_logging_is_active(), "throttle 95: logging");
  set(SIG_TPS, 90); tick(100); CHECK(!sd_logging_is_active(), "exactly 90 is not above 90");
  trig(LOG_START_SIGNAL, 0, SIG_OILP, false, 10);
  set(SIG_OILP, 40); tick(600); CHECK(!sd_logging_is_active(), "oil pressure 40 with 'below 10': not logging");
  set(SIG_OILP, 6); tick(600); CHECK(sd_logging_is_active(), "oil pressure 6: logging (below works too)");

  printf("7. bad settings are refused and change nothing\n");
  { SdLogTrigger before; sd_logging_get_trigger(&before);
    SdLogTrigger b = before; b.mode = 9; CHECK(!sd_logging_set_trigger(&b), "unknown mode refused");
    b = before; b.stop_delay_s = 601; CHECK(!sd_logging_set_trigger(&b), "stop delay over 600 s refused");
    b = before; b.mode = LOG_START_SIGNAL; b.sig = 0; CHECK(!sd_logging_set_trigger(&b), "sensor mode with no sensor refused");
    b = before; b.mode = LOG_START_SIGNAL; b.sig = SIG_COUNT; CHECK(!sd_logging_set_trigger(&b), "sensor number out of range refused");
    b = before; b.mode = LOG_START_SIGNAL; b.level = NAN; CHECK(!sd_logging_set_trigger(&b), "no level refused");
    b = before; b.format = LOG_FORMAT_COUNT; CHECK(!sd_logging_set_trigger(&b), "unknown file format refused");
    SdLogTrigger after; sd_logging_get_trigger(&after);
    CHECK(after.mode == before.mode && after.sig == before.sig && after.stop_delay_s == before.stop_delay_s, "and the saved setting is unchanged"); }

  printf("8. the setting survives a reboot\n");
  g_fmt = LOG_FORMAT_MLG; trig(LOG_START_SIGNAL, 30, SIG_TPS, true, 85.5f);
  sd_logging_init();
  { SdLogTrigger t; sd_logging_get_trigger(&t);
    CHECK(t.mode == LOG_START_SIGNAL && t.sig == SIG_TPS && t.above && fabsf(t.level - 85.5f) < 0.01f && t.stop_delay_s == 30 && t.format == LOG_FORMAT_MLG, "all six fields come back from NVS (format too)"); }
  g_fmt = LOG_FORMAT_CSV;

  printf("8b. with the hub's GPS clock: dated file names and a time column\n");
  { trig(LOG_START_KEY_ON, 0); lose(SIG_RPM); tick(200);
    screen_clock_set(gt_epoch(2026, 10, 26, 18, 32, 5), -240);
    set(SIG_RPM, 900); tick(600);
    std::string dated = std::string(SD_MOUNT_POINT) + "/2026-10-26_14-32-0";
    bool found = false; std::string fn;
    for (int s2 = 5; s2 <= 7 && !found; s2++) { fn = dated + std::to_string(s2) + ".csv"; found = exists(fn); }
    CHECK(found, "the file is named by the local date and time: 2026-10-26_14-32-05.csv");
    std::ifstream f(fn); std::string h, r; std::getline(f, h); std::getline(f, r);
    CHECK(r.find(",2026-10-26 14:32:0") != std::string::npos, "each row has the local time after millis");
    CHECK(std::string(sd_logging_status_text()).find("2026-10-26_14-32-0") != std::string::npos, "the status names the dated file");
    lose(SIG_RPM); tick(200); remove(fn.c_str()); }
  printf("10. MegaLogViewer .mlg (read back byte by byte, as the format says, not with the writer's own code)\n");
  { g_fmt = LOG_FORMAT_MLG; trig(LOG_START_KEY_ON, 0); lose(SIG_RPM); tick(200);
    uint32_t clockAtStart = 0; int16_t off = 0; screen_clock_now(&clockAtStart, &off);
    set(SIG_RPM, 2500); set(SIG_CLT, 185.5f); tick(100);
    std::string st = sd_logging_status_text(); size_t at = st.find("Logging to ");
    std::string name = at == std::string::npos ? "" : st.substr(at + 11);
    CHECK(name.size() > 4 && name.substr(name.size() - 4) == ".mlg", "the new file is a .mlg");
    std::string fn = std::string(SD_MOUNT_POINT) + "/" + name;
    tick(1000);
    g_logIat = true;                                   // a channel ticked mid-session: only from the next file
    lose(SIG_CLT); CHECK(sd_logging_mark(7), "a marker while logging to an .mlg is accepted");
    tick(500);
    g_logIat = false; lose(SIG_RPM); tick(100);         // stop delay 0: the session ends
    CHECK(!sd_logging_is_active(), "the .mlg session ended");

    std::ifstream f(fn, std::ios::binary); std::string s((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    const unsigned char *b = (const unsigned char *)s.data();
    auto u16 = [&](size_t o) { return (unsigned)(b[o] << 8 | b[o + 1]); };
    auto u32 = [&](size_t o) { return (uint32_t)b[o] << 24 | (uint32_t)b[o + 1] << 16 | (uint32_t)b[o + 2] << 8 | b[o + 3]; };
    auto f32 = [&](size_t o) { uint32_t u = u32(o); float x; memcpy(&x, &u, 4); return x; };
    auto str = [&](size_t o, size_t n) { std::string t((const char *)b + o, n); return t.substr(0, t.find('\0')); };
    CHECK(s.size() > 24 && s.compare(0, 6, std::string("MLVLG\0", 6)) == 0, "starts with MLVLG and its end byte");
    CHECK(s.size() > 24 && u16(6) == 2, "format version 2");
    CHECK(s.size() > 24 && u32(8) >= clockAtStart && u32(8) <= clockAtStart + 5, "the start time from the hub's GPS clock (unix seconds)");
    CHECK(s.size() > 24 && u32(12) == 0, "no info section");
    unsigned nf = s.size() > 24 ? u16(22) : 0, recLen = s.size() > 24 ? u16(20) : 0; size_t data = s.size() > 24 ? u32(16) : 0;
    CHECK(nf == 4, "4 fields: Time, RPM, CLT, Marker (IAT, ticked mid-session, is not in this file)");
    CHECK(data == 24 + 89 * 4, "data begins right after the 89-byte field list");
    CHECK(recLen == 4 + 4 + 4 + 2, "row: Time u32, two f32 channels, Marker u16");
    if (nf == 4 && data == 24 + 89u * 4 && s.size() >= data) {
      size_t fd = 24;
      CHECK(b[fd] == 4 && str(fd + 1, 34) == "Time" && str(fd + 35, 10) == "s" && fabsf(f32(fd + 46) - 0.001f) < 1e-9f && f32(fd + 50) == 0 && b[fd + 54] == 3,
            "Time: U32 in ms shown as seconds (scale 0.001), 3 decimals");
      fd += 89; CHECK(b[fd] == 7 && str(fd + 1, 34) == "RPM" && str(fd + 35, 10) == "rpm" && f32(fd + 46) == 1.0f && b[fd + 54] == 0, "RPM: F32, rpm, no decimals");
      fd += 89; CHECK(b[fd] == 7 && str(fd + 1, 34) == "CLT" && str(fd + 35, 10) == "F" && b[fd + 54] == 1, "CLT: F32, F, 1 decimal");
      CHECK(str(fd + 55, 34) == "MSP-DASH", "category MSP-DASH");
      fd += 89; CHECK(b[fd] == 2 && str(fd + 1, 34) == "Marker", "Marker: U16");
      size_t rl = recLen + 5, n = (s.size() - data) / rl;
      CHECK((s.size() - data) % rl == 0, "the file is whole rows (no torn row)");
      CHECK(n >= 4, "a row every 500 ms: at least 4 rows");
      bool blocks = true, counters = true, stamps = true, sums = true, times = true, rpm = true, cltEarly = true;
      int marks = 0, lastMark = -1; bool cltNanLast = false;
      for (size_t i = 0; i < n; i++) {
        size_t r = data + i * rl;
        if (b[r] != 0) blocks = false;
        if (b[r + 1] != (unsigned char)i) counters = false;
        uint32_t t = u32(r + 4);
        if (u16(r + 2) != ((t * 100u) & 0xFFFF)) stamps = false;
        if (t != 500u * i) times = false;
        unsigned char sum = 0; for (size_t k = 0; k < recLen; k++) sum = (unsigned char)(sum + b[r + 4 + k]);
        if (b[r + 4 + recLen] != sum) sums = false;
        if (f32(r + 8) != 2500.0f) rpm = false;
        float clt = f32(r + 12); unsigned mk = u16(r + 16);
        if (mk) { marks++; lastMark = (int)mk; }
        if (i + 1 < n && clt != 185.5f) cltEarly = false;
        if (i + 1 == n) cltNanLast = std::isnan(clt);
      }
      CHECK(blocks, "every block is a data block (type 0)");
      CHECK(counters, "the rolling counter counts 0, 1, 2 ...");
      CHECK(times, "Time is 0, 500, 1000 ... ms from the file's start");
      CHECK(stamps, "each block's timestamp is that time in 10 us ticks (16 bits, wrapping)");
      CHECK(sums, "each row's check byte is the 8-bit sum of its value bytes");
      CHECK(rpm, "RPM 2500 in every row");
      CHECK(cltEarly, "CLT 185.5 while it had data");
      CHECK(cltNanLast, "CLT with no live data: NaN (not 0 or a frozen value)");
      CHECK(marks == 1 && lastMark == 7, "marker 7 in exactly one row");
    }
    remove(fn.c_str()); g_fmt = LOG_FORMAT_CSV; }

  printf("11. Log now, Manual only, and the debug log (screens 257)\n");
  { g_mounted = true; sd_logging_init(); clean(); wipe("debug_"); wipe("2026-");
    for (int i = 1; i < SIG_COUNT; i++) g_has[i] = false;
    trig(LOG_START_MANUAL, 10);
    set(SIG_RPM, 3000); tick(2000);
    CHECK(!sd_logging_is_active() && newest("", ".csv").empty(), "Manual only: the engine running starts nothing");
    CHECK(std::string(sd_logging_status_text()).find("Log now") != std::string::npos, "status says it waits for Log now");
    CHECK(sd_logging_manual(1) && sd_logging_manual_on(), "Log now on");
    tick(1100);
    { std::string f1 = newest("", ".csv"); CHECK(sd_logging_is_active() && !f1.empty() && rows(f1) >= 3, "Log now: a file, rows every 500 ms"); }
    CHECK(!sd_logging_manual(-1), "toggled off");
    tick(100);
    CHECK(!sd_logging_is_active(), "Log now off: the file ends at once (no stop delay)");
    trig(LOG_START_RUNNING, 10);
    sd_logging_manual(1); tick(600); sd_logging_manual(0); tick(600);
    CHECK(sd_logging_is_active(), "Log now off while the start condition is true: logging carries on");
    lose(SIG_RPM); tick(11000);
    CHECK(!sd_logging_is_active(), "... and stops after the stop delay as usual");
    // the debug log
    std::string dir = SD_MOUNT_POINT; uint32_t t0 = g_fake_millis;
    CHECK(sd_logging_debug(1) && sd_logging_debug_on(), "debug log on");
    set(SIG_RPM, 1234); tick(1000);
    std::string dbg = newest("debug_", ".csv");
    CHECK(!dbg.empty(), "its own file: debug_<date-time or number>.csv");
    { std::ifstream f(dbg); std::string h; std::getline(f, h);
      CHECK(h.rfind("millis,time,sim,RPM,CLT", 0) == 0, "header: millis, time, sim, then every signal");
      CHECK(h.find("GPS Lock") == std::string::npos ? h.find(",x,x") != std::string::npos : true, "every signal is a column"); }
    CHECK(rows(dbg) >= 9 && rows(dbg) <= 12, "a row every 100 ms (10 a second)");
    g_simActive = true; tick(300);
    { std::ifstream f(dbg); std::string l, last; while (std::getline(f, l)) last = l;
      CHECK(last.find(",1,1234.000") != std::string::npos, "keeps going while the simulator runs, with sim = 1"); }
    g_simActive = false;
    CHECK(!sd_logging_debug(0) && !sd_logging_debug_on(), "debug log off");
    int n = rows(dbg); tick(500);
    CHECK(rows(dbg) == n, "off: no more rows");
    g_fake_millis += 2000;   // a new second: a dated name differs
    sd_logging_debug(1); tick(1200);
    { int files = 0; if (DIR *d = opendir(SD_MOUNT_POINT)) { while (dirent *e = readdir(d)) if (std::string(e->d_name).rfind("debug_", 0) == 0) files++; closedir(d); }
      CHECK(files == 2, "on again: a new file"); }
    sd_logging_debug(0); tick(100);
    sd_logging_init();
    CHECK(!sd_logging_debug_on() && !sd_logging_manual_on() == true, "neither is saved: after a restart both are off (sd_logging_init only loads the trigger)");
    wipe("debug_"); wipe("2026-"); clean(); (void)t0; (void)dir;
    trig(LOG_START_RUNNING, 10); }

  printf("9. no SD card\n");
  g_mounted = false; sd_logging_init(); clean();
  set(SIG_TPS, 99); tick(1000);
  CHECK(!sd_logging_is_active() && !exists(P(1)), "nothing written and the logging dot stays off");
  CHECK(std::string(sd_logging_status_text()).find("No SD card") != std::string::npos, "status says there is no card");
  CHECK(!sd_logging_mark(5), "no card: a marker is refused (the screen says so)");
  CHECK(!sd_logging_manual(1) && !sd_logging_debug(1), "no card: Log now and the debug log stay off");

  clean();
  printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
