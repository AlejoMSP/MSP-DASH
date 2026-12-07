// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
#include "Arduino.h"
struct NetworkClient { size_t available() { return 0; } int readBytes(uint8_t *, size_t n) { return (int)n; } bool connected() { return false; } };
struct NetworkClientSecure : NetworkClient { void setCACert(const char *) {} void setTimeout(int) {} };
