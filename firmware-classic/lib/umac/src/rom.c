/* umac ROM-patching code
 *
 * Copyright 2024 Matt Evans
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

#include <stdio.h>
#include <inttypes.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

#include "machw.h"
#include "rom.h"

#ifdef DEBUG
#define RDBG(...)       printf(__VA_ARGS__)
#else
#define RDBG(...)       do {} while(0)
#endif

#define RERR(...)       fprintf(stderr, __VA_ARGS__)

#define ROM_PLUSv3_VERSION      0x4d1f8172
/* Tiny Mac: v2 ("Lonely Heifers") has the same bytes at every site patched
 * below, including the .Sony driver at 0x17d30, so it takes the same patches. */
#define ROM_PLUSv2_VERSION      0x4d1eeae1
#define ROM_PLUSv3_SONYDRV      0x17d30

#define M68K_INST_NOP           0x4e71

////////////////////////////////////////////////////////////////////////////////
// Replacement drivers to thwack over the ROM

static const uint8_t sony_driver[] = {
#include "sonydrv.h"
};

/* Tiny Mac: a new Open for the driver, put after it (the PV address stays
 * the driver's last long word, where its PC-relative loads expect it). Like
 * the real Sony driver it installs a VBL task, which asks the platform every
 * half second (PV op 4) whether a disk went in and posts diskEvt if so. It
 * also adds drive 2, empty, for a second disk (PV op 5). Offsets are from the
 * driver's start:
 *   9c  movem.l a0-a1,-(sp)       a0  moveq #$2c,d0 (DrvSts + VBL task)
 *   a2  _NewPtrSysClear           a4  movea.l a0,a2
 *   a6  movem.l (sp)+,a0-a1       aa  cmpa.l #0,a2
 *   b0  beq.w $48 (openErr)       b4  movea.l pv(pc),a3
 *   b8  move.b #0,(a3) [PV open]  bc  lea $1e(a2),a1 (the VBL task)
 *   c0  move.w #1,4(a1) (vType)   c6  lea vbl(pc),a3
 *   ca  move.l a3,6(a1) (vblAddr) ce  move.w #30,10(a1) (vblCount)
 *   d4  movea.l a1,a0             d6  _VInstall
 *   d8  move.l #$1fffb,d0         de  movea.l a2,a0
 *   e0  addq.l #6,a0              e2  _AddDrive (drive 1)
 *   e4  moveq #$1e,d0             e6  _NewPtrSysClear (drive 2's DrvSts)
 *   e8  movea.l a0,a2             ea  move.l a2,d0
 *   ec  beq.s $102                ee  movea.l pv(pc),a3
 *   f2  move.b #5,(a3) [PV open 2] f6 move.l #$2fffb,d0
 *   fc  movea.l a2,a0             fe  addq.l #6,a0
 *  100  _AddDrive (drive 2)      102  moveq #0,d0
 *  104  rts
 * vbl:
 *  106  move.w #30,10(a0) (again in half a second)
 *  10c  movea.l pv(pc),a1        110  move.b #4,(a1) [PV: d0 = drive or 0]
 *  114  tst.l d0                 116  beq.s $11e
 *  118  movea.w #7,a0 (diskEvt)  11c  _PostEvent (d0 = the drive)
 *  11e  rts
 */
static const uint8_t sony_open_vbl[] = {
        0x48, 0xe7, 0x00, 0xc0, 0x70, 0x2c, 0xa7, 0x1e, 0x24, 0x48, 0x4c, 0xdf, 0x03, 0x00, 0xb5, 0xfc,
        0x00, 0x00, 0x00, 0x00, 0x67, 0x00, 0xff, 0x96, 0x26, 0x7a, 0xff, 0xe2, 0x16, 0xbc, 0x00, 0x00,
        0x43, 0xea, 0x00, 0x1e, 0x33, 0x7c, 0x00, 0x01, 0x00, 0x04, 0x47, 0xfa, 0x00, 0x3e, 0x23, 0x4b,
        0x00, 0x06, 0x33, 0x7c, 0x00, 0x1e, 0x00, 0x0a, 0x20, 0x49, 0xa0, 0x33, 0x20, 0x3c, 0x00, 0x01,
        0xff, 0xfb, 0x20, 0x4a, 0x5c, 0x88, 0xa0, 0x4e, 0x70, 0x1e, 0xa7, 0x1e, 0x24, 0x48, 0x20, 0x0a,
        0x67, 0x14, 0x26, 0x7a, 0xff, 0xa8, 0x16, 0xbc, 0x00, 0x05, 0x20, 0x3c, 0x00, 0x02, 0xff, 0xfb,
        0x20, 0x4a, 0x5c, 0x88, 0xa0, 0x4e, 0x70, 0x00, 0x4e, 0x75, 0x31, 0x7c, 0x00, 0x1e, 0x00, 0x0a,
        0x22, 0x7a, 0xff, 0x8a, 0x12, 0xbc, 0x00, 0x04, 0x4a, 0x80, 0x67, 0x06, 0x30, 0x7c, 0x00, 0x07,
        0xa0, 0x2f, 0x4e, 0x75,
};


