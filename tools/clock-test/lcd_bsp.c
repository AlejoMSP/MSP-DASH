// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
#include "lcd_bsp.h"
#include "lcd_perf.h"
#include "lcd_rotate.h"   // the picture's turn, in flush_cb (screens 274)
#include "esp_lcd_sh8601.h"
#include "lcd_config.h"
#include "FT3168.h"
#include "read_lcd_id_bsp.h"
#include "gauge_app.h"
#include "touch_input.h"   // gestures and the picture's turn (screens 254)
#include "esp_rom_sys.h"   // esp_rom_delay_us, for the phase-delay tearing test only
static lv_disp_t *s_disp = NULL;
static volatile int s_rotPending = -1, s_rot = BOARD_LCD_ROTATE;
static SemaphoreHandle_t lvgl_mux = NULL; //mutex semaphores
// ---- the picture's turn, done in flush_cb (screens 274) ----
#define ROT_BUF_PX (BOARD_LCD_RES * 8)                 // pixels per turn buffer: 2 x 7.3 KB of DMA RAM on the 1.43
static lv_color_t *s_rotBuf[2] = {NULL, NULL};
static SemaphoreHandle_t s_rotDone = NULL;           // one give per finished chunk
static volatile bool s_directPending = false;        // an unturned transfer is out: its interrupt tells LVGL
static volatile uint32_t s_oddAreas = 0;             // areas the rounder didn't make even (should stay 0)
uint32_t lcd_odd_areas(void) { return s_oddAreas; }
#define LCD_HOST    SPI2_HOST

#define SH8601_ID 0x86
#define CO5300_ID 0xff
static uint8_t READ_LCD_ID = 0x00; 

static const sh8601_lcd_init_cmd_t sh8601_lcd_init_cmds[] = 
{
  {0x11, (uint8_t []){0x00}, 0, 120},
  {0x44, (uint8_t []){0x01, 0xD1}, 2, 0},
  {0x35, (uint8_t []){0x00}, 1, 0},
  {0x53, (uint8_t []){0x20}, 1, 10},
  {0x51, (uint8_t []){0x00}, 1, 10},
  {0x29, (uint8_t []){0x00}, 0, 10},
  {0x51, (uint8_t []){0xFF}, 1, 0},
  //{0x36, (uint8_t []){0x80}, 1, 0},
};
static const sh8601_lcd_init_cmd_t co5300_lcd_init_cmds[] = 
{
  {0x11, (uint8_t []){0x00}, 0, 80},   
  {0xC4, (uint8_t []){0x80}, 1, 0},
  //{0x44, (uint8_t []){0x01, 0xD1}, 2, 0},
  //{0x35, (uint8_t []){0x00}, 1, 0},//TE ON
  {0x53, (uint8_t []){0x20}, 1, 1},
  {0x63, (uint8_t []){0xFF}, 1, 1},
  {0x51, (uint8_t []){0x00}, 1, 1},
  {0x29, (uint8_t []){0x00}, 0, 10},
  {0x51, (uint8_t []){0xFF}, 1, 0},
  //{0x36, (uint8_t []){0x60}, 1, 0},
};


