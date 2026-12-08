// The microSD card: everything Apple-made comes from here, never from the
// firmware. docs/sd-card.md has the layout:
//   /tinymac/macplus.rom   the Mac Plus ROM (checked, then kept in flash)
//   /tinymac/system.dsk    the boot disk (/tinymac.dsk also works)
//   /tinymac/logo.png|bmp  optional logo for the firmware's own screens
// The card stays mounted on the ESP32's second SPI host (touch is bit-banged).
// A test build (TINYMAC_TEST_CARD) uses a LittleFS partition as the card.
#include <FS.h>
#include <SD.h>
#include <esp32/rom/crc.h>
#include <algorithm>
#include <esp_partition.h>
#include <pngle.h>
#include "card.h"
extern "C" uint32_t umac_ram_size;  // machw.h
#include "paging.h"
extern "C" {
#include "rom.h"
}
#ifdef TINYMAC_TEST_CARD
#include <LittleFS.h>
static fs::LittleFSFS test_card;
#else
#include <esp32/rom/gpio.h>
#include <soc/gpio_sig_map.h>
#endif

fs::FS *card = nullptr;
static SPIClass sd_spi(HSPI);

#ifdef TINYMAC_TEST_CARD
// Test build: "pulling" the card is a flag in NVS, set with {"type":"_card","out":true}.
#include <Preferences.h>
static bool test_card_out()
{
    Preferences p;
    p.begin("tmclassic", true);
    bool out = p.getBool("cardout", false);
    p.end();
    return out;
}
static bool test_mounted;
#endif

// {"type":"_card","out":true} over USB: act as if the card were pulled (in
// every build, so the normal firmware tests the eject with the real card in
// the slot). The card's data line is cut off inside the chip (it reads high,
// like an empty slot), so the SD driver meets what a real pull gives it. The
// test build keeps it in NVS for the next boot instead.
static bool sim_out;
bool card_test_out_now() { return sim_out; }
void card_test_set_out(bool out)
{
    sim_out = out;
#ifdef TINYMAC_TEST_CARD
    Preferences p;
    p.begin("tmclassic", false);
    p.putBool("cardout", out);
    p.end();
#else
    gpio_matrix_in(out ? 0x38 : 19, HSPIQ_IN_IDX, false);  // 0x38: a constant 1; GPIO 19 is the card's MISO
#endif
    Serial.printf("[card] test: card %s\n", out ? "out" : "in");
}

// One command to the card, straight over SPI (CS low for just this command).
// With a real CRC: the driver turned CRC checking on, and a card keeps it.
static uint8_t raw_cmd(uint8_t cmd, uint32_t arg)
{
    digitalWrite(5, LOW);
    sd_spi.transfer(0xFF);
    uint8_t b[6] = {(uint8_t)(0x40 | cmd), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16), (uint8_t)(arg >> 8), (uint8_t)arg, 0};
    uint8_t crc = 0;
    for (int i = 0; i < 5; i++)
        for (int bit = 7; bit >= 0; bit--) {
            crc = crc << 1 ^ ((b[i] >> bit & 1) ^ (crc >> 6 & 1) ? 0x09 : 0);
            crc &= 0x7F;
        }
    b[5] = crc << 1 | 1;
    for (auto x : b) sd_spi.transfer(x);
    uint8_t r = 0xFF;
    for (int i = 0; i < 16 && (r & 0x80); i++) r = sd_spi.transfer(0xFF);
    for (int i = 0; i < 4; i++) sd_spi.transfer(0xFF);  // the rest of an R7/R3, ignored
    digitalWrite(5, HIGH);
    sd_spi.transfer(0xFF);
    return r;
}