////////////////////////////////////////////////////////////////////////////////

/* Tiny Mac: the ROM can sit in eight 16 KB pieces (with the SD card mounted
 * the board's biggest free block is under 32 KB), so every byte goes through RB(). */
static uint8_t *rom_part[ROM_PIECES];
#define RB(o)   rom_part[(o) / ROM_PIECE][(o) % ROM_PIECE]
#define RB16(o) ((RB(o) << 8) | RB((o) + 1))

static uint32_t rom_get_version(uint8_t *rom_base)
{
        (void)rom_base;
        return ((uint32_t)RB16(0) << 16) | RB16(2);
}

/* Not perf-critical, so open-coding to support BE _and_ unaligned access */
#define ROM_WR32(offset, data) do {                                     \
                RB((offset)+0) = ((data) >> 24) & 0xff;           \
                RB((offset)+1) = ((data) >> 16) & 0xff;           \
                RB((offset)+2) = ((data) >> 8) & 0xff;            \
                RB((offset)+3) = (data) & 0xff;                   \
        } while (0)
#define ROM_WR16(offset, data) do {                             \
                RB((offset)+0) = ((data) >> 8) & 0xff;    \
                RB((offset)+1) = (data) & 0xff;           \
        } while (0)
#define ROM_WR8(offset, data) do {                              \
                RB((offset)+0) = (data) & 0xff;           \
        } while (0)


