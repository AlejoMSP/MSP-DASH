#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Runs every host test in one go and prints a summary. Linux / WSL (and the GitHub Actions workflow).
#   ./tests/host/run_all.sh
# Needs: gcc, g++, node. Optional, found automatically in the repo's .arduino/libraries (or the PC's Arduino libraries) or set by hand:
#   ARDUINOJSON=<ArduinoJson>/src   config, custom slot, logging and simulator tests, the screen compile checks
#   LVGL=<lvgl 8.4 folder>          the display tests (the real gauge_app.c drawn by the real LVGL)
# A group whose library is missing is reported as SKIPPED, not passed. Exit code 0 only when nothing failed.
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
S="$ROOT/esp32s3-amoled-bsp-base"; H="$ROOT/esp32-input"
cd "$HERE"
T="$(mktemp -d)"; trap 'rm -rf "$T"' EXIT
JOBS="$(nproc 2>/dev/null || echo 4)"

for d in "$ROOT/.arduino/libraries" "$HOME/Arduino/libraries" "$HOME/Documents/Arduino/libraries" /mnt/c/Users/*/*/Documents/Arduino/libraries /mnt/c/Users/*/Documents/Arduino/libraries; do
  [ -z "$ARDUINOJSON" ] && [ -f "$d/ArduinoJson/src/ArduinoJson.h" ] && ARDUINOJSON="$d/ArduinoJson/src"
  [ -z "$LVGL" ] && [ -f "$d/lvgl/lvgl.h" ] && LVGL="$d/lvgl"
done
export ARDUINOJSON

passed=(); failed=(); skipped=()
# run NAME CMD... : runs a command, keeps its output in $T/log_NAME, shows the end of it only on failure
run() {
  local name="$1"; shift
  if "$@" > "$T/log_$name" 2>&1; then passed+=("$name"); echo "PASS  $name"
  else failed+=("$name"); echo "FAIL  $name"; grep -v 'warning\|note:\|^ *[0-9]* |\|^ *|' "$T/log_$name" | tail -25 | sed 's/^/      /'; fi
}
# build_run NAME "RUN ARGS" COMPILER ARGS... : compile into $T/NAME, then run it with RUN ARGS (split on spaces)
build_run() {
  local name="$1" args="$2"; shift 2
  "$@" -o "$T/$name" && "$T/$name" $args
}
ctest() { local name="$1"; run "$name" build_run "$@"; }

CXX=(g++ -std=c++17 -O1 -g -fsanitize=address,undefined)
CC=(gcc -std=gnu11 -O1 -g -fsanitize=address,undefined)

echo "== C++ tests (no libraries)"
ctest test_aircore         "" "${CXX[@]}" -I"$ROOT/aircore" -I"$S" test_aircore.cpp
ctest test_board_status    "" "${CXX[@]}" -I"$S" test_board_status.cpp
ctest test_btn_logic       "" "${CXX[@]}" -I"$H" -I"$S" test_btn_logic.cpp
ctest test_live_listeners "" "${CXX[@]}" -I"$H" test_live_listeners.cpp
run check_android_signals ./check_android_signals.sh
ctest test_can_vss         "" "${CXX[@]}" -Istubs -I"$H" -I"$S" test_can_vss.cpp
ctest test_fw_release      "" "${CXX[@]}" -I"$S" test_fw_release.cpp
ctest test_board_profiles  "" "${CXX[@]}" -I"$S" test_board_profiles.cpp
ctest test_touch_input     "" "${CXX[@]}" -I"$S" test_touch_input.cpp
ctest test_gps_time        "" "${CXX[@]}" -I"$S" -I"$H" test_gps_time.cpp
ctest test_lcd_rotate      "" "${CXX[@]}" -I"$S" test_lcd_rotate.cpp
ctest test_hub_buttons     "" "${CXX[@]}" -I"$H" -I"$S" test_hub_buttons.cpp
ctest test_hub_ecu         "" "${CXX[@]}" -Istubs -I"$H" test_hub_ecu.cpp
ctest test_hub_inputs      "" "${CXX[@]}" -I"$H" test_hub_inputs.cpp
ctest test_hub_wifi        "" "${CXX[@]}" -I"$H" test_hub_wifi.cpp
ctest test_hubnet          "" "${CXX[@]}" -I"$S" test_hubnet.cpp
ctest test_imu_math        "" "${CXX[@]}" -I"$H" test_imu_math.cpp
ctest test_max31856       "" "${CXX[@]}" -I"$H" test_max31856.cpp
ctest test_ota_guard       "" "${CXX[@]}" -I"$S" test_ota_guard.cpp
ctest test_link_pair       "" "${CXX[@]}" -I"$S" test_link_pair.cpp
ctest test_sd_file_name    "" "${CXX[@]}" -I"$S" test_sd_file_name.cpp
ctest test_oled_pages      "" "${CXX[@]}" -I"$H" test_oled_pages.cpp
ctest test_oled_panel      "" "${CXX[@]}" -I"$H" test_oled_panel.cpp
ctest test_rf_decode       "" "${CXX[@]}" -I"$H" test_rf_decode.cpp
ctest test_settings_backup "" "${CXX[@]}" -I"$S" test_settings_backup.cpp
ctest test_shift_light     "" "${CXX[@]}" -I"$H" -I"$S" test_shift_light.cpp
ctest test_speed_sensors   "" "${CXX[@]}" -I"$H" -I"$S" test_speed_sensors.cpp   # gps_time.h lives in the screen folder (copied next to the hub only at build time)
ctest test_game_data       "" "${CXX[@]}" -I"$H" test_game_data.cpp
ctest test_config_chunk    "" "${CXX[@]}" -I"$S" test_config_chunk.cpp

echo "== C tests (no libraries)"
ctest test_can_flags       "$ROOT/docs/rusefi.dbc" "${CC[@]}" -I"$S" test_can_flags.c
ctest test_indicators      "" "${CC[@]}" -I"$S" test_indicators.c -lm
ctest test_style_defaults  "" "${CC[@]}" -I"$S" test_style_defaults.c
ctest test_zones           "" "${CC[@]}" -I"$S" test_zones.c

echo "== Sketch compile checks"
run hub_typecheck     ./hub_typecheck.sh
run aircore_typecheck ./aircore_typecheck.sh

if [ -n "$ARDUINOJSON" ]; then
  echo "== Tests with ArduinoJson ($ARDUINOJSON)"
  AJ=(-DARDUINOJSON_ENABLE_ARDUINO_STRING=1 -I"$HERE/stubs" -I"$ARDUINOJSON" -I"$S")
  mkdir -p "$T/cfg" "$T/cfg2" "$T/sd"
  ctest test_gauge_config "" "${CXX[@]}" "${AJ[@]}" -DGAUGE_CFG_DIR="\"$T/cfg\"" \
    "$S/gauge_config.cpp" "$S/screen_clock.cpp" "$S/custom_slots_screen.cpp" test_gauge_config.cpp
  ctest test_custom_slots "" "${CXX[@]}" "${AJ[@]}" -DGAUGE_CFG_DIR="\"$T/cfg2\"" \
    "$S/custom_slots_screen.cpp" "$S/gauge_config.cpp" "$S/screen_clock.cpp" test_custom_slots.cpp
  ctest test_simulator    "" "${CXX[@]}" "${AJ[@]}" "$S/simulator.cpp" test_simulator.cpp
  ctest test_sim_logging  "" "${CXX[@]}" "${AJ[@]}" -DSD_MOUNT_POINT="\"$T/sd\"" \
    "$S/sd_logging.cpp" "$S/screen_clock.cpp" test_sim_logging.cpp
  run typecheck                  ./typecheck.sh
  run check_pages_match_compiler ./check_pages_match_compiler.sh
  run check_app_copies           ./check_app_copies.sh
else
  skipped+=("ArduinoJson tests"); echo "SKIP  ArduinoJson tests: set ARDUINOJSON=<ArduinoJson>/src"
fi

if [ -n "$LVGL" ] && [ -n "$ARDUINOJSON" ]; then
  echo "== Display tests with LVGL ($LVGL)"
  # host build of LVGL: the repo's lv_conf.h with LVGL's own heap swapped for malloc
  mkdir -p "$T/lvconf" "$T/lvobj" "$T/disp" "$T/cfg3"
  sed 's/^#define LV_MEM_CUSTOM 0/#define LV_MEM_CUSTOM 1/' "$ROOT/lvgl-config/lv_conf.h" > "$T/lvconf/lv_conf.h"
  LVF=(-DLV_CONF_INCLUDE_SIMPLE -I"$T/lvconf" -I"$LVGL" -I"$LVGL/src")
  echo "      building LVGL..."
  find "$LVGL/src" -name '*.c' | xargs -P "$JOBS" -I{} sh -c \
    'gcc -O1 -g -w -DLV_CONF_INCLUDE_SIMPLE -I"$1/lvconf" -I"$2" -I"$2/src" -c "{}" -o "$1/lvobj/$(echo "{}" | md5sum | cut -c1-12).o"' _ "$T" "$LVGL"
  LVOBJ=("$T"/lvobj/*.o)
  DISP=("${CC[@]}" "${LVF[@]}" -I"$S")
  # gauge_app.c and the fonts compiled once, shared by every display test
  for f in "$S/gauge_app.c" "$S"/font_*.c "$HERE/stubs/screen_clock_stub.c"; do
    "${DISP[@]}" -w -c "$f" -o "$T/disp/$(basename "$f" .c).o" || failed+=("compile $(basename "$f")")
  done
  APP=("$T/disp/gauge_app.o" "$T"/disp/font_*.o)
  CLOCK="$T/disp/screen_clock_stub.o"   # the C display tests: the clock never knows the time
  ctest test_icons     "" "${DISP[@]}" test_icons.c "$T"/disp/font_icons_*.o "${LVOBJ[@]}" -lm
  ctest test_gauge_app "" "${DISP[@]}" test_gauge_app.c "${APP[@]}" "$CLOCK" "${LVOBJ[@]}" -lm
  for t in "test_dial_text:num1 num2up num3up num2x2 needleval needleval4 ticks angles angleshalf nan decimals" \
           "test_zones_needle:zones zoneshalf zonepix bandpix needlepix" \
           "test_indicator_page:layout states pixels nav" \
           "test_caption_layout:capnum capdial caphist units face valign valignnum" \
           "test_bar_gauge:layout zones smooth"; do
    name="${t%%:*}"
    if "${DISP[@]}" "$name.c" "${APP[@]}" "$CLOCK" "${LVOBJ[@]}" -lm -o "$T/$name" > "$T/log_build_$name" 2>&1; then
      for m in ${t#*:}; do run "${name}_$m" "$T/$name" "$m"; done
    else failed+=("$name (build)"); echo "FAIL  $name (build)"; tail -20 "$T/log_build_$name" | sed 's/^/      /'; fi
  done
  # the gauge editor's preview against the real screen: half-moon size and place (screens 276)
  if "${DISP[@]}" probe_halfmoon.c "${APP[@]}" "$CLOCK" "${LVOBJ[@]}" -lm -o "$T/probe_halfmoon" > "$T/log_build_probe" 2>&1 && "$T/probe_halfmoon" > "$T/halfmoon.json"; then
    run test_halfmoon_preview node test_halfmoon_preview.js "$T/halfmoon.json"
  else failed+=("probe_halfmoon (build)"); echo "FAIL  probe_halfmoon (build)"; tail -20 "$T/log_build_probe" | sed 's/^/      /'; fi
  # end to end: real simulator -> real config -> real display code, linked as C++
  ctest test_integration "" "${CXX[@]}" "${LVF[@]}" "${AJ[@]}" -DGAUGE_CFG_DIR="\"$T/cfg3\"" \
    "$S/gauge_config.cpp" "$S/simulator.cpp" "$S/screen_clock.cpp" "$S/custom_slots_screen.cpp" test_integration.cpp \
    "${APP[@]}" "${LVOBJ[@]}" -lm
else
  skipped+=("LVGL display tests"); echo "SKIP  display tests: set LVGL=<lvgl 8.4 folder> (and ARDUINOJSON)"
fi

echo "== Web page tests (node)"
for f in test_*.js; do [ "$f" = test_halfmoon_preview.js ] && continue; run "${f%.js}" node "$f"; done   # the half-moon test needs the LVGL probe (above)

echo
echo "${#passed[@]} passed, ${#failed[@]} failed, ${#skipped[@]} groups skipped"
for f in "${failed[@]}"; do echo "  FAILED: $f"; done
for s in "${skipped[@]}"; do echo "  SKIPPED: $s"; done
[ ${#failed[@]} -eq 0 ]
