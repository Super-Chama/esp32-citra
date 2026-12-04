// Freenove FNK0112: ESP32 without PSRAM, 240x240 ST7789, one touch pad on top.
#pragma once

#define SCREEN_W 240
#define SCREEN_H 240

#define PIN_LCD_SCLK 14
#define PIN_LCD_MOSI 13
#define PIN_LCD_DC 2
#define PIN_LCD_CS 15
#define LCD_SPI_HOST SPI2_HOST
#define LCD_SPI_HZ (80 * 1000 * 1000)   // SCLK and MOSI are HSPI's IO_MUX pins

#define PIN_BACKLIGHT 19   // active low
#define PIN_PANEL_VDD 21   // active low

#define TOUCH_PAD TOUCH_PAD_NUM9   // GPIO32
#define TOUCH_TAP_MAX_MS 600
#define TOUCH_HOLD_MS 3000
