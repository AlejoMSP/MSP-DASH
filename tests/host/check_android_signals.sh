#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# The tablet app's signal list (android/core/.../Signals.kt) must be in the same order as SignalId in gauge_config.h:
# the position is the index in the hub's live packet. Run from anywhere.
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
H="$ROOT/esp32s3-amoled-bsp-base/gauge_config.h"; K="$ROOT/android/core/src/main/kotlin/com/mspdash/core/Signals.kt"
hub=$(sed -n '/^typedef enum {/,/} SignalId;/p' "$H" | sed 's|//.*||' | grep -o 'SIG_[A-Z0-9_]*' | grep -v '^SIG_COUNT$' | sed 's/^SIG_//')
app=$(sed -n '/val ALL: List<SignalDef> = listOf(/,/^    )/p' "$K" | grep -oE 'SignalDef\("[A-Z0-9_]+"|f\("[A-Z0-9_]+"|c\([0-9]+\)' \
      | sed -E 's/SignalDef\("([A-Z0-9_]+)"/\1/; s/f\("([A-Z0-9_]+)"/\1/; s/c\(([0-9]+)\)/C\1/')
if [ "$hub" = "$app" ]; then echo "OK tablet signals match the hub ($(echo "$hub" | wc -l))"; exit 0; fi
echo "FAILED: the tablet's signal list is out of step with gauge_config.h"; diff <(echo "$hub") <(echo "$app"); exit 1
