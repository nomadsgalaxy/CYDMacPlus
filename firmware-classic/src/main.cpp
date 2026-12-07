// Tiny Mac Classic: a Mac Plus (umac + Musashi) on the ESP32-2432S028R.
//
// Core 1 runs the 68000 in loop(). Core 0 runs one task that draws the Mac
// framebuffer on the panel, turns touch into mouse events and talks to the
// Mac helper over USB serial (bridge.cpp).
//
// The touch read and panel setup follow ../firmware/src/main.cpp, which is
// adapted from tobymarks/esp32-ai-monitor (MIT), see NOTICE.
#include <Arduino.h>
#include <Preferences.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <esp32/rom/crc.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <mbedtls/base64.h>
#include "classic.h"
extern "C" {
#include "umac.h"
}

#ifndef TINYMAC_ROTATION
#define TINYMAC_ROTATION 1
#endif

static const int PIN_BL = 21;
static const int PIN_BOOT = 0;
static const int PIN_LED_R = 4, PIN_LED_G = 16, PIN_LED_B = 17;  // active low
static const int PIN_TOUCH_CLK = 25, PIN_TOUCH_MISO = 39, PIN_TOUCH_MOSI = 32, PIN_TOUCH_CS = 33;
static const int LCD_W = 320, LCD_H = 240;

static_assert(FB_START % 256 == 0, "framebuffer must start on a RAM page");
// The framebuffer buffer is rounded up to whole pages; the guest RAM just
// past the end of the screen lives in its tail.
static const uint32_t FB_PAGES = (FB_SIZE + 255) >> RAM_PAGE_SHIFT;
static const int FB_ROW = DISP_WIDTH / 8;
static const uint32_t CAPS = MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL;
static const size_t HEAP_RESERVE = 16 * 1024;  // left for serial, JSON and the core-0 task

static TFT_eSPI tft;
static SPIClass touch_spi(HSPI);
static Preferences prefs;
static uint8_t *fb;
static disc_descr_t discs[DISC_NUM_DRIVES];
static uint32_t boot_ms;

// ---------------------------------------------------------------- assets

// Written by tools/prepare_assets.py after the 128 KB patched ROM.
struct __attribute__((packed)) RomHeader {
    char magic[8];  // "TMACROM1"
    uint32_t orig_checksum, crc32;
    uint16_t width, height, memsize_kb, pad;
};
// First 4 KB of the macdisk partition; the image starts at 0x1000.
struct __attribute__((packed)) DiskHeader {
    char magic[8];  // "TMACDSK1"
    uint32_t size, crc32;
};

static const char *asset_error = nullptr;
static char asset_msg[160];

static const void *map_partition(const char *name, size_t size)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, name);
    if (!p || size > p->size) return nullptr;
    const void *ptr = nullptr;
    spi_flash_mmap_handle_t h;
    if (esp_partition_mmap(p, 0, size, SPI_FLASH_MMAP_DATA, &ptr, &h) != ESP_OK) return nullptr;
    return ptr;
}

static const uint8_t *load_rom()
{
    const uint8_t *rom = (const uint8_t *)map_partition("macrom", 0x20000 + sizeof(RomHeader));
    if (!rom) return asset_error = "no macrom partition", nullptr;
    RomHeader h;
    memcpy(&h, rom + 0x20000, sizeof(h));
    if (memcmp(h.magic, "TMACROM1", 8)) return asset_error = "no ROM flashed (run tools/prepare_assets.py --flash)", nullptr;
    uint32_t crc = crc32_le(0, rom, 0x20000);
    Serial.printf("[classic] ROM: original checksum %08X, patched for %ux%u %uK, crc %08X (stored %08X)\n",
                  (unsigned)h.orig_checksum, h.width, h.height, h.memsize_kb, (unsigned)crc, (unsigned)h.crc32);
    if (crc != h.crc32) return asset_error = "ROM partition is corrupt (crc mismatch)", nullptr;
    if (h.width != DISP_WIDTH || h.height != DISP_HEIGHT || h.memsize_kb != UMAC_MEMSIZE) {
        snprintf(asset_msg, sizeof(asset_msg), "ROM is patched for %ux%u %uK, firmware wants %ux%u %uK", h.width,
                 h.height, h.memsize_kb, DISP_WIDTH, DISP_HEIGHT, UMAC_MEMSIZE);
        return asset_error = asset_msg, nullptr;
    }
    return rom;
}

