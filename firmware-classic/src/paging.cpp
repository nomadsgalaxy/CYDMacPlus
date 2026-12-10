// Paged guest RAM: the Mac's memory lives on the card's scratch partition
// (MBR type 0xDA, docs/sd-card.md), and the part it's using sits in an SRAM
// cache. Pages are 1 KB, two card sectors each.
//
// Replacement is a clock with second chances done by unmapping: the hand
// clears a page's mapped bits (it keeps its frame), and if the Mac touches it before the hand
// comes round again it faults back in from SRAM for free. Only pages the hand
// finds still unmapped are evicted, and only dirty ones are written. A page
// never written yet is zero-filled instead of read.
#include <SD.h>
#include <sd_diskio.h>
#include "ff.h"
#include "diskio.h"
#include "classic.h"
#include "card.h"
#include "paging.h"
extern "C" {
#include "machw.h"
}

static const int PAGE = 1 << RAM_PAGE_SHIFT, SECTORS = PAGE / 512;
static uint32_t swap_lba;  // the scratch partition's first sector
static uint8_t **frame;    // PAGE-byte frames
static int16_t *frame_page;  // the page a frame holds, -1 for none
static uint8_t *frame_pinned;
static uint32_t (*frame_sum)[2];  // a frame's contents when it was first written, to skip unchanged write-backs
static int nframes, hand;
static uint16_t frame0;      // umac_ram_frames index of frame[0]; the rest follow
static uint8_t *on_card;     // bit per page: the card has it (it was evicted dirty once)
static uint8_t *dirty_bits;  // bit per page: written since it came in
static bool active;
static PagingStats st;
static uint8_t pdrv = 0xFF;  // the card's FatFs drive, for multi-sector reads

// The SD library keeps its drive number private and only reads one sector per
// command; ff_sd_read() reads a page's sectors in one (CMD18), which saves the
// card's access time on the second. Found by its size and type: there's one card.
DRESULT ff_sd_read(uint8_t pdrv, uint8_t *buffer, DWORD sector, UINT count);
DRESULT ff_sd_write(uint8_t pdrv, const uint8_t *buffer, DWORD sector, UINT count);

bool paging_active() { return active; }
const PagingStats &paging_stats() { return st; }

static bool has_bit(const uint8_t *b, int p) { return b[p >> 3] & (1 << (p & 7)); }
static void set_bit(uint8_t *b, int p, bool v)
{
    if (v) b[p >> 3] |= 1 << (p & 7);
    else b[p >> 3] &= ~(1 << (p & 7));
}

uint16_t classic_add_frame(uint8_t *p);  // main.cpp: the next umac_ram_frames entry

static void unmap(int p) { umac_ram_map[p] &= RAM_MAP_FRAME; }  // still in SRAM, but the next touch faults

// No scratch partition: /tinymac/scratch.bin on the FAT side, so a card fresh
// from a computer works too. Seeking past the end allocates the clusters
// without writing them (FatFs), and a card that isn't fragmented gives one
// run; the pages are then read and written as raw sectors, like the partition.
// Its contents are never trusted, the same as the partition's.
static uint32_t find_swap_file()
{
    static const UINT MAX_RAM = RAM_SIZE_MAX;  // the biggest `ram`, so changing it never re-makes the file
    char path[32];
    snprintf(path, sizeof(path), "%u:/tinymac/scratch.bin", pdrv);
    FIL *f = (FIL *)malloc(sizeof(FIL));
    if (!f) return 0;
    uint32_t lba = 0;
    FRESULT r = f_open(f, path, FA_READ | FA_WRITE | FA_OPEN_ALWAYS);
    if (r == FR_OK) {
        bool made = f_size(f) < MAX_RAM;
        if (made && (r = f_lseek(f, MAX_RAM)) == FR_OK && f_tell(f) != MAX_RAM) r = FR_DENIED;  // card full
        FATFS *fs = f->obj.fs;
        DWORD first = f->obj.sclust, csize = fs->csize * 512u;
        bool run = r == FR_OK && first >= 2;
        for (UINT off = 0; run && off < MAX_RAM; off += csize)  // one run of clusters, or no good
            run = f_lseek(f, off + 1) == FR_OK && f->clust == first + off / csize;
        if (run) lba = fs->database + (first - 2) * fs->csize;
        f_close(f);
        Serial.printf("[ram] %s %s: %s\n", made ? "made" : "found", path + 2,
                      lba ? "ok" : r != FR_OK ? "no room on the card" : "in pieces (copy the card's files off and back)");
        if (!lba && made) f_unlink(path);
    }
    free(f);
    return lba;
}

