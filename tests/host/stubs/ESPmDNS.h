// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
#include <stdint.h>
struct MDNSResponder { bool begin(const char *) { return true; } bool addService(const char *, const char *, uint16_t) { return true; } };
static MDNSResponder MDNS;
