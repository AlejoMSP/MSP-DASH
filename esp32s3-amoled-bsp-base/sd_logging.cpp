// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
/*
  sd_logging.cpp
  Logging to the SD card, as MegaLogViewer binary (.mlg) or CSV, with TunerStudio-style start conditions
  (sd_logging.h): key on, engine running, moving, or a chosen signal above / below a level.

  - Logging starts when the condition becomes true and stops once it has been false for the stop delay,
    so a short stop does not split the log.
  - Every start opens a NEW file, named by the GPS date and time (2026-10-26_14-32-05.mlg) or numbered
    (log_7.mlg; the number is kept in NVS). No empty files are left behind: a file is only made when logging
    actually starts.
  - Rows every 500 ms, with the signals ticked on the Log Channels page. The list is fixed when the file is made,
    so ticking a channel mid-session takes effect from the next file (an .mlg row has a fixed length).
  - A signal with no live data is an empty CSV field, or NaN in an .mlg (a 0.000 or a frozen value would look
    like a real reading).
  - .mlg columns: Time (s since the file started), each channel as a 32-bit float with its units, Marker.
    CSV columns: millis, time (the GPS local time), the channels, marker. Format: mlg_log.h.
  - Never logs while the simulator runs (this board's or the hub's): the current file is closed at once.
  - Uses POSIX file I/O on the ESP-IDF VFS mount (sd_storage.cpp).
*/

#include "serial_log.h"   // RT_LOG: runtime messages off unless SERIAL_STREAM
#include "sd_logging.h"
#include "sd_storage.h"
#include "gauge_config.h"
#include "simulator.h"
#include "screen_clock.h"   // the hub's GPS date/time: file names, the time column, the .mlg start time
#include "mlg_log.h"
#include <Arduino.h>
#include <Preferences.h>
#include <stdio.h>
#include <math.h>
#include <string.h>

#ifndef SD_MOUNT_POINT
#define SD_MOUNT_POINT "/sd_card" // the host tests point this at a temp folder
#endif

static Preferences s_prefs;
static bool s_prefsOpen = false;
static SdLogTrigger s_trig = { LOG_START_RUNNING, SIG_TPS, true, 90.0f, 10, LOG_FORMAT_MLG };
static char s_logPath[300] = "";
static bool s_logging = false;              // a file is open for this session
static uint32_t s_lastTrueMs = 0;           // when the start condition was last true
static uint32_t s_lastRowMs = 0;
static const uint32_t LOG_INTERVAL_MS = 500;
static volatile bool s_isLoggingActive = false;
static char s_status[96] = "Starting...";
static volatile int s_pendingMark = 0;      // marker to write in the next row (0 = none)
static volatile bool s_forced = false;       // race mode: logging on regardless of the start condition
static volatile bool s_manual = false;       // Log now: on until switched off or a reboot (never saved)
static volatile bool s_manualOff = false;    // Log now just switched off: end the file at once, no stop delay
// debug log: its own CSV, every signal + health, 100 ms rows, off at every boot
static volatile bool s_debug = false;
static bool s_dbgOpen = false;
static char s_dbgPath[300] = "";
static uint32_t s_dbgLastMs = 0;
static const uint32_t DEBUG_INTERVAL_MS = 100;
static const char *s_healthCols = "";
static SdHealthFn s_healthFn = nullptr;

// this session's file: its format and channels, fixed when it was made
static uint8_t s_fmt = LOG_FORMAT_MLG;
static uint8_t s_chans[SIG_COUNT];
static int s_nChans = 0;
static uint32_t s_startMs = 0;
static uint8_t s_mlgCounter = 0;

static bool validTrigger(const SdLogTrigger *t) {
  if (t->mode >= LOG_START_COUNT || t->stop_delay_s > LOG_STOP_DELAY_MAX || t->format >= LOG_FORMAT_COUNT) return false;
  if (t->mode == LOG_START_SIGNAL && (t->sig < 1 || t->sig >= SIG_COUNT || !isfinite(t->level))) return false;
  return true;
}