static const uint8_t *load_disk(uint32_t *size)
{
    const uint8_t *hp = (const uint8_t *)map_partition("macdisk", 0x1000);
    if (!hp) return asset_error = "no macdisk partition", nullptr;
    DiskHeader h;
    memcpy(&h, hp, sizeof(h));
    if (memcmp(h.magic, "TMACDSK1", 8)) {
        Serial.println("[classic] no disk flashed: the Mac will show the disk-with-a-question-mark");
        *size = 0;
        return nullptr;
    }
    const uint8_t *d = (const uint8_t *)map_partition("macdisk", 0x1000 + h.size);
    if (!d) return asset_error = "disk image bigger than its partition", nullptr;
    uint32_t t = millis();
    uint32_t crc = crc32_le(0, d + 0x1000, h.size);
    Serial.printf("[classic] disk: %u bytes, crc %08X (stored %08X), checked in %u ms\n", (unsigned)h.size,
                  (unsigned)crc, (unsigned)h.crc32, (unsigned)(millis() - t));
    if (crc != h.crc32) return asset_error = "disk partition is corrupt (crc mismatch)", nullptr;
    *size = h.size;
    return d + 0x1000;
}

// Called by umac when the guest ejects a disc; the default resets the machine.
extern "C" void umac_disc_ejected(void) {}

// ---------------------------------------------------------------- guest RAM

static size_t ram_chunks = 0;

static bool alloc_guest_ram()
{
    fb = (uint8_t *)heap_caps_malloc(FB_PAGES << RAM_PAGE_SHIFT, CAPS);
    if (!fb) return false;
    memset(fb, 0, FB_PAGES << RAM_PAGE_SHIFT);
    const uint32_t fb_first = FB_START >> RAM_PAGE_SHIFT, fb_pages = FB_PAGES;
    for (uint32_t i = 0; i < fb_pages; i++) umac_ram_pages[fb_first + i] = fb + (i << RAM_PAGE_SHIFT);

    uint32_t page = 0;
    while (page < RAM_PAGES) {
        if (page == fb_first) {
            page += fb_pages;
            continue;
        }
        uint32_t want = (page < fb_first ? fb_first : RAM_PAGES) - page;  // pages up to the next hole
        size_t free_now = heap_caps_get_free_size(CAPS);
        size_t largest = heap_caps_get_largest_free_block(CAPS);
        if (free_now < HEAP_RESERVE + 256) break;
        size_t take = largest > 32 ? (largest - 32) & ~(size_t)255 : 0;
        if (take > free_now - HEAP_RESERVE) take = (free_now - HEAP_RESERVE) & ~(size_t)255;
        if (take > (size_t)want << RAM_PAGE_SHIFT) take = (size_t)want << RAM_PAGE_SHIFT;
        if (take < 256) break;
        uint8_t *blk = (uint8_t *)heap_caps_malloc(take, CAPS);
        if (!blk) break;
        memset(blk, 0, take);
        Serial.printf("[classic] guest RAM chunk %u: %u bytes at %p (pages %u-%u)\n", (unsigned)ram_chunks,
                      (unsigned)take, blk, (unsigned)page, (unsigned)(page + (take >> RAM_PAGE_SHIFT) - 1));
        ram_chunks++;
        for (size_t off = 0; off < take; off += 256) umac_ram_pages[page++] = blk + off;
    }
    if (page < RAM_PAGES) {
        Serial.printf("[classic] FAIL: only %u of %u KB guest RAM fits (free %u, largest %u, reserve %u)\n",
                      (unsigned)(page / 4), (unsigned)UMAC_MEMSIZE, (unsigned)heap_caps_get_free_size(CAPS),
                      (unsigned)heap_caps_get_largest_free_block(CAPS), (unsigned)HEAP_RESERVE);
        return false;
    }
    return true;
}

