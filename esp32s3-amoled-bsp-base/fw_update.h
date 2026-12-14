// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// fw_update.h - updates from the latest GitHub Release, on the home network only.
//   Checking: reads the release's manifest.json once FW_CHECK_FIRST_MS after the home network is joined, then once a
//   day (and when asked). Only reads: nothing is downloaded or installed by itself.
//   Installing: only when someone clicks Install (the hub's Firmware page or the board's own Update page). Reads the
//   manifest again, downloads this board's file over HTTPS (GitHub's certificate checked, fw_roots.h), writes it to
//   the spare app slot while checking its size and sha256 against the manifest, and restarts only when both match.
//   Anything wrong leaves the running firmware as it is.
// Include in ONE source file of a sketch (it keeps its state in statics). The caller checks the update password and
// the OTA guard (ota_guard.h) before fw_update_install().
#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <SHA2Builder.h>
#include <Update.h>
#include <esp_heap_caps.h>
#include "fw_release.h"
#include "fw_roots.h"

typedef struct { const char *firmware, *board; FwPick pick; int have; } FwWant;   // a file to look for in the manifest

static FwWant *s_fwWant = nullptr;
static int s_fwWantN = 0, s_fwSelf = 0, s_fwBuild = 0;
static volatile bool s_fwBusy = false;      // a check or an install is running
static volatile bool s_fwInstalling = false;
static volatile int s_fwPct = -1;           // install progress, -1 when none
static volatile bool s_fwCheckNow = false;
static char s_fwMsg[112] = "";
static uint32_t s_fwOnlineMs = 0, s_fwCheckedMs = 0;
static bool s_fwChecked = false, s_fwCheckOk = false;

static void fw_msg(const char *m) { strncpy(s_fwMsg, m, sizeof s_fwMsg - 1); s_fwMsg[sizeof s_fwMsg - 1] = 0; Serial.printf("Release: %s\n", s_fwMsg); }
static unsigned fw_free_kb() { return (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024); }

