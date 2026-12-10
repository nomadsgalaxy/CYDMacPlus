/*
 * Copyright 2024 Matt Evans
 *
 * Portions of the {READ,WRITE}_{BYTE,WORD,LONG} macros are from
 * Musashi, Copyright 1998-2002 Karl Stenerud.
 *
 * Permission is hereby granted, free of charge, to any person
 * obtaining a copy of this software and associated documentation files
 * (the "Software"), to deal in the Software without restriction,
 * including without limitation the rights to use, copy, modify, merge,
 * publish, distribute, sublicense, and/or sell copies of the Software,
 * and to permit persons to whom the Software is furnished to do so,
 * subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be
 * included in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
 * NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS
 * BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN
 * ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
 * CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef MACHW_H
#define MACHW_H

#include <stdint.h>
#include <string.h>
#include "rom.h"

#define ROM_ADDR        0x400000        /* Regular base (and 0, when overlay=0 */
/* Tiny Mac: the Mac's RAM size is chosen at power-up (ram=128K, 256K, 512K,
 * 1M or 2M), always a power of two, so wrapping an address is a mask. */
extern uint32_t umac_ram_size;
#define RAM_SIZE        umac_ram_size
#define RAM_SIZE_MAX    (2048 * 1024)
#define RAM_HIGH_ADDR   0x600000

#define PV_SONY_ADDR    0xc00069        /* Magic address for replacement driver PV ops */

////////////////////////////////////////////////////////////////////////////////
// RAM accessors
//
// This isn't a wonderful place, but RAM access is needed in various files.

extern uint8_t *_ram_base;
extern uint8_t *_rom_base;
extern uint8_t *_fb_base;  // Separate framebuffer in internal RAM

// Framebuffer region: offset and size
#define FB_SIZE         (DISP_WIDTH * DISP_HEIGHT / 8)
#define FB_START        (RAM_SIZE - (FB_SIZE + 0x380))
#define FB_END          (FB_START + FB_SIZE)
#define IS_FB_ADDR(x)   ((x) >= FB_START && (x) < FB_END)
#define FB_OFFSET(x)    ((x) - FB_START)

static inline uint8_t *ram_get_base(void)
{
        return _ram_base;
}

static inline uint8_t *rom_get_base(void)
{
        return _rom_base;
}

static inline uint8_t *fb_get_base(void)
{
        return _fb_base;
}

extern int overlay;

#define ADR24(x)                        ((x) & 0xffffff)

/* Let's do it like this:
 *
 * When overlay=1:  (reset)
 *  - ROM is at 0-0x10_0000 (hm, to 0x40_0000 pretty much) and 0x40_0000-0x50_0000
 *  - RAM is at 0x60_0000-0x80_0000
 *
 * When overlay=0:
 *  - ROM is at 0x40_0000-0x50_0000
 *  - RAM is at 0-0x40_0000
 *  - manuals say 0x60_0000-0x80_00000 is "unassigned", but may as well make RAM here too
 *
 * i.e. RAM is 60-80, or !overlay and 0.  And ROM is 40-50, or overlay and 0.
 */
#define IS_ROM(x)       (((ADR24(x) & 0xf00000) == ROM_ADDR) || (overlay && (ADR24(x) & 0xf00000) == 0))
/* RAM: always at 0x600000-0x7fffff, sometimes at 0 (0 most likely so check first!) */
#define IS_RAM(x)       ((!overlay && ((ADR24(x) & 0xc00000) == 0)) || ((ADR24(x) & 0xe00000) == RAM_HIGH_ADDR))

#define CLAMP_RAM_ADDR(x) ((x) & (RAM_SIZE - 1))

#define IS_VIA(x)       ((ADR24(x) & 0xe80000) == 0xe80000)
#define IS_IWM(x)       ((ADR24(x) >= 0xdfe1ff) && (ADR24(x) < (0xdfe1ff + 0x2000)))
#define IS_SCC_RD(x)    ((ADR24(x) & 0xf00000) == 0x900000)
#define IS_SCC_WR(x)    ((ADR24(x) & 0xf00000) == 0xb00000)
#define IS_DUMMY(x)     (((ADR24(x) >= 0x800000) && (ADR24(x) < 0x9ffff8)) || ((ADR24(x) & 0xf00000) == 0x500000))
#define IS_TESTSW(x)    (ADR24(x) >= 0xf00000)
#define IS_ESP_IPC(x)   ((ADR24(x) >= 0xF00000) && (ADR24(x) < 0xF000100))


