// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Tearing control test: the exact same display driver as MSP-DASH's screens (lcd_bsp.c, unmodified), with
// everything else stripped out - no WiFi, no CAN, no SD, no web server, no ESP-NOW, no gauge dashboard. Just a
// clock, updated once a second. If this still tears, the display driver/panel itself is the whole story.
//
// Phase-delay test: type a number of microseconds into the Serial monitor and hit Enter. That becomes a wait
// inserted right before every screen write, live, no reflash. Sweep it while watching the clock face for a value
// where tearing eases or stops. Type 0 to turn it back off.
#include "board.h"
#include "lcd_bsp.h"
#include "FT3168.h"

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nClock-only tearing control test - no WiFi/CAN/SD/web, just lcd_bsp.c + a clock");
  Serial.println("Type a number of microseconds + Enter to set the write delay (0 = off).");
  Touch_Init();
  lcd_lvgl_Init();
}

void loop() {
  if (Serial.available()) {
    long v = Serial.parseInt();
    while (Serial.available()) Serial.read();   // drop the trailing newline/junk
    if (v < 0) v = 0;
    lcd_set_flush_delay_us((uint32_t)v);
    Serial.printf("write delay now: %lu us\n", (unsigned long)lcd_get_flush_delay_us());
  }
  delay(1000);   // the LVGL task (lcd_bsp.c) runs on its own FreeRTOS task; nothing needed here
}
