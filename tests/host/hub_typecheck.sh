#!/bin/bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Compile check of the hub sketch (esp32-input) against host stubs: catches C++ errors before Daniel compiles it.
# Copies the shared headers in the same way the flash command does. Run from tests/host.
set -e
H=../../esp32-input; S=../../esp32s3-amoled-bsp-base; T=$(mktemp -d)
cp $H/*.ino $H/*.h $T/
for f in $(grep -v '^#' $H/shared_files.txt | tr -d '\r'); do cp $S/$f $T/; done   # the same list tools/build-hub.ps1 uses
(echo '#include "hub_extra.h"'; cat $T/esp32-input.ino) > $T/main.cpp
if g++ -std=c++17 -fsyntax-only -w -Istubs_hub -Istubs -I$T $T/main.cpp 2> $T/err.txt; then echo "OK hub sketch"; else head -40 $T/err.txt; echo "FAILED hub sketch"; exit 1; fi
# the sketch's other source files (simulator.cpp, copied in): only the hub folder on the include path, as on Daniel's PC
for c in $T/*.cpp; do
  [ "$(basename $c)" = main.cpp ] && continue
  if g++ -std=c++17 -fsyntax-only -w -include hub_extra.h -Istubs_hub -Istubs -I$T $c 2> $T/err.txt; then echo "OK hub $(basename $c)"; else head -20 $T/err.txt; echo "FAILED hub $(basename $c)"; exit 1; fi
done