void sd_logging_init(void) {
  s_prefsOpen = s_prefs.begin("sdlog", false);
  if (s_prefsOpen) {
    SdLogTrigger t;
    t.mode = s_prefs.getUChar("tmode", LOG_START_RUNNING);
    t.sig = s_prefs.getUChar("tsig", SIG_TPS);
    t.above = s_prefs.getUChar("tabove", 1) != 0;
    t.level = s_prefs.getFloat("tlevel", 90.0f);
    t.stop_delay_s = s_prefs.getUShort("tstop", 10);
    t.format = s_prefs.getUChar("tfmt", LOG_FORMAT_MLG);
    if (validTrigger(&t)) s_trig = t;
  }
  if (!sd_storage_is_mounted()) {
    strcpy(s_status, "No SD card (not mounted) - nothing is logged");
    Serial.println("SD logging unavailable - card not mounted");
  } else {
    strcpy(s_status, "Waiting for the start condition");
    Serial.printf("SD logging ready: starts on mode %d\n", s_trig.mode);
  }
}

void sd_logging_get_trigger(SdLogTrigger *t) { *t = s_trig; }

bool sd_logging_set_trigger(const SdLogTrigger *t) {
  if (!validTrigger(t)) return false;
  s_trig = *t;
  if (s_prefsOpen) {
    s_prefs.putUChar("tmode", t->mode);
    s_prefs.putUChar("tsig", t->sig);
    s_prefs.putUChar("tabove", t->above ? 1 : 0);
    s_prefs.putFloat("tlevel", t->level);
    s_prefs.putUShort("tstop", t->stop_delay_s);
    s_prefs.putUChar("tfmt", t->format);
  }
  return true;
}

bool sd_logging_is_active(void) { return s_isLoggingActive; }
bool sd_logging_manual(int on) {
  bool want = on < 0 ? !s_manual : on != 0;
  if (!sd_storage_is_mounted()) want = false;
  if (s_manual && !want) s_manualOff = true;
  s_manual = want;
  return s_manual;
}
bool sd_logging_manual_on(void) { return s_manual; }
bool sd_logging_debug(int on) {
  bool want = on < 0 ? !s_debug : on != 0;
  if (!sd_storage_is_mounted()) want = false;
  s_debug = want;
  return s_debug;
}
bool sd_logging_debug_on(void) { return s_debug; }
void sd_logging_set_health(const char *columns, SdHealthFn fn) { s_healthCols = columns ? columns : ""; s_healthFn = fn; }
void sd_logging_force(bool on) { s_forced = on; }
bool sd_logging_mark(int n) { if (!s_logging || !sd_storage_is_mounted() || n <= 0) return false; s_pendingMark = n; return true; }
const char *sd_logging_status_text(void) { return s_status; }

// Is the start condition true right now? A signal with no live data never counts.
static bool conditionNow(void) {
  switch (s_trig.mode) {
    case LOG_START_KEY_ON:  return gauge_config_signal_has_data(SIG_RPM);   // rusEFI sends RPM (0 too) whenever it is powered
    case LOG_START_RUNNING: return gauge_config_signal_has_data(SIG_RPM) && gauge_config_signal_value(SIG_RPM) > LOG_RUNNING_RPM;
    case LOG_START_MOVING:  return gauge_config_signal_has_data(SIG_VSS) && gauge_config_signal_value(SIG_VSS) > LOG_MOVING_MPH;
    case LOG_START_MANUAL:  return false;   // only Log now
    case LOG_START_SIGNAL: {
      SignalId s = (SignalId)s_trig.sig;
      if (!gauge_config_signal_has_data(s)) return false;
      float v = gauge_config_signal_value(s);
      return s_trig.above ? v > s_trig.level : v < s_trig.level;
    }
  }
  return false;
}

