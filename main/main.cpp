#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_random.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "ble.h"
#include "board.h"
#include "st7789.h"
#include "touch.h"
extern "C" {
#include "gfx.h"
#include "rig.h"
}

static const char* TAG = "citra";
static SemaphoreHandle_t s_spi, s_go, s_done;
static int s_next_band;               // shared by both cores while a frame renders
static gfx_band *s_band0, *s_band1;   // without s_band1, core 0 renders alone

static void flush(int y0, int y1, const uint16_t* px)
{
    xSemaphoreTake(s_spi, portMAX_DELAY);
    st7789::blit(0, y0, SCREEN_W - 1, y1, px);
    xSemaphoreGive(s_spi);
}

static void render_task(void*)
{
    for (;;) {
        xSemaphoreTake(s_go, portMAX_DELAY);
        gfx_render_bands(s_band1, &s_next_band, RIG_BG_TOP, RIG_BG_BOTTOM, flush);
        xSemaphoreGive(s_done);
    }
}

// Both cores take bands from s_next_band until the frame is done, so the core
// that is less busy with the radio draws more of it.
static void render_frame()
{
    s_next_band = 0;
    if (s_band1) xSemaphoreGive(s_go);
    gfx_render_bands(s_band0, &s_next_band, RIG_BG_TOP, RIG_BG_BOTTOM, flush);
    if (s_band1) xSemaphoreTake(s_done, portMAX_DELAY);
}

static void reply(const char* msg)
{
    ESP_LOGI(TAG, "%s", msg);
    ble::notify(msg);
}

static void command(char* line)
{
    char* arg = strchr(line, ' ');
    if (arg) *arg++ = 0;
    else arg = line + strlen(line);
    bool ok = true;
    if (!strcmp(line, "play")) ok = rig_play(arg);
    else if (!strcmp(line, "poke")) ok = rig_poke(arg);
    else if (!strcmp(line, "tap")) rig_tap();
    else if (!strcmp(line, "look")) {
        float x, y;
        if (sscanf(arg, "%f %f", &x, &y) == 2 && std::isfinite(x) && std::isfinite(y)) rig_look(1, x, y);
        else rig_look(0, 0, 0);
    } else ok = false;
    if (!ok) {
        char msg[80];
        snprintf(msg, sizeof msg, "err %s %s", line, arg);
        reply(msg);
    }
}

extern "C" void app_main()
{
    st7789::init();
    touch::init();
    rig_init(esp_random());
    s_spi = xSemaphoreCreateMutex();
    s_go = xSemaphoreCreateBinary();
    s_done = xSemaphoreCreateBinary();
    // The two 46 KB band buffers go first, before BLE fragments the heap.
    s_band0 = gfx_band_new();
    s_band1 = gfx_band_new();
    ble::start("Citra");
    if (s_band1) xTaskCreatePinnedToCore(render_task, "render", 4096, nullptr, 5, nullptr, 1);
    else ESP_LOGW(TAG, "rendering on one core: no memory for a second band");

    const char* shown = nullptr;
    bool lit = false;
    int64_t last = esp_timer_get_time(), stats_at = last;
    int frames = 0;
    for (;;) {
        char cmd[64];
        while (ble::take(cmd, sizeof cmd)) command(cmd);

        const int64_t now = esp_timer_get_time();
        switch (touch::poll(now / 1000)) {
        case touch::Gesture::tap: rig_tap(); break;
        case touch::Gesture::hold: rig_play("sleep"); break;
        case touch::Gesture::none: break;
        }
        rig_tick(std::min((now - last) / 1e6f, 0.1f));
        last = now;
        render_frame();
        if (!lit) {   // after the first frame, so the panel never shows garbage
            st7789::backlight_on();
            lit = true;
        }

        if (rig_clip() != shown) {
            shown = rig_clip();
            char msg[32];
            snprintf(msg, sizeof msg, "clip %s", shown);
            reply(msg);
        }
        if (++frames, now - stats_at > 10000000) {
            ESP_LOGI(TAG, "%.1f fps, heap %u (lowest %u), dropped %d", frames * 1e6f / (now - stats_at),
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                     (unsigned)heap_caps_get_minimum_free_size(MALLOC_CAP_8BIT), gfx_dropped());
            stats_at = now;
            frames = 0;
        }
        vTaskDelay(1);   // let the idle task run
    }
}