// The card's 0xDA partition if it's big enough for the Mac's RAM, or else the
// scratch file.
static bool find_swap()
{
    uint8_t *mbr = (uint8_t *)malloc(512);
    bool ok = mbr && SD.readRAW(mbr, 0) && mbr[510] == 0x55 && mbr[511] == 0xAA;
    for (int i = 0; ok && i < 4 && !swap_lba; i++) {
        const uint8_t *e = mbr + 446 + 16 * i;
        uint32_t start = e[8] | e[9] << 8 | e[10] << 16 | (uint32_t)e[11] << 24;
        uint32_t count = e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24;
        if (e[4] == 0xDA && count >= RAM_SIZE / 512) swap_lba = start;
    }
    for (uint8_t d = 0; ok && d < FF_VOLUMES && pdrv == 0xFF; d++)
        if (sdcard_type(d) == SD.cardType() && sdcard_num_sectors(d) == SD.numSectors()) pdrv = d;
    uint8_t *check = ok && pdrv != 0xFF ? (uint8_t *)malloc(1024) : nullptr;  // the MBR both ways, then sector 1
    if (!check || ff_sd_read(pdrv, check, 0, 2) != RES_OK || memcmp(check, mbr, 512)) pdrv = 0xFF;
    free(check);
    free(mbr);
    if (!swap_lba && pdrv != 0xFF) swap_lba = find_swap_file();
    return swap_lba != 0;
}

// Two independent 32-bit hashes of a page (FNV-1a and a multiply-rotate), so
// a page that only looks unchanged is about a 2^-64 chance.
static void page_sum(const uint8_t *m, uint32_t out[2])
{
    const uint32_t *w = (const uint32_t *)m;
    uint32_t a = 2166136261u, b = 0x9E3779B9u;
    for (int i = 0; i < PAGE / 4; i++) {
        a = (a ^ w[i]) * 16777619u;
        b = ((b + w[i]) * 0x85EBCA6Bu);
        b = b << 13 | b >> 19;
    }
    out[0] = a, out[1] = b;
}

static void card_io(bool write, uint8_t *buf, int p)
{
    uint32_t t0 = micros();
    bool ok = true;
    if (pdrv != 0xFF && sdcard_type(pdrv) != CARD_NONE)  // the card can be remounted under us
        // One command for the page's sectors (CMD18, or CMD25 for a write) saves the card's access time on the second.
        ok = (write ? ff_sd_write(pdrv, buf, swap_lba + p * SECTORS, SECTORS)
                    : ff_sd_read(pdrv, buf, swap_lba + p * SECTORS, SECTORS)) == RES_OK;
    else
        for (int s = 0; s < SECTORS && ok; s++)
            ok = write ? SD.writeRAW(buf + s * 512, swap_lba + p * SECTORS + s)
                       : SD.readRAW(buf + s * 512, swap_lba + p * SECTORS + s);
    st.io_us += micros() - t0;
    if (card_test_out_now()) ok = false;  // {"type":"_card","out":true}: as if it had gone mid-transfer
    if (!ok) {  // the Mac's memory went with the card: say so and start again when it's back
        active = false;
        classic_ram_card_gone();
    }
}

static int victim()
{
    umac_pc_flush();  // pages are about to be unmapped or evicted, maybe the one the 68000 runs from
    for (;;) {
        int f = hand;
        hand = (hand + 1) % nframes;
        if (frame_pinned[f]) continue;
        int p = frame_page[f];
        if (p < 0) return f;
        if (umac_ram_map[p] & RAM_MAP_R) {  // touched since the hand last came by: a second chance
            unmap(p);
            continue;
        }
        if (has_bit(dirty_bits, p)) {  // written, but back to what it was (often, in the Finder): the card has it
            uint32_t now[2];
            page_sum(frame[f], now);
            if (now[0] == frame_sum[f][0] && now[1] == frame_sum[f][1]) {
                st.same++;
                set_bit(dirty_bits, p, false);
            }
        }
        if (has_bit(dirty_bits, p)) {
            card_io(true, frame[f], p);
            st.writes++;
            set_bit(on_card, p, true);
            set_bit(dirty_bits, p, false);
        }
        umac_ram_map[p] = 0;
        frame_page[f] = -1;
        return f;
    }
}

