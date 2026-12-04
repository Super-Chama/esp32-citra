#pragma once
#include <cstdint>

namespace st7789 {

// Powers the panel and initialises it with the backlight off.
void init();
void backlight_on();

// Queues big-endian RGB565 pixels for DMA and returns. Keep `data` untouched
// until the next blit() returns. Not thread-safe.
void blit(int x1, int y1, int x2, int y2, const uint16_t* data);

} // namespace st7789
