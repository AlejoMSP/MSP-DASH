// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <functional>
struct AsyncUDPPacket { uint8_t *data() { return nullptr; } size_t length() { return 0; } size_t write(const uint8_t *, size_t n) { return n; } };
struct AsyncUDP { bool listen(uint16_t) { return true; } void onPacket(std::function<void(AsyncUDPPacket &)>) {} void close() {} };