static void     rom_patch_plusv3(uint8_t *rom_base)
{
        /* Inspired by patches in BasiliskII!
         */

        /* Disable checksum check by bodging out the comparison, an "eor.l d3, d1",
         * into a simple eor.l d1,d1:
         */
        ROM_WR16(0xd92, 0xb381 /* eor.l d1, d1 */);     // Checksum compares 'same' kthx

        /* Replace .Sony driver: */
        for (unsigned i = 0; i < sizeof(sony_driver); i++) RB(ROM_PLUSv3_SONYDRV + i) = sony_driver[i];
        /* Register the FaultyRegion for the Sony driver: */
        ROM_WR32(ROM_PLUSv3_SONYDRV + sizeof(sony_driver) - 4, PV_SONY_ADDR);
        for (unsigned i = 0; i < sizeof(sony_open_vbl); i++) RB(ROM_PLUSv3_SONYDRV + sizeof(sony_driver) + i) = sony_open_vbl[i];
        ROM_WR16(ROM_PLUSv3_SONYDRV + 8, sizeof(sony_driver));  /* drvrOpen: the new Open */

        /* To do:
         *
         * - No IWM init
         * - new Sound?
         */
        if (RAM_SIZE > 128 * 1024 && RAM_SIZE < 512 * 1024) {  /* Tiny Mac: chosen at power-up */
        /* Hack to change memtop: try out a 256K Mac :) */
        for (int i = 0x376; i < 0x37e; i += 2)
                ROM_WR16(i, M68K_INST_NOP);
        ROM_WR16(0x376, 0x2a7c); // moveal #RAM_SIZE, A5
        ROM_WR16(0x378, RAM_SIZE >> 16);
        ROM_WR16(0x37a, RAM_SIZE & 0xffff);
        /* That overrides the probed memory size, but
         * P_ChecksumRomAndTestMemory returns a failure code for
         * things that aren't 128/512.  Skip that:
         */
        ROM_WR16(0x132, 0x6000); // Bra (was BEQ)
        /* FIXME: We should also remove the memory probe routine, by
         * allowing the ROM checksum to fail (it returns failure, then
         * we carry on).  This avoids wild RAM addrs being accessed.
         */
        }

#if DISP_WIDTH != 512 || DISP_HEIGHT != 342
#define SCREEN_SIZE                     (DISP_WIDTH*DISP_HEIGHT/8)
#define SCREEN_DISTANCE_FROM_TOP        (SCREEN_SIZE + 0x380)
#if (SCREEN_DISTANCE_FROM_TOP >= 65536)
#error "rom.c: Screen res patching maths won't work for a screen this large"
#endif
#define SCREEN_BASE                     (0x400000-SCREEN_DISTANCE_FROM_TOP)
#define SCREEN_BASE_L16                 (SCREEN_BASE & 0xffff)
#define SBCOORD(x, y)                   (SCREEN_BASE + ((DISP_WIDTH/8)*(y)) + ((x)/8))

        /* Changing video res:
         *
         * Original 512*342 framebuffer is 0x5580 bytes; the screen
         * buffer lands underneath sound/other buffers at top of mem,
         * i,e, 0x3fa700 = 0x400000-0x5580-0x380.  So any new buffer
         * will be placed (and read out from for the GUI) at
         * MEM_TOP-0x380-SCREEN_SIZE.
         *
         * For VGA, size is 0x9600 bytes (0x2580 words)
         */

        /* We need some space, low down, to create jump-out-and-patch
         * routines where a patch is too large to put inline.  The
         * TestSoftware check at 0x42 isn't used:
         */
        ROM_WR16(0x42, 0x6000);                 /* bra */
        ROM_WR16(0x44, 0x62-0x44);              /* offset */
        /* Now 0x46-0x57 can be used */
        unsigned int patch_0 = 0x46;
        ROM_WR16(patch_0 + 0, 0x9bfc);          /* suba.l #imm32, A5 */
        ROM_WR16(patch_0 + 2, 0);               /* (Could add more here) */
        ROM_WR16(patch_0 + 4, SCREEN_DISTANCE_FROM_TOP);
        ROM_WR16(patch_0 + 6, 0x6000);          /* bra */
        ROM_WR16(patch_0 + 8, 0x3a4 - (patch_0 + 8));   /* Return to 3a4 */

        /* Magic screen-related locations in Mac Plus ROM 4d1f8172:
         *
         * 8c : screen base addr (usually 3fa700, now 3f6680)
         * 148 : screen base addr again
         * 164 : u32 screen address of crash Mac/critErr hex numbers
         * 188 : u16 bytes per row (critErr)
         * 194 : u16 bytes per row (critErr)
         * 19c : u16 (bytes per row * 6)-1 (critErr)
         * 1a4 : u32 screen address of critErr twiddly pattern
         * 1ee : u16 screen sie in words minus one
         * 3a2 : u16 screen size in bytes (BUT can't patch immediate)
         * 474 : u16 bytes per row
         * 494 : u16 screen y
         * 498 : u16 screen x
         * a0e : y
         * a10 : x
         * ee2 : u16 bytes per row minus 4 (tPutIcon)
         * ef2 : u16 bytes per row (tPutIcon)
         * 7e0 : u32 screen address of disk icon (240, 145)
         * 7f2 : u32 screen address of disk icon's symbol (248, 160)
         * f0c : u32 screen address of Mac icon (240, 145)
         * f18 : u32 screen address of Mac icon's face (248, 151)
         * f36 : u16 bytes per row minus 2 (mPutSymbol)
         * 1cd1 : hidecursor's bytes per line
         * 1d48 : xres minus 32 (for cursor rect clipping)
         * 1d4e : xres minus 32
         * 1d74 : y
         * 1d93 : bytes per line (showcursor)
         * 1e68 : y
         * 1e6e : x
         * 1e82 : y
         */
        ROM_WR16(0x8c, SCREEN_BASE_L16);
        ROM_WR16(0x148, SCREEN_BASE_L16);
        ROM_WR32(0x164, SBCOORD(DISP_WIDTH/2 - (48/2), DISP_HEIGHT/2 + 8));
        ROM_WR16(0x188, DISP_WIDTH/8);
        ROM_WR16(0x194, DISP_WIDTH/8);
        ROM_WR16(0x19c, (6*DISP_WIDTH/8)-1);
        ROM_WR32(0x1a4, SBCOORD(DISP_WIDTH/2 - 8, DISP_HEIGHT/2 + 8 + 8));
        ROM_WR16(0x1ee, (SCREEN_SIZE/4)-1);

        ROM_WR32(0xf0c, SBCOORD(DISP_WIDTH/2 - 16, DISP_HEIGHT/2 - 26));
        ROM_WR32(0xf18, SBCOORD(DISP_WIDTH/2 - 8, DISP_HEIGHT/2 - 20));
        ROM_WR32(0x7e0, SBCOORD(DISP_WIDTH/2 - 16, DISP_HEIGHT/2 - 26));
        ROM_WR32(0x7f2, SBCOORD(DISP_WIDTH/2 - 8, DISP_HEIGHT/2 - 11));

        /* Patch "SubA #$5900, A5" to subtract 0x9880.
         * However... can't just patch the int16 immediate, as that's
         * sign-extended (and we end up with a subtract-negative,
         * i.e. an add).  There isn't space here to turn it into sub.l
         * so add some rigamarole to branch to some bytes stolen at
         * patch_0 up above.
         */
        ROM_WR16(0x3a0, 0x6000);                /* bra */
        ROM_WR16(0x3a2, patch_0 - 0x3a2);       /* ...to patch0, returns at 0x3a4 */

        ROM_WR16(0x474, DISP_WIDTH/8);
        ROM_WR16(0x494, DISP_HEIGHT);
        ROM_WR16(0x498, DISP_WIDTH);
        ROM_WR16(0xa0e, DISP_HEIGHT);           /* copybits? */
        ROM_WR16(0xa10, DISP_WIDTH);
        ROM_WR16(0xee2, (DISP_WIDTH/8)-4);      /* tPutIcon bytes per row, minus 4 */
        ROM_WR16(0xef2, DISP_WIDTH/8);          /* tPutIcon bytes per row */
        ROM_WR16(0xf36, (DISP_WIDTH/8)-2);      /* tPutIcon bytes per row, minus 2 */
        ROM_WR8(0x1cd1, DISP_WIDTH/8);          /* hidecursor */
        ROM_WR16(0x1d48, DISP_WIDTH-32);        /* 1d46+2 was originally 512-32 rite? */
        ROM_WR16(0x1d4e, DISP_WIDTH-32);        /* 1d4c+2 is 480, same */
        ROM_WR16(0x1d6e, DISP_HEIGHT-16);       /* showcursor (YESS fixed Y crash bug!) */
        ROM_WR16(0x1d74, DISP_HEIGHT);          /* showcursor */
        ROM_WR8(0x1d93, DISP_WIDTH/8);          /* showcursor */
        ROM_WR16(0x1e68, DISP_HEIGHT);          /* mScrnSize */
        ROM_WR16(0x1e6e, DISP_WIDTH);           /* mScrnSize */
        ROM_WR16(0x1e82, DISP_HEIGHT);          /* tScrnBitMap */

        /* FIXME: Welcome To Macintosh is drawn at the wrong position. Find where that's done. */
#endif
}

