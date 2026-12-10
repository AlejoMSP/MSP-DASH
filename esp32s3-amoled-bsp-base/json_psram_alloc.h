// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// json_psram_alloc.h (screens 259) - ArduinoJson v7 lets a JsonDocument take a custom Allocator. Every
// "JsonDocument doc;" on the screen used the library's default, which is plain malloc/realloc/free: internal RAM,
// same as everything else fighting over the ~27 KB this board has. These documents are all short-lived (built for
// one web request or one save, then dropped), so PSRAM's extra latency costs nothing noticeable; same pattern as
// bigAlloc() in gauge_config.cpp, just for ArduinoJson's own node storage instead of raw string buffers.
#pragma once
#include <ArduinoJson.h>
#include <esp_heap_caps.h>

class PsramJsonAllocator : public ArduinoJson::Allocator {
 public:
  void *allocate(size_t size) override {
    void *p = heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : malloc(size);   // PSRAM absent/exhausted: fall back rather than fail the request
  }
  void deallocate(void *pointer) override { free(pointer); }   // heap_caps_malloc and malloc share one free()
  void *reallocate(void *ptr, size_t new_size) override {
    void *p = heap_caps_realloc(ptr, new_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    return p ? p : realloc(ptr, new_size);
  }
};

// One shared instance: ArduinoJson only needs the pointer to stay valid for the JsonDocument's lifetime.
inline ArduinoJson::Allocator *json_psram_allocator() {
  static PsramJsonAllocator a;
  return &a;
}
