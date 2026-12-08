#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Builds every firmware for a GitHub Release (used by .github/workflows/release.yml; runs on Linux with arduino-cli,
# the ESP32 core and the pinned libraries already installed). Output goes to dist/:
#   <name>.bin        the app, for updates over WiFi
#   <name>-full.bin   bootloader + partitions + app, flash at address 0 over USB for a first install
#   manifest.json     board, firmware, build number, size and sha256 of every file
# No wifi_config.h goes in: each build uses wifi_config.h.example (no WiFi, no update password).
#   bash tools/release-build.sh [tag]
set -euo pipefail
root="$(cd "$(dirname "$0")/.." && pwd)"
tag="${1:-dev}"
dist="$root/dist"; rm -rf "$dist"; mkdir -p "$dist"
work="$(mktemp -d)"; trap 'rm -rf "$work"' EXIT

# copy a sketch folder to a work folder, with the example WiFi config in place of any real one
stage() {  # stage <sketch dir name> -> prints the staged path
  local src="$root/$1" dst="$work/$1"
  rm -rf "$dst"; cp -r "$src" "$dst"; rm -f "$dst/wifi_config.h"
  if [ -f "$dst/wifi_config.h.example" ]; then cp "$dst/wifi_config.h.example" "$dst/wifi_config.h"; fi
  echo "$dst"
}
num() { grep -oE "define[[:space:]]+$2[[:space:]]+[0-9]+" "$1" | grep -oE '[0-9]+$'; }
# board names: the ones the boards check for (fw_release.h), so a release file always matches its board
str() { grep -oE "define[[:space:]]+$2[[:space:]]+\"[^\"]+\"" "$1" | sed -E 's/.*"([^"]+)"/\1/'; }
rel="$root/esp32s3-amoled-bsp-base/fw_release.h"
board_hub="$(str "$rel" FW_BOARD_HUB)"; board_143="$(str "$rel" FW_BOARD_SCREENS_143)"; board_175="$(str "$rel" FW_BOARD_SCREENS_175)"
[ -n "$board_hub" ] && [ -n "$board_143" ] && [ -n "$board_175" ] || { echo "board names not found in fw_release.h"; exit 1; }
# and each screen profile must carry the same name (board_*.h), or its board would never take its own file
for b in 143 175; do n="$(str "$root/esp32s3-amoled-bsp-base/board_$b.h" BOARD_FW_NAME)"; v="board_$b"; [ "$n" = "${!v}" ] || { echo "board_$b.h BOARD_FW_NAME ($n) is not ${!v}"; exit 1; }; done

entries=()
build() {  # build <name> <firmware> <board> <fqbn> <staged sketch dir> <build number> [-D flag for the board profile]
  local name=$1 fw=$2 board=$3 fqbn=$4 sk=$5 bn=$6 def=${7:-} out="$work/build-$1"
  echo "=== $name ($fqbn${def:+ $def})"
  local props=()
  [ -n "$def" ] && props=(--build-property "compiler.c.extra_flags=$def" --build-property "compiler.cpp.extra_flags=$def")
  arduino-cli compile --clean --fqbn "$fqbn" "${props[@]}" --build-path "$out" "$sk"
  local base; base="$(basename "$sk")"
  cp "$out/$base.ino.bin" "$dist/$name.bin"
  # the merged image is padded with 0xFF to the whole flash size (16 MB on the screens): trim the padding, so the file
  # is small and flashing it leaves the rest of the flash alone
  python3 - "$out/$base.ino.merged.bin" "$dist/$name-full.bin" <<'PY'
import sys
d = open(sys.argv[1], 'rb').read().rstrip(b'\xff')
d += b'\xff' * (-len(d) % 4096)
open(sys.argv[2], 'wb').write(d)
PY
  for f in "$name.bin" "$name-full.bin"; do
    local kind=ota; [[ $f == *-full.bin ]] && kind=full
    entries+=("$(printf '{"file":"%s","kind":"%s","firmware":"%s","board":"%s","build":%s,"size":%s,"sha256":"%s"}' \
      "$f" "$kind" "$fw" "$board" "$bn" "$(stat -c %s "$dist/$f")" "$(sha256sum "$dist/$f" | cut -d' ' -f1)")")
  done
}

scr="$(stage esp32s3-amoled-bsp-base)"
sfq="esp32:esp32:esp32s3:PSRAM=opi,FlashSize=16M,CDCOnBoot=cdc,PartitionScheme=app3M_fat9M_16MB"
sbn="$(num "$root/esp32s3-amoled-bsp-base/build_info.h" FW_BUILD_NUMBER)"
build screens-waveshare-amoled-1.43 screens "$board_143" "$sfq" "$scr" "$sbn"
build screens-waveshare-amoled-1.75 screens "$board_175" "$sfq" "$scr" "$sbn" -DMSP_BOARD_175

hub="$(stage esp32-input)"
grep -vE '^\s*(#|$)' "$root/esp32-input/shared_files.txt" | while read -r f; do cp "$root/esp32s3-amoled-bsp-base/$f" "$hub/"; done
build hub-esp32-devkitc hub "$board_hub" \
  "esp32:esp32:esp32:FlashFreq=40,FlashMode=dio,PartitionScheme=min_spiffs" \
  "$hub" "$(num "$root/esp32-input/esp32-input.ino" INPUT_BUILD)"

ac="$(stage aircore)"; acn="$(num "$root/aircore/aircore.ino" AIRCORE_BUILD)"
build aircore-esp32-devkitc aircore esp32-devkitc "esp32:esp32:esp32" "$ac" "$acn"
build aircore-esp32-s3-supermini aircore esp32-s3-supermini "esp32:esp32:esp32s3:CDCOnBoot=cdc" "$ac" "$acn"
build aircore-esp32-s3-zero aircore esp32-s3-zero "esp32:esp32:esp32s3:CDCOnBoot=cdc" "$ac" "$acn" -DAC_BOARD_ZERO

{ printf '{"tag":"%s","date":"%s","commit":"%s","files":[\n' "$tag" "$(date -u +%Y-%m-%dT%H:%M:%SZ)" \
    "$(git -C "$root" rev-parse --short HEAD 2>/dev/null || echo unknown)"
  ( IFS=$'\n'; echo "${entries[*]}" ) | sed '$!s/$/,/'
  printf ']}\n'; } > "$dist/manifest.json"
python3 -m json.tool "$dist/manifest.json" > /dev/null
ls -l "$dist"
cat "$dist/manifest.json"
