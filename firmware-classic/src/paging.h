// Paged guest RAM on the card's scratch partition (paging.cpp).
#pragma once
#include <Arduino.h>

struct PagingStats {
    uint32_t faults, soft, reads, writes;  // faults: pairs brought in; soft: remapped from SRAM
    uint32_t same;                         // dirty pages not written back: their contents were unchanged
    uint32_t io_us;                        // time spent reading and writing the card
};

// Puts the Mac's RAM (below the framebuffer) on the card with cache_kb of it
// in SRAM, the first pinned_kb always there. Call before umac_init(), with the
// framebuffer pages already mapped. False (nothing changed) without a scratch
// partition or the cache memory.
bool paging_begin(int cache_kb, int pinned_kb, uint32_t fb_first_page, uint32_t heap_reserve);
bool paging_active();
bool paging_possible();  // the card has a scratch partition big enough for the Mac's RAM
const PagingStats &paging_stats();
// main.cpp: the card went while the Mac's memory was on it.
void classic_ram_card_gone();