static bool fw_begin(HTTPClient &h, NetworkClientSecure &c, const char *url) {
  c.setCACert(FW_ROOTS);
  c.setTimeout(15);
  h.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);   // github.com sends the file from another host
  h.setTimeout(15000);
  h.setUserAgent("MSP-DASH");
  return h.begin(c, url);
}
// Read the manifest and fill every FwWant. true when it was read.
static bool fw_read_manifest() {
  { IPAddress ip; bool ok = WiFi.hostByName("github.com", ip); Serial.printf("Release: DNS github.com -> %s\n", ok ? ip.toString().c_str() : "failed"); }
  NetworkClientSecure c; HTTPClient h;
  if (!fw_begin(h, c, FW_MANIFEST_URL)) { fw_msg("Could not start the check"); return false; }
  int code = h.GET();
  if (code != 200) {
    char m[96];
    if (code == 404) snprintf(m, sizeof m, "No release on GitHub yet");
    else if (code < 0) snprintf(m, sizeof m, "Could not reach GitHub (%s; %u KB free)", HTTPClient::errorToString(code).c_str(), fw_free_kb());
    else snprintf(m, sizeof m, "GitHub answered %d", code);
    fw_msg(m); h.end(); return false;
  }
  int len = h.getSize();
  if (len > FW_MANIFEST_MAX) { fw_msg("Release list too big"); h.end(); return false; }
  String body = h.getString();
  h.end();
  if (!body.length() || body.length() > FW_MANIFEST_MAX) { fw_msg("Release list empty"); return false; }
  for (int i = 0; i < s_fwWantN; i++)
    s_fwWant[i].have = fw_manifest_pick(body.c_str(), body.length(), s_fwWant[i].firmware, s_fwWant[i].board, &s_fwWant[i].pick);
  return true;
}
static void fw_do_check() {
  s_fwCheckOk = fw_read_manifest();
  s_fwChecked = true; s_fwCheckedMs = millis();
  if (s_fwCheckOk) {
    const FwWant &me = s_fwWant[s_fwSelf];
    char m[96];
    if (!me.have) snprintf(m, sizeof m, "The latest release has no file for this board");
    else if (fw_is_newer(me.pick.build, s_fwBuild)) snprintf(m, sizeof m, "Build %d is out (release %s)", me.pick.build, me.pick.tag);
    else snprintf(m, sizeof m, "Up to date (latest release %s, build %d)", me.pick.tag, me.pick.build);
    fw_msg(m);
  }
}
static void fw_do_install() {
  char m[112];
  s_fwPct = 0;
  if (!fw_read_manifest()) goto fail;
  {
    const FwWant &me = s_fwWant[s_fwSelf];
    s_fwChecked = true; s_fwCheckOk = true; s_fwCheckedMs = millis();
    if (!me.have) { fw_msg("The latest release has no file for this board"); goto fail; }
    if (!fw_is_newer(me.pick.build, s_fwBuild)) { snprintf(m, sizeof m, "Already up to date (build %d)", s_fwBuild); fw_msg(m); goto fail; }
    char url[192];
    if (!fw_file_url(&me.pick, url, sizeof url)) { fw_msg("Bad file name in the release"); goto fail; }
    snprintf(m, sizeof m, "Downloading build %d...", me.pick.build); fw_msg(m);
    NetworkClientSecure c; HTTPClient h;
    if (!fw_begin(h, c, url)) { fw_msg("Could not start the download"); goto fail; }
    int code = h.GET();
    if (code != 200) { snprintf(m, sizeof m, "Download failed: GitHub answered %d", code); fw_msg(m); h.end(); goto fail; }
    int len = h.getSize();
    if (len > 0 && (uint32_t)len != me.pick.size) { fw_msg("Download is not the size the release lists: not installed"); h.end(); goto fail; }
    if (!Update.begin(me.pick.size)) { snprintf(m, sizeof m, "Could not start the update: %s", Update.errorString()); fw_msg(m); h.end(); goto fail; }
    SHA256Builder sha; sha.begin();
    NetworkClient *s = h.getStreamPtr();
    static uint8_t buf[2048];
    uint32_t got = 0, last = millis();
    bool ok = true;
    while (got < me.pick.size) {
      size_t av = s->available();
      if (!av) {
        if (millis() - last > 20000) { fw_msg("Download stopped: not installed"); ok = false; break; }
        delay(5); continue;
      }
      size_t want = av; if (want > sizeof buf) want = sizeof buf; if (want > me.pick.size - got) want = me.pick.size - got;
      int n = s->readBytes(buf, want);
      if (n <= 0) continue;
      if (Update.write(buf, n) != (size_t)n) { snprintf(m, sizeof m, "Write failed: %s", Update.errorString()); fw_msg(m); ok = false; break; }
      sha.add(buf, n);
      got += n; last = millis();
      s_fwPct = (int)((uint64_t)got * 100 / me.pick.size);
    }
    h.end();
    if (!ok) { Update.abort(); goto fail; }
    sha.calculate();
    String hex = sha.toString();
    if (!fw_hex_eq(hex.c_str(), me.pick.sha256)) { Update.abort(); fw_msg("Checksum does not match the release: not installed"); goto fail; }
    if (!Update.end()) { snprintf(m, sizeof m, "Update not accepted: %s", Update.errorString()); fw_msg(m); goto fail; }
    snprintf(m, sizeof m, "Build %d installed: restarting", me.pick.build); fw_msg(m);
    s_fwPct = 100;
    delay(1500);
    ESP.restart();
  }
fail:
  s_fwPct = -1; s_fwInstalling = false;
}
// One worker, made at start-up while memory is free (screens 254 / hub 83: making it at check time could fail with
// "Out of memory"). It sleeps until a check or an install is asked for. The secure connection keeps its buffers on
// the heap, so 10 KB of stack is plenty.
#define FW_JOB_CHECK 1
#define FW_JOB_INSTALL 2
static TaskHandle_t s_fwTask = nullptr;
static volatile int s_fwJob = 0;
static void fw_worker(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    int job = s_fwJob; s_fwJob = 0;
    if (job == FW_JOB_CHECK) fw_do_check();
    else if (job == FW_JOB_INSTALL) fw_do_install();
    s_fwBusy = false;
  }
}
// list: the files this board shows (its own at index self; the hub also lists the screens'); build: its own build
static void fw_update_setup(FwWant *list, int n, int self, int build) {
  s_fwWant = list; s_fwWantN = n; s_fwSelf = self; s_fwBuild = build;
  if (!s_fwTask && xTaskCreatePinnedToCore(fw_worker, "fwupd", 10240, nullptr, 1, &s_fwTask, 0) != pdPASS) {
    s_fwTask = nullptr;
    char m[64]; snprintf(m, sizeof m, "Updates off: no memory for the worker (%u KB free)", fw_free_kb()); fw_msg(m);
  }
}
static bool fw_start(int job) {
  if (!s_fwTask) { s_fwInstalling = false; return false; }
  s_fwBusy = true; s_fwJob = job;
  xTaskNotifyGive(s_fwTask);
  return true;
}
// Call from loop(). online: joined to the home network (never true in the car).
static void fw_update_loop(bool online) {
  uint32_t now = millis();
  if (!online) { s_fwOnlineMs = 0; s_fwCheckNow = false; return; }
  if (!s_fwOnlineMs) s_fwOnlineMs = now ? now : 1;
  if (s_fwBusy || !s_fwWantN) return;
  bool due = s_fwCheckNow;   // only when asked (the "Check now" button) - the automatic check kept failing on networks with no real path to GitHub
  if (due) {
    s_fwCheckNow = false;
    if (!s_fwTask) { s_fwChecked = true; s_fwCheckedMs = now; return; }   // the message at start-up says why
    fw_msg("Checking GitHub for a new release..."); fw_start(FW_JOB_CHECK);
  }
}
static void fw_update_check_now() { s_fwCheckNow = true; }
// Start an install. NULL when it started, otherwise why not.
static const char *fw_update_install(bool online) {
  if (!online) return "Not on the home network: updates from GitHub need the internet";
  if (s_fwBusy) return s_fwInstalling ? "Already installing" : "Busy checking: try again in a few seconds";
  s_fwInstalling = true;
  fw_msg("Starting the update...");
  return fw_start(FW_JOB_INSTALL) ? nullptr : "Updates are off on this board (no memory for them at start-up)";
}
static String fw_json_esc(const char *s) { String o; for (; *s; s++) { if (*s == '"' || *s == '\\') o += '\\'; if ((unsigned char)*s >= 32) o += *s; } return o; }
// {"build":<own>,"checked":<s ago or -1>,"ok":..,"busy":..,"installing":..,"pct":..,"msg":"..","latest":{"<firmware>":{"build":..,"tag":".."}}}
static String fw_update_json() {
  String j = "{\"build\":" + String(s_fwBuild) + ",\"board\":\"" + String(s_fwWantN ? s_fwWant[s_fwSelf].board : "") + "\",\"checked\":" + String(s_fwChecked ? (long)((millis() - s_fwCheckedMs) / 1000) : -1L);
  j += ",\"ok\":"; j += s_fwCheckOk ? "true" : "false";
  j += ",\"busy\":"; j += s_fwBusy ? "true" : "false";
  j += ",\"installing\":"; j += s_fwInstalling ? "true" : "false";
  j += ",\"pct\":" + String((int)s_fwPct) + ",\"msg\":\"" + fw_json_esc(s_fwMsg) + "\",\"latest\":{";
  bool first = true;
  for (int i = 0; i < s_fwWantN; i++) {
    if (!s_fwWant[i].have) continue;
    if (!first) j += ","; first = false;
    j += "\""; j += s_fwWant[i].firmware; j += "\":{\"build\":" + String(s_fwWant[i].pick.build) + ",\"tag\":\""; j += s_fwWant[i].pick.tag; j += "\"}";
  }
  return j + "}}";
}