// Is a card in, with nothing mounted? The SD driver's way in needs ~9 KB of
// heap in one piece, which after a pull the Mac's paging and Wi-Fi may not
// leave, so this talks to the card itself, at 400 kHz. A card can answer and
// still never finish powering up: after a hand reinsert one stayed like that
// (ACMD41 busy for 8 s and more, across resets) until its power was cut.
CardLook card_look()
{
#ifdef TINYMAC_TEST_CARD
    return sim_out || test_card_out() ? LOOK_EMPTY : LOOK_READY;
#else
    sd_spi.begin(18, 19, 23, 5);
    if (sim_out) gpio_matrix_in(0x38, HSPIQ_IN_IDX, false);  // keep the test pull on
    pinMode(5, OUTPUT);
    sd_spi.beginTransaction(SPISettings(400000, MSBFIRST, SPI_MODE0));
    digitalWrite(5, HIGH);
    for (int i = 0; i < 20; i++) sd_spi.transfer(0xFF);  // 160 clocks with CS high: wake it up
    CardLook look = LOOK_EMPTY;
    if (raw_cmd(0, 0) == 0x01) {  // GO_IDLE: a card is in
        bool v2 = raw_cmd(8, 0x1AA) == 0x01;
        uint8_t r = 1;
        for (uint32_t t0 = millis(); r == 1 && millis() - t0 < 1000; delay(5)) {
            raw_cmd(55, 0);
            r = raw_cmd(41, v2 ? 0x40000000 : 0);
        }
        look = r == 0 ? LOOK_READY : LOOK_STUCK;
    }
    sd_spi.endTransaction();
    return look;
#endif
}

// Mounts the card if one is in. Safe to call again to look for a card (the
// slot has no card-detect pin): a failed try costs a few milliseconds.
bool card_begin()
{
    static bool said_none = false;
    if (card) return true;
#ifdef TINYMAC_TEST_CARD
    if (sim_out) return false;
    if (!test_card_out() && (test_mounted || (test_mounted = test_card.begin(false, "/card", 5, "testcard"))))
        card = &test_card;
#else
    sd_spi.begin(18, 19, 23, 5);
    // One file open at a time (the disk): each file the SD driver allows costs
    // a 4 KB sector buffer, and the Mac needs that heap. Anything else that
    // opens a file while the Mac runs goes through card_disk_suspend().
    // 20 MHz halves the time a page of the Mac's RAM takes off the card
    // (docs/flash-and-ram.md); CRC is on, so a bad transfer is retried, not
    // used. A card that won't start at 20 gets the old 10.
    for (uint32_t hz : {20000000, 10000000}) {
        if (SD.begin(5, sd_spi, hz, "/sd", 1)) {
            card = &SD;
            break;
        }
        SD.end();
    }
#endif
    if (card || !said_none) Serial.printf("[card] %s\n", card ? "card mounted" : "no card");
    said_none = !card;
    return card != nullptr;
}

// ---------------------------------------------------------------- ROM

// The 68000 ROM checksum: the 32-bit sum of the big-endian words after the
// first four bytes, which hold the expected sum.
static uint32_t mac_sum(uint8_t *h[ROM_PIECES], uint32_t *stored)
{
    uint32_t sum = 0;
    for (uint32_t o = 4; o < 0x20000; o += 2) sum += h[o / ROM_PIECE][o % ROM_PIECE] << 8 | h[o / ROM_PIECE][o % ROM_PIECE + 1];
    *stored = (uint32_t)h[0][0] << 24 | h[0][1] << 16 | h[0][2] << 8 | h[0][3];
    return sum;
}

static bool write_rom(const esp_partition_t *p, uint8_t *h[ROM_PIECES], const RomHeader &hd)
{
    if (esp_partition_erase_range(p, 0, 0x21000)) return false;
    for (int i = 0; i < ROM_PIECES; i++)
        if (esp_partition_write(p, i * ROM_PIECE, h[i], ROM_PIECE)) return false;
    return !esp_partition_write(p, 0x20000, &hd, sizeof(hd));
}

static char rom_problem_buf[96];
const char *rom_problem = nullptr;