// Guest low memory, valid once the ROM has set it up.
static uint16_t guest_rd16(uint32_t a) { return RAM_RD16(a); }

// ---------------------------------------------------------------- mouse

// Absolute positioning: write the cursor straight into the Mac's low-memory
// mouse globals (MTemp, RawMouse) and set CrsrNew, the same trick Mini vMac
// uses. The button goes through umac's VIA emulation.
struct MouseEv {
    int16_t x, y;  // x < 0: no move
    int8_t btn;    // -1: no change
};
static QueueHandle_t mouse_q;
static volatile int16_t cursor_x = DISP_WIDTH / 2, cursor_y = DISP_HEIGHT / 2;

static void post_mouse(int x, int y, int btn)
{
    if (x >= 0) {
        x = constrain(x, 0, DISP_WIDTH - 1);
        y = constrain(y, 0, DISP_HEIGHT - 1);
        cursor_x = x;
        cursor_y = y;
    }
    MouseEv e = {(int16_t)x, (int16_t)y, (int8_t)btn};
    xQueueSend(mouse_q, &e, 0);
}

// Runs on core 1 once per guest vsync. Moves are coalesced; a button change
// ends the batch so the Mac sees every press and release for at least a tick.
static void apply_mouse()
{
    static int hold = 0;
    if (hold) {
        hold--;
        return;
    }
    MouseEv e;
    while (xQueueReceive(mouse_q, &e, 0)) {
        if (e.x >= 0) {
            RAM_WR16(0x828, e.y);
            RAM_WR16(0x82A, e.x);
            RAM_WR16(0x82C, e.y);
            RAM_WR16(0x82E, e.x);
            RAM_WR8(0x8CE, RAM_RD8(0x8CF));
        }
        if (e.btn >= 0) {
            umac_mouse(0, 0, e.btn);
            hold = 1;
            return;
        }
    }
}

// ---------------------------------------------------------------- touch

static int cal_x0 = 300, cal_x1 = 3800, cal_y0 = 200, cal_y1 = 3700;  // raw at screen 0 and max
static volatile bool touch_raw_log = false;

static bool touch_read_raw(int *rx, int *ry, int *z)
{
    touch_spi.beginTransaction(SPISettings(2000000, MSBFIRST, SPI_MODE0));
    digitalWrite(PIN_TOUCH_CS, LOW);
    touch_spi.transfer(0xB0);
    int32_t z1 = touch_spi.transfer16(0xC0) >> 3;
    int32_t z2 = touch_spi.transfer16(0) >> 3;
    int32_t pressure = 4095 + z1 - z2;
    int sx = 0, sy = 0;
    if (pressure > 250) {
        // Four samples each, keep the middle two: resistive panels are noisy.
        int xs[4], ys[4];
        for (int i = 0; i < 4; i++) {
            touch_spi.transfer(0xD0);
            xs[i] = touch_spi.transfer16(0xD0) >> 3;
            touch_spi.transfer(0x90);
            ys[i] = touch_spi.transfer16(0x90) >> 3;
        }
        std::sort(xs, xs + 4);
        std::sort(ys, ys + 4);
        sx = (xs[1] + xs[2]) / 2;
        sy = (ys[1] + ys[2]) / 2;
    }
    touch_spi.transfer(0x80);  // power down, keep PENIRQ enabled
    digitalWrite(PIN_TOUCH_CS, HIGH);
    touch_spi.endTransaction();
    *z = pressure;
    *rx = sx;
    *ry = sy;
    return pressure > 250 && sx > 100 && sx < 4000 && sy > 100 && sy < 4000;
}

