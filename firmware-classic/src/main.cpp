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
#include <SD.h>
#include <WiFi.h>
#include <TFT_eSPI.h>
#include <esp32/rom/crc.h>
#include <esp_heap_caps.h>
#include <esp_partition.h>
#include <esp_system.h>
#ifdef TINYMAC_BT
#include <esp_bt.h>
#endif
#include <mbedtls/base64.h>
#include "classic.h"
#include "touch.h"
#include "net.h"
#include "config.h"
#include "wizard.h"
#include "tinymac_update.h"
#include "card.h"
#include "paging.h"
#ifdef TINYMAC_PROFILE_OPS
extern "C" { uint32_t m68k_op_count[2000]; }
#endif

// The 68000 runs in loop(); it needs little stack, and the heap needs the 2 KB.
SET_LOOP_TASK_STACK_SIZE(6 * 1024);
extern "C" {
#include "umac.h"
#include "keymap.h"
}

#ifndef TINYMAC_ROTATION
#define TINYMAC_ROTATION 1
#endif

static const int PIN_BL = 21;
static const int PIN_BOOT = 0;
static const int PIN_LED_R = 4, PIN_LED_G = 16, PIN_LED_B = 17;  // active low
static const int LCD_W = 320, LCD_H = 240;

static const int FB_ROW = DISP_WIDTH / 8;
static const uint32_t CAPS = MALLOC_CAP_8BIT | MALLOC_CAP_INTERNAL;
static const size_t HEAP_RESERVE = 12 * 1024;  // left for Wi-Fi buffers, mDNS, JSON and art (the card costs 15 KB, so 16 KB no longer fit)

static TFT_eSPI tft;
static Preferences prefs;
static uint8_t *fb;         // the framebuffer the display reads (inside fb_region)
static uint8_t *fb_region;  // the pages from the framebuffer's to the top of RAM, in one block
static disc_descr_t discs[DISC_NUM_DRIVES];
static uint32_t boot_ms;

// ---------------------------------------------------------------- assets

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

static volatile bool mac_stopped = false;  // an update took the Mac's memory, or the card went with it
static bool rom_has_vbl = false;  // load_rom(): the ROM's Sony driver can be told a disk went in
static volatile bool want_restart_mac = false;  // a disk went in: boot the Mac from it

static const uint8_t *load_rom()
{
    const uint8_t *rom = (const uint8_t *)map_partition("macrom", 0x20000 + sizeof(RomHeader));
    if (!rom) return asset_error = "no macrom partition", nullptr;
    RomHeader h;
    memcpy(&h, rom + 0x20000, sizeof(h));
    if (memcmp(h.magic, "TMACROM1", 8)) return asset_error = "no ROM yet", nullptr;
    uint32_t crc = crc32_le(0, rom, 0x20000);
    Serial.printf("[classic] ROM: original checksum %08X, patched for %ux%u %uK, crc %08X (stored %08X)\n",
                  (unsigned)h.orig_checksum, h.width, h.height, h.memsize_kb, (unsigned)crc, (unsigned)h.crc32);
    if (crc != h.crc32) return asset_error = "ROM partition is corrupt (crc mismatch)", nullptr;
    // The memory size only shows in the patch for a 256K Mac (128 marks the
    // one patch that serves 128K, 512K and 1M, whose sizes the ROM finds itself).
    if (h.width != DISP_WIDTH || h.height != DISP_HEIGHT || (h.memsize_kb == 256) != (RAM_SIZE == 256 * 1024)) {
        snprintf(asset_msg, sizeof(asset_msg), "ROM is patched for %ux%u %uK, firmware wants %ux%u %uK", h.width,
                 h.height, h.memsize_kb, DISP_WIDTH, DISP_HEIGHT, (unsigned)(RAM_SIZE / 1024));
        return asset_error = asset_msg, nullptr;
    }
    // A copy patched by an older firmware has no disk-inserted VBL task in its
    // Sony driver (its Open isn't at 0x9c); it's refreshed the next time the
    // card has the ROM on it. Until then a pulled card restarts the Mac.
    rom_has_vbl = rom[0x17d30 + 8] == 0x00 && rom[0x17d30 + 9] == 0x9c;
    return rom;
}

static const char *no_disk_hint = nullptr;
static uint32_t last_disk_ms = 0;
// The no-disk hint sits over the bottom of the picture; it's redrawn after
// any frame that touched those rows.
static const int HINT_Y = LCD_H - 22;
static bool hint_dirty = true;
static const char *overlay_text();

// Floppy pacing, modelled on the Mac Plus's 800K Sony drive rather than a
// flat rate: GCR in five speed zones (tracks 0-15 have 12 sectors a side and
// spin at 394 rpm, down to 8 sectors at 590 rpm on tracks 64-79), two sides,
// a 2:1 sector interleave (so reading a track takes two turns), about 12 ms
// per track stepped plus 30 ms to settle, and on average half a turn waiting
// for the first sector after any seek. Each read the Mac asks for costs what
// it would have on the real drive; the emulator thread just waits, as the
// real Mac did. disk=fast in the config skips it.
static bool disk_fast = false;
static uint32_t mac_start_ms = 0, disk_bytes = 0, disk_wait_ms = 0, disk_seeks = 0;
static int head_track = 0, next_sector = -1;

static void sector_place(int lba, int *track, int *per_track, float *rev_ms)
{
    static const int spt[5] = {12, 11, 10, 9, 8};
    static const float rpm[5] = {394, 429, 472, 525, 590};
    for (int z = 0; z < 5; z++) {
        int zone_sectors = 16 * 2 * spt[z];  // 16 tracks, two sides
        if (lba < zone_sectors) {
            *track = z * 16 + lba / (2 * spt[z]);
            *per_track = spt[z];
            *rev_ms = 60000.0f / rpm[z];
            return;
        }
        lba -= zone_sectors;
    }
    *track = 79, *per_track = 8, *rev_ms = 60000.0f / 590;
}

extern "C" void umac_disc_access(uint32_t offset, uint32_t len)
{
    disk_bytes += len;
    last_disk_ms = millis();
    if (disk_fast) return;
    float ms = 0;
    for (uint32_t lba = offset / 512; lba < (offset + len + 511) / 512; lba++) {
        int track, per_track;
        float rev;
        sector_place(lba, &track, &per_track, &rev);
        if ((int)lba != next_sector) {  // a seek: step, settle, wait for the sector to come round
            int steps = abs(track - head_track);
            ms += steps * 12.0f + (steps ? 30 : 0) + rev / 2;
            disk_seeks++;
        }
        ms += 2 * rev / per_track;  // 2:1 interleave: every other sector passes under the head
        head_track = track;
        next_sector = lba + 1;
    }
    disk_wait_ms += (uint32_t)ms;
    vTaskDelay(pdMS_TO_TICKS((uint32_t)ms));
}

// Keys typed for the Mac, one at a time as it reads them (umac holds one).
// Each byte is the keyboard's own: (key << 1) | 1, plus 0x80 for a release.
// A queue, since the Bluetooth keyboard types from its own task.
static QueueHandle_t keys_out = xQueueCreate(64, 1);

static void type_keys(const uint8_t *k, int n)
{
    for (int i = 0; i < n; i++) xQueueSend(keys_out, &k[i], 0);
}

void classic_type_keys(const uint8_t *k, int n) { type_keys(k, n); }

static void feed_keys()
{
    uint8_t k;
    if (umac_kbd_busy() || !xQueueReceive(keys_out, &k, 0)) return;
    umac_kbd_event(k & 0x7f, !(k & 0x80));
}

// The card went: eject the disk the way a Mac user would, with
// Command-Shift-1. The Mac flushes the disk (card.cpp holds those writes),
// takes it offline and asks the driver to eject, which now goes through.
void classic_card_pulled()
{
    disc_arm_eject(0);
    static const uint8_t cmd_shift_1[] = {MKC_Command << 1 | 1, MKC_Shift << 1 | 1, MKC_1 << 1 | 1,
                                          MKC_1 << 1 | 0x81, MKC_Shift << 1 | 0x81, MKC_Command << 1 | 0x81};
    type_keys(cmd_shift_1, sizeof(cmd_shift_1));
}

// The same disk is back: it goes in, and the Mac mounts it again (or the
// "Please insert the disk" alert goes away).
void classic_card_back()
{
    if (rom_has_vbl) disc_insert(0);
    else want_restart_mac = true;
}

static void card_wait_screen(bool service);