// Units and decimals for MegaLogViewer's channel list (the CSV header has names only).
static const char *mlgUnits(int sig, int8_t *digits) {
  *digits = 1;
  switch (sig) {
    case SIG_RPM: *digits = 0; return "rpm";
    case SIG_CLT: case SIG_OILT: case SIG_IAT: case SIG_AMBT: return "F";
    case SIG_EGT: *digits = 0; return "F";
    case SIG_MAP: case SIG_OILP: case SIG_FUELP: return "psi";
    case SIG_AFR: *digits = 2; return "AFR";
    case SIG_FLEX: case SIG_TPS: case SIG_HUM: case SIG_FUEL: return "%";
    case SIG_BATTV: *digits = 2; return "V";
    case SIG_VSS: case SIG_GPS_SPD: return "mph";
    case SIG_GPS_SATS: *digits = 0; return "";
    case SIG_GPS_FIX: *digits = 0; return "";
    case SIG_CLOCK: *digits = 0; return "min";
    case SIG_GLAT: case SIG_GLONG: case SIG_GVERT: *digits = 2; return "g";
    case SIG_YAW: return "deg/s";
    case SIG_GEAR: *digits = 0; return "";
  }
  if (sig >= SIG_FIRST_FLAG && sig < SIG_FIRST_FLAG + SIG_FLAG_COUNT) *digits = 0;   // on/off flags: 0 or 1
  else *digits = 2;                                                                   // custom slots
  return "";
}

// Bytes of values in one .mlg row: Time u32, each channel f32, Marker u16
static uint16_t mlgRowLen(void) { return (uint16_t)(4 + 4 * s_nChans + 2); }

static const char *fileName(void) { const char *p = strrchr(s_logPath, '/'); return p ? p + 1 : s_logPath; }

// Writes the .mlg header and field list. Returns false if the card did not take all of it.
static bool writeMlgHeader(FILE *f) {
  uint32_t utc = 0; int16_t off = 0;
  if (!screen_clock_now(&utc, &off)) utc = 0;                    // MegaLogViewer shows the start time when it is known
  uint8_t b[MLG_FIELD_SIZE];
  mlg_header(b, utc, (uint16_t)(s_nChans + 2), mlgRowLen());     // fields: Time, the channels, Marker
  bool ok = fwrite(b, 1, MLG_HEADER_SIZE, f) == MLG_HEADER_SIZE;
  mlg_field(b, MLG_U32, "Time", "s", 0.001f, 0.0f, 3, "MSP-DASH");   // ms since the file started
  ok = ok && fwrite(b, 1, MLG_FIELD_SIZE, f) == MLG_FIELD_SIZE;
  for (int i = 0; i < s_nChans; i++) {
    int8_t dg; const char *u = mlgUnits(s_chans[i], &dg);
    mlg_field(b, MLG_F32, gauge_config_signal_name((SignalId)s_chans[i]), u, 1.0f, 0.0f, dg, "MSP-DASH");
    ok = ok && fwrite(b, 1, MLG_FIELD_SIZE, f) == MLG_FIELD_SIZE;
  }
  mlg_field(b, MLG_U16, "Marker", "", 1.0f, 0.0f, 0, "MSP-DASH");     // hub: press both buttons to put a number here
  ok = ok && fwrite(b, 1, MLG_FIELD_SIZE, f) == MLG_FIELD_SIZE;
  return ok;
}

