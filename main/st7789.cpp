#include "st7789.h"

#include <driver/gpio.h>
#include <driver/spi_master.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "board.h"

namespace st7789 {

static spi_device_handle_t s_spi;

static void IRAM_ATTR set_dc(spi_transaction_t* t)
{
    gpio_set_level((gpio_num_t)PIN_LCD_DC, (int)(intptr_t)t->user);
}

static void send(bool data, const void* bytes, int len)
{
    spi_transaction_t t = {};
    t.length = 8 * len;
    t.tx_buffer = bytes;
    t.user = (void*)(intptr_t)data;
    ESP_ERROR_CHECK(spi_device_polling_transmit(s_spi, &t));
}

static void cmd(uint8_t c) { send(false, &c, 1); }
static void data(uint8_t d) { send(true, &d, 1); }

static void set_window(int x0, int y0, int x1, int y1)
{
    const uint8_t cols[] = { uint8_t(x0 >> 8), uint8_t(x0), uint8_t(x1 >> 8), uint8_t(x1) };
    const uint8_t rows[] = { uint8_t(y0 >> 8), uint8_t(y0), uint8_t(y1 >> 8), uint8_t(y1) };
    cmd(0x2A); send(true, cols, 4);   // CASET
    cmd(0x2B); send(true, rows, 4);   // RASET
    cmd(0x2C);                        // RAMWR
}

void init()
{
    gpio_config_t io = {};
    io.mode = GPIO_MODE_OUTPUT;
    io.pin_bit_mask = (1ULL << PIN_LCD_DC) | (1ULL << PIN_BACKLIGHT) | (1ULL << PIN_PANEL_VDD);
    ESP_ERROR_CHECK(gpio_config(&io));
    gpio_set_level((gpio_num_t)PIN_BACKLIGHT, 1);
    gpio_set_level((gpio_num_t)PIN_PANEL_VDD, 0);

    spi_bus_config_t bus = {};
    bus.mosi_io_num = PIN_LCD_MOSI;
    bus.miso_io_num = -1;
    bus.sclk_io_num = PIN_LCD_SCLK;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = SCREEN_W * SCREEN_H * 2;
    ESP_ERROR_CHECK(spi_bus_initialize(LCD_SPI_HOST, &bus, SPI_DMA_CH_AUTO));

    spi_device_interface_config_t dev = {};
    dev.clock_speed_hz = LCD_SPI_HZ;
    dev.spics_io_num = PIN_LCD_CS;
    dev.queue_size = 7;
    dev.pre_cb = set_dc;
    ESP_ERROR_CHECK(spi_bus_add_device(LCD_SPI_HOST, &dev, &s_spi));
    ESP_ERROR_CHECK(spi_device_acquire_bus(s_spi, portMAX_DELAY));   // sole device on the bus

    // No reset line is wired, so start with a software reset.
    cmd(0x01); vTaskDelay(pdMS_TO_TICKS(150));   // SWRESET
    cmd(0x11); vTaskDelay(pdMS_TO_TICKS(120));   // SLPOUT
    cmd(0x3A); data(0x55);                       // COLMOD: RGB565
    cmd(0x36); data(0x00);                       // MADCTL
    cmd(0x21);                                   // INVON: this IPS panel needs inverted colours
    cmd(0x13);                                   // NORON
    cmd(0x29); vTaskDelay(pdMS_TO_TICKS(10));    // DISPON
}

void backlight_on()
{
    gpio_set_level((gpio_num_t)PIN_BACKLIGHT, 0);
}

void blit(int x1, int y1, int x2, int y2, const uint16_t* data)
{
    static spi_transaction_t px;
    static bool pending;
    const int w = x2 - x1 + 1, h = y2 - y1 + 1;
    if (w <= 0 || h <= 0) return;
    if (pending) {   // polling transfers may only start once the queue is empty
        spi_transaction_t* done;
        ESP_ERROR_CHECK(spi_device_get_trans_result(s_spi, &done, portMAX_DELAY));
        pending = false;
    }
    set_window(x1, y1, x2, y2);
    px = {};
    px.length = 8 * w * h * 2;
    px.tx_buffer = data;
    px.user = (void*)1;
    ESP_ERROR_CHECK(spi_device_queue_trans(s_spi, &px, portMAX_DELAY));
    pending = true;
}

} // namespace st7789
