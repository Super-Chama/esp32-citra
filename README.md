# ESP32 Citra

Citra, an animated mascot, living on a palm-sized ESP32 cube with a 240x240
screen. A small anti-aliased vector renderer draws every frame in bands
straight to the panel, at about 49 fps on both cores. A web page controls it
over Bluetooth.

<img src="web/clips/happy.webp" width="240" alt="Citra">

## Hardware

Freenove FNK0112: ESP32 with 4 MB flash and no PSRAM, a 240x240 ST7789 IPS
panel, and a capacitive touch pad on top. Pins are in `main/board.h`.

## Build and flash

Install [ESP-IDF v5.5](https://docs.espressif.com/projects/esp-idf/en/v5.5/esp32/get-started/), then:

```bash
idf.py build
idf.py flash monitor
```

## Control

Open the [control page](https://super-chama.github.io/esp32-citra/), click
**Connect** and pick Citra. It needs Web Bluetooth: Chrome or Edge on
Windows, macOS, ChromeOS or Android. On Linux, turn on
`chrome://flags/#enable-experimental-web-platform-features` first. Firefox
and Safari don't support it.

**Follow me** turns on the camera and makes Citra look at the closest face.
Detection runs in the browser with MediaPipe's face detector, fetched from
jsDelivr on first use (about 4 MB); the video never leaves the page. Looks go
out at most four times a second and only when the face moves, so Citra still
hangs up while you sit still and the next move reconnects (about 2 s). `GAIN`
in `web/app.js` sets how far the eyes travel.

Press `` ` `` or the console button in the corner for a debug console that
logs every connect, write, status read and retry with timings.

On the cube, tap the pad to poke Citra (or wake it), hold it for 3 s to put
it to sleep.

## Bluetooth protocol

Citra advertises as `Citra`, takes one connection at a time and needs no
pairing.

| | UUID | |
|---|---|---|
| Service | `1e90ae01-6745-481a-bfbc-5f6f22178d4c` | |
| Command | `1e90ae02-6745-481a-bfbc-5f6f22178d4c` | write, one command per line |
| Status | `1e90ae03-6745-481a-bfbc-5f6f22178d4c` | read and notify |

Commands: `play <clip>`, `poke spin|bounce|nod`, `look <x> <y>` (each -1 to
1), `look off`, `tap`. Status reads `clip <name>` or `err <command>`.

Clients connect, write and leave. Citra hangs up 2 s after the last command
or status read (5 s after connecting if nothing arrives), so the next client
can connect.

## Layout

```text
main/               app loop, BLE, ST7789 and touch drivers
components/citra/   renderer and rig in portable C; citra_data.h is generated
tests/host.c        renders on a PC and checks against tests/oracle.h
tools/              data generator and clip preview renderer
web/                control page, deployed to GitHub Pages by .github/workflows/pages.yml
```

## Tests

```bash
gcc -O2 -std=c11 -fsingle-precision-constant -fno-math-errno -o citra tests/host.c -lm
./citra                          # oracle checks and a transition sweep
./citra still idle 1.2 idle.ppm  # render one frame
```
