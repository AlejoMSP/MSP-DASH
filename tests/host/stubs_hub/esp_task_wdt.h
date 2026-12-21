// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Stub for hub_typecheck.sh only (compile check, never linked).
#pragma once
#include <stdint.h>
typedef int esp_err_t_wdt;
typedef struct { uint32_t timeout_ms; uint32_t idle_core_mask; bool trigger_panic; } esp_task_wdt_config_t;
int esp_task_wdt_reconfigure(const esp_task_wdt_config_t *); int esp_task_wdt_init(const esp_task_wdt_config_t *);
int esp_task_wdt_add(void *); int esp_task_wdt_reset();
