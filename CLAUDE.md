# CLAUDE.md

ESP32 Citra: an animated mascot on a Freenove FNK0112 (ESP32, 4 MB flash, no
PSRAM, 240x240 ST7789, one touch pad), controlled over BLE from `web/`.
ESP-IDF v5.5, no Arduino. See README.md for the layout and protocol.

## Commands

```bash
source ~/esp/esp-idf-v5.5/export.sh
idf.py build
idf.py -p /dev/ttyUSB0 flash monitor
gcc -O2 -std=c11 -fsingle-precision-constant -fno-math-errno -o /tmp/citra tests/host.c -lm && /tmp/citra
node tools/gen_citra_data.mjs <rig page index.html>   # regenerates citra_data.h and tests/oracle.h
python3 tools/previews.py                             # re-renders web/clips/*.webp
python3 -m http.server -d web 8000                    # the page locally (Web Bluetooth works on localhost)
```

## Rules

- `components/citra` stays portable C with no ESP-IDF includes: `tests/host.c`
  compiles it on a PC. Never edit `citra_data.h` by hand.
- The main loop and a core-1 task render bands together; the BLE stack runs
  on core 1. Free heap is about 33 KB: budget RAM carefully.
- BLE clients connect, write and leave; Citra hangs up idle clients. Never
  hold a link open.
- ASCII only in code, strings and the page.
- Don't re-enable `CONFIG_ESP_BROWNOUT_DET`: USB power dips reset the board.
- `sdkconfig.defaults` changes need `rm sdkconfig` before rebuilding.
- The CH340 port reboots the board when opened; stop any monitor before
  flashing.

## Explanations

Audience: beginner. After changing firmware, explain each change in simple
terms: where it is, why it is needed, and what it does on the device. If the
user asks to skip explanations, set this to expert and only report changes.
