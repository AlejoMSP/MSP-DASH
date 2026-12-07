// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
#include "Arduino.h"
#include "NetworkClientSecure.h"
enum followRedirects_t { HTTPC_DISABLE_FOLLOW_REDIRECTS, HTTPC_STRICT_FOLLOW_REDIRECTS, HTTPC_FORCE_FOLLOW_REDIRECTS };
struct HTTPClient {
  bool begin(NetworkClient &, String) { return true; } void setFollowRedirects(followRedirects_t) {} void setTimeout(uint16_t) {}
  void setUserAgent(const String &) {} int GET() { return 404; } int getSize() { return 0; } String getString() { return ""; }
  NetworkClient *getStreamPtr() { return nullptr; } void end() {} static String errorToString(int) { return "error"; }
};
