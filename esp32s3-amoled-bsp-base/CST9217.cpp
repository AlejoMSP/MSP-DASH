// SPDX-License-Identifier: MIT
// Copyright (c) 2026 AlejoMSP
// Touch for the 1.75" board (CST9217 on I2C). Same API as FT3168.cpp (FT3168.h: Touch_Init, getTouch); only one of the
// two is built, by the board profile (board.h).
#include "board.h"
#if defined(BOARD_TOUCH_CST9217)
#include "FT3168.h"
#include "cst9217.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define TOUCH_I2C_PORT I2C_NUM_0

void Touch_Init(void)
{
  i2c_config_t conf = {};
  conf.mode = I2C_MODE_MASTER;
  conf.sda_io_num = BOARD_TOUCH_SDA;
  conf.scl_io_num = BOARD_TOUCH_SCL;
  conf.sda_pullup_en = GPIO_PULLUP_ENABLE;
  conf.scl_pullup_en = GPIO_PULLUP_ENABLE;
  conf.master.clk_speed = 300 * 1000;
  ESP_ERROR_CHECK(i2c_param_config(TOUCH_I2C_PORT, &conf));
  ESP_ERROR_CHECK(i2c_driver_install(TOUCH_I2C_PORT, conf.mode, 0, 0, 0));
#if BOARD_TOUCH_RST >= 0
  gpio_reset_pin((gpio_num_t)BOARD_TOUCH_RST);
  gpio_set_direction((gpio_num_t)BOARD_TOUCH_RST, GPIO_MODE_OUTPUT);
  gpio_set_level((gpio_num_t)BOARD_TOUCH_RST, 0);
  vTaskDelay(pdMS_TO_TICKS(10));
  gpio_set_level((gpio_num_t)BOARD_TOUCH_RST, 1);
  vTaskDelay(pdMS_TO_TICKS(60));   // the chip needs a moment after reset before it answers
#endif
}

uint8_t getTouch(uint16_t *x, uint16_t *y)
{
  const uint8_t cmd[2] = { CST9217_READ_CMD >> 8, CST9217_READ_CMD & 0xFF };
  uint8_t buf[CST9217_FRAME] = {0};
  if (i2c_master_write_read_device(TOUCH_I2C_PORT, CST9217_ADDR, cmd, 2, buf, sizeof buf, pdMS_TO_TICKS(20)) != ESP_OK) return 0;
  const uint8_t ack[3] = { CST9217_READ_CMD >> 8, CST9217_READ_CMD & 0xFF, CST9217_ACK };
  i2c_master_write_to_device(TOUCH_I2C_PORT, CST9217_ADDR, ack, 3, pdMS_TO_TICKS(20));
#ifndef BOARD_TOUCH_MIRROR_X
#define BOARD_TOUCH_MIRROR_X 0
#endif
#ifndef BOARD_TOUCH_MIRROR_Y
#define BOARD_TOUCH_MIRROR_Y 0
#endif
  return (uint8_t)cst9217_parse(buf, BOARD_LCD_RES, BOARD_TOUCH_MIRROR_X, BOARD_TOUCH_MIRROR_Y, x, y);
}
#endif