// Reads /tinymac/macplus.rom, checks it, patches it for this build and keeps
// it in the macrom flash partition, rewriting that only when it changed. Needs
// 128 KB of heap in 4 KB blocks (the Bluetooth build has no 16 KB ones left
// by then), so it runs before Wi-Fi and the Mac.
void rom_install_from_card()
{
    if (!card) return;
    File f = card->open("/tinymac/macplus.rom");
    if (!f) return;
    if (f.size() != 0x20000) {
        snprintf(rom_problem_buf, sizeof(rom_problem_buf), "macplus.rom is %u bytes, not 131072", (unsigned)f.size());
        rom_problem = rom_problem_buf;
        return;
    }
    uint8_t *h[ROM_PIECES] = {};
    bool ok = true;
    int bad = -1;
    size_t bad_got = 0;
    for (auto &p : h) {
        p = (uint8_t *)malloc(ROM_PIECE);
        size_t got = 0;  // a card read can come back short: keep going
        while (ok && p && got < ROM_PIECE) {
            int n = f.read(p + got, ROM_PIECE - got);
            if (n <= 0) break;
            got += n;
        }
        if (ok && (!p || got != ROM_PIECE)) bad = &p - h, bad_got = p ? got : (size_t)-1;
        ok = ok && p && got == ROM_PIECE;
    }
    if (!ok) {
        snprintf(rom_problem_buf, sizeof(rom_problem_buf), "couldn't read macplus.rom (piece %d: %d bytes, largest block %u)",
                 bad, (int)bad_got, (unsigned)ESP.getMaxAllocHeap());
        rom_problem = rom_problem_buf;
    } else {
        uint32_t stored, sum = mac_sum(h, &stored);
        const char *rev = stored == ROM_PLUS_V3 ? "v3" : stored == ROM_PLUS_V2 ? "v2" : stored == ROM_PLUS_V1 ? "v1" : nullptr;
        Serial.printf("[rom] card: checksum %08X (computed %08X), %s\n", (unsigned)stored, (unsigned)sum,
                      rev ? rev : "not a Mac Plus ROM");
        if (sum != stored) {
            snprintf(rom_problem_buf, sizeof(rom_problem_buf), "macplus.rom is damaged (sum %08X, not %08X)",
                     (unsigned)sum, (unsigned)stored);
            rom_problem = rom_problem_buf;
        } else if (!rev) {
            snprintf(rom_problem_buf, sizeof(rom_problem_buf), "macplus.rom is %08X, not a Mac Plus ROM",
                     (unsigned)stored);
            rom_problem = rom_problem_buf;
        } else if (rom_patch_split(h)) {
            rom_problem = "this ROM can't be patched (try v3, 4D1F8172)";
        } else {
            RomHeader hd = {{'T', 'M', 'A', 'C', 'R', 'O', 'M', '1'}, stored, 0, DISP_WIDTH, DISP_HEIGHT,
                           (uint16_t)(umac_ram_size == 256 * 1024 ? 256 : 128), 0};  // 128: the patch 128K, 512K and 1M share
            hd.crc32 = 0;
            for (auto p : h) hd.crc32 = crc32_le(hd.crc32, p, ROM_PIECE);
            const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, "macrom");
            RomHeader old = {};
            if (p) esp_partition_read(p, 0x20000, &old, sizeof(old));
            if (!p) {
                rom_problem = "no macrom partition (reflash over USB)";
            } else if (!memcmp(&old, &hd, sizeof(hd))) {
                Serial.println("[rom] flash already has this ROM");
            } else if (!write_rom(p, h, hd)) {
                rom_problem = "couldn't write the ROM to flash";
            } else {
                Serial.printf("[rom] copied to flash, patched for %dx%d %dK (crc %08X)\n", DISP_WIDTH, DISP_HEIGHT,
                              (unsigned)(umac_ram_size / 1024), (unsigned)hd.crc32);
            }
        }
    }
    for (auto p : h) free(p);
    if (rom_problem) Serial.printf("[rom] %s\n", rom_problem);
}

// ---------------------------------------------------------------- disk