// The card went while the Mac's memory was paged onto it: the Mac can't go
// on. It stops, the way a Mac with no startup disk does, and starts again
// when a card is back. Runs on the Mac's core.
void classic_ram_card_gone()
{
    mac_stopped = true;  // core 0 stops drawing the Mac
    delay(50);
    Serial.println("[ram] the card is out and the Mac's memory was on it: restarting when it's back");
    card_unmount();
    card_wait_screen(false);
}

// ---- the second drive
//
// The B button opens a list of /tinymac/disks/. A disk goes in at once if the
// drive is empty; otherwise the board types Command-Shift-2 (the Mac's eject
// key for the external drive), and the new disk goes in once the Mac has let
// go of the old one, so nothing meant for one disk lands on the other.
static volatile bool want_picker = false, want_disk2_restore = false;
static bool disk2_full = false;
static String disk2_next;  // goes in when the eject finishes ("" = just eject)

void classic_open_picker() { want_picker = true; }

static void disk2_insert(const String &name)  // the Mac is paused or ejecting
{
    disc_descr_t d;
    const char *why = card_open_disk2(name.c_str(), &d);
    if (why) {
        Serial.printf("[disk] %s: %s\n", name.c_str(), why);
        return;
    }
    disc_set(1, &d);
    disc_insert(1);
    disk2_full = true;
    prefs.putString("disk2", name);
}

static void disk2_pick()
{
    String name;
    if (!wizard_disk_picker(tft, disk2_full, &name)) return;  // Cancel
#ifdef TINYMAC_BT
    if (name == WIZARD_BLUETOOTH) return wizard_bluetooth(tft);
#endif
    if (name.length()) {
        wizard_message(tft, "Checking the Disk", "Making a backup the first time...");
        if (const char *why = card_check_disk2(name.c_str())) {
            wizard_message(tft, "Can't Use That Disk", why);
            delay(2500);
            return;
        }
    }
    if (disk2_full) {
        static const uint8_t cmd_shift_2[] = {MKC_Command << 1 | 1, MKC_Shift << 1 | 1, MKC_2 << 1 | 1,
                                              MKC_2 << 1 | 0x81, MKC_Shift << 1 | 0x81, MKC_Command << 1 | 0x81};
        disk2_next = name;
        disc_arm_eject(1);
        type_keys(cmd_shift_2, sizeof(cmd_shift_2));
    } else if (name.length()) {
        disk2_insert(name);
    }
}

static void disk2_restore()
{
    String name = prefs.getString("disk2", "");
    if (name.length() && !disk2_full) disk2_insert(name);
}

// Called by umac when an eject went through: drive 0 when the card was
// pulled, drive 1 whenever the Mac ejects the second disk.
extern "C" void umac_disc_ejected(int drive)
{
    Serial.printf("[disk] the Mac ejected %s\n", drive ? "the second disk" : "the disk");
    if (drive == 0) {
        if (card_disk_in()) disc_insert(0);  // the card was back before the Mac got round to ejecting
        return;
    }
    card_close_disk2();
    disk2_full = false;
    String next = disk2_next;
    disk2_next = "";
    if (next.length()) disk2_insert(next);  // already checked and backed up by the picker
    else prefs.remove("disk2");              // ejected for good: don't put it back at the next boot
}

// ---------------------------------------------------------------- guest RAM

static size_t ram_chunks = 0;
static uint8_t *ram_chunk_ptr[16];  // so an update can hand the memory back

// ram=128K, 256K, 512K, 1M or 2M. More than 128K only fits paged, so without
// room for it on the card (the scratch partition or file) it's 128K. Before the ROM is installed: a 256K
// Mac needs its own ROM patch.
static void choose_ram_size()
{
    String r = config_get("ram");
    if (r.isEmpty()) r = bt_on ? "2M" : "128K";  // with Bluetooth the Mac is paged anyway, so it may as well have room
    uint32_t kb = r == "2M" ? 2048 : r == "1M" ? 1024 : r == "512K" ? 512 : r == "256K" ? 256 : 128;
    umac_ram_size = kb * 1024;
    if (kb > 128 && !paging_possible()) {
        Serial.printf("[ram] ram=%s needs the card's scratch partition or file: 128K\n", r.c_str());
        umac_ram_size = 128 * 1024;
    }
}

// The next entry in umac_ram_frames (machw.h) for a 1 KB block of SRAM.
static uint16_t frames_used = 0;
uint16_t classic_add_frame(uint8_t *p)
{
    umac_ram_frames[++frames_used] = p;
    return frames_used;
}

