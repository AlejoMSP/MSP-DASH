#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 AlejoMSP
# Writes esp32s3-amoled-bsp-base/fw_roots.h: the root certificates the boards trust when they download a release from
# GitHub. Linux with the ca-certificates package (the Mozilla list). Run from the repo folder: bash tools/gen_fw_roots.sh
set -e
out=esp32s3-amoled-bsp-base/fw_roots.h
roots="USERTrust_ECC_Certification_Authority USERTrust_RSA_Certification_Authority DigiCert_Global_Root_G2 DigiCert_Global_Root_G3 DigiCert_TLS_ECC_P384_Root_G5 DigiCert_TLS_RSA4096_Root_G5 ISRG_Root_X1 ISRG_Root_X2"
{ echo '// SPDX-License-Identifier: MIT'; echo '// Copyright (c) 2026 AlejoMSP'; echo '#pragma once'
  echo '// fw_roots.h - root certificates the firmware download trusts (github.com and its file servers). Made by'
  echo '// tools/gen_fw_roots.sh from the Mozilla list; run it again if GitHub moves to a root that is not here.'
  echo 'static const char FW_ROOTS[] ='
  for f in $roots; do echo "  // $f"; sed 's/.*/  "&\\n"/' "/etc/ssl/certs/$f.pem"; done; echo '  ;'; } > "$out"
echo "wrote $out"
