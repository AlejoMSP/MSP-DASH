// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#pragma once
// Firmware updates over WiFi are refused while the engine runs or the car moves: an update ends in a restart, and a
// restart blanks the gauges (or the hub's data to them) on the road. Bench data from the simulator does not count, so
// updating on the bench works as before. The hub and the screens use this same rule (the hub gets a copy at build time).
#include "gauge_config.h"
#include "simulator.h"
#include <stddef.h>
#include <string.h>

#define OTA_MAX_SPEED_MPH 3.0f   // parked GPS speed wanders by a mph or two

// The update password: OTA_PASSWORD in the board's git-ignored wifi_config.h (include that first). Sent as /update?pw=...
// Empty or not defined: no password is asked, as before (so a board flashed before it is set can still be updated).
#ifndef OTA_PASSWORD
#define OTA_PASSWORD ""
#endif
static inline bool ota_password_ok(const char *given) {
  return OTA_PASSWORD[0] == '\0' || (given && strcmp(given, OTA_PASSWORD) == 0);
}
#define OTA_WRONG_PASSWORD "Refused: wrong or missing update password (OTA_PASSWORD in wifi_config.h)."

// NULL when an update may go ahead, otherwise the reason, shown on the web page that sent the file
static inline const char *ota_refusal(void) {
  if (sim_is_active()) return NULL;
  if (gauge_config_signal_has_data(SIG_RPM) && gauge_config_signal_value(SIG_RPM) > 0.0f)
    return "Refused: the engine is running. Switch it off (key on is fine) and try again.";
  if ((gauge_config_signal_has_data(SIG_VSS) && gauge_config_signal_value(SIG_VSS) > OTA_MAX_SPEED_MPH) ||
      (gauge_config_signal_has_data(SIG_GPS_SPD) && gauge_config_signal_value(SIG_GPS_SPD) > OTA_MAX_SPEED_MPH))
    return "Refused: the car is moving.";
  return NULL;
}