static bool startSession(void) {
  s_fmt = s_trig.format;
  const char *ext = s_fmt == LOG_FORMAT_MLG ? "mlg" : "csv";
  // Named by the date and time when the hub's GPS has given it ("2026-10-26_14-32-05.mlg"), else numbered (log_7.mlg).
  char stamp[24];
  if (screen_clock_text(1, stamp, sizeof stamp)) snprintf(s_logPath, sizeof(s_logPath), "%s/%s.%s", SD_MOUNT_POINT, stamp, ext);
  else {
    int n = (s_prefsOpen ? s_prefs.getInt("session", 0) : 0) + 1;
    if (s_prefsOpen) s_prefs.putInt("session", n);
    snprintf(s_logPath, sizeof(s_logPath), "%s/log_%d.%s", SD_MOUNT_POINT, n, ext);
  }
  s_nChans = 0;
  for (int sig = 1; sig < SIG_COUNT; sig++) if (gauge_config_is_log_enabled((SignalId)sig)) s_chans[s_nChans++] = (uint8_t)sig;

  FILE *f = fopen(s_logPath, "wb");   // "b" changes nothing for CSV on the ESP-IDF VFS (or POSIX)
  if (!f) {
    snprintf(s_status, sizeof(s_status), "Could not create %s on the SD card", fileName());
    RT_LOG("%s\n", s_status);
    return false;
  }
  bool ok = true;
  if (s_fmt == LOG_FORMAT_MLG) ok = writeMlgHeader(f);
  else {
    fprintf(f, "millis,time");
    for (int i = 0; i < s_nChans; i++) fprintf(f, ",%s", gauge_config_signal_name((SignalId)s_chans[i]));
    fprintf(f, ",marker\n");   // hub: press both buttons to put a number here
  }
  fclose(f);
  if (!ok) {
    remove(s_logPath);
    snprintf(s_status, sizeof(s_status), "Could not write the log header (SD card full?)");
    RT_LOG("%s\n", s_status);
    return false;
  }
  s_logging = true;
  s_mlgCounter = 0;
  s_startMs = millis();
  s_lastRowMs = s_startMs - LOG_INTERVAL_MS;   // first row right away
  RT_LOG("SD logging started: %s\n", s_logPath);
  return true;
}

static void endSession(const char *why) {
  if (!s_logging) return;
  s_logging = false;
  RT_LOG("SD logging stopped (%s): %s\n", why, s_logPath);
}

static void writeMlgRow(FILE *f, uint32_t now, int mark) {
  uint8_t v[4 + 4 * SIG_COUNT + 2], rec[sizeof v + MLG_RECORD_EXTRA];
  uint32_t t = now - s_startMs;
  mlg_be32(v, t);
  for (int i = 0; i < s_nChans; i++) {
    SignalId s = (SignalId)s_chans[i];
    mlg_bef32(v + 4 + 4 * i, gauge_config_signal_has_data(s) ? gauge_config_signal_value(s) : NAN);
  }
  mlg_be16(v + 4 + 4 * s_nChans, (uint16_t)(mark > 0 && mark <= 65535 ? mark : 0));
  size_t n = mlg_record(rec, s_mlgCounter++, (uint16_t)(t * 100u), v, mlgRowLen());
  fwrite(rec, 1, n, f);
}

static void writeCsvRow(FILE *f, uint32_t now, int mark) {
  char when[24]; screen_clock_text(0, when, sizeof when);   // "" while the time is not known
  fprintf(f, "%lu,%s", (unsigned long)now, when);
  for (int i = 0; i < s_nChans; i++) {
    SignalId s = (SignalId)s_chans[i];
    if (gauge_config_signal_has_data(s)) fprintf(f, ",%.3f", gauge_config_signal_value(s));
    else fprintf(f, ",");
  }
  if (mark) fprintf(f, ",%d\n", mark); else fprintf(f, ",\n");
}

