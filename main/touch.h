#pragma once
#include <cstdint>

namespace touch {

enum class Gesture { none, tap, hold };

// Calibrates against the untouched pad for ~400 ms.
void init();

// Call every frame. A hold fires once, while still held, and is not also a tap.
Gesture poll(uint32_t now_ms);

} // namespace touch
