// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
#include "Arduino.h"
#define UPDATE_SIZE_UNKNOWN 0xFFFFFFFF
struct UpdateClass { bool begin(size_t) { return true; } bool isFinished() { return true; } void abort() {} size_t write(uint8_t *, size_t n) { return n; } bool end(bool = false) { return true; } bool hasError() { return false; } const char *errorString() { return "error"; } template <typename T> void printError(T &) {} } extern Update;