// In landscape the touch axes are swapped: screen x follows raw y.
static void raw_to_screen(int rx, int ry, int *x, int *y)
{
    *x = constrain((ry - cal_x0) * (LCD_W - 1) / (cal_x1 - cal_x0), 0, LCD_W - 1);
    *y = constrain((rx - cal_y0) * (LCD_H - 1) / (cal_y1 - cal_y0), 0, LCD_H - 1);
}

void classic_set_touch_cal(int x0, int x1, int y0, int y1)
{
    if (x0 == x1 || y0 == y1) return;
    cal_x0 = x0, cal_x1 = x1, cal_y0 = y0, cal_y1 = y1;
    int c[4] = {x0, x1, y0, y1};
    prefs.putBytes("cal", c, sizeof(c));
    Serial.printf("[touch] calibration x %d..%d y %d..%d saved\n", x0, x1, y0, y1);
}

void classic_touch_raw(bool on) { touch_raw_log = on; }

// Two-point calibration, run before the emulator starts when BOOT is held at
// reset. Each target: press and hold until it turns black, then let go.
static void touch_calibrate()
{
    const int tx[2] = {24, LCD_W - 25}, ty[2] = {24, LCD_H - 25};
    int rawx[2], rawy[2];
    for (int i = 0; i < 2; i++) {
        tft.fillScreen(TFT_WHITE);
        tft.setTextColor(TFT_BLACK, TFT_WHITE);
        tft.drawCentreString("Touch the cross and hold", LCD_W / 2, LCD_H / 2 - 8, 2);
        tft.drawFastHLine(tx[i] - 10, ty[i], 21, TFT_BLACK);
        tft.drawFastVLine(tx[i], ty[i] - 10, 21, TFT_BLACK);
        long sx = 0, sy = 0;
        int n = 0, rx, ry, z;
        while (touch_read_raw(&rx, &ry, &z)) delay(10);  // wait for release first
        while (n < 40) {
            if (touch_read_raw(&rx, &ry, &z)) {
                sx += rx;
                sy += ry;
                n++;
            } else {
                sx = sy = n = 0;  // a lift restarts the sample
            }
            delay(10);
        }
        tft.fillCircle(tx[i], ty[i], 6, TFT_BLACK);
        rawx[i] = sx / n;
        rawy[i] = sy / n;
        while (touch_read_raw(&rx, &ry, &z)) delay(10);
        delay(200);
    }
    // Screen x follows raw y, screen y follows raw x; extrapolate to the edges.
    float kx = float(rawy[1] - rawy[0]) / (tx[1] - tx[0]);
    float ky = float(rawx[1] - rawx[0]) / (ty[1] - ty[0]);
    int x0 = rawy[0] - kx * tx[0], y0 = rawx[0] - ky * ty[0];
    classic_set_touch_cal(x0, x0 + kx * (LCD_W - 1), y0, y0 + ky * (LCD_H - 1));
}

// ---------------------------------------------------------------- view

enum View { VIEW_NATIVE, VIEW_PAN, VIEW_FIT };
static volatile View view = (DISP_WIDTH == LCD_W && DISP_HEIGHT == LCD_H) ? VIEW_NATIVE : VIEW_PAN;
static volatile int view_x = 0, view_y = 0;  // pan origin, guest pixels
static volatile bool full_redraw = true;
static const int FIT_H = DISP_HEIGHT * LCD_W / DISP_WIDTH, FIT_TOP = (LCD_H - FIT_H) / 2;

static void screen_to_guest(int sx, int sy, int *gx, int *gy)
{
    switch (view) {
    case VIEW_NATIVE: *gx = sx, *gy = sy; break;
    case VIEW_PAN: *gx = view_x + sx, *gy = view_y + sy; break;
    case VIEW_FIT:
        *gx = sx * DISP_WIDTH / LCD_W;
        *gy = (sy - FIT_TOP) * DISP_HEIGHT / FIT_H;
        break;
    }
}

