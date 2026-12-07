// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
#include "Arduino.h"
struct SHA256Builder { void begin() {} void add(const uint8_t *, size_t) {} void calculate() {} String toString() { return ""; } };
