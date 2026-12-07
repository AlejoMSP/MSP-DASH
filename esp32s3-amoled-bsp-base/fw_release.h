// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// fw_release.h - the latest GitHub Release: read its manifest.json (written by tools/release-build.sh) and pick this
// board's file. Pure C: host-tested (tests/host/test_fw_release.cpp). The hub and the screens use it (the hub gets a
// copy at build time, esp32-input/shared_files.txt). The download itself is in fw_update.h.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FW_REPO "AlejoMSP/MSP-DASH"
#define FW_MANIFEST_URL "https://github.com/" FW_REPO "/releases/latest/download/manifest.json"
#define FW_MANIFEST_MAX 16384                   // a real one is about 2 KB
#define FW_CHECK_FIRST_MS 30000UL                // first check this long after joining the home network
#define FW_CHECK_EVERY_MS (24UL * 3600UL * 1000UL)

typedef struct { char tag[32]; char file[64]; int build; uint32_t size; char sha256[65]; } FwPick;

// the first "needle" in [p, end), or NULL
static inline const char *fw_find(const char *p, const char *end, const char *needle) {
  size_t n = strlen(needle);
  for (; p && p + n <= end; p++) if (!memcmp(p, needle, n)) return p;
  return NULL;
}
// the text after "key": (spaces skipped), or NULL
static inline const char *fw_value(const char *p, const char *end, const char *key) {
  char k[40]; snprintf(k, sizeof k, "\"%s\"", key);
  const char *v = fw_find(p, end, k);
  if (!v) return NULL;
  v += strlen(k);
  while (v < end && (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n')) v++;
  if (v >= end || *v != ':') return NULL;
  v++;
  while (v < end && (*v == ' ' || *v == '\t' || *v == '\r' || *v == '\n')) v++;
  return v < end ? v : NULL;
}
// a string value (no escapes: the manifest has none) into out; 1 when found and it fits
static inline int fw_json_str(const char *p, const char *end, const char *key, char *out, size_t cap) {
  const char *v = fw_value(p, end, key);
  if (!v || *v != '"') return 0;
  v++;
  size_t n = 0;
  for (; v < end && *v != '"'; v++) { if (*v == '\\' || n + 1 >= cap) return 0; out[n++] = *v; }
  if (v >= end) return 0;
  out[n] = 0;
  return 1;
}
static inline int fw_json_num(const char *p, const char *end, const char *key, long *out) {
  const char *v = fw_value(p, end, key);
  if (!v || *v < '0' || *v > '9') return 0;
  long x = 0;
  for (; v < end && *v >= '0' && *v <= '9'; v++) { x = x * 10 + (*v - '0'); if (x > 100000000L) return 0; }
  *out = x;
  return 1;
}
// letters, digits, dot, dash, underscore only: safe in a URL path
static inline int fw_safe_name(const char *s) {
  if (!s[0]) return 0;
  for (; *s; s++) {
    char c = *s;
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) return 0;
  }
  return 1;
}
static inline int fw_is_hex64(const char *s) {
  int n = 0;
  for (; s[n]; n++) { char c = s[n]; if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return 0; }
  return n == 64;
}
static inline int fw_hex_eq(const char *a, const char *b) {
  if (!fw_is_hex64(a) || !fw_is_hex64(b)) return 0;
  for (int i = 0; i < 64; i++) { char x = a[i] | 0x20, y = b[i] | 0x20; if (x != y) return 0; }
  return 1;
}

// This board's update file (kind "ota") in the manifest: 1 and *out filled, or 0 when the manifest has none for this
// firmware and board (the board name is the safety check: a screen never takes the hub's file and so on).
static inline int fw_manifest_pick(const char *json, size_t len, const char *firmware, const char *board, FwPick *out) {
  const char *end = json + len;
  char tag[sizeof out->tag];
  const char *files = fw_find(json, end, "\"files\"");
  if (!files || !fw_json_str(json, files, "tag", tag, sizeof tag) || !fw_safe_name(tag)) return 0;
  const char *p = fw_find(files, end, "[");
  while (p && (p = fw_find(p, end, "{")) != NULL) {
    const char *q = fw_find(p, end, "}");
    if (!q) return 0;
    char fwn[24], brd[64], kind[8], file[sizeof out->file], sha[sizeof out->sha256 + 1];
    long build = 0, size = 0;
    if (fw_json_str(p, q, "firmware", fwn, sizeof fwn) && !strcmp(fwn, firmware) &&
        fw_json_str(p, q, "board", brd, sizeof brd) && !strcmp(brd, board) &&
        fw_json_str(p, q, "kind", kind, sizeof kind) && !strcmp(kind, "ota") &&
        fw_json_str(p, q, "file", file, sizeof file) && fw_safe_name(file) &&
        fw_json_str(p, q, "sha256", sha, sizeof sha) && fw_is_hex64(sha) &&
        fw_json_num(p, q, "build", &build) && build > 0 &&
        fw_json_num(p, q, "size", &size) && size > 0) {
      memset(out, 0, sizeof *out);
      strcpy(out->tag, tag); strcpy(out->file, file); strcpy(out->sha256, sha);
      out->build = (int)build; out->size = (uint32_t)size;
      return 1;
    }
    p = q + 1;
  }
  return 0;
}
// where the file is: https://github.com/<repo>/releases/download/<tag>/<file>
static inline int fw_file_url(const FwPick *p, char *out, size_t cap) {
  int n = snprintf(out, cap, "https://github.com/" FW_REPO "/releases/download/%s/%s", p->tag, p->file);
  return n > 0 && (size_t)n < cap;
}
// Offer it? Only a newer build: an older release never replaces a newer one built on the PC.
static inline int fw_is_newer(int latest, int mine) { return latest > mine; }

// Board names, as in manifest.json (tools/release-build.sh reads them from here)
#define FW_BOARD_HUB "esp32-devkitc"
#define FW_BOARD_SCREENS_143 "waveshare-esp32-s3-touch-amoled-1.43"   // the screens' own name: BOARD_FW_NAME in board_*.h
#define FW_BOARD_SCREENS_175 "waveshare-esp32-s3-touch-amoled-1.75"
#define FW_BOARD_SCREENS FW_BOARD_SCREENS_143                          // the hub lists this one
