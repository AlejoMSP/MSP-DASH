// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Tearing control test: the exact same display driver as MSP-DASH's screens (lcd_bsp.c, unmodified), with
// everything else stripped out - no WiFi, no CAN, no SD, no web server, no ESP-NOW, no gauge dashboard. Just a
// clock, updated once a second. If this still tears, the display driver/panel itself is the whole story.
#include "board.h"
#include "lcd_bsp.h"
#include "FT3168.h"

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nClock-only tearing control test - no WiFi/CAN/SD/web, just lcd_bsp.c + a clock");
  Touch_Init();
  lcd_lvgl_Init();
}

void loop() {
  delay(1000);   // the LVGL task (lcd_bsp.c) runs on its own FreeRTOS task; nothing needed here
  uint16_t line = lcd_read_scanline();
  esp_err_t err = lcd_read_scanline_err();
  Serial.printf("[%lu ms] scan line: %u  (err: %s)\n", (unsigned long)millis(), line, esp_err_to_name(err));
}