static File disk_file;  // the card allows one open file: it holds whichever drive was used last
static int open_drive = 0;  // whose file disk_file is (0 the boot disk, 1 the second disk, -1 none)
static String disk_path;
static bool disk_ro;
static size_t disk_size;

// The second drive: any image in /tinymac/disks/, picked on the board.
static struct {
    String path;
    bool ro;
    size_t base;  // 84 for a DiskCopy 4.2 image
} d2;

// Points disk_file at drive d's image (closing the other drive's).
static bool use(int d)
{
    if (open_drive == d && disk_file) return true;
    if (disk_file) disk_file.close();
    open_drive = d;
    const String &path = d ? d2.path : disk_path;
    bool ro = d ? d2.ro : disk_ro;
    if (card && path.length()) disk_file = card->open(path, ro ? FILE_READ : "r+");
    return (bool)disk_file;
}

// ---- pulling the card
//
// The card is the floppy, and pulling it works like ejecting one: the Mac is
// told (with Command-Shift-1, its own eject key), puts the disk away, and
// asks for it ("Please insert the disk") the next time it needs it. Writes it
// makes while the card is out (the System tidying the disk as it ejects it)
// wait in RAM, and go onto the card only when the same disk comes back: same
// size, and its volume header exactly as the Mac last left it. A different
// card, or the same one changed on a computer meanwhile, is never written.
static bool pulled;
static uint32_t mdb_crc;  // the volume header (offset 1024) as it is on the card
struct Held {
    uint32_t offset;
    uint8_t data[512];
};
static Held *held[8];  // 4 KB at most: the heap is tight with Wi-Fi and the Mac
static int nheld;

static int held_find(uint32_t offset)
{
    for (int i = 0; i < nheld; i++)
        if (held[i]->offset == offset) return i;
    return -1;
}

static bool hold(uint32_t offset, const uint8_t *data)
{
    int i = held_find(offset);
    if (i < 0) {
        if (nheld == 8 || ESP.getFreeHeap() < 6 * 1024 || !(held[nheld] = (Held *)malloc(sizeof(Held)))) return false;
        i = nheld++;
        held[i]->offset = offset;
    }
    memcpy(held[i]->data, data, 512);
    return true;
}

// Forget the mount (the card went), so card_begin() looks for a card again.
void card_unmount()
{
    if (disk_file) disk_file.close();
    card = nullptr;
#ifndef TINYMAC_TEST_CARD
    SD.end();
#endif
}

static void card_lost()
{
    if (paging_active()) classic_ram_card_gone();  // the Mac's memory was on it: start again
    pulled = true;
    if (disk_file) disk_file.close();
    card = nullptr;
#ifndef TINYMAC_TEST_CARD
    SD.end();
#endif
    Serial.println("[card] pulled: the Mac ejects the disk");
    classic_card_pulled();
}

// Closes the disk so another file can be opened (the card allows one at a
// time); the caller has the Mac paused. card_disk_resume() reopens it.
void card_disk_suspend()
{
    if (disk_file) disk_file.close();
}

void card_disk_resume()
{
    if (card && !pulled) use(0);
}

static int disk_read(void *, uint8_t *data, unsigned int offset, unsigned int len)
{
    int i = held_find(offset);
    if (i >= 0 && len == 512) {
        memcpy(data, held[i]->data, 512);
        return 0;
    }
    if (pulled || !use(0)) return -1;
    if (disk_file.seek(offset) && disk_file.read(data, len) == (int)len) return 0;
    card_lost();
    return -1;
}

static int disk_write(void *, uint8_t *data, unsigned int offset, unsigned int len)
{
    if (!pulled && use(0) && disk_file.seek(offset) && disk_file.write(data, len) == len) {
        disk_file.flush();  // a pulled card loses at most this sector
        if (offset == 1024) mdb_crc = crc32_le(0, data, 512);
        return 0;
    }
    if (!pulled) card_lost();
    return len == 512 && hold(offset, data) ? 0 : -1;
}

