// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// board.h - which Waveshare screen this build is for. One profile per board (pins, display, touch, SD card, name),
// picked at build time: tools/build-screens.ps1 -Board 1.75 passes -DMSP_BOARD_175; no flag = the 1.43" (default).
// Pure defines: C and C++.
#if defined(MSP_BOARD_175)
#include "board_175.h"
#else
#include "board_143.h"
#endif