extern "C" uint8_t *umac_ram_fault(uint32_t p)
{
    unsigned e = umac_ram_map[p];
    if (e & RAM_MAP_FRAME) {  // still in SRAM, only unmapped by the clock
        st.soft++;
        umac_ram_map[p] = e | RAM_MAP_R;
        return umac_ram_frames[e & RAM_MAP_FRAME];
    }
    int f = victim();
    if (has_bit(on_card, p)) {
        card_io(false, frame[f], p);
        st.reads++;
    } else {
        memset(frame[f], 0, PAGE);  // never written: zeros, no card read
    }
    st.faults++;
    frame_page[f] = p;
    umac_ram_map[p] = (frame0 + f) | RAM_MAP_R;
    return frame[f];
}

// The first write to a page since it came in (or was written back): mark it
// dirty and map it for writing.
extern "C" uint8_t *umac_ram_wfault(uint32_t p)
{
    uint8_t *m = ram_page(p);  // make sure it's in, and mapped for reading
    if (!has_bit(dirty_bits, p)) {  // the first write since it came in: remember what the card has
        int f = (umac_ram_map[p] & RAM_MAP_FRAME) - frame0;
        if (f >= 0 && f < nframes && !frame_pinned[f]) page_sum(m, frame_sum[f]);
    }
    set_bit(dirty_bits, p, true);
    umac_ram_map[p] |= RAM_MAP_W;
    return m;
}

bool paging_possible() { return card && card == &SD && (swap_lba || find_swap()); }

bool paging_begin(int cache_kb, int pinned_kb, uint32_t fb_first_page, uint32_t heap_reserve)
{
    if (!paging_possible()) {
        Serial.println("[ram] no scratch partition (type 0xDA) or scratch file on the card");
        return false;
    }
    int pages = RAM_PAGES;
    nframes = cache_kb * 1024 / PAGE;
    frame = (uint8_t **)calloc(nframes, sizeof(uint8_t *));
    frame_page = (int16_t *)malloc(nframes * sizeof(int16_t));
    frame_pinned = (uint8_t *)calloc(nframes, 1);
    frame_sum = (uint32_t(*)[2])calloc(nframes, sizeof(*frame_sum));
    on_card = (uint8_t *)calloc(pages / 8 + 1, 1);
    dirty_bits = (uint8_t *)calloc(pages / 8 + 1, 1);
    if (!frame || !frame_page || !frame_pinned || !frame_sum || !on_card || !dirty_bits) return false;
    int got = 0;
    while (got < nframes) {  // frames come out of the heap in as few blocks as it allows
        size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT);
        size_t free_now = heap_caps_get_free_size(MALLOC_CAP_8BIT);
        size_t n = std::min<size_t>((size_t)(nframes - got), (largest > 64 ? largest - 64 : 0) / PAGE);
        if (free_now < heap_reserve + PAGE || !n) break;
        n = std::min<size_t>(n, (free_now - heap_reserve) / PAGE);
        uint8_t *blk = n ? (uint8_t *)malloc(n * PAGE) : nullptr;
        if (!blk) break;
        for (size_t i = 0; i < n; i++) frame[got++] = blk + i * PAGE;
    }
    int pinned = pinned_kb * 1024 / PAGE;
    if (got < pinned + 8) {
        Serial.printf("[ram] only %d KB of cache fits\n", got * PAGE / 1024);
        return false;
    }
    if (got < nframes) Serial.printf("[ram] only %d of %d KB of cache fits\n", got * PAGE / 1024, cache_kb);
    nframes = got;
    for (int f = 0; f < nframes; f++) {
        frame_page[f] = -1;
        uint16_t i = classic_add_frame(frame[f]);
        if (!f) frame0 = i;
    }
    // Below the framebuffer every page is paged, except low memory (vectors,
    // system globals, the start of the system heap), which stays in SRAM.
    for (uint32_t p = 0; p < fb_first_page; p++) {
        umac_ram_map[p] = 0;
        if ((int)p < pinned) {
            memset(frame[p], 0, PAGE);
            frame_pinned[p] = 1;
            frame_page[p] = p;
            umac_ram_map[p] = (frame0 + p) | RAM_MAP_R | RAM_MAP_W;  // never written back, so never dirty
        }
    }
    hand = 0;
    active = true;
    Serial.printf("[ram] paged: %u KB for the Mac, %d KB of it in SRAM (%d KB pinned), the rest on the card from "
                  "sector %u (%s reads); heap left: free %u largest %u\n",
                  (unsigned)(RAM_SIZE / 1024), nframes * PAGE / 1024, pinned_kb, (unsigned)swap_lba,
                  pdrv != 0xFF ? "2-sector" : "1-sector",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    return true;
}