static bool alloc_guest_ram()
{
    const uint32_t fb_first = FB_START >> RAM_PAGE_SHIFT, fb_pages = RAM_PAGES - fb_first;
    // ram_cache=N (KB): the Mac's RAM on the card's scratch partition, N KB of it in SRAM.
    // With Bluetooth on, 32 KB unless set: the BLE stack needs the RAM (docs/flash-and-ram.md).
    bool bt = bt_on;
    int cache_kb = config_get("ram_cache").length() ? config_get("ram_cache").toInt()
                   : bt                       ? 32
                   : RAM_SIZE > 128 * 1024    ? 64  // a bigger Mac only fits paged
                                              : 0;
    if (RAM_SIZE > 128 * 1024 && cache_kb <= 0) cache_kb = 64;
    if (bt && (cache_kb <= 0 || cache_kb > 48)) {  // with the BLE stack up there's no room for more
        Serial.printf("[ram] ram_cache %d doesn't fit with Bluetooth on: using 32\n", cache_kb);
        cache_kb = 32;
    }
    // The page map (2 bytes a page) and the frame table: the framebuffer's
    // pages, then the cache's frames or, unpaged, every page of a 128K Mac.
    umac_ram_map = (uint16_t *)calloc(RAM_PAGES, sizeof(uint16_t));
    umac_ram_frames = (uint8_t **)calloc(1 + fb_pages + std::max<uint32_t>(cache_kb, 128), sizeof(uint8_t *));
    if (!umac_ram_map || !umac_ram_frames) return false;
    frames_used = 0;
    // The framebuffer isn't page-aligned: its pages, up to the top of RAM, are one block the display reads.
    fb_region = (uint8_t *)heap_caps_malloc(fb_pages << RAM_PAGE_SHIFT, CAPS);
    if (!fb_region) return false;
    memset(fb_region, 0, fb_pages << RAM_PAGE_SHIFT);
    for (uint32_t i = 0; i < fb_pages; i++)
        umac_ram_map[fb_first + i] = classic_add_frame(fb_region + (i << RAM_PAGE_SHIFT)) | RAM_MAP_R | RAM_MAP_W;
    fb = fb_region + (FB_START - (fb_first << RAM_PAGE_SHIFT));
    // Bluetooth needs heap after the Mac starts, and Wi-Fi needs ~17 KB free or its sends stall (no buffers
    // for the ACKs): with Bluetooth, the cache gets what is left above 30 KB (docs/flash-and-ram.md).
    uint32_t reserve = HEAP_RESERVE + (bt ? 18 * 1024 : 0);
    if (cache_kb > 0 && (uint32_t)cache_kb < RAM_SIZE / 1024 && paging_begin(cache_kb, 4, fb_first, reserve))
        return true;
    if (RAM_SIZE > 128 * 1024) return false;  // only a 128K Mac fits in SRAM

    uint32_t page = 0;
    while (page < RAM_PAGES) {
        if (page >= fb_first) break;
        uint32_t want = fb_first - page;
        size_t free_now = heap_caps_get_free_size(CAPS);
        size_t largest = heap_caps_get_largest_free_block(CAPS);
        const size_t PG = 1 << RAM_PAGE_SHIFT;
        if (free_now < HEAP_RESERVE + PG) break;
        size_t take = largest > 32 ? (largest - 32) & ~(PG - 1) : 0;
        if (take > free_now - HEAP_RESERVE) take = (free_now - HEAP_RESERVE) & ~(PG - 1);
        if (take > (size_t)want << RAM_PAGE_SHIFT) take = (size_t)want << RAM_PAGE_SHIFT;
        if (take < PG) break;
        uint8_t *blk = (uint8_t *)heap_caps_malloc(take, CAPS);
        if (!blk) break;
        memset(blk, 0, take);
        Serial.printf("[classic] guest RAM chunk %u: %u bytes at %p (pages %u-%u)\n", (unsigned)ram_chunks,
                      (unsigned)take, blk, (unsigned)page, (unsigned)(page + (take >> RAM_PAGE_SHIFT) - 1));
        if (ram_chunks < 16) ram_chunk_ptr[ram_chunks] = blk;
        ram_chunks++;
        for (size_t off = 0; off < take; off += PG) umac_ram_map[page++] = classic_add_frame(blk + off) | RAM_MAP_R | RAM_MAP_W;
    }
    if (page < fb_first) {
        Serial.printf("[classic] FAIL: only %u of %u KB guest RAM fits (free %u, largest %u, reserve %u)\n",
                      (unsigned)page, (unsigned)(RAM_SIZE / 1024), (unsigned)heap_caps_get_free_size(CAPS),
                      (unsigned)heap_caps_get_largest_free_block(CAPS), (unsigned)HEAP_RESERVE);
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- mouse

// Absolute positioning: write the cursor straight into the Mac's low-memory
// mouse globals (MTemp, RawMouse) and set CrsrNew, the same trick Mini vMac
// uses. The button goes through umac's VIA emulation.
struct MouseEv {
    int16_t x, y;  // x < 0: no move; x == -2: a move by y >> 8, y & 0xff signed (a Bluetooth mouse)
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
// A Bluetooth mouse: a move (each step -127..127) and/or the button (-1: no change).
void classic_mouse_rel(int dx, int dy, int btn)
{
    while (dx || dy) {
        int sx = dx > 127 ? 127 : dx < -127 ? -127 : dx, sy = dy > 127 ? 127 : dy < -127 ? -127 : dy;
        MouseEv e = {-2, (int16_t)((sx & 0xff) << 8 | (sy & 0xff)), -1};
        xQueueSend(mouse_q, &e, 0);
        dx -= sx, dy -= sy;
    }
    if (btn >= 0) {
        MouseEv e = {-1, 0, (int8_t)btn};
        xQueueSend(mouse_q, &e, 0);
    }
}

// The Mac's "ID = 10" bomb is a line-F opcode: say where it ran, with the
// registers and the code around it, so a crash can be found from the log.
extern "C" unsigned int m68k_get_reg(void *context, int reg);  // musashi/m68k.h: D0-D7 0-7, A0-A7 8-15
extern "C" void umac_line_f(unsigned int pc, unsigned int op)
{
    static int said = 0;
    if (said++ >= 4) return;
    char app[32] = "";
    uint8_t n = RAM_RD8(0x910);
    for (int i = 0; i < n && i < 31; i++) app[i] = RAM_RD8(0x911 + i), app[i + 1] = 0;
    Serial.printf("[cpu] line-F %04x at %06x in \"%s\"\n[cpu] D:", op, pc, app);
    for (int r = 0; r < 8; r++) Serial.printf(" %08x", m68k_get_reg(nullptr, r));
    Serial.print("\n[cpu] A:");
    for (int r = 8; r < 16; r++) Serial.printf(" %08x", m68k_get_reg(nullptr, r));
    Serial.print("\n[cpu] code:");
    for (int a = (int)(pc & 0xfffffe) - 16; a < (int)(pc & 0xfffffe) + 16; a += 2)
        Serial.printf(" %04x", a >= 0 && (uint32_t)a + 1 < RAM_SIZE ? RAM_RD16(a) : 0);
    Serial.println();
}

static void apply_mouse()
{
    static int hold = 0;
    if (hold) {
        hold--;
        return;
    }
    MouseEv e;
    while (xQueueReceive(mouse_q, &e, 0)) {
        if (e.x == -2) {  // relative: from where the pointer is, kept on the screen
            int x = RAM_RD16(0x82E) + (int8_t)(e.y >> 8), y = RAM_RD16(0x82C) + (int8_t)(e.y & 0xff);
            e.x = x < 0 ? 0 : x > DISP_WIDTH - 1 ? DISP_WIDTH - 1 : x;
            e.y = y < 0 ? 0 : y > DISP_HEIGHT - 1 ? DISP_HEIGHT - 1 : y;
        }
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

// ---------------------------------------------------------------- touch settings

enum { TOUCH_DIRECT = 0, TOUCH_TRACKPAD = 1 };
static volatile bool touch_raw_log = false, want_calibrate = false;
static volatile int touch_mode = TOUCH_DIRECT;
static volatile int touch_offset = 0;  // direct mode: pointer this many px above the finger

void classic_touch_raw(bool on) { touch_raw_log = on; }
void classic_request_calibration() { want_calibrate = true; }
int classic_touch_mode() { return touch_mode; }
int classic_touch_offset() { return touch_offset; }

void classic_set_touch_mode(int mode, int offset)
{
    touch_mode = mode == TOUCH_TRACKPAD ? TOUCH_TRACKPAD : TOUCH_DIRECT;
    touch_offset = constrain(offset, 0, 40);
    prefs.putInt("tmode", touch_mode);
    prefs.putInt("toff", touch_offset);
    Serial.printf("[touch] mode %s, pointer offset %d px\n", touch_mode ? "trackpad" : "direct", touch_offset);
}

// ---------------------------------------------------------------- view
//
// The 512x342 Mac doesn't fit a 320x240 panel 1:1. VIEW_FILL (the default)
// scales it to the whole panel, 0.625 across and 0.702 down: text gets 12%
// more rows than with VIEW_FIT, which keeps the 0.625 aspect (320x214, with
// a black band top and bottom) but reads worse. Both are anti-aliased:
// each panel pixel is the exact area-weighted share of black under it, turned
// into a grey through a lookup table (gamma and contrast are settings), so
// thin lines and 1-px text become grey instead of vanishing. VIEW_NEAREST is
// the same 0.625 shrink without filtering, for comparison; VIEW_PAN shows a
// 320x240 window onto the Mac 1:1.

enum View { VIEW_NATIVE, VIEW_PAN, VIEW_FIT, VIEW_FILL, VIEW_NEAREST };
static const char *VIEW_NAMES[] = {"native", "pan", "fit", "fill", "nearest"};
static volatile View view = (DISP_WIDTH == LCD_W && DISP_HEIGHT == LCD_H) ? VIEW_NATIVE : VIEW_FILL;
static volatile int view_x = 0, view_y = 0;  // pan origin, guest pixels
static volatile bool full_redraw = true;
static const int FIT_H = (DISP_HEIGHT * LCD_W + DISP_WIDTH / 2) / DISP_WIDTH, FIT_TOP = (LCD_H - FIT_H) / 2;

static int view_top() { return view == VIEW_FILL ? 0 : FIT_TOP; }
static int view_h() { return view == VIEW_FILL ? LCD_H : FIT_H; }

static void screen_to_guest(int sx, int sy, int *gx, int *gy)
{
    switch (view) {
    case VIEW_NATIVE: *gx = sx, *gy = sy; break;
    case VIEW_PAN: *gx = view_x + sx, *gy = view_y + sy; break;
    default:  // the centre of the panel pixel, through the same scale as the picture
        *gx = (2 * sx + 1) * DISP_WIDTH / (2 * LCD_W);
        *gy = constrain((2 * (sy - view_top()) + 1) * DISP_HEIGHT / (2 * view_h()), 0, DISP_HEIGHT - 1);
        break;
    }
}

// Box-filter taps: an output pixel covers 1.6 source columns (and 1.6 or 1.43
// rows), so at most 3 source pixels per axis, weights summing to 256.
struct Taps {
    int16_t first;
    uint8_t n;
    uint16_t w[3];
};
static Taps col_taps[LCD_W], row_taps[LCD_H];
static uint16_t aa_lut[257];  // black coverage (0..256) -> RGB565
static float aa_gamma = 1.5f, aa_contrast = 1.0f;  // gamma 1.5: thin text stays dark (compared 0.45, 1, 1.6, contrast 1.3)

static void make_taps(Taps *t, int out, int in)
{
    const float step = float(in) / out;
    for (int o = 0; o < out; o++) {
        float a = o * step, b = (o + 1) * step;
        int k0 = (int)a, sum = 0;
        t[o].first = k0;
        t[o].n = 0;
        for (int k = k0; k < b - 1e-4f && t[o].n < 3 && k < in; k++) {
            float ov = fminf(b, k + 1) - fmaxf(a, k);
            int w = lroundf(ov / step * 256);
            t[o].w[t[o].n++] = w;
            sum += w;
        }
        t[o].w[t[o].n - 1] += 256 - sum;  // exact total
    }
}

// grey = 255 * (1 - coverage)^gamma, then a contrast stretch around mid-grey.
// gamma 1 is a plain average; above 1 darkens part-covered pixels so thin
// strokes stay readable; 1/2.2 would be a gamma-correct (lighter) average.
static void make_lut()
{
    for (int c = 0; c <= 256; c++) {
        float v = 255.0f * powf(1.0f - c / 256.0f, aa_gamma);
        v = constrain(128.0f + (v - 128.0f) * aa_contrast, 0.0f, 255.0f);
        uint8_t g = (uint8_t)lroundf(v);
        aa_lut[c] = ((g & 0xF8) << 8) | ((g & 0xFC) << 3) | (g >> 3);
    }
}

static void setup_view()
{
    if (DISP_WIDTH == LCD_W) return;
    make_taps(col_taps, LCD_W, DISP_WIDTH);
    make_taps(row_taps, view_h(), DISP_HEIGHT);
    make_lut();
    full_redraw = true;
}

void classic_set_view(const char *mode, float gamma, float contrast)
{
    if (DISP_WIDTH == LCD_W) return;  // the 320x240 build only has 1:1
    for (int i = 1; i < 5; i++)
        if (!strcmp(mode, VIEW_NAMES[i])) view = (View)i;
    if (gamma > 0) aa_gamma = gamma;
    if (contrast > 0) aa_contrast = contrast;
    setup_view();
    Serial.printf("[view] %s, gamma %.2f, contrast %.2f\n", VIEW_NAMES[view], aa_gamma, aa_contrast);
}

// ---------------------------------------------------------------- touch gestures
//
// A contact starts after 3 readings above the touch-down pressure and ends
// after 2 below the (lower) release pressure. The first readings of a press
// and the last ones before a lift are the noisiest, so the first two are
// dropped and positions are used two readings late, which means the lift
// readings never move the pointer.
//
// Direct mode: a finger keeps settling for about 100 ms after it lands
// (Anthony's taps drifted 9-12 px in that time), so the button waits until
// SETTLE_MS have passed, and the click goes to the median of the readings
// taken while settling. The pointer only follows the finger once it has
// moved more than DRAG_PX from there, so a tap never turns into a tiny drag. A second tap
// within the Mac's double-click time and 16 px of the first lands exactly on
// the first, so the Mac sees a real double-click.
//
// Trackpad mode: sliding moves the pointer by the finger's movement, a quick
// tap clicks where the pointer is, and tap-then-touch-again holds the button
// down for dragging (a double-tap is a double-click).

static const int DRAG_PX = 8;
static const uint32_t SETTLE_MS = 100;
static const uint32_t TAP_MS = 250;

// Test touches from the serial hook. They're queued, and a press is held for
// at least 4 readings before its release applies, so a burst of serial lines
// read in one go still comes out as separate taps.
struct Injected {
    int16_t x, y;
    bool down;
};
static QueueHandle_t inject_q;
static volatile bool inject_active = false;
static bool inject_down = false;
static int inject_x = 0, inject_y = 0, inject_held = 4;

void classic_inject_touch(int x, int y, bool down)
{
    if (!inject_q) inject_q = xQueueCreate(32, sizeof(Injected));
    Injected e = {(int16_t)x, (int16_t)y, down};
    xQueueSend(inject_q, &e, 0);
    inject_active = true;
    Serial.printf("[touch] inject %s %d,%d\n", down ? "down" : "up", x, y);
}

// The current injected state; false once the queue is empty and released.
static bool inject_step()
{
    Injected e;
    if (inject_held >= 4 && xQueuePeek(inject_q, &e, 0) == pdTRUE) {  // each press and lift lasts 4 readings at least
        xQueueReceive(inject_q, &e, 0);
        inject_x = e.x, inject_y = e.y, inject_down = e.down, inject_held = 0;
    }
    inject_held++;
    if (!inject_down && inject_held > 3 && uxQueueMessagesWaiting(inject_q) == 0) inject_active = false;
    return inject_down;
}

// The Mac's DoubleTime (low memory 0x2F0, in ticks) as milliseconds.
static uint32_t double_click_ms()
{
    uint32_t ticks = RAM_RD32(0x2F0);
    return ticks >= 10 && ticks <= 60 ? ticks * 1000 / 60 : 500;
}

static void pan_follow(int gx, int gy)
{
    if (view != VIEW_PAN) return;
    int nx = view_x, ny = view_y;
    if (gx < view_x + 16) nx = gx - 16;
    if (gx > view_x + LCD_W - 17) nx = gx - LCD_W + 17;
    if (gy < view_y + 16) ny = gy - 16;
    if (gy > view_y + LCD_H - 17) ny = gy - LCD_H + 17;
    nx = constrain(nx, 0, DISP_WIDTH - LCD_W);
    ny = constrain(ny, 0, DISP_HEIGHT - LCD_H);
    if (nx != view_x || ny != view_y) view_x = nx, view_y = ny, full_redraw = true;
}

static int last_click_gx = -999, last_click_gy = -999;
static uint32_t last_up_ms = 0;

static struct {
    int start_x, start_y, prev_x, prev_y;
    float acc_x, acc_y;
    bool moved, tapdrag, settled;
    uint32_t down_ms;
    int n, xs[16], ys[16];  // readings while settling
} c;

static int median(int *v, int n)
{
    std::sort(v, v + n);
    return v[n / 2];
}

// Direct mode: the touch has settled; place the pointer and press.
static void direct_press()
{
    c.settled = true;
    int sx = median(c.xs, c.n), sy = median(c.ys, c.n);
    c.start_x = c.prev_x = sx;
    c.start_y = c.prev_y = sy;
    int gx, gy;
    screen_to_guest(sx, sy - touch_offset, &gx, &gy);
    bool snapped = false;
    if (millis() - last_up_ms < double_click_ms() && abs(gx - last_click_gx) <= 16 && abs(gy - last_click_gy) <= 16) {
        gx = last_click_gx, gy = last_click_gy;
        snapped = true;
    }
    post_mouse(gx, gy, -1);
    post_mouse(-1, -1, 1);
    Serial.printf("[touch] press at %d,%d (%d readings) -> guest %d,%d%s\n", sx, sy, c.n, gx, gy,
                  snapped ? " (double-click)" : "");
}
static void contact_begin(int sx, int sy)
{
    c.start_x = c.prev_x = sx;
    c.start_y = c.prev_y = sy;
    c.moved = false;
    c.acc_x = c.acc_y = 0;
    c.down_ms = millis();
    if (touch_mode == TOUCH_DIRECT) {
        c.settled = false;
        c.n = 1;
        c.xs[0] = sx, c.ys[0] = sy;
    } else {
        c.tapdrag = millis() - last_up_ms < 300;
        if (c.tapdrag) post_mouse(-1, -1, 1);
    }
}

static void contact_move(int sx, int sy)
{
    if (touch_mode == TOUCH_DIRECT && !c.settled) {
        if (c.n < 16) c.xs[c.n] = sx, c.ys[c.n] = sy, c.n++;
        if (millis() - c.down_ms >= SETTLE_MS) direct_press();
        return;
    }
    if (!c.moved && (abs(sx - c.start_x) > DRAG_PX || abs(sy - c.start_y) > DRAG_PX)) c.moved = true;
    if (touch_mode == TOUCH_DIRECT) {
        if (!c.moved) return;
        if (view == VIEW_PAN) {  // dragging at an edge scrolls the view
            int nx = view_x + (sx < 16 ? -8 : sx > LCD_W - 17 ? 8 : 0);
            int ny = view_y + (sy < 16 ? -8 : sy > LCD_H - 17 ? 8 : 0);
            nx = constrain(nx, 0, DISP_WIDTH - LCD_W);
            ny = constrain(ny, 0, DISP_HEIGHT - LCD_H);
            if (nx != view_x || ny != view_y) view_x = nx, view_y = ny, full_redraw = true;
        }
        int gx, gy;
        screen_to_guest(sx, sy - touch_offset, &gx, &gy);
        if (gx != cursor_x || gy != cursor_y) post_mouse(gx, gy, -1);
    } else {
        // Faster finger, farther pointer: 1x when slow, up to 2.5x.
        float dx = sx - c.prev_x, dy = sy - c.prev_y, speed = fabsf(dx) + fabsf(dy);
        float gain = constrain(1.0f + speed / 8.0f, 1.0f, 2.5f);
        c.acc_x += dx * gain;
        c.acc_y += dy * gain;
        int mx = (int)c.acc_x, my = (int)c.acc_y;
        if (c.moved && (mx || my)) {
            c.acc_x -= mx, c.acc_y -= my;
            post_mouse(cursor_x + mx, cursor_y + my, -1);
            pan_follow(cursor_x, cursor_y);
        }
    }
    c.prev_x = sx, c.prev_y = sy;
}

static void contact_end()
{
    uint32_t held = millis() - c.down_ms;
    if (touch_mode == TOUCH_DIRECT) {
        if (!c.settled) direct_press();  // a tap shorter than the settling time
        post_mouse(-1, -1, 0);
        if (!c.moved) last_click_gx = cursor_x, last_click_gy = cursor_y, last_up_ms = millis();
        else last_up_ms = 0;
        Serial.printf("[touch] %s, held %u ms, guest %d,%d\n", c.moved ? "drag" : "click", (unsigned)held, cursor_x,
                      cursor_y);
    } else if (c.tapdrag) {
        post_mouse(-1, -1, 0);
        last_up_ms = 0;
        Serial.printf("[touch] trackpad %s\n", c.moved ? "drag" : "second click");
    } else if (!c.moved && held < TAP_MS) {
        post_mouse(-1, -1, 1);
        post_mouse(-1, -1, 0);
        last_up_ms = millis();
        Serial.printf("[touch] trackpad click at guest %d,%d\n", cursor_x, cursor_y);
    }
}

int classic_touch_z(int *sx, int *sy, bool *ok)
{
    *ok = true;
    if (inject_active) {
        bool down = inject_step();
        *sx = inject_x, *sy = inject_y;
        return down ? 2000 : 0;
    }
    int rx, ry, z = touch_read(&rx, &ry);
    if (z) *ok = touch_map(rx, ry, sx, sy);
    return z;
}

bool classic_touch_sample(int *sx, int *sy)
{
    if (inject_active) {
        bool down = inject_step();
        *sx = inject_x, *sy = inject_y;
        return down;
    }
    int rx, ry;
    return touch_read(&rx, &ry) > TOUCH_Z_DOWN && touch_map(rx, ry, sx, sy);
}

static void touch_task_step()
{
    static bool contact = false;
    static int above = 0, below = 0, hx[3], hy[3];
    bool pressed;
    int sx = 0, sy = 0;
    if (inject_active) {
        pressed = inject_step();
        sx = inject_x, sy = inject_y;
    } else {
        int rx, ry, z = touch_read(&rx, &ry);
        pressed = z > (contact ? TOUCH_Z_UP : TOUCH_Z_DOWN);
        if (pressed && !touch_map(rx, ry, &sx, &sy)) {  // a reading far off the panel: noise
            pressed = contact;                             // don't start or end a contact on it
            sx = hx[2], sy = hy[2];
        }
        if (touch_raw_log && z) Serial.printf("[touch] raw %d,%d z %d -> %d,%d\n", rx, ry, z, sx, sy);
    }
    if (pressed) above++, below = 0;
    else below++, above = 0;

    if (!contact) {
        if (above >= 3) {
            contact = true;
            for (int i = 0; i < 3; i++) hx[i] = sx, hy[i] = sy;
            contact_begin(sx, sy);
        }
        return;
    }
    if (pressed) {
        hx[0] = hx[1], hy[0] = hy[1], hx[1] = hx[2], hy[1] = hy[2], hx[2] = sx, hy[2] = sy;
        contact_move(hx[0], hy[0]);  // two readings late
    } else if (below >= 2) {
        contact = false;
        contact_end();
    }
}

// ---------------------------------------------------------------- display

static uint16_t line_buf[LCD_W * 2];  // two rows per push: RAM is tight with Wi-Fi up
static uint32_t row_hash[DISP_HEIGHT];  // 0 never matches a real FNV hash, so the first frame is all sent
static bool row_dirty[DISP_HEIGHT];
static volatile uint32_t frames_drawn = 0, rows_drawn = 0;

static inline int px(int x, int y) { return (fb[y * FB_ROW + (x >> 3)] >> (7 - (x & 7))) & 1; }

static void push_rows(int y, int n)
{
    if (overlay_text() && y + n > HINT_Y) {
        hint_dirty = true;
        if (y >= HINT_Y) return;
        n = HINT_Y - y;
    }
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
    case VIEW_FIT:
    case VIEW_FILL:
    case VIEW_NEAREST: {
        int oy = ly - view_top();
        if (oy < 0 || oy >= view_h()) {
            if (!all) return false;
            for (int x = 0; x < LCD_W; x++) out[x] = TFT_BLACK;
            return true;
        }
        const Taps &rt = row_taps[oy];
        bool dirty = all;
        for (int k = 0; k < rt.n; k++) dirty |= row_dirty[rt.first + k];
        if (!dirty) return false;
        if (view == VIEW_NEAREST) {
            int sy = (2 * oy + 1) * DISP_HEIGHT / (2 * view_h());
            for (int x = 0; x < LCD_W; x++) out[x] = px((2 * x + 1) * DISP_WIDTH / (2 * LCD_W), sy) ? TFT_BLACK : TFT_WHITE;
            return true;
        }
        static uint16_t cov[LCD_W];
        memset(cov, 0, sizeof(cov));
        for (int k = 0; k < rt.n; k++) {
            const uint8_t *row = fb + (rt.first + k) * FB_ROW;
            uint32_t wy = rt.w[k];
            for (int x = 0; x < LCD_W; x++) {
                const Taps &ct = col_taps[x];
                uint32_t h = 0;
                for (int j = 0; j < ct.n; j++) {
                    int sx = ct.first + j;
                    if ((row[sx >> 3] >> (7 - (sx & 7))) & 1) h += ct.w[j];
                }
                cov[x] += (h * wy + 128) >> 8;
            }
        }
        for (int x = 0; x < LCD_W; x++) out[x] = aa_lut[cov[x] > 256 ? 256 : cov[x]];
        return true;
    }
    }
    return false;
}

// What the bottom band says: a pairing code beats the no-disk hint.
// Only a pairing code goes over the Mac's screen; with no disk the ROM's own
// insert-disk screen stays clean (the help is in docs/sd-card.md).
static const char *overlay_text() { return lan_pairing_banner(); }

static void draw_hint()
{
    tft.fillRect(0, HINT_Y, LCD_W, LCD_H - HINT_Y, TFT_BLACK);
    tft.fillRect(2, HINT_Y + 2, LOGO_SMALL + 2, LOGO_SMALL + 2, TFT_WHITE);
    logo_draw(tft, 3, HINT_Y + 3, false);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.drawCentreString(overlay_text(), LCD_W / 2 + 10, HINT_Y + 3, 2);
    hint_dirty = false;
}


static void render()
{
    if (mac_stopped) return;
    bool all = full_redraw;
    full_redraw = false;
    for (int y = 0; y < DISP_HEIGHT; y++) {
        const uint32_t *w = (const uint32_t *)(fb + y * FB_ROW);
        // FNV-1a over the words. (A rotate-and-xor hash cancels out on rows of
        // identical words, so black, white and 50% grey rows all looked alike
        // and the grey desktop the ROM paints over them was never sent.)
        uint32_t h = 2166136261u;
        for (int i = 0; i < FB_ROW / 4; i++) h = (h ^ w[i]) * 16777619u;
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
        if (run_n && (!d || run_n == 2 || ly == LCD_H - 1)) {
            push_rows(run_y, run_n);
            run_n = 0;
        }
    }
    frames_drawn++;
    static const char *shown = nullptr;
    const char *o = overlay_text();
    if (o != shown) {
        if (!o) full_redraw = true;  // the band is gone: give the rows back to the Mac
        hint_dirty = true;
        shown = o;
    }
    if (o && (hint_dirty || all)) draw_hint();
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

// A progress bar along the bottom of the panel while an update is written.
static void update_progress(const tmu_status &st)
{
    static uint32_t last = 0;
    if (st.state != TMU_WRITING || !st.total || millis() - last < 200) return;
    last = millis();
    int w = (int64_t)(LCD_W - 20) * st.done / st.total;
    tft.fillRect(0, LCD_H - 22, LCD_W, 22, TFT_BLACK);
    tft.drawRect(10, LCD_H - 16, LCD_W - 20, 10, TFT_WHITE);
    tft.fillRect(10, LCD_H - 16, w, 10, TFT_WHITE);
}

// The panel's own memory, read back over SPI: proof of what's really on the
// glass, wizard screens included. 18 s at 115200 baud.
static volatile bool want_paneldump = false;
void classic_paneldump() { want_paneldump = true; }

static void do_paneldump()
{
    uint16_t *row = (uint16_t *)malloc(LCD_W * 2);
    if (!row) return;
    Serial.printf("PANELDUMP %d %d\n", LCD_W, LCD_H);
    for (int y = 0; y < LCD_H; y++) {
        tft.readRect(0, y, LCD_W, 1, row);
        unsigned char out[880];
        size_t olen = 0;
        mbedtls_base64_encode(out, sizeof(out), &olen, (const unsigned char *)row, LCD_W * 2);
        Serial.printf("P%04d ", y);
        Serial.write(out, olen);
        Serial.write('\n');
    }
    Serial.println("PANELEND");
    free(row);
}

void wizard_service()
{
    if (want_paneldump) {
        want_paneldump = false;
        do_paneldump();
    }
}

static volatile bool want_fbdump = false;
void classic_fbdump() { want_fbdump = true; }

static volatile bool emu_paused = false, emu_parked = false;  // parked: core 1 is waiting at the top of loop()

// The guest is paused while dumping, so the picture is one consistent frame.
static void do_fbdump()
{
    emu_paused = true;
    delay(20);
    Serial.printf("FBDUMP %d %d view=%s vx=%d vy=%d cursor=%d,%d gamma=%.3f contrast=%.3f t=%u\n", DISP_WIDTH,
                  DISP_HEIGHT, VIEW_NAMES[view], view_x, view_y, cursor_x, cursor_y, aa_gamma, aa_contrast,
                  (unsigned)(millis() - boot_ms));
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
    if (paging_active()) {
        static PagingStats last;
        const PagingStats &p = paging_stats();
        Serial.printf("[ram] per second: %u faults (%u card reads, %u writes, %u unchanged), %u from SRAM; card time %u ms/s\n",
                      (unsigned)((p.faults - last.faults) * 1000 / dt), (unsigned)((p.reads - last.reads) * 1000 / dt),
                      (unsigned)((p.writes - last.writes) * 1000 / dt), (unsigned)((p.same - last.same) * 1000 / dt),
                      (unsigned)((p.soft - last.soft) * 1000 / dt),
                      (unsigned)((p.io_us - last.io_us) / dt));
        last = p;
    }
    sound_stats(dt);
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
        static bool healthy = false;
#ifndef TMU_TEST_NEVER_HEALTHY  // a test build that has to be rolled back
        if (!healthy && (!strcmp(name, "NowPlaying") || !strcmp(name, "Finder"))) {
#else
        if (false) {
#endif
            tmu_mark_healthy();  // the Mac booted and the bridge is running: keep this firmware
            healthy = true;
            Serial.println("[update] marked healthy");
        }
        static bool restored = false;
        if (!restored) restored = want_disk2_restore = true;  // the Mac is up: the second disk can go in
        Serial.printf("[mac] app \"%s\" at %u ms (%u ms after Mac power-on, guest time %u ms; disk read %u KB, "
                      "%u seeks, floppy wait %u ms)\n",
                      name, (unsigned)(millis() - boot_ms), (unsigned)(millis() - mac_start_ms),
                      (unsigned)(emu_us / 1000), (unsigned)(disk_bytes / 1024), (unsigned)disk_seeks,
                      (unsigned)disk_wait_ms);
    }
}

// ---------------------------------------------------------------- core 0 task

static void io_task(void *)
{
    uint32_t last_draw = 0, last_stats = 0, last_app = 0;
    for (;;) {
        bridge_poll();
        if (mac_stopped) {  // an update has the Mac's memory (or the card went with it): only the links run
            wizard_service();  // panel dumps still work, for the screen that says why
            net_poll();
            lan_poll();
            vTaskDelay(pdMS_TO_TICKS(2));
            continue;
        }
        touch_task_step();
        uint32_t now = millis();
        if (want_calibrate) {  // the check first: Try Again there runs the 5-point calibration
            want_calibrate = false;
            classic_pause(true);  // the Mac waits while the screen is the check's
            wizard_touch_check(tft);
            classic_pause(false);
            full_redraw = true;
        }
        // The B button, pressed briefly while the Mac runs: the disk picker.
        static uint32_t boot_down = 0;
        if (digitalRead(PIN_BOOT) == LOW) {
            if (!boot_down) boot_down = now;
        } else if (boot_down) {
            if (now - boot_down > 50 && now - boot_down < 1500) want_picker = true;
            boot_down = 0;
        }
        if (want_picker || want_disk2_restore) {
            classic_pause(true);
            if (want_picker) disk2_pick();
            else disk2_restore();
            want_picker = want_disk2_restore = false;
            classic_pause(false);
            full_redraw = true;
        }
        if (want_fbdump) {
            want_fbdump = false;
            do_fbdump();
        }
        if (want_paneldump) {
            emu_paused = true;
            delay(20);
            wizard_service();
            emu_paused = false;
        }
        net_poll();
        lan_poll();
        backlight_poll(bridge_local_hour());
        if (now - last_draw >= 30) {
            last_draw = now;
            render();
        }
        static uint32_t last_card = 0;
        if (no_disk_hint && now - last_card >= 1000) {  // the drive is empty: is a card in now?
            last_card = now;
            if (card_begin()) {
                disc_descr_t d = {};
                if (!card_open_disk(&d)) {
                    Serial.println("[disk] card inserted: starting the Mac from it");
                    discs[0] = d;
                    no_disk_hint = nullptr;
                    want_restart_mac = true;
                }
            }
        }
        if (now - last_app >= 500) {
            last_app = now;
            watch_app();
#ifndef TMU_TEST_NEVER_HEALTHY
            // With no disk the Mac can't get past the floppy "?", so a minute of
            // the emulator, the panel and the bridge running counts as healthy.
            static bool healthy_nodisk = false;
            if (!healthy_nodisk && no_disk_hint && now - mac_start_ms > 60000) {
                tmu_mark_healthy();
                healthy_nodisk = true;
                Serial.println("[update] marked healthy (no disk, but everything else runs)");
            }
#endif
        }
        if (now - last_stats >= 10000) {
            last_stats = now;
            classic_print_stats();
        }
        vTaskDelay(pdMS_TO_TICKS(8));
    }
}

// ---------------------------------------------------------------- setup / loop

// Power-up: the logo while the card, the ROM and Wi-Fi get going.
static void splash()
{
    tft.fillScreen(TFT_WHITE);
    logo_draw(tft, LCD_W / 2 - LOGO_BIG / 2, 70, true);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawCentreString("Tiny Mac", LCD_W / 2, 132, 4);
}

// The help behind the insert-disk screen (touch and hold): what the card needs.
static void rom_help()
{
    wizard_window(tft, "What Goes on the Card");
    logo_draw(tft, 14, 32, true);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawString("The microSD card is the Mac's floppy.", 74, 34, 2);
    tft.drawString("It needs, in a folder called tinymac:", 74, 52, 2);
    tft.drawString("macplus.rom  your Mac Plus ROM, 131,072", 14, 88, 2);
    tft.drawString("  bytes: v3 4D1F8172, v2 4D1EEAE1, v1 4D1EEEE1", 14, 106, 2);
    tft.drawString("system.dsk  a System 3.2 boot floppy image", 14, 130, 2);
    tft.drawString("The ROM is kept in flash after the first", 14, 158, 2);
    tft.drawString("boot. More: docs/sd-card.md on GitHub.", 14, 176, 2);
    if (rom_problem) {
        tft.setTextColor(TFT_RED, TFT_WHITE);
        tft.drawCentreString(rom_problem, LCD_W / 2, 212, 2);
    }
}

// An original floppy icon (scale u, top-left x,y), with or without its "?".
static void floppy(int x, int y, int u, bool question)
{
    tft.fillRect(x, y, 16 * u, 16 * u, TFT_WHITE);
    tft.drawRect(x, y, 16 * u, 16 * u, TFT_BLACK);
    tft.fillTriangle(x + 13 * u, y, x + 16 * u - 1, y, x + 16 * u - 1, y + 3 * u, TFT_BLACK);  // clipped corner
    tft.drawRect(x + 4 * u, y, 7 * u, 5 * u, TFT_BLACK);            // shutter
    tft.fillRect(x + 8 * u, y + u, 2 * u, 3 * u, TFT_BLACK);        // its window
    tft.drawRect(x + 3 * u, y + 8 * u, 10 * u, 8 * u - 1, TFT_BLACK);  // label
    if (question) {
        tft.setTextColor(TFT_BLACK);  // no background: font 4's box is taller than the label and stuck out below the disk
        tft.drawCentreString("?", x + 8 * u, y + 9 * u, 4);
    }
}

// No ROM on the card or in flash: like a Mac with no startup disk, a grey
// desktop and a floppy whose question mark blinks. The card is checked every
// second; once it has a usable ROM the boot carries on. Touch and hold for
// the help. This runs before Wi-Fi, so installing the ROM has the heap.
static void desktop()
{
    for (int y = 0; y < LCD_H; y++)
        for (int x = 0; x < LCD_W; x += 2) tft.drawPixel(x + (y & 1), y, TFT_BLACK), tft.drawPixel(x + 1 - (y & 1), y, TFT_WHITE);
}

// No card to start the Mac from (pulled with the Mac's memory on it, or none
// at power-up): the same grey desktop and blinking floppy. Once a card is in
// and awake the board restarts, and the Mac boots from it; the settings,
// Wi-Fi and pairings are in flash and stay. `service`: before the io task
// exists, this loop keeps the USB link going itself.
static void card_wait_screen(bool service)
{
    desktop();
    const int u = 3, fx = LCD_W / 2 - 8 * u, fy = LCD_H / 2 - 8 * u;
    bool q = true, hinted = false;
    int ready = 0;
    uint32_t stuck_since = 0;
    for (;;) {
        floppy(fx, fy, u, q = !q);
        for (uint32_t t0 = millis(); millis() - t0 < 600; delay(20))
            if (service) bridge_poll(), wizard_service();
        CardLook look = card_look();
        static CardLook said = LOOK_READY;
        if (look != said) Serial.printf("[card] %s\n", (said = look) == LOOK_EMPTY ? "no card" : look == LOOK_STUCK ? "a card, waking up" : "a card, ready");
        ready = look == LOOK_READY ? ready + 1 : 0;
        if (ready == 2) {  // twice in a row: it's all the way in
            Serial.println("[card] a card is in: restarting to start the Mac from it");
            // Wi-Fi off first, from here. Left to ESP.restart(), its shutdown runs on
            // this core while the LAN code is still busy on core 0: two restarts in
            // three stalled about 10 s in it, and one in my tests never came back
            // until the board was reset. With Wi-Fi off first, it's back in 22 s.
            WiFi.mode(WIFI_OFF);
            delay(100);
            ESP.restart();
        }
        if (look != LOOK_STUCK) stuck_since = 0;
        else if (!stuck_since) stuck_since = millis();
        if (stuck_since && millis() - stuck_since > 6000 && !hinted) {
            hinted = true;
            Serial.println("[card] the card answers but won't wake up: it needs its power cut");
            tft.fillRect(20, fy + 16 * u + 14, LCD_W - 40, 40, TFT_WHITE);
            tft.drawRect(20, fy + 16 * u + 14, LCD_W - 40, 40, TFT_BLACK);
            tft.setTextColor(TFT_BLACK, TFT_WHITE);
            tft.drawCentreString("The card didn't wake up. Unplug", LCD_W / 2, fy + 16 * u + 18, 2);
            tft.drawCentreString("Tiny Mac for a moment, then plug it in.", LCD_W / 2, fy + 16 * u + 34, 2);
        }
    }
}

static void insert_disk_screen()
{
    desktop();
    const int u = 3, fx = LCD_W / 2 - 8 * u, fy = LCD_H / 2 - 8 * u;
    Serial.printf("[classic] no Mac ROM (%s): insert-disk screen\n", rom_problem ? rom_problem : "none on the card or in flash");
    bool q = true, helping = false;
    uint32_t last_blink = 0, last_poll = 0, held_since = 0;
    for (;;) {
        bridge_poll();
        wizard_service();
        uint32_t now = millis();
        int sx, sy;
        bool down = classic_touch_sample(&sx, &sy);
        if (down && !held_since) held_since = now;
        if (!down) {
            if (helping && held_since && now - held_since < 1500) {  // a tap closes the help
                helping = false;
                desktop();
            }
            held_since = 0;
        }
        if (down && !helping && now - held_since > 1500) helping = true, rom_help();
        if (!helping && now - last_blink > 600) {
            last_blink = now;
            floppy(fx, fy, u, q = !q);
        }
        if (now - last_poll > 1000) {
            last_poll = now;
            if (card_begin()) {
                rom_install_from_card();
                if (load_rom()) {
                    Serial.println("[classic] the card has a ROM: carrying on");
                    tft.fillScreen(TFT_BLACK);
                    return;
                }
            }
        }
        delay(20);
    }
}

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
    Serial.setRxBufferSize(2560);  // one art chunk fits while core 0 is drawing (protocol v1)
    Serial.begin(115200);
    for (int p : {PIN_LED_R, PIN_LED_G, PIN_LED_B}) {
        pinMode(p, OUTPUT);
        digitalWrite(p, HIGH);
    }
    pinMode(PIN_BOOT, INPUT_PULLUP);
    Serial.printf("\n[classic] Tiny Mac Classic %s: Mac Plus, %uK RAM, %ux%u screen\n", CLASSIC_FW_VERSION,
                  (unsigned)(RAM_SIZE / 1024), DISP_WIDTH, DISP_HEIGHT);
    static const char *why[] = {"unknown", "power-on or EN (the USB adapter pulses EN when a host opens the port)",
                                "external", "software", "panic", "interrupt watchdog", "task watchdog", "watchdog",
                                "deep sleep", "BROWNOUT: the supply sagged", "SDIO"};
    int rr = (int)esp_reset_reason();
    Serial.printf("[classic] reset reason %d, %s\n", rr, rr >= 0 && rr <= 10 ? why[rr] : "?");
    Serial.printf("[classic] heap at boot: free %u largest %u\n", (unsigned)heap_caps_get_free_size(CAPS),
                  (unsigned)heap_caps_get_largest_free_block(CAPS));

    tft.init();
    tft.invertDisplay(TINYMAC_INVERT);
    tft.setRotation(TINYMAC_ROTATION);
    tft.fillScreen(TFT_BLACK);
    backlight_begin();

    bridge_begin();  // the 18 KB line buffer, while the heap is still in one piece
    bool have_file = config_read_file();  // before the touch SPI starts: the microSD borrows it
#ifdef TINYMAC_BT
    // bluetooth=off (the default): the BLE controller's reserved RAM and NimBLE's
    // statics go to the heap, and so to the Mac's page cache. Only a restart gets them back.
    bt_on = config_get("bluetooth") == "on";
    if (!bt_on) esp_bt_mem_release(ESP_BT_MODE_BTDM);
    Serial.printf("[bt] %s; heap free %u largest %u\n", bt_on ? "on" : "off, its RAM released",
                  (unsigned)heap_caps_get_free_size(CAPS), (unsigned)heap_caps_get_largest_free_block(CAPS));
#endif
    tmu_config uc;
    uc.progress = update_progress;
    uc.pause = [](bool p) { emu_paused = p; };
    tmu_begin(uc);  // installs /update/tinymac.bin from the card if it's there, and restarts
    auto heap = [](const char *what) {
        Serial.printf("[heap] %s: free %u largest %u\n", what, (unsigned)heap_caps_get_free_size(CAPS),
                      (unsigned)heap_caps_get_largest_free_block(CAPS));
    };
    heap("before the card");
    card_begin();
    heap("card mounted");
    choose_ram_size();
    rom_install_from_card();  // needs 128 KB in 4 KB blocks: before Wi-Fi and the Mac take the heap
    heap("after the ROM");
    logo_load();
    heap("after the logo");
    if (!load_rom()) insert_disk_screen();  // the card is the floppy: wait for one with a ROM
    splash();
    net_load_config();
    touch_begin();
    prefs.begin("tmclassic", false);
    {  // the last few reset reasons, newest first, so an old brownout (9) still shows
        String h = String(rr) + " " + prefs.getString("resets", "");
        if (h.length() > 24) h = h.substring(0, h.lastIndexOf(' ', 24));
        prefs.putString("resets", h);
        Serial.printf("[classic] reset reasons, newest first: %s\n", h.c_str());
    }
    touch_mode = prefs.getInt("tmode", TOUCH_DIRECT);
    touch_offset = prefs.getInt("toff", 0);
    bool have_cal = touch_load_cal();
    Serial.printf("[touch] %s; mode %s, offset %d\n", have_cal ? "calibration from NVS" : "not calibrated yet",
                  touch_mode ? "trackpad" : "direct", touch_offset);
    // BOOT held for 3 s at power-up: the Wi-Fi wizard.
    bool boot_held = false;
    if (digitalRead(PIN_BOOT) == LOW) {
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        tft.drawCentreString("Keep holding B for Wi-Fi setup", LCD_W / 2, LCD_H / 2 - 8, 2);
        uint32_t t0 = millis();
        while (millis() - t0 < 3000 && digitalRead(PIN_BOOT) == LOW) delay(20);
        boot_held = millis() - t0 >= 3000;
        tft.fillScreen(TFT_BLACK);
    }
    // A finger held on the screen at power-up: calibrate. Either way, until a
    // calibration has been confirmed, the touch check comes up.
    bool held = false;
    int rx, ry;
    if (touch_read(&rx, &ry) > TOUCH_Z_DOWN) {
        tft.setTextColor(TFT_WHITE, TFT_BLACK);
        tft.drawCentreString("Keep holding to calibrate touch", LCD_W / 2, LCD_H / 2 - 8, 2);
        uint32_t t0 = millis();
        while (millis() - t0 < 1500 && touch_read(&rx, &ry) > TOUCH_Z_UP) delay(20);
        held = millis() - t0 >= 1500;
        tft.fillScreen(TFT_BLACK);
    }
    if (held) touch_calibrate(tft, 0);
    if (held || !have_cal) wizard_touch_check(tft);  // first boot: check the default calibration
    tft.fillScreen(TFT_BLACK);

    // Wi-Fi before the Mac: the wizard has the whole heap to itself, and the
    // Wi-Fi driver's buffers are in place before guest RAM takes the rest.
    uint32_t t_net = millis();
    if (net_wants_setup(boot_held && !have_file)) wizard_run(tft);
    else if (!cfg.ssid.isEmpty() && config_get("wifi") != "off" && !wizard_join_saved(tft)) wizard_run(tft);
    if (tmu_take_request() && WiFi.status() == WL_CONNECTED) {  // asked for last boot, before guest RAM exists
        tmu_err e = tmu_check();
        const tmu_status &st = tmu_get_status();
        Serial.printf("[update] GitHub check: %s, latest %s, this is %s\n", tmu_err_str(e), st.latest, TINYMAC_FW_VERSION);
        if (e == TMU_OK && st.state == TMU_AVAILABLE) {
            e = tmu_install();  // restarts on success
            Serial.printf("[update] install from GitHub: %s\n", tmu_err_str(e));
        }
    }
    net_begin();
    Serial.printf("[boot] Wi-Fi done after %u ms (%u ms in this step), heap free %u largest %u\n",
                  (unsigned)(millis() - boot_ms), (unsigned)(millis() - t_net), (unsigned)heap_caps_get_free_size(CAPS),
                  (unsigned)heap_caps_get_largest_free_block(CAPS));
    tft.fillScreen(TFT_BLACK);
    disk_fast = config_get("disk") == "fast";

    const uint8_t *rom = load_rom();
    if (!rom) halt(asset_error);
    no_disk_hint = card_open_disk(&discs[0]);  // with no disk the drive is empty and the ROM asks for one
    if (no_disk_hint) Serial.printf("[disk] %s\n", no_disk_hint);

    setup_view();
    mouse_q = xQueueCreate(64, sizeof(MouseEv));
    // The core-0 task exists before guest RAM is carved out, so its stack is
    // already accounted for.
#ifdef TINYMAC_BT
    if (bt_on) bt_begin();  // before guest RAM: the BLE stack takes what it needs first
#endif
    // Sound's ~4 KB: with the Mac's RAM on the card it comes out of the page
    // cache, so before guest RAM. A 128K Mac all in SRAM goes first, and sound
    // only gets what's left above the reserve.
    bool paged_mac = RAM_SIZE > 128 * 1024 || bt_on || config_get("ram_cache").toInt() > 0;
    if (paged_mac) sound_begin(0);
    if (!alloc_guest_ram()) {
        if (!card) card_wait_screen(true);  // no card (or one that won't wake): the Mac's memory goes on it
        halt(bt_on ? "Bluetooth keeps the Mac's memory on the card: it needs 2 MB free there"
                   : "not enough RAM for the guest (see serial log)");
    }
    Serial.printf("[classic] guest RAM %u KB in %u chunks + %u B framebuffer; heap left: free %u largest %u\n",
                  (unsigned)(RAM_SIZE / 1024), (unsigned)ram_chunks, (unsigned)FB_SIZE,
                  (unsigned)heap_caps_get_free_size(CAPS), (unsigned)heap_caps_get_largest_free_block(CAPS));

    if (!paged_mac) sound_begin(HEAP_RESERVE);
    umac_init(umac_ram_frames[umac_ram_map[0] & RAM_MAP_FRAME], (void *)rom, fb, discs);
    xTaskCreatePinnedToCore(io_task, "io", 5120, nullptr, 2, nullptr, 0);
    mac_start_ms = millis();
    Serial.printf("[boot] Mac powered on at %u ms (disk timing: %s)\n", (unsigned)(mac_start_ms - boot_ms),
                  disk_fast ? "fast" : "real 800K floppy");
}

void loop()
{
    // umac_loop() runs UMAC_EXECLOOP_QUANTUM (5 ms) of guest time per call.
    static uint64_t next_vsync = 16667;
    static uint32_t last_1hz = millis();
    if (emu_paused || mac_stopped) {
        emu_parked = true;
        while (emu_paused || mac_stopped) delay(1);
        emu_parked = false;
    }
    if (want_restart_mac) {  // like inserting a floppy at the "?": the Mac starts from it
        want_restart_mac = false;
        umac_init(umac_ram_frames[umac_ram_map[0] & RAM_MAP_FRAME], (void *)load_rom(), fb, discs);
        mac_start_ms = millis();
    }
    for (int i = 0; i < 20; i++) {
        feed_keys();  // every 5 ms of the Mac's time: in a paging Finder 20 of these take over a second
        umac_loop();
        emu_us += UMAC_EXECLOOP_QUANTUM;
        if (emu_us >= next_vsync) {
            next_vsync += 16667;
            sound_vsync();  // the frame that just played, before the Mac's VBL task refills it
            umac_vsync_event();
            apply_mouse();
            vsyncs++;
        }
    }
    // The card has no card-detect pin: look for it going (and coming back)
    // while the disk is quiet, on this core, so it never meets a disk read.
    static uint32_t last_card_poll = 0;
    if (!no_disk_hint && millis() - last_card_poll >= 500 && millis() - last_disk_ms >= 300) {
        last_card_poll = millis();
        card_poll();
    }
    // The 1 Hz tick drives the Mac's clock, so it follows real time.
    if (millis() - last_1hz >= 1000) {
        last_1hz += 1000;
        umac_1hz_event();
    }
}

void classic_settings_changed() { backlight_reload(), sound_reload(); }

bool bt_on = false;

// For settings that only take effect at boot (Wi-Fi, bluetooth): the Mac
// finishes its slice first, so no disk write is cut short, and Wi-Fi goes off
// before ESP.restart(), whose own Wi-Fi shutdown can stall (see card_wait_screen).
void classic_restart()
{
    Serial.println("[classic] restarting for a setting");
    classic_pause(true);
    Serial.flush();
    WiFi.mode(WIFI_OFF);
    delay(100);
    ESP.restart();
}

// An update needs more heap than the Mac leaves (ECDSA, TCP buffers, flash
// writes), so the Mac stops for good and its 150 KB go back to the heap. On
// success the board restarts into the new firmware; on failure the caller
// restarts it to bring the Mac back.
void classic_stop_mac_for_update()
{
    if (mac_stopped) return;
    mac_stopped = true;
    delay(30);  // core 1 parks at the top of loop()
    for (size_t i = 0; i < ram_chunks && i < 16; i++) free(ram_chunk_ptr[i]);
    free(fb_region);
    fb = fb_region = nullptr;
    tft.fillScreen(TFT_WHITE);
    tft.setTextColor(TFT_BLACK, TFT_WHITE);
    tft.drawCentreString("Updating Tiny Mac...", LCD_W / 2, LCD_H / 2 - 20, 4);
    tft.drawCentreString("Don't unplug it. It restarts by itself.", LCD_W / 2, LCD_H / 2 + 14, 2);
    Serial.printf("[update] the Mac is stopped for the update; heap free %u, largest %u\n", (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMaxAllocHeap());
}

// Stop the Mac at the end of its slice, and wait until it has: callers then
// use the card, which the Mac's paging and disk reads share. A slice can take
// seconds while the ROM's memory test pages 2 MB through the card, and _sdput
// that went ahead after a 1 s timeout wrote a disk image with 384 zero bytes
// in it (the Finder bombed with ID = 10). Not on the Mac's own core, and not
// before the Mac has started: nothing to wait for there.
void classic_pause(bool p)
{
    emu_paused = p;
    if (!p || !mac_start_ms || xPortGetCoreID() == ARDUINO_RUNNING_CORE) return;
    uint32_t t0 = millis();
    while (!emu_parked && millis() - t0 < 30000) delay(1);
    if (!emu_parked) Serial.println("[classic] the Mac didn't stop within 30 s");
}
