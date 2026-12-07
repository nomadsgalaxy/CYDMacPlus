#pragma once
#include <lvgl.h>

// Builds an RGB565A8 image from ASCII-art rows (nullptr-terminated), each
// pixel repeated `scale` times. Returns nullptr if the rows differ in width.
const lv_image_dsc_t *icon_make(const char *const *rows, int scale);
void icon_free(const lv_image_dsc_t *dsc);
// Black/white RGB565 tile from 0/1 bits, for tiled backgrounds.
const lv_image_dsc_t *tile_make(int w, int h, const uint8_t *bits);

extern const char *const ICON_COMPUTER_HAPPY[];
extern const char *const ICON_COMPUTER_ASLEEP[];
extern const char *const ICON_APPLE[];
extern const char *const ICON_PREV[];
extern const char *const ICON_NEXT[];
extern const char *const ICON_PLAY[];
extern const char *const ICON_PAUSE[];
extern const char *const ICON_NOTE[];
extern const char *const ICON_SUN[];
extern const char *const ICON_MOON[];
extern const char *const ICON_CLOUD[];
extern const char *const ICON_RAIN[];
extern const char *const ICON_SNOW[];
extern const char *const ICON_STORM[];
extern const char *const ICON_FOG[];
extern const char *const ICON_TRASH[];