// Is the card still there? One sector read, straight from the card.
static bool probe()
{
#ifdef TINYMAC_TEST_CARD
    return !sim_out;
#else
    uint8_t *b = (uint8_t *)malloc(512);
    bool ok = b && SD.readRAW(b, 0);
    free(b);
    return ok || !b;  // no memory to look with: assume it's there
#endif
}

// Called from the Mac's loop when the disk has been quiet for a moment.
void card_poll()
{
    if (!disk_path.length()) return;
    if (!pulled) {
        if (!probe()) card_lost();
        return;
    }
    static bool said_other;
    if (!card_begin()) {
        said_other = false;
        return;
    }
    File f = card->open(disk_path, disk_ro ? FILE_READ : "r+");
    uint8_t *mdb = (uint8_t *)malloc(512);
    bool same = f && mdb && f.size() == disk_size && f.seek(1024) && f.read(mdb, 512) == 512 &&
                crc32_le(0, mdb, 512) == mdb_crc;
    free(mdb);
    if (!same) {
        if (!said_other) Serial.println("[card] a different disk is in: waiting for the one the Mac was using");
        said_other = true;
        if (f) f.close();
        card = nullptr;
#ifndef TINYMAC_TEST_CARD
        SD.end();
#endif
        return;
    }
    int n = nheld;
    for (int i = 0; i < nheld; i++) {
        f.seek(held[i]->offset);
        f.write(held[i]->data, 512);
        if (held[i]->offset == 1024) mdb_crc = crc32_le(0, held[i]->data, 512);
        free(held[i]);
    }
    nheld = 0;
    f.flush();
    disk_file = f;
    open_drive = 0;
    pulled = said_other = false;
    Serial.printf("[card] back: the same disk, %d held write%s put on it\n", n, n == 1 ? "" : "s");
    classic_card_back();
}

bool card_disk_in() { return disk_path.length() && !pulled; }

// ---- the second drive

static int disk2_read(void *, uint8_t *data, unsigned int offset, unsigned int len)
{
    return !pulled && use(1) && disk_file.seek(d2.base + offset) && disk_file.read(data, len) == (int)len ? 0 : -1;
}

static int disk2_write(void *, uint8_t *data, unsigned int offset, unsigned int len)
{
    if (pulled || !use(1) || !disk_file.seek(d2.base + offset) || disk_file.write(data, len) != len) return -1;
    disk_file.flush();
    return 0;
}

int card_list_disks(String *names, int max)
{
    if (!card || pulled) return 0;
    if (disk_file) disk_file.close();  // the listing needs the one file the card allows
    open_drive = -1;
    int n = 0;
    File dir = card->open("/tinymac/disks");
    for (File f = dir ? dir.openNextFile() : File(); f && n < max; f = dir.openNextFile()) {
        String name = f.name();
        String low = name;
        low.toLowerCase();
        if (!f.isDirectory() && !name.startsWith(".") && !low.endsWith(".bak") &&
            (low.endsWith(".dsk") || low.endsWith(".img") || low.endsWith(".image") || low.endsWith(".dc42")))
            names[n++] = name;
        f.close();
    }
    if (dir) dir.close();
    std::sort(names, names + n, [](const String &a, const String &b) { return a.compareTo(b) < 0; });
    return n;
}

