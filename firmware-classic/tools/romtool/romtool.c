/* Host tool: apply umac's Mac Plus v3 ROM patches (rom.c, unchanged from umac)
 * for one screen size and RAM size, so the board can run the ROM straight from
 * flash.  Build: cc -DDISP_WIDTH=320 -DDISP_HEIGHT=240 -DUMAC_MEMSIZE=128 ...
 * Usage: romtool <in.rom> <out.rom>
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "rom.h"

uint32_t umac_ram_size = UMAC_MEMSIZE * 1024;  /* rom.c reads it (the board picks it at power-up) */

int main(int argc, char **argv)
{
        static uint8_t rom[ROM_SIZE];
        if (argc != 3) {
                fprintf(stderr, "usage: %s in.rom out.rom\n", argv[0]);
                return 2;
        }
        FILE *f = fopen(argv[1], "rb");
        if (!f || fread(rom, 1, ROM_SIZE, f) != ROM_SIZE) {
                fprintf(stderr, "can't read %d bytes from %s\n", ROM_SIZE, argv[1]);
                return 1;
        }
        fclose(f);
        if (rom_patch(rom)) return 1;
        f = fopen(argv[2], "wb");
        if (!f || fwrite(rom, 1, ROM_SIZE, f) != ROM_SIZE) return 1;
        fclose(f);
        return 0;
}
