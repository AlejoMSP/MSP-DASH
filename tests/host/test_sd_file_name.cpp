// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// The SD page's download / upload accept only a plain file name in the card's top folder
// (esp32s3-amoled-bsp-base/sd_file_name.h).
// Build: g++ -std=c++17 -I../../esp32s3-amoled-bsp-base test_sd_file_name.cpp
#include "sd_file_name.h"
#include <cstdio>
#include <string>

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)

int main() {
  printf("1. the files the board makes, and ordinary uploads\n");
  CHECK(sd_file_name_ok("2026-10-26_14-32-05.mlg"), "a dated .mlg log");
  CHECK(sd_file_name_ok("log_7.csv"), "a numbered CSV log");
  CHECK(sd_file_name_ok("my tune (v2).msq"), "spaces and brackets");
  CHECK(sd_file_name_ok(std::string(SD_FILE_NAME_MAX, 'a').c_str()), "the longest name allowed");

  printf("2. anything that could leave the card's folder\n");
  CHECK(!sd_file_name_ok("../ffat/gauges.json"), "../ up a folder");
  CHECK(!sd_file_name_ok(".."), "..");
  CHECK(!sd_file_name_ok("."), ".");
  CHECK(!sd_file_name_ok("logs/../../x"), "a folder, then up");
  CHECK(!sd_file_name_ok("/etc/passwd"), "an absolute path");
  CHECK(!sd_file_name_ok("a/b.csv"), "any slash");
  CHECK(!sd_file_name_ok("..\\x"), "a backslash");
  CHECK(!sd_file_name_ok("C:x"), "a drive letter colon");

  printf("3. names that would break the download header, and empty ones\n");
  CHECK(!sd_file_name_ok("a\".csv"), "a double quote");
  CHECK(!sd_file_name_ok("a\r\nX-Evil: 1"), "a line break");
  CHECK(!sd_file_name_ok("a\x7f"), "DEL");
  CHECK(!sd_file_name_ok(""), "empty");
  CHECK(!sd_file_name_ok(nullptr), "missing");
  CHECK(!sd_file_name_ok(".hidden"), "a hidden (dot) file");
  CHECK(!sd_file_name_ok(std::string(SD_FILE_NAME_MAX + 1, 'a').c_str()), "too long");

  printf("%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
