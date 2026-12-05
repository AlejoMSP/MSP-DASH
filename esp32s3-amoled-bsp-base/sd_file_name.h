// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// The SD page's download and upload take a file name from the browser. Only a plain name in the card's top folder is
// accepted, so a request cannot reach outside it ("../", "/", "\") or break the download's Content-Disposition header
// (quotes, control characters). Log files ("2026-10-26_14-32-05.mlg", "log_7.csv") always pass.
#include <stddef.h>
#include <string.h>

#define SD_FILE_NAME_MAX 64

static inline bool sd_file_name_ok(const char *name) {
  if (!name || !name[0] || name[0] == '.') return false;   // empty, ".", "..", hidden files
  size_t n = strlen(name);
  if (n > SD_FILE_NAME_MAX) return false;
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)name[i];
    if (c < 0x20 || c == 0x7F || c == '/' || c == '\\' || c == '"' || c == ':') return false;
  }
  return true;
}