// ---- the debug log ----
static void debugStep(uint32_t now) {
  if (!s_debug) { if (s_dbgOpen) { s_dbgOpen = false; RT_LOG("Debug log stopped: %s\n", s_dbgPath); } return; }
  if (!s_dbgOpen) {
    char stamp[24];
    if (screen_clock_text(1, stamp, sizeof stamp)) snprintf(s_dbgPath, sizeof s_dbgPath, "%s/debug_%s.csv", SD_MOUNT_POINT, stamp);
    else {
      int n = (s_prefsOpen ? s_prefs.getInt("dsession", 0) : 0) + 1;
      if (s_prefsOpen) s_prefs.putInt("dsession", n);
      snprintf(s_dbgPath, sizeof s_dbgPath, "%s/debug_%d.csv", SD_MOUNT_POINT, n);
    }
    FILE *f = fopen(s_dbgPath, "wb");
    if (!f) { s_debug = false; RT_LOG("Could not create the debug log\n"); return; }
    fprintf(f, "millis,time,sim");
    for (int sig = 1; sig < SIG_COUNT; sig++) fprintf(f, ",%s", gauge_config_signal_name((SignalId)sig));
    if (s_healthCols[0]) fprintf(f, ",%s", s_healthCols);
    fprintf(f, "\n");
    fclose(f);
    s_dbgOpen = true; s_dbgLastMs = now - DEBUG_INTERVAL_MS;
    RT_LOG("Debug log started: %s\n", s_dbgPath);
  }
  if (now - s_dbgLastMs < DEBUG_INTERVAL_MS) return;
  s_dbgLastMs = now;
  FILE *f = fopen(s_dbgPath, "ab");
  if (!f) return;
  char when[24]; screen_clock_text(0, when, sizeof when);
  fprintf(f, "%lu,%s,%d", (unsigned long)now, when, sim_is_active() ? 1 : 0);
  for (int sig = 1; sig < SIG_COUNT; sig++) {
    if (gauge_config_signal_has_data((SignalId)sig)) fprintf(f, ",%.3f", gauge_config_signal_value((SignalId)sig));
    else fprintf(f, ",");
  }
  if (s_healthFn) { char h[200] = ""; s_healthFn(h, sizeof h); fputs(h, f); }
  fputc('\n', f);
  fclose(f);
}

static const char *dbgName(void) { const char *p = strrchr(s_dbgPath, '/'); return p ? p + 1 : s_dbgPath; }

void sd_logging_loop(void) {
  if (!sd_storage_is_mounted()) { s_logging = false; s_isLoggingActive = false; s_debug = false; s_dbgOpen = false; s_manual = false; return; }   // card gone: the session ends
  uint32_t now = millis();
  debugStep(now);

  // The simulator feeds fake values: never write those to a log.
  if (sim_is_active()) {
    endSession("simulator running");
    s_isLoggingActive = false;
    strcpy(s_status, "Paused: the simulator is running");
    return;
  }

  bool auto_ = conditionNow();
  bool cond = s_forced || s_manual || auto_;
  if (s_manualOff) {   // Log now switched off: this file ends now (unless the start condition itself is true)
    s_manualOff = false;
    if (!cond) { endSession("Log now off"); s_lastTrueMs = 0; }
  }
  if (cond) s_lastTrueMs = now;
  if (cond && !s_logging && !startSession()) { s_isLoggingActive = false; return; }
  if (!cond && s_logging && now - s_lastTrueMs >= (uint32_t)s_trig.stop_delay_s * 1000u) endSession("start condition ended");

  s_isLoggingActive = s_logging;
  if (!s_logging) {
    if (s_debug && s_dbgOpen) snprintf(s_status, sizeof(s_status), "Debug log: %s", dbgName());
    else strcpy(s_status, s_trig.mode == LOG_START_MANUAL ? "Off: starts only with Log now" : "Waiting for the start condition");
    return;
  }
  if (cond) snprintf(s_status, sizeof(s_status), "Logging to %s%s%s", fileName(), s_manual && !auto_ && !s_forced ? " (Log now)" : "", s_debug ? " + debug log" : "");
  else snprintf(s_status, sizeof(s_status), "Logging to %s, stops in %u s", fileName(),
                (unsigned)((s_trig.stop_delay_s * 1000u - (now - s_lastTrueMs) + 999u) / 1000u));

  if (now - s_lastRowMs < LOG_INTERVAL_MS) return;
  s_lastRowMs = now;
  FILE *f = fopen(s_logPath, "ab");
  if (!f) return;
  int mark = s_pendingMark; s_pendingMark = 0;
  if (s_fmt == LOG_FORMAT_MLG) writeMlgRow(f, now, mark); else writeCsvRow(f, now, mark);
  fclose(f);
}