void lcd_lvgl_Init(void)
{
#if BOARD_LCD_FIXED_ID
  READ_LCD_ID = BOARD_LCD_FIXED_ID;   // this board has one display chip: no need to ask it
#else
  READ_LCD_ID = read_lcd_id();
#endif
  static lv_disp_draw_buf_t disp_buf; // contains internal graphic buffer(s) called draw buffer(s)
  static lv_disp_drv_t disp_drv;      // contains callback functions

  const spi_bus_config_t buscfg = SH8601_PANEL_BUS_QSPI_CONFIG(EXAMPLE_PIN_NUM_LCD_PCLK,
                                                               EXAMPLE_PIN_NUM_LCD_DATA0,
                                                               EXAMPLE_PIN_NUM_LCD_DATA1,
                                                               EXAMPLE_PIN_NUM_LCD_DATA2,
                                                               EXAMPLE_PIN_NUM_LCD_DATA3,
                                                               EXAMPLE_LCD_H_RES * EXAMPLE_LCD_V_RES * LCD_BIT_PER_PIXEL / 8);
  ESP_ERROR_CHECK_WITHOUT_ABORT(spi_bus_initialize(LCD_HOST, &buscfg, SPI_DMA_CH_AUTO));
  esp_lcd_panel_io_handle_t io_handle = NULL;
  extern esp_lcd_panel_io_handle_t s_lcd_io;

  const esp_lcd_panel_io_spi_config_t io_config = SH8601_PANEL_IO_QSPI_CONFIG(EXAMPLE_PIN_NUM_LCD_CS,
                                                                              example_notify_lvgl_flush_ready,
                                                                              &disp_drv);

  sh8601_vendor_config_t vendor_config = 
  {
    .flags = 
    {
      .use_qspi_interface = 1,
    },
  };
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t)LCD_HOST, &io_config, &io_handle));
  esp_lcd_panel_handle_t panel_handle = NULL;
  const esp_lcd_panel_dev_config_t panel_config = 
  {
    .reset_gpio_num = EXAMPLE_PIN_NUM_LCD_RST,
    .rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
    .bits_per_pixel = LCD_BIT_PER_PIXEL,
    .vendor_config = &vendor_config,
  };
  vendor_config.init_cmds = (READ_LCD_ID == SH8601_ID) ? sh8601_lcd_init_cmds : co5300_lcd_init_cmds;
  vendor_config.init_cmds_size = (READ_LCD_ID == SH8601_ID) ? sizeof(sh8601_lcd_init_cmds) / sizeof(sh8601_lcd_init_cmds[0]) : sizeof(co5300_lcd_init_cmds) / sizeof(co5300_lcd_init_cmds[0]);
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_new_panel_sh8601(io_handle, &panel_config, &panel_handle));
  s_lcd_io = io_handle;
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_panel_reset(panel_handle));
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_panel_init(panel_handle));
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_lcd_panel_disp_on_off(panel_handle, true));

  lv_init();
  lv_color_t *buf1 = heap_caps_malloc(EXAMPLE_LCD_H_RES * EXAMPLE_LVGL_BUF_HEIGHT * sizeof(lv_color_t), MALLOC_CAP_DMA);
  assert(buf1);
  lv_color_t *buf2 = heap_caps_malloc(EXAMPLE_LCD_H_RES * EXAMPLE_LVGL_BUF_HEIGHT * sizeof(lv_color_t), MALLOC_CAP_DMA);
  assert(buf2);
  lv_disp_draw_buf_init(&disp_buf, buf1, buf2, EXAMPLE_LCD_H_RES * EXAMPLE_LVGL_BUF_HEIGHT);
  lv_disp_drv_init(&disp_drv);
  disp_drv.hor_res = EXAMPLE_LCD_H_RES;
  disp_drv.ver_res = EXAMPLE_LCD_V_RES;
  disp_drv.flush_cb = example_lvgl_flush_cb;
  disp_drv.rounder_cb = example_lvgl_rounder_cb;
  disp_drv.draw_buf = &disp_buf;
  disp_drv.user_data = panel_handle;
  // Screens 274: the turn is done here in flush_cb (rotated_flush), not by LVGL's sw_rotate. LVGL 8.4's sw_rotate cuts
  // each area into chunks of 5120 / width rows, often an odd number, and sends them without the rounder: the panel
  // then gets odd start columns and odd widths, which the SH8601 / CO5300 draw garbled. Ours are always even.
  // LVGL still uses .rotated for touch points and the (square) screen size.
  disp_drv.sw_rotate = 0;
  disp_drv.rotated = BOARD_LCD_ROTATE;     // the board profile's (the 1.43" sits at 270 degrees); LV_DISP_ROT_90 = 1, _180 = 2, _270 = 3
  s_rotBuf[0] = heap_caps_malloc(ROT_BUF_PX * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  s_rotBuf[1] = heap_caps_malloc(ROT_BUF_PX * sizeof(lv_color_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
  assert(s_rotBuf[0] && s_rotBuf[1]);
  s_rotDone = xSemaphoreCreateCounting(2, 0);
  assert(s_rotDone);
  lv_disp_t *disp = lv_disp_drv_register(&disp_drv);
  s_disp = disp;

  static lv_indev_drv_t indev_drv;    // Input device driver (Touch)
  lv_indev_drv_init(&indev_drv);
  indev_drv.type = LV_INDEV_TYPE_POINTER;
  indev_drv.disp = disp;
  indev_drv.read_cb = example_lvgl_touch_cb;
  lv_indev_drv_register(&indev_drv);

  const esp_timer_create_args_t lvgl_tick_timer_args = 
  {
    .callback = &example_increase_lvgl_tick,
    .name = "lvgl_tick"
  };
  esp_timer_handle_t lvgl_tick_timer = NULL;
  ESP_ERROR_CHECK(esp_timer_create(&lvgl_tick_timer_args, &lvgl_tick_timer));
  ESP_ERROR_CHECK(esp_timer_start_periodic(lvgl_tick_timer, EXAMPLE_LVGL_TICK_PERIOD_MS * 1000));

  lvgl_mux = xSemaphoreCreateMutex(); //mutex semaphores
  assert(lvgl_mux);
  // Not pinned (screens 275): 274 pinned it to core 1, where it starved setup()/loop() (same core, lower priority):
  // the no-data sweep crawled and a screen never joined WiFi. Either core keeps it free to run while core 1 is busy.
  xTaskCreate(example_lvgl_port_task, "LVGL", EXAMPLE_LVGL_TASK_STACK_SIZE, NULL, EXAMPLE_LVGL_TASK_PRIORITY, NULL);
  if (example_lvgl_lock(-1)) 
  {   
    build_gauge_app();      /* Our multi-page gauge cluster - replaces the original lv_demo_widgets() placeholder */

    // Release the mutex
    example_lvgl_unlock();
  }
}

static bool example_lvgl_lock(int timeout_ms)
{
  assert(lvgl_mux && "bsp_display_start must be called first");

  const TickType_t timeout_ticks = (timeout_ms == -1) ? portMAX_DELAY : pdMS_TO_TICKS(timeout_ms);
  return xSemaphoreTake(lvgl_mux, timeout_ticks) == pdTRUE;
}

static void example_lvgl_unlock(void)
{
  assert(lvgl_mux && "bsp_display_start must be called first");
  xSemaphoreGive(lvgl_mux);
}
// ---- the picture's turn and touch gestures (lcd_perf.h, touch_input.h) ----
volatile int g_touch_on = 0, g_touch_gesture = 0;
static TgState s_tg;
static TgTaps s_taps;
void lcd_set_rotation(int rot) { s_rotPending = rot & 3; }
int lcd_get_rotation(void) { return s_rotPending >= 0 ? s_rotPending : s_rot; }
static void rotation_apply(void) {   // LVGL task, lock held
  int r = s_rotPending;
  if (r < 0 || !s_disp) return;
  s_rotPending = -1; s_rot = r;
  lv_disp_set_rotation(s_disp, (lv_disp_rot_t)r);
}
// ---- brightness (lcd_perf.h): SH8601 command 0x51, sent from the LVGL task so it never cuts into a frame transfer ----
esp_lcd_panel_io_handle_t s_lcd_io = NULL;
static volatile int s_briPending = -1, s_briPct = 100;
void lcd_set_brightness_pct(int pct) { if (pct < 5) pct = 5; if (pct > 100) pct = 100; s_briPct = pct; s_briPending = pct; }
int lcd_get_brightness_pct(void) { return s_briPct; }
static void brightness_apply(void) {
  int p = s_briPending;
  if (p < 0 || !s_lcd_io) return;
  s_briPending = -1;
  uint8_t v = (uint8_t)(p * 255 / 100);
  esp_lcd_panel_io_tx_param(s_lcd_io, (0x02 << 24) | (0x51 << 8), &v, 1);
}

// ---- scan-line tearing test only: SH8601 RDSCAN (0x45), read over the same QSPI command bus as the TE pin this
// board doesn't have. Returns the panel's current scan line (0 = start of a new frame), or 0xFFFF if the read
// didn't come back clean. Not used by anything else - this is purely to see whether the panel answers honestly. ----
static volatile esp_err_t s_lastScanlineErr = ESP_OK;
esp_err_t lcd_read_scanline_err(void) { return s_lastScanlineErr; }   // scan-line tearing test only
uint16_t lcd_read_scanline(void) {
  if (!s_lcd_io) { s_lastScanlineErr = ESP_ERR_INVALID_STATE; return 0xFFFF; }
  uint8_t buf[2] = {0xAA, 0xAA};   // poison value: if the read leaves these untouched, we'll see it
  esp_err_t err = esp_lcd_panel_io_rx_param(s_lcd_io, (0x03 << 24) | (0x45 << 8), buf, 2);
  s_lastScanlineErr = err;
  if (err != ESP_OK) return 0xFFFF;
  return ((uint16_t)buf[0] << 8) | buf[1];
}

// ---- performance numbers (lcd_perf.h) ----
static volatile uint32_t s_frames = 0, s_fps = 0, s_busyPct = 0;
static volatile bool s_overlayWant = false;
static lv_obj_t *s_overlay = NULL;
uint32_t lcd_perf_fps(void) { return s_fps; }
uint32_t lcd_perf_busy_pct(void) { return s_busyPct; }
void lcd_perf_overlay(bool on) { s_overlayWant = on; }
bool lcd_perf_overlay_on(void) { return s_overlayWant; }

static void perf_second(void) {   // runs in the LVGL task with the lock held
  if (s_overlayWant && !s_overlay) {
    s_overlay = lv_label_create(lv_layer_top());
    lv_obj_set_style_text_color(s_overlay, lv_color_hex(0x00FF00), 0);
    lv_obj_set_style_bg_color(s_overlay, lv_color_hex(0x000000), 0);
    lv_obj_set_style_bg_opa(s_overlay, LV_OPA_COVER, 0);
    lv_obj_align(s_overlay, LV_ALIGN_TOP_MID, 0, 40);
  } else if (!s_overlayWant && s_overlay) {
    lv_obj_del(s_overlay); s_overlay = NULL;
  }
  if (s_overlay) lv_label_set_text_fmt(s_overlay, "%lu fps  %lu%%", (unsigned long)s_fps, (unsigned long)s_busyPct);
}

static void example_lvgl_port_task(void *arg)
{
  int64_t winStart = esp_timer_get_time(), busyUs = 0;
  uint32_t task_delay_ms = EXAMPLE_LVGL_TASK_MAX_DELAY_MS;
  for(;;)
  {
    if (example_lvgl_lock(-1))
    {
      brightness_apply();
      rotation_apply();
      int64_t t0 = esp_timer_get_time();
      task_delay_ms = lv_timer_handler();
      busyUs += esp_timer_get_time() - t0;
      int64_t now = esp_timer_get_time();
      if (now - winStart >= 1000000) {
        s_fps = s_frames; s_frames = 0;
        s_busyPct = (uint32_t)(busyUs * 100 / (now - winStart)); busyUs = 0; winStart = now;
        perf_second();
      }
      
      example_lvgl_unlock();
    }
    if (task_delay_ms > EXAMPLE_LVGL_TASK_MAX_DELAY_MS)
    {
      task_delay_ms = EXAMPLE_LVGL_TASK_MAX_DELAY_MS;
    }
    else if (task_delay_ms < EXAMPLE_LVGL_TASK_MIN_DELAY_MS)
    {
      task_delay_ms = EXAMPLE_LVGL_TASK_MIN_DELAY_MS;
    }
    vTaskDelay(pdMS_TO_TICKS(task_delay_ms));
  }
}
static void example_increase_lvgl_tick(void *arg)
{
  lv_tick_inc(EXAMPLE_LVGL_TICK_PERIOD_MS);
}
// Phase-delay tearing test only: a live-tunable wait right before each write, set from the serial monitor
// (lcd_set_flush_delay_us), so Daniel can sweep it while watching the screen without reflashing each try.
volatile uint32_t s_flushDelayUs = 0;
void lcd_set_flush_delay_us(uint32_t us) { s_flushDelayUs = us; }
uint32_t lcd_get_flush_delay_us(void) { return s_flushDelayUs; }
// A color transfer finished (DMA interrupt). An unturned frame part tells LVGL straight away; a turned one's chunks
// are counted on s_rotDone by rotated_flush, which tells LVGL itself once the last chunk is out.
static bool example_notify_lvgl_flush_ready(esp_lcd_panel_io_handle_t panel_io, esp_lcd_panel_io_event_data_t *edata, void *user_ctx)
{
  if (s_directPending) {
    s_directPending = false;
    lv_disp_flush_ready((lv_disp_drv_t *)user_ctx);
    return false;
  }
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(s_rotDone, &woken);
  return woken == pdTRUE;
}
// x1..x2, y1..y2 inclusive, in the panel's own (unturned) coordinates
static void panel_write(esp_lcd_panel_handle_t panel, int x1, int y1, int x2, int y2, const void *px)
{
  const int dx = (READ_LCD_ID == SH8601_ID) ? 0 : 0x06;
  esp_lcd_panel_draw_bitmap(panel, x1 + dx, y1, x2 + dx + 1, y2 + 1, px);
}
// Turn one LVGL area into the panel's coordinates, in chunks of an even number of rows, through two DMA buffers
// (one is filled while the other is sent). The rounder makes every area start on an even pixel with an even width
// and height, and the panel size is even, so every window sent here is even too.
static void rotated_flush(esp_lcd_panel_handle_t panel, int rot, const lv_area_t *a, const lv_color_t *src)
{
  const int w = lv_area_get_width(a);
  const int n = lcd_rot_rows(w, ROT_BUF_PX);
  int inFlight = 0, k = 0;
  for (int y = a->y1; y <= a->y2; y += n) {
    int rows = a->y2 - y + 1;
    if (rows > n) rows = n;
    if (inFlight == 2) { xSemaphoreTake(s_rotDone, portMAX_DELAY); inFlight--; }   // this buffer's last send is done
    lcd_win_t o = lcd_rot_chunk(rot, EXAMPLE_LCD_H_RES, EXAMPLE_LCD_V_RES, a->x1, a->x2, a->y1, y, rows,
                                (const uint16_t *)src, (uint16_t *)s_rotBuf[k]);
    panel_write(panel, o.x1, o.y1, o.x2, o.y2, s_rotBuf[k]);
    inFlight++; k ^= 1;
  }
  while (inFlight--) xSemaphoreTake(s_rotDone, portMAX_DELAY);
}
static void example_lvgl_flush_cb(lv_disp_drv_t *drv, const lv_area_t *area, lv_color_t *color_map)
{
  if (lv_disp_flush_is_last(drv)) s_frames++;
  uint32_t d = s_flushDelayUs;
  if (d) esp_rom_delay_us(d);
  esp_lcd_panel_handle_t panel_handle = (esp_lcd_panel_handle_t) drv->user_data;
  if (((area->x1 | area->y1) & 1) || !((area->x2 & area->y2) & 1)) s_oddAreas++;   // should stay 0 (rounder)
  const int rot = drv->rotated;
  if (rot == LV_DISP_ROT_NONE) {
    s_directPending = true;
    panel_write(panel_handle, area->x1, area->y1, area->x2, area->y2, color_map);
    return;   // the DMA interrupt tells LVGL
  }
  rotated_flush(panel_handle, rot, area, color_map);
  lv_disp_flush_ready(drv);
}
void example_lvgl_rounder_cb(struct _lv_disp_drv_t *disp_drv, lv_area_t *area)
{
  uint16_t x1 = area->x1;
  uint16_t x2 = area->x2;

  uint16_t y1 = area->y1;
  uint16_t y2 = area->y2;

  // round the start of coordinate down to the nearest 2M number
  area->x1 = (x1 >> 1) << 1;
  area->y1 = (y1 >> 1) << 1;
  // round the end of coordinate up to the nearest 2N+1 number
  area->x2 = ((x2 >> 1) << 1) + 1;
  area->y2 = ((y2 >> 1) << 1) + 1;
}
static void example_lvgl_touch_cb(lv_indev_drv_t *drv, lv_indev_data_t *data)
{
  uint16_t tp_x,tp_y;
  uint8_t win = getTouch(&tp_x,&tp_y);
  {   // gestures, with the point turned like the picture. Always read: the logging tap zones work with touch off
    int gx = tp_x, gy = tp_y;
    tg_rotate(s_rot, BOARD_LCD_RES, &gx, &gy);
    uint32_t now = lv_tick_get();
    int g = tg_feed(&s_tg, win, gx, gy, now);
    if (g == TG_TAP && gauge_app_alert_showing()) g = TG_NONE;   // that tap dismissed the warning: not counted
    g = tg_taps_feed(&s_taps, g, s_tg.y0, BOARD_LCD_RES, now);
    if (g) g_touch_gesture = g;
  }
  if(win)
  {
    data->point.x = tp_x;
    data->point.y = tp_y;
    data->state = LV_INDEV_STATE_PRESSED;
  }
  else
  {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}