void classic_set_view(const char *mode)
{
    if (DISP_WIDTH == LCD_W) return;  // the 320x240 build only has 1:1
    if (!strcmp(mode, "fit")) view = VIEW_FIT;
    else if (!strcmp(mode, "pan")) view = VIEW_PAN;
    full_redraw = true;
}

// ---------------------------------------------------------------- touch gestures
//
// Tap = click where you tap. Press and move more than a few pixels = drag
// (the button stays down). Double-tap: a second tap within 500 ms and 12 px of
// the first lands exactly on the first, so the Mac sees a real double-click
// even though the resistive panel jitters. In the panned view, dragging near
// an edge scrolls the view.

struct Touch {
    bool down = false;
    int sx = 0, sy = 0;
};
static volatile bool inject_active = false;
static Touch injected;

void classic_inject_touch(int x, int y, bool down)
{
    injected.sx = x;
    injected.sy = y;
    injected.down = down;
    inject_active = true;
    Serial.printf("[touch] inject %s %d,%d\n", down ? "down" : "up", x, y);
}

static void touch_task_step()
{
    static int good = 0, bad = 0;
    static bool pressed = false, dragging = false;
    static int start_sx, start_sy, last_tap_gx = -100, last_tap_gy = -100;
    static uint32_t last_tap_ms = 0;

    Touch t;
    if (inject_active) {
        t = injected;
    } else {
        int rx, ry, z;
        t.down = touch_read_raw(&rx, &ry, &z);
        if (t.down) raw_to_screen(rx, ry, &t.sx, &t.sy);
        if (touch_raw_log && t.down) Serial.printf("[touch] raw %d,%d z %d -> %d,%d\n", rx, ry, z, t.sx, t.sy);
    }

    // Debounce: two good samples to press, three missing ones to release.
    if (t.down) good++, bad = 0;
    else bad++, good = 0;

    if (!pressed && good >= 2) {
        pressed = true;
        dragging = false;
        start_sx = t.sx;
        start_sy = t.sy;
        int gx, gy;
        screen_to_guest(t.sx, t.sy, &gx, &gy);
        if (millis() - last_tap_ms < 500 && abs(gx - last_tap_gx) <= 12 && abs(gy - last_tap_gy) <= 12)
            gx = last_tap_gx, gy = last_tap_gy;
        post_mouse(gx, gy, -1);
        post_mouse(-1, -1, 1);
    } else if (pressed && t.down) {
        if (!dragging && (abs(t.sx - start_sx) > 6 || abs(t.sy - start_sy) > 6)) dragging = true;
        if (dragging) {
            if (view == VIEW_PAN) {  // drag at an edge scrolls the view
                int nx = view_x + (t.sx < 16 ? -8 : t.sx > LCD_W - 17 ? 8 : 0);
                int ny = view_y + (t.sy < 16 ? -8 : t.sy > LCD_H - 17 ? 8 : 0);
                nx = constrain(nx, 0, DISP_WIDTH - LCD_W);
                ny = constrain(ny, 0, DISP_HEIGHT - LCD_H);
                if (nx != view_x || ny != view_y) view_x = nx, view_y = ny, full_redraw = true;
            }
            int gx, gy;
            screen_to_guest(t.sx, t.sy, &gx, &gy);
            if (gx != cursor_x || gy != cursor_y) post_mouse(gx, gy, -1);
        }
    } else if (pressed && bad >= 3) {
        pressed = false;
        post_mouse(-1, -1, 0);
        if (!dragging) {
            last_tap_ms = millis();
            last_tap_gx = cursor_x;
            last_tap_gy = cursor_y;
        } else {
            last_tap_ms = 0;
        }
    }
}

// ---------------------------------------------------------------- display

static uint16_t line_buf[LCD_W * 8];
static uint32_t row_hash[DISP_HEIGHT];
static bool row_dirty[DISP_HEIGHT];
static volatile uint32_t frames_drawn = 0, rows_drawn = 0;
static uint16_t gray[5];

