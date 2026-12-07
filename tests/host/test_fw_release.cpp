// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Reading a release's manifest.json and picking this board's file (esp32s3-amoled-bsp-base/fw_release.h).
// Build: g++ -std=c++17 -I../../esp32s3-amoled-bsp-base test_fw_release.cpp
#include "fw_release.h"
#include <stdio.h>
#include <string>
static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) pass++; else { fail++; printf("  FAIL: %s (line %d)\n", m, __LINE__); } } while (0)
static const char *SHA_A = "c2e8040540d7bd9ce82f6d25c375739642ccedf2ea2867b0add84f77e5cb7c14";
static const char *SHA_B = "90f7f96f714858bde16ff083c3ac17814eb9e05f7d6d91a01566dadf9935c028";
// the same shape tools/release-build.sh writes
static std::string manifest(const char *tag = "v1.0.0") {
  std::string m = std::string("{\"tag\":\"") + tag + "\",\"date\":\"2026-12-07T00:14:36Z\",\"commit\":\"fbdd71a\",\"files\":[\n";
  m += std::string("{\"file\":\"screens-waveshare-amoled-1.43.bin\",\"kind\":\"ota\",\"firmware\":\"screens\",\"board\":\"" FW_BOARD_SCREENS "\",\"build\":251,\"size\":2064560,\"sha256\":\"") + SHA_A + "\"},\n";
  m += std::string("{\"file\":\"screens-waveshare-amoled-1.43-full.bin\",\"kind\":\"full\",\"firmware\":\"screens\",\"board\":\"" FW_BOARD_SCREENS "\",\"build\":251,\"size\":2134016,\"sha256\":\"") + SHA_B + "\"},\n";
  m += std::string("{\"file\":\"hub-esp32-devkitc.bin\",\"kind\":\"ota\",\"firmware\":\"hub\",\"board\":\"esp32-devkitc\",\"build\":81,\"size\":1382368,\"sha256\":\"") + SHA_B + "\"},\n";
  m += std::string("{\"file\":\"aircore-esp32-devkitc.bin\",\"kind\":\"ota\",\"firmware\":\"aircore\",\"board\":\"esp32-devkitc\",\"build\":14,\"size\":930416,\"sha256\":\"") + SHA_A + "\"}\n]}\n";
  return m;
}
int main() {
  FwPick p;
  std::string m = manifest();
  CHECK(fw_manifest_pick(m.data(), m.size(), "screens", FW_BOARD_SCREENS, &p), "screens: found");
  CHECK(!strcmp(p.file, "screens-waveshare-amoled-1.43.bin") && p.build == 251 && p.size == 2064560 && !strcmp(p.sha256, SHA_A) && !strcmp(p.tag, "v1.0.0"),
        "screens: the WiFi update file (not the -full one), build, size, sha256, tag");
  CHECK(fw_manifest_pick(m.data(), m.size(), "hub", FW_BOARD_HUB, &p) && !strcmp(p.file, "hub-esp32-devkitc.bin") && p.build == 81, "hub: its own file");
  CHECK(fw_manifest_pick(m.data(), m.size(), "aircore", "esp32-devkitc", &p) && p.build == 14, "same board name, other firmware: the right one");
  CHECK(!fw_manifest_pick(m.data(), m.size(), "hub", FW_BOARD_SCREENS, &p), "the hub's firmware for a screen board: none");
  CHECK(!fw_manifest_pick(m.data(), m.size(), "screens", "waveshare-esp32-s3-touch-amoled-1.75", &p), "a board the release does not have: none");
  // a broken or hostile manifest gives nothing
  std::string bad = manifest("../x");
  CHECK(!fw_manifest_pick(bad.data(), bad.size(), "hub", FW_BOARD_HUB, &p), "a tag with a slash: refused");
  std::string m2 = m; m2.replace(m2.find("hub-esp32-devkitc.bin"), 21, "../../evil/hub-xx.bin");
  CHECK(!fw_manifest_pick(m2.data(), m2.size(), "hub", FW_BOARD_HUB, &p), "a file name with a path: refused");
  std::string m3 = m; m3.replace(m3.find(SHA_B, m3.find("\"hub\"")), 4, "zzzz");
  CHECK(!fw_manifest_pick(m3.data(), m3.size(), "hub", FW_BOARD_HUB, &p), "a sha256 that is not hex: refused");
  std::string m4 = m; m4.replace(m4.find("\"build\":81"), 10, "\"build\":-1");
  CHECK(!fw_manifest_pick(m4.data(), m4.size(), "hub", FW_BOARD_HUB, &p), "a negative build: refused");
  CHECK(!fw_manifest_pick(m.data(), m.size() / 3, "hub", FW_BOARD_HUB, &p), "cut short: nothing");
  CHECK(!fw_manifest_pick("", 0, "hub", FW_BOARD_HUB, &p) && !fw_manifest_pick("<html>Not Found</html>", 22, "hub", FW_BOARD_HUB, &p), "empty or an error page: nothing");
  // spaces and line breaks as a pretty-printed manifest would have them
  std::string pretty = "{\n  \"tag\" : \"v2.0.1\",\n  \"files\" : [\n    {\n      \"file\" : \"hub-esp32-devkitc.bin\",\n      \"kind\" : \"ota\",\n      \"firmware\" : \"hub\",\n"
                       "      \"board\" : \"esp32-devkitc\",\n      \"build\" : 90,\n      \"size\" : 100,\n      \"sha256\" : \"" + std::string(SHA_A) + "\"\n    }\n  ]\n}\n";
  CHECK(fw_manifest_pick(pretty.data(), pretty.size(), "hub", FW_BOARD_HUB, &p) && p.build == 90 && !strcmp(p.tag, "v2.0.1"), "pretty-printed: still read");
  char url[192];
  fw_manifest_pick(m.data(), m.size(), "hub", FW_BOARD_HUB, &p);
  CHECK(fw_file_url(&p, url, sizeof url) && !strcmp(url, "https://github.com/AlejoMSP/MSP-DASH/releases/download/v1.0.0/hub-esp32-devkitc.bin"), "download URL");
  CHECK(!fw_file_url(&p, url, 20), "a URL that does not fit: refused");
  CHECK(fw_is_newer(82, 81) && !fw_is_newer(81, 81) && !fw_is_newer(80, 81), "only a newer build is offered");
  std::string up = SHA_A; for (auto &c : up) c = (char)toupper(c);
  CHECK(fw_hex_eq(SHA_A, up.c_str()) && !fw_hex_eq(SHA_A, SHA_B) && !fw_hex_eq(SHA_A, "") && !fw_hex_eq("abc", "abc"), "sha256 compare: case ignored, full length only");
  printf("\n%d passed, %d failed\n", pass, fail);
  return fail ? 1 : 0;
}
