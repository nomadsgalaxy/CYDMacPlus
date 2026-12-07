#pragma once
#include <lvgl.h>

bool art_init();                             // allocate buffers once at boot
bool art_load(const char *b64, bool color);  // decodes base64 JPEG; false on bad data
bool art_rerender(bool color);               // redraw the kept JPEG after the colour toggle
void art_clear();
bool art_loaded();
const lv_image_dsc_t *art_image();           // 120x120 RGB565, stable pointer