static inline int px(int x, int y) { return (fb[y * FB_ROW + (x >> 3)] >> (7 - (x & 7))) & 1; }

static void push_rows(int y, int n)
{
    tft.startWrite();
    tft.setAddrWindow(0, y, LCD_W, n);
    tft.pushColors(line_buf, LCD_W * n, true);
    tft.endWrite();
    rows_drawn += n;
}

// Fills one LCD row in line_buf; returns false if nothing under it changed.
static bool render_row(int ly, uint16_t *out, bool all)
{
    switch (view) {
    case VIEW_NATIVE:
    case VIEW_PAN: {
        int sy = ly + (view == VIEW_PAN ? view_y : 0);
        if (sy >= DISP_HEIGHT || (!all && !row_dirty[sy])) return false;
        int ox = view == VIEW_PAN ? view_x : 0;
        for (int x = 0; x < LCD_W; x++) out[x] = px(ox + x, sy) ? TFT_BLACK : TFT_WHITE;
        return true;
    }
    case VIEW_FIT: {
        int oy = ly - FIT_TOP;
        if (oy < 0 || oy >= FIT_H) {
            if (!all) return false;
            for (int x = 0; x < LCD_W; x++) out[x] = TFT_BLACK;
            return true;
        }
        // 2x2 samples per output pixel, 5 grey levels.
        int sa = (oy * DISP_HEIGHT + DISP_HEIGHT / 4) / FIT_H;
        int sb = (oy * DISP_HEIGHT + DISP_HEIGHT * 3 / 4) / FIT_H;
        if (sb >= DISP_HEIGHT) sb = DISP_HEIGHT - 1;
        if (!all && !row_dirty[sa] && !row_dirty[sb]) return false;
        for (int x = 0; x < LCD_W; x++) {
            int xa = (x * DISP_WIDTH + DISP_WIDTH / 4) / LCD_W, xb = (x * DISP_WIDTH + DISP_WIDTH * 3 / 4) / LCD_W;
            out[x] = gray[px(xa, sa) + px(xb, sa) + px(xa, sb) + px(xb, sb)];
        }
        return true;
    }
    }
    return false;
}

static void render()
{
    bool all = full_redraw;
    full_redraw = false;
    for (int y = 0; y < DISP_HEIGHT; y++) {
        const uint32_t *w = (const uint32_t *)(fb + y * FB_ROW);
        uint32_t h = 0;
        for (int i = 0; i < FB_ROW / 4; i++) h = ((h << 5) | (h >> 27)) ^ w[i];
        row_dirty[y] = h != row_hash[y];
        row_hash[y] = h;
    }
    int run_y = -1, run_n = 0;
    for (int ly = 0; ly < LCD_H; ly++) {
        bool d = render_row(ly, line_buf + (run_n * LCD_W), all);
        if (d) {
            if (run_n == 0) run_y = ly;
            run_n++;
        }
        if (run_n && (!d || run_n == 8 || ly == LCD_H - 1)) {
            push_rows(run_y, run_n);
            run_n = 0;
        }
    }
    frames_drawn++;
}

// ---------------------------------------------------------------- debug dumps

// Numbered lines ("F0012 <base64>") so the host can spot any line that
// another print cut into.
static void dump_base64(const uint8_t *p, size_t n)
{
    unsigned char out[90];
    for (size_t off = 0; off < n; off += 48) {
        size_t olen = 0;
        mbedtls_base64_encode(out, sizeof(out), &olen, p + off, n - off < 48 ? n - off : 48);
        Serial.printf("F%04u ", (unsigned)(off / 48));
        Serial.write(out, olen);
        Serial.write('\n');
    }
}

static volatile bool want_fbdump = false;
void classic_fbdump() { want_fbdump = true; }

static volatile bool emu_paused = false;

