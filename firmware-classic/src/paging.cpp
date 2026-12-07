// Paged guest RAM: the Mac's memory lives on the card's scratch partition
// (MBR type 0xDA, docs/sd-card.md), and the part it's using sits in an SRAM
// cache. Pages move in pairs of 256 bytes, one card sector each.
//
// Replacement is a clock with second chances done by unmapping: the hand
// clears a pair's page-table entries, and if the Mac touches it before the
// hand comes round again it faults back in from SRAM for free. Only pairs the
// hand finds still unmapped are evicted, and only dirty ones are written. A
// pair never written yet is zero-filled instead of read.
#include <SD.h>
#include "classic.h"
#include "card.h"
#include "paging.h"
extern "C" {
#include "machw.h"
}

static const int PAIRS = RAM_PAGES / 2;
static uint32_t swap_lba;  // the scratch partition's first sector
static uint8_t **frame;    // 512-byte frames
static int16_t *frame_pair;  // the pair a frame holds, -1 for none
static uint8_t *frame_pinned;
static int nframes, hand;
static int16_t pair_frame[PAIRS];   // the frame holding a pair, -1 for none
static uint8_t on_card[PAIRS / 8];  // the card has this pair (it was evicted dirty once)
static bool active;
static PagingStats st;

bool paging_active() { return active; }
const PagingStats &paging_stats() { return st; }

static uint8_t pair_dirty[PAIRS / 8];
static bool dirty(int q) { return pair_dirty[q >> 3] & (1 << (q & 7)); }
static bool mapped(int q) { return umac_ram_pages[2 * q] || umac_ram_pages[2 * q + 1]; }

static void map(int q, int f)  // for reading; writes map on their first fault, once the pair is marked dirty
{
    umac_ram_pages[2 * q] = frame[f];
    umac_ram_pages[2 * q + 1] = frame[f] + 256;
}

static void unmap(int q)
{
    umac_ram_pages[2 * q] = umac_ram_pages[2 * q + 1] = nullptr;
    umac_ram_wpages[2 * q] = umac_ram_wpages[2 * q + 1] = nullptr;
}

// The card's 0xDA partition, if it's big enough for the Mac's RAM.
static bool find_swap()
{
    uint8_t *mbr = (uint8_t *)malloc(512);
    bool ok = mbr && SD.readRAW(mbr, 0) && mbr[510] == 0x55 && mbr[511] == 0xAA;
    for (int i = 0; ok && i < 4 && !swap_lba; i++) {
        const uint8_t *e = mbr + 446 + 16 * i;
        uint32_t start = e[8] | e[9] << 8 | e[10] << 16 | (uint32_t)e[11] << 24;
        uint32_t count = e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24;
        if (e[4] == 0xDA && count >= (uint32_t)PAIRS) swap_lba = start;
    }
    free(mbr);
    return swap_lba != 0;
}

// The Mac's memory is gone with the card: say so and start again when it's back.
static void card_gone()
{
    active = false;
    classic_ram_card_gone();
}

static int victim()
{
    for (;;) {
        int f = hand;
        hand = (hand + 1) % nframes;
        if (frame_pinned[f]) continue;
        int q = frame_pair[f];
        if (q < 0) return f;
        if (mapped(q)) {  // touched since the hand last came by: a second chance
            unmap(q);
            continue;
        }
        if (dirty(q)) {
            uint32_t t0 = micros();
            if (!SD.writeRAW(frame[f], swap_lba + q)) card_gone();
            st.io_us += micros() - t0;
            st.writes++;
            on_card[q >> 3] |= 1 << (q & 7);
            pair_dirty[q >> 3] &= ~(1 << (q & 7));
        }
        pair_frame[q] = -1;
        frame_pair[f] = -1;
        return f;
    }
}

extern "C" uint8_t *umac_ram_fault(uint32_t page)
{
    int q = page >> 1, f = pair_frame[q];
    if (f >= 0) {  // still in SRAM, only unmapped by the clock
        st.soft++;
        map(q, f);
        return umac_ram_pages[page];
    }
    f = victim();
    if (on_card[q >> 3] & (1 << (q & 7))) {
        uint32_t t0 = micros();
        if (!SD.readRAW(frame[f], swap_lba + q)) card_gone();
        st.io_us += micros() - t0;
        st.reads++;
    } else {
        memset(frame[f], 0, 512);  // never written: zeros, no card read
    }
    st.faults++;
    pair_frame[q] = f;
    frame_pair[f] = q;
    map(q, f);
    return umac_ram_pages[page];
}

