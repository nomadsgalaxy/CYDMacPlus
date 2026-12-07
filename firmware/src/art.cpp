// Album art: base64 JPEG in, 120x120 RGB565 out, either in colour or
// Atkinson-dithered to pure black and white for the 1-bit look.
//
// Memory: the two big buffers come from the heap once at boot (static DRAM on
// the ESP32 is capped well below the heap size) and are never freed.
//   jpeg  12 KB (kept so we can redraw when the colour toggle changes)
//   art   28.8 KB (120*120*2)
//   tjpgd work area 4 KB, static
#include "art.h"
#include "app.h"
#include <stdlib.h>
#include <string.h>
#include "libs/tjpgd/tjpgd.h"

static uint8_t *jpeg_buf;
static size_t jpeg_len = 0;
static size_t jpeg_pos = 0;
static int16_t *art_px;  // ART_SIZE^2: grey work buffer, then RGB565
static uint8_t jd_work[4096];
static lv_image_dsc_t art_dsc;

static int b64_val(char c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static size_t b64_decode(const char *in, uint8_t *out, size_t out_max)
{
    uint32_t acc = 0;
    int bits = 0;
    size_t n = 0;
    for (; *in && *in != '='; in++) {
        int v = b64_val(*in);
        if (v < 0) return 0;
        acc = (acc << 6) | (uint32_t)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (n >= out_max) return 0;
            out[n++] = (uint8_t)(acc >> bits);
        }
    }
    return n;
}

static size_t jd_in(JDEC *jd, uint8_t *buf, size_t len)
{
    (void)jd;
    if (len > jpeg_len - jpeg_pos) len = jpeg_len - jpeg_pos;
    if (buf) memcpy(buf, jpeg_buf + jpeg_pos, len);
    jpeg_pos += len;
    return len;
}

static bool decode_mono;

// LVGL's tjpgd hands us 3-byte pixels in B, G, R order (checked against a
// known test image in the simulator).
static int jd_out(JDEC *jd, void *bitmap, JRECT *r)
{
    (void)jd;
    const uint8_t *p = (const uint8_t *)bitmap;
    for (int y = r->top; y <= r->bottom; y++) {
        for (int x = r->left; x <= r->right; x++, p += 3) {
            if (x >= ART_SIZE || y >= ART_SIZE) continue;
            int16_t v;
            if (decode_mono) v = (int16_t)((p[2] * 77 + p[1] * 150 + p[0] * 29) >> 8);
            else v = (int16_t)lv_color_to_u16(lv_color_make(p[2], p[1], p[0]));
            art_px[y * ART_SIZE + x] = v;
        }
    }
    return 1;
}

// Bill Atkinson's dither: pass 6/8 of the error to six neighbours.
static void atkinson()
{
    static const int8_t dx[6] = {1, 2, -1, 0, 1, 0};
    static const int8_t dy[6] = {0, 0, 1, 1, 1, 2};
    for (int y = 0; y < ART_SIZE; y++) {
        for (int x = 0; x < ART_SIZE; x++) {
            int16_t &p = art_px[y * ART_SIZE + x];
            int old = p;
            int nw = old < 128 ? 0 : 255;
            int err = (old - nw) / 8;
            p = nw ? (int16_t)0xFFFF : 0;
            for (int i = 0; i < 6; i++) {
                int nx = x + dx[i], ny = y + dy[i];
                if (nx < 0 || nx >= ART_SIZE || ny >= ART_SIZE) continue;
                int16_t &q = art_px[ny * ART_SIZE + nx];
                int v = q + err;
                q = (int16_t)(v < -512 ? -512 : v > 767 ? 767 : v);
            }
        }
    }
}

static bool render(bool color)
{
    if (!jpeg_len || !art_px) return false;
    JDEC jd;
    jpeg_pos = 0;
    if (jd_prepare(&jd, jd_in, jd_work, sizeof(jd_work), nullptr) != JDR_OK) return false;
    decode_mono = !color;
    // White background in case the JPEG is smaller than 120x120.
    for (int i = 0; i < ART_SIZE * ART_SIZE; i++) art_px[i] = decode_mono ? 255 : (int16_t)0xFFFF;
    if (jd_decomp(&jd, jd_out, 0) != JDR_OK) return false;
    if (decode_mono) atkinson();
    return true;
}

bool art_init()
{
    jpeg_buf = (uint8_t *)malloc(ART_JPEG_MAX);
    art_px = (int16_t *)malloc(ART_SIZE * ART_SIZE * 2);
    if (art_px) memset(art_px, 0xFF, ART_SIZE * ART_SIZE * 2);
    return jpeg_buf && art_px;
}

bool art_load(const char *b64, bool color)
{
    if (!jpeg_buf) return false;
    size_t n = b64_decode(b64, jpeg_buf, ART_JPEG_MAX);
    jpeg_len = n;
    if (!n || !render(color)) { jpeg_len = 0; return false; }
    return true;
}

bool art_rerender(bool color)
{
    return render(color);
}

void art_clear()
{
    jpeg_len = 0;
}

bool art_loaded()
{
    return jpeg_len > 0;
}

const lv_image_dsc_t *art_image()
{
    art_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    art_dsc.header.cf = LV_COLOR_FORMAT_RGB565;
    art_dsc.header.w = ART_SIZE;
    art_dsc.header.h = ART_SIZE;
    art_dsc.header.stride = ART_SIZE * 2;
    art_dsc.data_size = ART_SIZE * ART_SIZE * 2;
    art_dsc.data = (const uint8_t *)art_px;
    return &art_dsc;
}