// The guest is paused while dumping, so the picture is one consistent frame.
static void do_fbdump()
{
    emu_paused = true;
    delay(20);
    Serial.printf("FBDUMP %d %d view=%d vx=%d vy=%d cursor=%d,%d t=%u\n", DISP_WIDTH, DISP_HEIGHT, (int)view,
                  view_x, view_y, cursor_x, cursor_y, (unsigned)(millis() - boot_ms));
    dump_base64(fb, FB_SIZE);
    Serial.println("FBEND");
    emu_paused = false;
}

// ---------------------------------------------------------------- stats

static volatile uint64_t emu_us = 0;  // emulated microseconds
static volatile uint32_t vsyncs = 0;
static char cur_app[32] = "";

void classic_print_stats()
{
    static uint32_t last_ms = 0, last_frames = 0, last_vsyncs = 0;
    static uint64_t last_emu = 0;
    uint32_t now = millis();
    uint64_t e = emu_us;
    uint32_t dt = now - last_ms ? now - last_ms : 1;
    Serial.printf("[stats] t=%us guest speed %u%% of a Mac Plus, guest vsync %u/s, panel frames %u/s, rows %u, "
                  "heap free %u min %u largest %u, app \"%s\"\n",
                  (unsigned)((now - boot_ms) / 1000), (unsigned)((e - last_emu) / 10 / dt),
                  (unsigned)((vsyncs - last_vsyncs) * 1000 / dt), (unsigned)((frames_drawn - last_frames) * 1000 / dt),
                  (unsigned)rows_drawn, (unsigned)heap_caps_get_free_size(CAPS), (unsigned)ESP.getMinFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(CAPS), cur_app);
    last_ms = now, last_emu = e, last_frames = frames_drawn, last_vsyncs = vsyncs;
}

// CurApName (0x910) is the running application's name: logs Finder coming up
// and apps launching, which is the boot/launch proof in the serial log.
static void watch_app()
{
    if (emu_us < 3000000) return;  // low memory isn't set up yet
    char name[32];
    uint8_t len = RAM_RD8(0x910);
    if (len > 31) return;
    for (int i = 0; i < len; i++) {
        char c = RAM_RD8(0x911 + i);
        name[i] = (c >= 32 && c < 127) ? c : '?';
    }
    name[len] = 0;
    if (strcmp(name, cur_app)) {
        strcpy(cur_app, name);
        Serial.printf("[mac] app \"%s\" at %u ms (guest time %u ms)\n", name, (unsigned)(millis() - boot_ms),
                      (unsigned)(emu_us / 1000));
    }
}

// ---------------------------------------------------------------- core 0 task

