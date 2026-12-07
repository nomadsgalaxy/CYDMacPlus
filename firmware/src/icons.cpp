// Pixel icons, drawn for this project as ASCII art and turned into LVGL images
// at startup. Nothing here is copied from Apple artwork.
//
// Palette: '.' transparent, '#' black, ' ' white, 'G' grey.
#include "icons.h"
#include <stdlib.h>
#include <string.h>

static bool pal(char c, uint16_t *rgb, uint8_t *a)
{
    uint32_t hex;
    switch (c) {
        case '.': *rgb = 0; *a = 0; return true;
        case '#': hex = 0x000000; break;
        case ' ': hex = 0xFFFFFF; break;
        case 'G': hex = 0x888888; break;
        default: return false;
    }
    *rgb = lv_color_to_u16(lv_color_hex(hex));
    *a = 255;
    return true;
}

const lv_image_dsc_t *icon_make(const char *const *rows, int scale)
{
    int h = 0;
    while (rows[h]) h++;
    const int w = (int)strlen(rows[0]);
    for (int y = 0; y < h; y++) {
        if ((int)strlen(rows[y]) != w) return nullptr;  // a typo in the art; caught by the sim test
    }
    const int W = w * scale, H = h * scale;
    uint8_t *buf = (uint8_t *)malloc((size_t)W * H * 3);
    lv_image_dsc_t *dsc = (lv_image_dsc_t *)calloc(1, sizeof(lv_image_dsc_t));
    if (!buf || !dsc) { free(buf); free(dsc); return nullptr; }
    uint16_t *px = (uint16_t *)buf;
    uint8_t *alpha = buf + (size_t)W * H * 2;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint16_t rgb; uint8_t a;
            if (!pal(rows[y / scale][x / scale], &rgb, &a)) { rgb = 0xF81F; a = 255; }  // magenta = bad char
            px[y * W + x] = rgb;
            alpha[y * W + x] = a;
        }
    }
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565A8;
    dsc->header.w = W;
    dsc->header.h = H;
    dsc->header.stride = W * 2;
    dsc->data_size = (uint32_t)W * H * 3;
    dsc->data = buf;
    return dsc;
}

void icon_free(const lv_image_dsc_t *dsc)
{
    if (!dsc) return;
    free((void *)dsc->data);
    free((void *)dsc);
}

// A tiny repeating tile in RGB565 (used for the desktop pattern and title stripes).
const lv_image_dsc_t *tile_make(int w, int h, const uint8_t *bits)
{
    lv_image_dsc_t *dsc = (lv_image_dsc_t *)calloc(1, sizeof(lv_image_dsc_t));
    uint16_t *px = (uint16_t *)malloc((size_t)w * h * 2);
    for (int i = 0; i < w * h; i++) px[i] = bits[i] ? 0x0000 : 0xFFFF;
    dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
    dsc->header.cf = LV_COLOR_FORMAT_RGB565;
    dsc->header.w = w;
    dsc->header.h = h;
    dsc->header.stride = w * 2;
    dsc->data_size = (uint32_t)w * h * 2;
    dsc->data = (const uint8_t *)px;
    return dsc;
}

// ---------------------------------------------------------------------------
// The little computer with a smile (boot screen). 28 x 36.
const char *const ICON_COMPUTER_HAPPY[] = {
    "..########################..",
    ".#                        #.",
    "#                          #",
    "#  ######################  #",
    "#  #                    #  #",
    "#  #                    #  #",
    "#  #                    #  #",
    "#  #     ##      ##     #  #",
    "#  #    ####    ####    #  #",
    "#  #    ####    ####    #  #",
    "#  #     ##      ##     #  #",
    "#  #                    #  #",
    "#  #  ##            ##  #  #",
    "#  #   ##          ##   #  #",
    "#  #    ###      ###    #  #",
    "#  #      ########      #  #",
    "#  #                    #  #",
    "#  #                    #  #",
    "#  ######################  #",
    "#                          #",
    "#                          #",
    "#                          #",
    "#                          #",
    "#    #        ##########   #",
    "#             #        #   #",
    "#             ##########   #",
    "#                          #",
    "#                          #",
    "#                          #",
    "############################",
    "#                          #",
    "#                          #",
    "############################",
    nullptr,
};

// Same computer, fast asleep (screensaver).
const char *const ICON_COMPUTER_ASLEEP[] = {
    "..########################..",
    ".#                        #.",
    "#                          #",
    "#  ######################  #",
    "#  #####################G  #",
    "#  ##GGGGGGGGGGGGGGGGGGGG  #",
    "#  ##G                 GG  #",
    "#  ##G                 GG  #",
    "#  ##G  ####    ####   GG  #",
    "#  ##G   ##      ##    GG  #",
    "#  ##G                 GG  #",
    "#  ##G                 GG  #",
    "#  ##G       ####      GG  #",
    "#  ##G      #    #     GG  #",
    "#  ##G       ####      GG  #",
    "#  ##G                 GG  #",
    "#  ##GGGGGGGGGGGGGGGGGGGG  #",
    "#  ##GGGGGGGGGGGGGGGGGGGG  #",
    "#  ######################  #",
    "#                          #",
    "#                          #",
    "#                          #",
    "#                          #",
    "#    #        ##########   #",
    "#             #        #   #",
    "#             ##########   #",
    "#                          #",
    "#                          #",
    "#                          #",
    "############################",
    "#                          #",
    "#                          #",
    "############################",
    nullptr,
};

