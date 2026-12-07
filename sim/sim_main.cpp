// Host simulator. Reads protocol lines on stdin exactly like the CYD reads
// its serial port, and writes the device's replies to stdout. Lines whose
// type starts with "_" are simulator controls (time, touch, screenshots).
#include "app.h"
#include <lvgl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>

static uint32_t now_ms = 0;
static uint16_t fb[SCREEN_W * SCREEN_H];
static bool pressed = false;
static int32_t px = 0, py = 0;

uint32_t plat_millis() { return now_ms; }
void plat_send_line(const char *json) { printf("%s\n", json); fflush(stdout); }
void plat_set_backlight(uint8_t pct) { printf("{\"type\":\"_backlight\",\"pct\":%u}\n", pct); fflush(stdout); }
void plat_save_settings(const Settings &s)
{
    printf("{\"type\":\"_saved\",\"color_art\":%s,\"night_from\":%u,\"night_to\":%u}\n",
           s.color_art ? "true" : "false", s.night_from, s.night_to);
    fflush(stdout);
}
void plat_set_wifi(const char *ssid, const char *) { printf("{\"type\":\"_wifi\",\"ssid\":\"%s\"}\n", ssid); fflush(stdout); }
uint32_t plat_free_heap() { return 0; }
uint32_t plat_min_free_heap() { return 0; }
const char *plat_link() { return "USB"; }

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px_map)
{
    const uint16_t *src = (const uint16_t *)px_map;
    for (int y = a->y1; y <= a->y2; y++)
        for (int x = a->x1; x <= a->x2; x++) fb[y * SCREEN_W + x] = *src++;
    lv_display_flush_ready(d);
}

static void touch_cb(lv_indev_t *, lv_indev_data_t *data)
{
    data->point.x = px;
    data->point.y = py;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void step(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 5) {
        now_ms += 5;
        app_tick();
        lv_timer_handler();
    }
}

static void shot(const char *path)
{
    lv_refr_now(nullptr);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", SCREEN_W, SCREEN_H);
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        uint16_t c = fb[i];
        uint8_t rgb[3] = {(uint8_t)(((c >> 11) & 0x1F) * 255 / 31), (uint8_t)(((c >> 5) & 0x3F) * 255 / 63),
                          (uint8_t)((c & 0x1F) * 255 / 31)};
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void wav(const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return;
    uint32_t n = CHIME_SAMPLES, bytes = n * 2, rate = CHIME_RATE, brate = rate * 2, riff = 36 + bytes, fmt = 16;
    uint16_t pcm = 1, ch = 1, align = 2, bits = 16;
    fwrite("RIFF", 1, 4, f); fwrite(&riff, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    fwrite(&fmt, 4, 1, f); fwrite(&pcm, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f);
    fwrite(&brate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&bytes, 4, 1, f);
    for (uint32_t i = 0; i < n; i++) { int16_t s = chime_sample(i); fwrite(&s, 2, 1, f); }
    fclose(f);
}

static long num(const std::string &s, const char *key)
{
    size_t p = s.find(std::string("\"") + key + "\":");
    return p == std::string::npos ? 0 : strtol(s.c_str() + p + strlen(key) + 3, nullptr, 10);
}

static std::string str(const std::string &s, const char *key)
{
    size_t p = s.find(std::string("\"") + key + "\":\"");
    if (p == std::string::npos) return "";
    p += strlen(key) + 4;
    return s.substr(p, s.find('"', p) - p);
}

int main()
{
    lv_init();
    lv_tick_set_cb(plat_millis);
    lv_display_t *disp = lv_display_create(SCREEN_W, SCREEN_H);
    static uint8_t buf[SCREEN_W * 20 * 2];
    lv_display_set_buffers(disp, buf, nullptr, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, touch_cb);

    Settings s;
    app_start(s);
    step(5);

    char *line = nullptr;
    size_t cap = 0;
    ssize_t len;
    while ((len = getline(&line, &cap, stdin)) > 0) {
        while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
        std::string l(line);
        if (l.rfind("{\"type\":\"_", 0) == 0) {
            std::string t = str(l, "type");
            if (t == "_advance") step((uint32_t)num(l, "ms"));
            else if (t == "_shot") shot(str(l, "path").c_str());
            else if (t == "_wav") wav(str(l, "path").c_str());
            else if (t == "_press") { px = num(l, "x"); py = num(l, "y"); pressed = true; }
            else if (t == "_release") pressed = false;
            else if (t == "_mem") {
                lv_mem_monitor_t m;
                lv_mem_monitor(&m);
                printf("{\"type\":\"_mem\",\"lv_total\":%u,\"lv_free\":%u,\"lv_max_used\":%u,\"lv_frag\":%u}\n",
                       (unsigned)m.total_size, (unsigned)m.free_size, (unsigned)m.max_used, (unsigned)m.frag_pct);
            } else if (t == "_quit") break;
            printf("{\"type\":\"_ok\"}\n");
            fflush(stdout);
        } else {
            app_handle_line(line, (size_t)len);
            step(5);
        }
    }
    free(line);
    return 0;
}
