// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#ifndef LCD_BSP_H
#define LCD_BSP_H
#include "Arduino.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_lcd_panel_interface.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_commands.h"
#include "lvgl.h"
// lv_conf.h checks (in .arduino/libraries, next to lvgl; tools/setup-pc.ps1 puts it there): a fresh template compiles but shows wrong colours.
// Use lvgl-config/lv_conf.h from this repo (see PREREQUISITES.md).
#if LV_COLOR_DEPTH != 16 || !LV_COLOR_16_SWAP
#error "lv_conf.h: this display needs LV_COLOR_DEPTH 16 and LV_COLOR_16_SWAP 1 (copy lvgl-config/lv_conf.h from the repo)"
#endif
#if !LV_FONT_MONTSERRAT_28 || !LV_FONT_MONTSERRAT_36 || !LV_FONT_MONTSERRAT_48
#error "lv_conf.h: turn on LV_FONT_MONTSERRAT_28, _36 and _48 (copy lvgl-config/lv_conf.h from the repo)"
#endif
#include "esp_check.h"
#include "driver/gpio.h"

#ifdef __cplusplus
extern "C" {
#endif 

static bool example_notify_lvgl_flush_ready(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_io_event_data_t *edata, void *user_ctx);
static void example_lvgl_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map);
void example_lvgl_rounder_cb(struct _lv_disp_drv_t *disp_drv, lv_area_t *area);
static void example_increase_lvgl_tick(void *arg);
static void example_lvgl_port_task(void *arg);
static void example_lvgl_unlock(void);
static bool example_lvgl_lock(int timeout_ms);
void lcd_lvgl_Init(void);
uint16_t lcd_read_scanline(void);   // scan-line tearing test only (SH8601 RDSCAN, 0x45): current panel scan line, or 0xFFFF on read error
esp_err_t lcd_read_scanline_err(void);   // scan-line tearing test only: esp_err_t from the last lcd_read_scanline() call
void lcd_set_flush_delay_us(uint32_t us);   // phase-delay tearing test only: wait this long before each screen write
uint32_t lcd_get_flush_delay_us(void);      // phase-delay tearing test only: current wait, for the serial echo
static void example_lvgl_touch_cb(lv_indev_drv_t *drv, lv_indev_data_t *data);
#ifdef __cplusplus
}
#endif

#endif