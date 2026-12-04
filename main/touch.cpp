#include "touch.h"

#include <driver/touch_pad.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include "board.h"

namespace touch {

static uint16_t s_baseline, s_delta;
static bool s_down, s_held;
static uint32_t s_since;

static uint16_t read()
{
    uint16_t v = 0;
    touch_pad_read_filtered(TOUCH_PAD, &v);
    return v;
}

void init()
{
    ESP_ERROR_CHECK(touch_pad_init());
    touch_pad_set_voltage(TOUCH_HVOLT_2V7, TOUCH_LVOLT_0V5, TOUCH_HVOLT_ATTEN_1V);
    touch_pad_config(TOUCH_PAD, 0);
    touch_pad_filter_start(10);
    vTaskDelay(pdMS_TO_TICKS(200));   // let the IIR filter settle
    uint32_t sum = 0;
    for (int i = 0; i < 16; i++) {
        sum += read();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_baseline = sum / 16;
    s_delta = s_baseline / 8 ? s_baseline / 8 : 1;
}

Gesture poll(uint32_t now_ms)
{
    const uint16_t v = read();
    const bool down = v + s_delta < s_baseline || v > s_baseline + s_delta;
    Gesture g = Gesture::none;
    if (down && !s_down) {
        s_since = now_ms;
        s_held = false;
    }
    if (down && !s_held && now_ms - s_since >= TOUCH_HOLD_MS) {
        s_held = true;
        g = Gesture::hold;
    }
    if (!down && s_down && !s_held && now_ms - s_since < TOUCH_TAP_MAX_MS) g = Gesture::tap;
    s_down = down;
    return g;
}

} // namespace touch