// The Tiny Mac logo: a little compact computer (our own drawing, nobody's
// trademark), for the menu bar, the About box and the welcome box. 13 x 16.
const char *const ICON_LOGO[] = {
    ".###########.",
    ".#         #.",
    ".# ####### #.",
    ".# #     # #.",
    ".# #     # #.",
    ".# #     # #.",
    ".# #     # #.",
    ".# ####### #.",
    ".#         #.",
    ".#         #.",
    ".#  ###    #.",
    ".#         #.",
    ".###########.",
    "..#########..",
    "..#########..",
    ".............",
    nullptr,
};

// Transport controls, 13 x 9.
const char *const ICON_PREV[] = {
    "##.....#....#",
    "##....##...##",
    "##...###..###",
    "##..####.####",
    "##.##########",
    "##..####.####",
    "##...###..###",
    "##....##...##",
    "##.....#....#",
    nullptr,
};
const char *const ICON_NEXT[] = {
    "#....#.....##",
    "##...##....##",
    "###..###...##",
    "####.####..##",
    "##########.##",
    "####.####..##",
    "###..###...##",
    "##...##....##",
    "#....#.....##",
    nullptr,
};
const char *const ICON_PLAY[] = {
    "...##........",
    "...####......",
    "...######....",
    "...########..",
    "...#########.",
    "...########..",
    "...######....",
    "...####......",
    "...##........",
    nullptr,
};
const char *const ICON_PAUSE[] = {
    "...###..###..",
    "...###..###..",
    "...###..###..",
    "...###..###..",
    "...###..###..",
    "...###..###..",
    "...###..###..",
    "...###..###..",
    "...###..###..",
    nullptr,
};

// Shown in place of album art. 16 x 16, drawn at 3x.
const char *const ICON_NOTE[] = {
    "................",
    "........######..",
    "........#######.",
    "........##...###",
    "........##.....#",
    "........##......",
    "........##......",
    "........##......",
    "........##......",
    "........##......",
    "....######......",
    "...#######......",
    "..########......",
    "..#######.......",
    "...#####........",
    "................",
    nullptr,
};

// Weather, 16 x 16, drawn at 2x.
const char *const ICON_SUN[] = {
    ".......#........",
    ".......#........",
    "..#....#....#...",
    "...#.......#....",
    "......###.......",
    ".....#####......",
    "....#######.....",
    "###.#######.###.",
    "....#######.....",
    ".....#####......",
    "......###.......",
    "...#.......#....",
    "..#....#....#...",
    ".......#........",
    ".......#........",
    "................",
    nullptr,
};
const char *const ICON_MOON[] = {
    "................",
    ".....####.......",
    "...###..........",
    "..###...........",
    ".###........#...",
    ".###............",
    "###.............",
    "###.............",
    "###.............",
    "###.............",
    ".###.........#..",
    ".####......##...",
    "..#####..####...",
    "...#########....",
    ".....#####......",
    "................",
    nullptr,
};
const char *const ICON_CLOUD[] = {
    "................",
    "................",
    "................",
    "......####......",
    "....##    ##....",
    "...#        #...",
    "..#          ##.",
    ".##            #",
    "#              #",
    "#              #",
    "#              #",
    ".##############.",
    "................",
    "................",
    "................",
    "................",
    nullptr,
};
const char *const ICON_RAIN[] = {
    "......####......",
    "....##    ##....",
    "...#        #...",
    "..#          ##.",
    ".##            #",
    "#              #",
    "#              #",
    ".##############.",
    "................",
    "..#...#...#...#.",
    ".#...#...#...#..",
    "................",
    "...#...#...#....",
    "..#...#...#.....",
    "................",
    "................",
    nullptr,
};
const char *const ICON_SNOW[] = {
    "......####......",
    "....##    ##....",
    "...#        #...",
    "..#          ##.",
    ".##            #",
    "#              #",
    "#              #",
    ".##############.",
    "................",
    "..#.....#.....#.",
    ".###...###...###",
    "..#.....#.....#.",
    "................",
    ".....#.....#....",
    "....###...###...",
    ".....#.....#....",
    nullptr,
};
const char *const ICON_STORM[] = {
    "......####......",
    "....##    ##....",
    "...#        #...",
    "..#          ##.",
    ".##            #",
    "#              #",
    "#              #",
    ".######..######.",
    "......##........",
    ".....##.........",
    "....######......",
    "......##........",
    ".....##.........",
    "....##..........",
    "....#...........",
    "................",
    nullptr,
};
const char *const ICON_FOG[] = {
    "................",
    "................",
    "................",
    "..##########....",
    "................",
    "....##########..",
    "................",
    ".############...",
    "................",
    "...###########..",
    "................",
    ".##########.....",
    "................",
    "................",
    "................",
    "................",
    nullptr,
};

// Desktop trash can, 20 x 24.
const char *const ICON_TRASH[] = {
    "........####........",
    "......##....##......",
    "..################..",
    ".#                #.",
    ".##################.",
    "..#              #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#  #   #   #   #..",
    "..#              #..",
    "..#              #..",
    "...##############...",
    "....................",
    "....................",
    nullptr,
};