// The first time a writable disk goes in, a copy of it as <name>.bak: the
// Mac can write anything onto it. The card allows one open file, so the copy
// goes a few KB at a time, opening each file in turn (a couple of seconds for an
// 800K disk; the Mac is paused).
static bool backup(const String &path)
{
    String bak = path + ".bak", part = bak + ".part";
    if (card->exists(bak)) return true;
    // As big as the heap allows (with Wi-Fi up the largest block can be under 4 KB), in whole sectors.
    size_t chunk = std::min<size_t>(4096, (ESP.getMaxAllocHeap() > 1024 ? ESP.getMaxAllocHeap() - 512 : 0) & ~511u);
    uint8_t *buf = chunk ? (uint8_t *)malloc(chunk) : nullptr;
    bool ok = buf != nullptr;
    size_t size = 0;
    card->remove(part);
    for (size_t off = 0; ok;) {
        File in = card->open(path, FILE_READ);
        size = in ? in.size() : 0;
        int n = in && in.seek(off) ? in.read(buf, chunk) : -1;
        if (in) in.close();
        if (n <= 0) {
            ok = n == 0 && off == size;
            break;
        }
        File out = card->open(part, FILE_APPEND);
        ok = out && out.write(buf, n) == (size_t)n;
        if (out) out.close();
        off += n;
        delay(1);  // a few seconds of this: let the idle task feed the watchdog
    }
    free(buf);
    if (ok) {
        File out = card->open(part, FILE_READ);
        ok = out && out.size() == size;
        if (out) out.close();
    }
    ok = ok && card->rename(part, bak);  // a half-made copy never looks like a backup
    if (!ok) card->remove(part);
    Serial.printf("[disk] backup %s: %s\n", bak.c_str(), ok ? "made" : "failed");
    return ok;
}

// Is it a disk image (raw, or DiskCopy 4.2: name, sizes, then 0x0100), and
// for a writable one, is there a backup? Fills in where the data starts, how
// big it is and whether it's read-only.
static const char *examine(const String &path, size_t *base, size_t *size, bool *ro)
{
    if (!card || pulled) return "No card";
    if (disk_file) disk_file.close();  // the card allows one open file
    open_drive = -1;
    File f = card->open(path, FILE_READ);
    if (!f) return "Can't open it";
    uint8_t h[84];
    size_t len = f.size();
    bool dc42 = f.read(h, 84) == 84 && h[0] < 64 && h[82] == 1 && h[83] == 0;
    f.close();
    *base = dc42 ? 84 : 0;
    *size = dc42 ? (uint32_t)h[64] << 24 | h[65] << 16 | h[66] << 8 | h[67] : len;
    if (!*size || *size % 512 || *base + *size > len) return "That isn't a disk image";
    *ro = dc42;  // a write would leave a DiskCopy image's checksum wrong
    if (!*ro) {
        File w = card->open(path, "r+");
        *ro = !w;
        if (w) w.close();
    }
    if (!*ro && !backup(path)) return "Couldn't back it up (is the card full?)";
    return nullptr;
}

const char *card_check_disk2(const char *name)
{
    size_t base, size;
    bool ro;
    return examine(String("/tinymac/disks/") + name, &base, &size, &ro);
}

const char *card_open_disk2(const char *name, disc_descr_t *d)
{
    String path = String("/tinymac/disks/") + name;
    size_t base, size;
    bool ro;
    if (const char *why = examine(path, &base, &size, &ro)) return why;
    d2.path = path, d2.ro = ro, d2.base = base;
    memset(d, 0, sizeof(*d));
    d->size = size;
    d->read_only = ro;
    d->op_read = disk2_read;
    d->op_write = disk2_write;
    Serial.printf("[disk] second disk: %s, %u KB%s%s\n", name, (unsigned)(size / 1024), base ? ", DiskCopy 4.2" : "",
                  ro ? ", read-only" : "");
    return nullptr;
}

void card_close_disk2()
{
    if (open_drive == 1 && disk_file) disk_file.close();
    if (open_drive == 1) open_drive = -1;
    d2.path = "";
}