// The first write to a pair since it came in (or was written back): mark it
// dirty and map it for writing.
extern "C" uint8_t *umac_ram_wfault(uint32_t page)
{
    int q = page >> 1;
    ram_page(page);  // make sure it's in (and mapped for reading)
    pair_dirty[q >> 3] |= 1 << (q & 7);
    umac_ram_wpages[2 * q] = umac_ram_pages[2 * q];
    umac_ram_wpages[2 * q + 1] = umac_ram_pages[2 * q + 1];
    return umac_ram_wpages[page];
}

bool paging_begin(int cache_kb, int pinned_kb, uint32_t fb_first_page, uint32_t heap_reserve)
{
    if (!card || card != &SD || !find_swap()) {
        Serial.println("[ram] no scratch partition (type 0xDA) on the card: guest RAM stays in SRAM");
        return false;
    }
    nframes = cache_kb * 2;
    frame = (uint8_t **)calloc(nframes, sizeof(uint8_t *));
    frame_pair = (int16_t *)malloc(nframes * sizeof(int16_t));
    frame_pinned = (uint8_t *)calloc(nframes, 1);
    if (!frame || !frame_pair || !frame_pinned) return false;
    int got = 0;
    while (got < nframes) {  // frames come out of the heap in as few blocks as it allows
        size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), free_now = ESP.getFreeHeap();
        size_t n = std::min<size_t>((size_t)(nframes - got), (largest > 64 ? largest - 64 : 0) / 512);
        if (free_now < heap_reserve + 512 || !n) break;
        n = std::min<size_t>(n, (free_now - heap_reserve) / 512);
        uint8_t *blk = n ? (uint8_t *)malloc(n * 512) : nullptr;
        if (!blk) break;
        for (size_t i = 0; i < n; i++) frame[got++] = blk + i * 512;
    }
    if (got < nframes) {
        Serial.printf("[ram] only %d of %d KB of cache fits\n", got / 2, cache_kb);
        nframes = got;
    }
    for (int f = 0; f < nframes; f++) frame_pair[f] = -1;
    memset(pair_dirty, 0, sizeof(pair_dirty));
    memcpy(umac_ram_wpages, umac_ram_pages, sizeof(umac_ram_wpages));  // the framebuffer and the odd page
    memset(on_card, 0, sizeof(on_card));
    // Low memory (vectors, system globals, the start of the system heap) stays in SRAM.
    int pinned = pinned_kb * 2, paged = fb_first_page / 2;  // pairs wholly below the framebuffer
    if (fb_first_page & 1) {  // the page just below the framebuffer has no partner: it stays in SRAM
        uint8_t *odd = (uint8_t *)calloc(1, 256);
        if (!odd) return false;
        umac_ram_pages[fb_first_page - 1] = odd;
    }
    for (int q = 0; q < PAIRS; q++) pair_frame[q] = -1;
    for (int q = 0; q < paged; q++) {
        unmap(q);
        if (q < pinned && q < nframes - 8) {
            memset(frame[q], 0, 512);
            frame_pinned[q] = 1;
            pair_frame[q] = q;
            frame_pair[q] = q;
            map(q, q);
            umac_ram_wpages[2 * q] = umac_ram_pages[2 * q];  // pinned: never written back, so never dirty
            umac_ram_wpages[2 * q + 1] = umac_ram_pages[2 * q + 1];
        }
    }
    hand = 0;
    active = true;
    Serial.printf("[ram] paged: %u KB for the Mac, %d KB of it in SRAM (%d KB pinned), the rest on the card from "
                  "sector %u; heap left: free %u largest %u\n",
                  (unsigned)UMAC_MEMSIZE, nframes / 2, pinned_kb, (unsigned)swap_lba, (unsigned)ESP.getFreeHeap(),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
    return true;
}