/* Unaligned/BE read/write macros from Mushashi: */
#define READ_BYTE(BASE, ADDR)           (BASE)[ADDR]
#define READ_WORD(BASE, ADDR)           (((BASE)[ADDR]<<8) |            \
                                         (BASE)[(ADDR)+1])
#define READ_LONG(BASE, ADDR)           (((BASE)[ADDR]<<24) |           \
                                         ((BASE)[(ADDR)+1]<<16) |       \
                                         ((BASE)[(ADDR)+2]<<8) |        \
                                         (BASE)[(ADDR)+3])
#define READ_WORD_AL(BASE, ADDR)         (__builtin_bswap16(*(uint16_t *)&(BASE)[(ADDR)]))

#define WRITE_BYTE(BASE, ADDR, VAL)     do { \
                (BASE)[ADDR] = (VAL)&0xff;   \
        } while(0)
#define WRITE_WORD(BASE, ADDR, VAL)     do {                            \
                (BASE)[ADDR] = ((VAL)>>8) & 0xff;                       \
                (BASE)[(ADDR)+1] = (VAL)&0xff;                          \
        } while(0)
#define WRITE_LONG(BASE, ADDR, VAL)     do {                            \
                (BASE)[ADDR] = ((VAL)>>24) & 0xff;                      \
                (BASE)[(ADDR)+1] = ((VAL)>>16)&0xff;                    \
                (BASE)[(ADDR)+2] = ((VAL)>>8)&0xff;                     \
                (BASE)[(ADDR)+3] = (VAL)&0xff;                          \
        } while(0)

/* Specific RAM/ROM access: */

/* Tiny Mac: guest RAM is paged. The ESP32 has ~250 KB of free 8-bit RAM
 * but no single block over ~110 KB, so RAM is a table of 1 KB pages
 * pointing into whatever heap blocks the board could get. The framebuffer
 * pages point into one contiguous buffer so the display can read it.
 * 68000 word/long accesses are even-aligned, so only a long at offset 0x3fe
 * (or an odd word, which a real 68000 would trap) can straddle pages.
 */
#ifndef RAM_PAGE_SHIFT
#define RAM_PAGE_SHIFT  10  /* 1 KB pages */
#endif
#define RAM_PAGE_MASK   ((1 << RAM_PAGE_SHIFT) - 1)
#define RAM_PAGES       (RAM_SIZE >> RAM_PAGE_SHIFT)
/* Tiny Mac: one 16-bit entry per page (4 KB for a 2 MB Mac, where two pointer
 * tables took 16 KB). The low 14 bits index umac_ram_frames, the 1 KB blocks
 * of SRAM the pages live in (0: the page isn't in SRAM). RAM_MAP_R maps it
 * for reads, RAM_MAP_W for writes. Without paging every page is mapped both
 * ways and nothing faults. With paging (the Mac's RAM on the card) a page
 * without RAM_MAP_R makes the platform's umac_ram_fault() bring it in, or
 * just map it again if the clock had only unmapped it, and the first write
 * since it came in goes through umac_ram_wfault(), which marks it dirty. */
#define RAM_MAP_R       0x4000
#define RAM_MAP_W       0x8000
#define RAM_MAP_FRAME   0x3fff
extern uint16_t *umac_ram_map;     /* RAM_PAGES entries, allocated by the platform */
extern uint8_t **umac_ram_frames;  /* [0] is unused */
uint8_t *umac_ram_fault(uint32_t page);
uint8_t *umac_ram_wfault(uint32_t page);
static inline uint8_t *ram_page(uint32_t page)
{
        unsigned e = umac_ram_map[page];
        return __builtin_expect((e & RAM_MAP_R) != 0, 1) ? umac_ram_frames[e & RAM_MAP_FRAME] : umac_ram_fault(page);
}
static inline uint8_t *ram_wpage(uint32_t page)
{
        unsigned e = umac_ram_map[page];
        return __builtin_expect((e & RAM_MAP_W) != 0, 1) ? umac_ram_frames[e & RAM_MAP_FRAME] : umac_ram_wfault(page);
}
/* Tiny Mac: the 68000 fetches its instruction words through a window, a host
 * pointer to the ROM or to the RAM page under the PC, so most fetches skip the
 * address decode and the page map (m68kcpu.h, m68ki_fetch_16). umac_pc_lim is
 * the window's size less one, 0 when it's empty. Whatever unmaps a RAM page or
 * moves it to another frame, or changes the memory map, empties it first. */
extern const uint8_t *umac_pc_base;
extern uint32_t umac_pc_lo, umac_pc_lim;
static inline void umac_pc_flush(void) { umac_pc_lim = 0; }
unsigned int umac_pc_fetch(unsigned int address);  /* the word there, the slow way, and the window moves to it */