const char *card_open_disk(disc_descr_t *d)
{
    if (!card) return "No disk: put /tinymac/system.dsk on a card";
    const char *path = "/tinymac/system.dsk";
    if (!card->exists(path)) path = "/tinymac.dsk";  // the older name, still accepted
    bool ro = false;
    disk_file = card->open(path, "r+");
    if (!disk_file) disk_file = card->open(path, FILE_READ), ro = true;
    if (!disk_file) {
        Serial.println("[disk] no /tinymac/system.dsk on the card");
        return "No disk: no /tinymac/system.dsk";
    }
    char lk[2] = {};
    disk_file.read((uint8_t *)lk, 2);
    size_t size = disk_file.size();
    if (lk[0] != 'L' || lk[1] != 'K' || size % 512 || size < 400 * 1024 || size > 1440 * 1024) {
        Serial.printf("[disk] %s: %u bytes, no boot blocks\n", path, (unsigned)size);
        disk_file.close();
        return "No disk: system.dsk isn't a boot floppy";
    }
    Serial.printf("[disk] %s: %u KB, %s\n", path, (unsigned)(size / 1024), ro ? "read-only" : "writable");
    uint8_t mdb[512];
    disk_file.seek(1024);
    mdb_crc = disk_file.read(mdb, 512) == 512 ? crc32_le(0, mdb, 512) : 0;
    disk_path = path;
    disk_ro = ro;
    disk_size = size;
    open_drive = 0;
    d->size = size;
    d->read_only = ro;
    d->op_read = disk_read;
    d->op_write = disk_write;
    return nullptr;
}

// ---------------------------------------------------------------- logo
//
// Any size of 1-bit, grey or colour PNG or BMP, shrunk to fit (keeping its
// shape) and thresholded at half brightness; transparent counts as white.
// Each source pixel adds to the bin it falls in, so no full-size picture is
// ever held.

struct Scaler {
    int w, h;  // source
    struct Out {
        int n;
        uint32_t *sum, *cnt;
    } out[2];
};
static Scaler sc;
uint8_t logo_small[LOGO_SMALL * LOGO_SMALL / 8], logo_big[LOGO_BIG * LOGO_BIG / 8];
bool logo_from_card = false;

static void add_pixel(int x, int y, int luma)
{
    int side = sc.w > sc.h ? sc.w : sc.h, ox = (side - sc.w) / 2, oy = (side - sc.h) / 2;  // centred in a square
    for (auto &o : sc.out) {
        int i = ((y + oy) * o.n / side) * o.n + (x + ox) * o.n / side;
        o.sum[i] += luma;
        o.cnt[i]++;
    }
}

static void finish(Scaler::Out &o, uint8_t *bits)
{
    memset(bits, 0, o.n * o.n / 8);
    for (int i = 0; i < o.n * o.n; i++) {
        uint32_t v = o.cnt[i] ? o.sum[i] / o.cnt[i] : 255;  // margins are white
        if (v < 128) bits[i / 8] |= 0x80 >> (i % 8);
    }
}

static void png_draw(pngle_t *, uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint8_t rgba[4])
{
    int luma = (rgba[0] * 77 + rgba[1] * 150 + rgba[2] * 29) >> 8;
    luma = 255 - (255 - luma) * rgba[3] / 255;  // transparent -> white
    for (uint32_t j = 0; j < h; j++)
        for (uint32_t i = 0; i < w; i++) add_pixel(x + i, y + j, luma);
}

static void png_init(pngle_t *, uint32_t w, uint32_t h) { sc.w = w, sc.h = h; }

static bool decode_png(File &f)
{
    pngle_t *p = pngle_new();
    if (!p) return false;
    pngle_set_init_callback(p, png_init);
    pngle_set_draw_callback(p, png_draw);
    uint8_t buf[512];
    int n;
    bool ok = true;
    while (ok && (n = f.read(buf, sizeof(buf))) > 0) ok = pngle_feed(p, buf, n) >= 0;
    pngle_destroy(p);
    return ok && sc.w;
}

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t v = 0;
    for (int i = n - 1; i >= 0; i--) v = v << 8 | p[i];
    return v;
}