/* Tiny Mac: rather than trusting the version number, check that every place
 * the patches touch holds what a Plus v3 ROM has there (v2 matches too). A
 * ROM that doesn't is refused instead of being patched into garbage. */
static int rom_sites_ok(void)
{
        static const char sony[] = "\x05.Sony";
        if (RB16(0xd92) != 0xb781) return 0;            /* eor.l d3, d1 */
        if (RB16(0x494) != 342 || RB16(0x498) != 512) return 0;
        if (RB16(0x1e68) != 342 || RB16(0x1e6e) != 512 || RB16(0x1e82) != 342) return 0;
        for (int i = 0; i < 6; i++)
                if (RB(ROM_PLUSv3_SONYDRV + 0x12 + i) != (uint8_t)sony[i]) return 0;
        return 1;
}

/* Patches a ROM held in ROM_PIECES pieces. 0 = done, -1 = not a ROM we can patch. */
int      rom_patch_split(uint8_t *part[ROM_PIECES])
{
        for (int i = 0; i < ROM_PIECES; i++) rom_part[i] = part[i];
        uint32_t v = rom_get_version(part[0]);
        if (!rom_sites_ok()) {
                RERR("ROM %08x: the bytes the patches change aren't what a Mac Plus v3 ROM has, no patching", v);
                return -1;
        }
        rom_patch_plusv3(part[0]);
        return 0;
}

int      rom_patch(uint8_t *rom_base)
{
        uint8_t *part[ROM_PIECES];
        for (int i = 0; i < ROM_PIECES; i++) part[i] = rom_base + i * ROM_PIECE;
        return rom_patch_split(part);
}