#define RAM_PTR(addr)   (ram_page((addr) >> RAM_PAGE_SHIFT) + ((addr) & RAM_PAGE_MASK))
#define RAM_WPTR(addr)  (ram_wpage((addr) >> RAM_PAGE_SHIFT) + ((addr) & RAM_PAGE_MASK))

static inline unsigned int ram_rd8(uint32_t a) { return *RAM_PTR(a); }
static inline unsigned int ram_rd16(uint32_t a)
{
        if (__builtin_expect((a & RAM_PAGE_MASK) != RAM_PAGE_MASK, 1)) {
                const uint8_t *p = RAM_PTR(a);
                return (p[0] << 8) | p[1];
        }
        return (ram_rd8(a) << 8) | ram_rd8(CLAMP_RAM_ADDR(a + 1));
}
static inline unsigned int ram_rd32(uint32_t a)
{
        if (__builtin_expect((a & RAM_PAGE_MASK) <= RAM_PAGE_MASK - 3, 1)) {
                const uint8_t *p = RAM_PTR(a);
                return (p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
        }
        return (ram_rd16(a) << 16) | ram_rd16(CLAMP_RAM_ADDR(a + 2));
}
static inline void ram_wr8(uint32_t a, unsigned int v) { *RAM_WPTR(a) = v; }
static inline void ram_wr16(uint32_t a, unsigned int v)
{
        if (__builtin_expect((a & RAM_PAGE_MASK) != RAM_PAGE_MASK, 1)) {
                uint8_t *p = RAM_WPTR(a);
                p[0] = v >> 8;
                p[1] = v;
                return;
        }
        ram_wr8(a, v >> 8);
        ram_wr8(CLAMP_RAM_ADDR(a + 1), v);
}
static inline void ram_wr32(uint32_t a, unsigned int v)
{
        if (__builtin_expect((a & RAM_PAGE_MASK) <= RAM_PAGE_MASK - 3, 1)) {
                uint8_t *p = RAM_WPTR(a);
                p[0] = v >> 24;
                p[1] = v >> 16;
                p[2] = v >> 8;
                p[3] = v;
                return;
        }
        ram_wr16(a, v >> 16);
        ram_wr16(CLAMP_RAM_ADDR(a + 2), v);
}
/* Bulk copies for the disc driver, which used to memcpy into flat RAM. */
static inline void ram_copy_in(uint32_t a, const uint8_t *src, uint32_t len)
{
        while (len) {
                uint32_t n = RAM_PAGE_MASK + 1 - (a & RAM_PAGE_MASK);
                if (n > len) n = len;
                memcpy(RAM_WPTR(a), src, n);
                a = CLAMP_RAM_ADDR(a + n); src += n; len -= n;
        }
}
static inline void ram_copy_out(uint8_t *dst, uint32_t a, uint32_t len)
{
        while (len) {
                uint32_t n = RAM_PAGE_MASK + 1 - (a & RAM_PAGE_MASK);
                if (n > len) n = len;
                memcpy(dst, RAM_PTR(a), n);
                a = CLAMP_RAM_ADDR(a + n); dst += n; len -= n;
        }
}

#define RAM_RD8(addr)                   ram_rd8(addr)
#define RAM_RD16(addr)                  ram_rd16(addr)
#define RAM_RD_ALIGNED_BE16(addr)       ram_rd16(addr)
#define RAM_RD32(addr)                  ram_rd32(addr)
#define RAM_WR8(addr, val)              ram_wr8(addr, val)
#define RAM_WR16(addr, val)             ram_wr16(addr, val)
#define RAM_WR32(addr, val)             ram_wr32(addr, val)

#define ROM_RD8(addr)                   READ_BYTE(_rom_base, addr)
#define ROM_RD16(addr)                  READ_WORD(_rom_base, addr)
#define ROM_RD_ALIGNED_BE16(addr)       READ_WORD_AL(_rom_base, addr)
#define ROM_RD32(addr)                  READ_LONG(_rom_base, addr)

// Emulator loop quantum and derived cycle count.
// Override via build flags or the outer project's machw.h; default = 5000 µs.
// Larger values reduce loop overhead but make mouse/kbd less responsive.
#ifndef UMAC_EXECLOOP_QUANTUM
#define UMAC_EXECLOOP_QUANTUM  5000
#endif
#ifndef UMAC_CYCLES_PER_QUANTUM
#define UMAC_CYCLES_PER_QUANTUM (UMAC_EXECLOOP_QUANTUM * 8)
#endif

#endif
