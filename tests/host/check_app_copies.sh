#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# The PC app carries its own copy of two screen files, for gauges built in a cluster mock-up with no screen pulled:
#   installer/MSP-DASH-Setup/web/gauges-builtin.html  the screens' gauge editor page (its drawing code), extract_page.js
#   installer/MSP-DASH-Setup/web/gauges-default.json  the factory pages and each signal's template scale, dump_default_pages.cpp
# and one hub file, for its Hub pages (inputs, outputs, pins, sensors edited offline in the pulled backup):
#   installer/MSP-DASH-Setup/web/hub-tables.json      NVS struct layouts, presets, pin roles, GPIOs, signal names, dump_hub_tables.cpp
# This fails when either is out of date. Refresh both with:  UPDATE=1 ARDUINOJSON=... ./tests/host/check_app_copies.sh
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
S="$HERE/../../esp32s3-amoled-bsp-base"; W="$HERE/../../installer/MSP-DASH-Setup/web"
AJ="${ARDUINOJSON:?set ARDUINOJSON to the ArduinoJson src folder}"
TMP="$(mktemp -d)"; trap 'rm -rf "$TMP"' EXIT
mkdir -p "$TMP/cfg"
node "$HERE/extract_page.js" GAUGES_HTML > "$TMP/gauges-builtin.html"
g++ -std=c++17 -O0 -w -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -I"$HERE/stubs" -I"$AJ" -I"$S" -DGAUGE_CFG_DIR="\"$TMP/cfg\"" \
  "$S/gauge_config.cpp" "$S/screen_clock.cpp" "$S/custom_slots_screen.cpp" "$HERE/dump_default_pages.cpp" -o "$TMP/dump"
"$TMP/dump" > "$TMP/gauges-default.json"
g++ -std=c++17 -O0 -w -DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -I"$HERE/stubs" -I"$AJ" -I"$HERE/../../esp32-input" -I"$S" -DGAUGE_CFG_DIR="\"$TMP/cfg\"" \
  "$S/gauge_config.cpp" "$S/screen_clock.cpp" "$S/custom_slots_screen.cpp" "$HERE/dump_hub_tables.cpp" -o "$TMP/hubdump"
"$TMP/hubdump" "$HERE/../../tools/icons/icons.txt" > "$TMP/hub-tables.json"
fail=0
for f in gauges-builtin.html gauges-default.json hub-tables.json; do
  if [ -n "$UPDATE" ]; then cp "$TMP/$f" "$W/$f"; echo "UPDATED  $f"
  elif cmp -s "$TMP/$f" "$W/$f"; then echo "CURRENT  $f"
  else echo "STALE    $f: run  UPDATE=1 ARDUINOJSON=... ./tests/host/check_app_copies.sh"; fail=1; fi
done
exit $fail
