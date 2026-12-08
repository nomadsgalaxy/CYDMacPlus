// The microSD card (card.cpp): the ROM, the boot disk and the logo all come
// from the user's card; the firmware ships none of them. docs/sd-card.md.
#pragma once
#include <Arduino.h>
#include <FS.h>
#include <TFT_eSPI.h>
extern "C" {
#include "disc.h"
}

// Mac Plus ROM checksums (the first four bytes of the file).
#define ROM_PLUS_V3 0x4D1F8172
#define ROM_PLUS_V2 0x4D1EEAE1
#define ROM_PLUS_V1 0x4D1EEEE1

// After the 128 KB patched ROM in the macrom partition.
struct __attribute__((packed)) RomHeader {
    char magic[8];  // "TMACROM1"
    uint32_t orig_checksum, crc32;
    uint16_t width, height, memsize_kb, pad;
};

extern fs::FS *card;
extern const char *rom_problem;  // why the card's ROM wasn't used, or nullptr

bool card_begin();  // mounts the card if one is in; call again to poll
void card_test_set_out(bool out);  // USB test hook: act as if the card were out (or back)
bool card_test_out_now();  // the test pull is on: the paging reads and writes fail too
void rom_install_from_card();                  // copies a good /tinymac/macplus.rom into flash
const char *card_open_disk(disc_descr_t *d);   // nullptr when the disk is ready, else the hint to show
void card_disk_suspend();  // close the disk file (Mac paused) so another file can be opened
void card_disk_resume();
void card_poll();     // from the Mac's loop with the disk quiet: notices the card going and coming back
bool card_disk_in();  // the disk is there (not pulled)
void card_unmount();
enum CardLook { LOOK_EMPTY, LOOK_STUCK, LOOK_READY };  // LOOK_STUCK: it answers but won't finish powering up
CardLook card_look();  // with nothing mounted: is a card in, and ready?  // the card went: forget the mount so card_begin() looks again
// The second drive: the images in /tinymac/disks/ (.dsk, .img, DiskCopy 4.2
// .image/.dc42), sorted; opening one backs a writable image up first.
int card_list_disks(String *names, int max);
const char *card_check_disk2(const char *name);  // nullptr if it can go in (backs it up), else why not
const char *card_open_disk2(const char *name, disc_descr_t *d);  // nullptr when ready, else why not
void card_close_disk2();
// main.cpp: the card went (eject the Mac's disk) and came back (put it in again).
void classic_card_pulled();
void classic_card_back();

#define LOGO_SMALL 16
#define LOGO_BIG 48
void logo_load();                                    // the card's logo, or the built-in one
void logo_draw(TFT_eSPI &tft, int x, int y, bool big);  // black on white