static void io_task(void *)
{
    uint32_t last_draw = 0, last_stats = 0, last_app = 0;
    for (;;) {
        bridge_poll();
        touch_task_step();
        uint32_t now = millis();
        if (want_fbdump) {
            want_fbdump = false;
            do_fbdump();
        }
        if (now - last_draw >= 30) {
            last_draw = now;
            render();
        }
        if (now - last_app >= 500) {
            last_app = now;
            watch_app();
        }
        if (now - last_stats >= 10000) {
            last_stats = now;
            classic_print_stats();
        }
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}

// ---------------------------------------------------------------- setup / loop

static void halt(const char *why)
{
    Serial.printf("[classic] STOP: %s\n", why);
    tft.fillScreen(TFT_WHITE);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawCentreString("Tiny Mac Classic can't start", LCD_W / 2, 90, 2);
    tft.drawCentreString(why, LCD_W / 2, 120, 1);
    for (;;) {
        bridge_poll();
        delay(50);
    }
}

void setup()
{
    boot_ms = millis();
    Serial.setRxBufferSize(4096);
    Serial.begin(115200);
    for (int p : {PIN_LED_R, PIN_LED_G, PIN_LED_B}) {
        pinMode(p, OUTPUT);
        digitalWrite(p, HIGH);
    }
    pinMode(PIN_BOOT, INPUT_PULLUP);
    Serial.printf("\n[classic] Tiny Mac Classic %s: Mac Plus, %uK RAM, %ux%u screen\n", CLASSIC_FW_VERSION,
                  (unsigned)UMAC_MEMSIZE, DISP_WIDTH, DISP_HEIGHT);
    Serial.printf("[classic] heap at boot: free %u largest %u\n", (unsigned)heap_caps_get_free_size(CAPS),
                  (unsigned)heap_caps_get_largest_free_block(CAPS));

    tft.init();
    tft.invertDisplay(TINYMAC_INVERT);
    tft.setRotation(TINYMAC_ROTATION);
    tft.fillScreen(TFT_BLACK);
    pinMode(PIN_BL, OUTPUT);
    digitalWrite(PIN_BL, HIGH);
    for (int i = 0; i < 5; i++) gray[i] = tft.color565(255 - i * 255 / 4, 255 - i * 255 / 4, 255 - i * 255 / 4);

    pinMode(PIN_TOUCH_CS, OUTPUT);
    digitalWrite(PIN_TOUCH_CS, HIGH);
    touch_spi.begin(PIN_TOUCH_CLK, PIN_TOUCH_MISO, PIN_TOUCH_MOSI, PIN_TOUCH_CS);
    prefs.begin("tmclassic", false);
    int c[4];
    if (prefs.getBytesLength("cal") == sizeof(c)) {
        prefs.getBytes("cal", c, sizeof(c));
        cal_x0 = c[0], cal_x1 = c[1], cal_y0 = c[2], cal_y1 = c[3];
        Serial.printf("[touch] calibration from NVS: x %d..%d y %d..%d\n", c[0], c[1], c[2], c[3]);
    } else {
        Serial.println("[touch] no calibration saved, using defaults (hold BOOT at reset to calibrate)");
    }
    if (digitalRead(PIN_BOOT) == LOW) touch_calibrate();

    const uint8_t *rom = load_rom();
    uint32_t disk_size = 0;
    if (!rom) halt(asset_error);
    const uint8_t *disk = load_disk(&disk_size);
    if (asset_error) halt(asset_error);

    mouse_q = xQueueCreate(64, sizeof(MouseEv));
    // The core-0 task exists before guest RAM is carved out, so its stack is
    // already accounted for.
    if (!alloc_guest_ram()) halt("not enough RAM for the guest (see serial log)");
    Serial.printf("[classic] guest RAM %u KB in %u chunks + %u B framebuffer; heap left: free %u largest %u\n",
                  (unsigned)UMAC_MEMSIZE, (unsigned)ram_chunks, (unsigned)FB_SIZE,
                  (unsigned)heap_caps_get_free_size(CAPS), (unsigned)heap_caps_get_largest_free_block(CAPS));

    discs[0].base = (uint8_t *)disk;  // memory-mapped flash: read-only
    discs[0].size = disk_size;
    discs[0].read_only = 1;
    umac_init(umac_ram_pages[0], (void *)rom, fb, discs);
    xTaskCreatePinnedToCore(io_task, "io", 6144, nullptr, 2, nullptr, 0);
    Serial.printf("[classic] emulator started at %u ms\n", (unsigned)(millis() - boot_ms));
}

void loop()
{
    // umac_loop() runs UMAC_EXECLOOP_QUANTUM (5 ms) of guest time per call.
    static uint64_t next_vsync = 16667;
    static uint32_t last_1hz = millis();
    while (emu_paused) delay(1);
    for (int i = 0; i < 20; i++) {
        umac_loop();
        emu_us += UMAC_EXECLOOP_QUANTUM;
        if (emu_us >= next_vsync) {
            next_vsync += 16667;
            umac_vsync_event();
            apply_mouse();
            vsyncs++;
        }
    }
    // The 1 Hz tick drives the Mac's clock, so it follows real time.
    if (millis() - last_1hz >= 1000) {
        last_1hz += 1000;
        umac_1hz_event();
    }
}
