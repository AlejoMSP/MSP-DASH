# Third-party code and assets

Everything in this repository is under the MIT license in `LICENSE` (software, the hub board files in
`hardware/hub-board/` and the enclosure in `hardware/enclosure/`), except the files below. They keep their
own licenses and carry no MIT tag.

| Files | From | License |
|---|---|---|
| `esp32s3-amoled-bsp-base/esp_lcd_sh8601.c`, `esp_lcd_sh8601.h` | Espressif Systems (AMOLED panel driver) | Apache-2.0 (header in the files) |
| `esp32s3-amoled-bsp-base/FT3168.cpp`, `FT3168.h`, `sd_storage.cpp`, `sd_storage.h` | Based on Waveshare's ESP32-S3-Touch-AMOLED-1.43 examples | Waveshare's example terms |
| `esp32s3-amoled-bsp-base/cst9217.h`, `CST9217.cpp`, `board_175.h` (the CST9217 read and acknowledge steps; the 1.75" pins) | Written for this project from SensorLib's TouchDrvCST92xx (Lewis He) and Waveshare's ESP32-S3-Touch-AMOLED-1.75 pin_config.h and hardware reference | MIT (SensorLib); the pin numbers are facts of Waveshare's board |
| `lvgl-config/lv_conf.h` | LVGL 8.4.0 config template, via Waveshare's examples | MIT (LVGL) |
| `esp32s3-amoled-bsp-base/font_digits_*.c`, `font_text_*.c` | Montserrat font, converted with lv_font_conv (`tools/gen_fonts.sh`) | SIL Open Font License 1.1 |
| `esp32s3-amoled-bsp-base/font_icons_*.c`, `gauge_icons.h`, `gauge_icons_js.h`, `esp32-input/oled_icons.h` | Material Design Icons 7.4.47 (pictogrammers.com), made by `tools/icons/` | Apache-2.0 |

Libraries installed by the setup steps in `PREREQUISITES.md` (LVGL, ArduinoJson, the ESP32 Arduino core and the
rest) are not in this repository and stay under their own licenses.