// Uncompressed BMP: 1, 8, 24 or 32 bits a pixel.
static bool decode_bmp(File &f)
{
    uint8_t hd[54];
    if (f.read(hd, 54) != 54 || hd[0] != 'B' || hd[1] != 'M' || le(hd + 30, 4) != 0) return false;
    uint32_t off = le(hd + 10, 4), bpp = le(hd + 28, 2);
    int32_t w = le(hd + 18, 4), h = le(hd + 22, 4);
    bool bottom_up = h > 0;
    if (h < 0) h = -h;
    if (w <= 0 || w > 2048 || h > 2048 || (bpp != 1 && bpp != 8 && bpp != 24 && bpp != 32)) return false;
    uint8_t pal[256][4] = {};
    if (bpp <= 8) f.read((uint8_t *)pal, (bpp == 1 ? 2 : 256) * 4);
    sc.w = w, sc.h = h;
    size_t row = ((w * bpp + 31) / 32) * 4;
    uint8_t *line = (uint8_t *)malloc(row);
    if (!line) return false;
    for (int r = 0; r < h; r++) {
        f.seek(off + r * row);
        if (f.read(line, row) != (int)row) break;
        int y = bottom_up ? h - 1 - r : r;
        for (int x = 0; x < w; x++) {
            const uint8_t *c;
            if (bpp == 1) c = pal[(line[x / 8] >> (7 - x % 8)) & 1];
            else if (bpp == 8) c = pal[line[x]];
            else c = line + x * (bpp / 8);
            add_pixel(x, y, (c[2] * 77 + c[1] * 150 + c[0] * 29) >> 8);  // BMP stores BGR
        }
    }
    free(line);
    return true;
}

// The fallback: a small compact computer, drawn here (no one's trademark).
static void fallback(uint8_t *bits, int n)
{
    memset(bits, 0, n * n / 8);
    auto set = [&](int x, int y) { bits[(y * n + x) / 8] |= 0x80 >> ((y * n + x) % 8); };
    auto rect = [&](int x0, int y0, int x1, int y1, bool fill) {
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
                if (fill || x == x0 || x == x1 || y == y0 || y == y1) set(x, y);
    };
    int u = n / 16;  // the 16x16 design, scaled
    rect(2 * u, 0, 13 * u + u - 1, 13 * u + u - 1, false);              // case
    rect(4 * u, 2 * u, 11 * u + u - 1, 8 * u + u - 1, false);           // screen
    rect(5 * u, 11 * u, 7 * u + u - 1, 11 * u + u - 1, true);           // floppy slot
    rect(3 * u, 14 * u, 12 * u + u - 1, 15 * u + u - 1, true);          // foot
}

void logo_load()
{
    fallback(logo_small, LOGO_SMALL);
    fallback(logo_big, LOGO_BIG);
    if (!card) return;
    const char *path = card->exists("/tinymac/logo.png") ? "/tinymac/logo.png"
                       : card->exists("/tinymac/logo.bmp") ? "/tinymac/logo.bmp" : nullptr;
    if (!path) return;
    // On the heap: the loop task's stack had 124 bytes left after a PNG with
    // these 2 KB on it.
    uint32_t *sum_s = (uint32_t *)calloc(LOGO_SMALL * LOGO_SMALL, 4), *cnt_s = (uint32_t *)calloc(LOGO_SMALL * LOGO_SMALL, 4);
    uint32_t *sum_b = (uint32_t *)calloc(LOGO_BIG * LOGO_BIG, 4), *cnt_b = (uint32_t *)calloc(LOGO_BIG * LOGO_BIG, 4);
    sc = {0, 0, {{LOGO_SMALL, sum_s, cnt_s}, {LOGO_BIG, sum_b, cnt_b}}};
    File f = card->open(path);
    bool ok = sum_s && cnt_s && sum_b && cnt_b && f && (strstr(path, ".png") ? decode_png(f) : decode_bmp(f));
    if (ok) {
        finish(sc.out[0], logo_small);
        finish(sc.out[1], logo_big);
        logo_from_card = true;
    }
    Serial.printf("[logo] %s: %s\n", path, ok ? "loaded" : "couldn't read it, using the built-in one");
    free(sum_s);
    free(cnt_s);
    free(sum_b);
    free(cnt_b);
}

void logo_draw(TFT_eSPI &tft, int x, int y, bool big)
{
    int n = big ? LOGO_BIG : LOGO_SMALL;
    tft.drawBitmap(x, y, big ? logo_big : logo_small, n, n, TFT_BLACK, TFT_WHITE);
}
