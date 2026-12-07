// Album art for the guest: the host's JPEG, decoded with the ESP32 ROM's
// TJpgDec, scaled to ART_SIZE square and dithered to 1-bit. Only the 1-bit
// result (800 bytes) is kept; the JPEG and the grey buffers are freed again.
#include <esp32/rom/tjpgd.h>
#include "classic.h"

ArtBits g_art;
static bool use_floyd = false;  // Atkinson by default; serial _dither switches

void art_set_dither(bool floyd) { use_floyd = floyd; }

struct Src {
    const uint8_t *p;
    size_t len, pos;
    uint8_t *grey;  // decoded picture, 1 byte per pixel
    int w;
};

static UINT jpg_in(JDEC *jd, BYTE *buf, UINT n)
{
    Src *s = (Src *)jd->device;
    if (n > s->len - s->pos) n = s->len - s->pos;
    if (buf) memcpy(buf, s->p + s->pos, n);
    s->pos += n;
    return n;
}

static UINT jpg_out(JDEC *jd, void *bitmap, JRECT *r)
{
    Src *s = (Src *)jd->device;
    const uint8_t *rgb = (const uint8_t *)bitmap;
    for (int y = r->top; y <= r->bottom; y++)
        for (int x = r->left; x <= r->right; x++, rgb += 3)
            s->grey[y * s->w + x] = (rgb[0] * 77 + rgb[1] * 150 + rgb[2] * 29) >> 8;
    return 1;
}

// Box-filters one row of the centre square of the grey picture to ART_SIZE.
static void scale_row(const Src &s, int side, int ox, int oy, int y, int16_t *out)
{
    int y0 = oy + y * side / ART_SIZE, y1 = oy + (y + 1) * side / ART_SIZE;
    if (y1 <= y0) y1 = y0 + 1;
    for (int x = 0; x < ART_SIZE; x++) {
        int x0 = ox + x * side / ART_SIZE, x1 = ox + (x + 1) * side / ART_SIZE;
        if (x1 <= x0) x1 = x0 + 1;
        int sum = 0, n = 0;
        for (int yy = y0; yy < y1; yy++)
            for (int xx = x0; xx < x1; xx++) sum += s.grey[yy * s.w + xx], n++;
        out[x] = sum / n;
    }
}

// Error diffusion to 1 bit, a row at a time through a 3-row ring (Atkinson
// pushes error two rows down), so it needs 768 bytes instead of 32 KB.
// Mac convention: a set bit is black.
static void dither(const Src &s, int side, int ox, int oy, uint8_t *bits)
{
    const int N = ART_SIZE;
    static int16_t ring[3][ART_SIZE];
    memset(bits, 0, ART_ROWBYTES * N);
    for (int r = 0; r < 3 && r < N; r++) scale_row(s, side, ox, oy, r, ring[r]);
    for (int y = 0; y < N; y++) {
        int16_t *row = ring[y % 3], *r1 = ring[(y + 1) % 3], *r2 = ring[(y + 2) % 3];
        for (int x = 0; x < N; x++) {
            int old = row[x], val = old < 128 ? 0 : 255, err = old - val;
            if (!val) bits[y * ART_ROWBYTES + x / 8] |= 0x80 >> (x & 7);
            auto add = [&](int16_t *rr, int xx, int num, int den, int dy) {
                if (xx >= 0 && xx < N && y + dy < N) rr[xx] += err * num / den;
            };
            if (use_floyd) {
                add(row, x + 1, 7, 16, 0), add(r1, x - 1, 3, 16, 1), add(r1, x, 5, 16, 1), add(r1, x + 1, 1, 16, 1);
            } else {  // Atkinson: 3/4 of the error, which keeps highlights clean
                add(row, x + 1, 1, 8, 0), add(row, x + 2, 1, 8, 0), add(r1, x - 1, 1, 8, 1), add(r1, x, 1, 8, 1),
                    add(r1, x + 1, 1, 8, 1), add(r2, x, 1, 8, 2);
            }
        }
        if (y + 3 < N) scale_row(s, side, ox, oy, y + 3, ring[y % 3]);  // refill the row just finished
    }
}

// Takes a decoded JPEG (the bridge decodes the base64 as it arrives) and
// frees it. Peak use: the JPEG, TJpgDec's 3.1 KB pool and the grey picture
// (14 KB for a 120x120 cover, or a quarter of that at half scale when the
// heap is tight, as it is with Wi-Fi up).
bool art_load_jpeg(const char *id, uint8_t *jpg, size_t jlen)
{
    uint32_t t0 = millis();
    void *pool = malloc(3200);
    bool ok = false;
    Src s = {jpg, jlen, 0, nullptr, 0};
    JDEC jd;
    int scale = 0;
    if (!jpg || !pool || jd_prepare(&jd, jpg_in, pool, 3200, &s) != JDR_OK) goto out;
    {
        // The smallest 1/2^n scale that's still at least ART_SIZE, or smaller
        // if the heap can't hold it.
        while (scale < 3 && (int)(jd.width >> (scale + 1)) >= ART_SIZE && (int)(jd.height >> (scale + 1)) >= ART_SIZE)
            scale++;
        for (; scale <= 3 && !s.grey; scale++) {
            s.w = (jd.width + (1 << scale) - 1) >> scale;
            int h = (jd.height + (1 << scale) - 1) >> scale;
            s.grey = (uint8_t *)malloc(s.w * h);
            if (s.grey && jd_decomp(&jd, jpg_out, scale) != JDR_OK) goto out;
            if (s.grey) break;
        }
        if (!s.grey) goto out;
        int h = (jd.height + (1 << scale) - 1) >> scale;
        int side = s.w < h ? s.w : h, ox = (s.w - side) / 2, oy = (h - side) / 2;
        g_art.valid = false;  // dithered in place (no 2 KB copy): the guest shows the placeholder meanwhile
        dither(s, side, ox, oy, g_art.bits);
        portENTER_CRITICAL(&g_state_lock);
        snprintf(g_art.id, sizeof(g_art.id), "%s", id);
        g_art.valid = true;
        g_art.seq++;
        portEXIT_CRITICAL(&g_state_lock);
        Serial.printf("[art] %s: %ux%u JPEG (%u B), decoded at 1/%d -> %dx%d %s in %u ms, heap free %u\n", id, jd.width,
                      jd.height, (unsigned)jlen, 1 << scale, ART_SIZE, ART_SIZE, use_floyd ? "Floyd-Steinberg" : "Atkinson",
                      (unsigned)(millis() - t0), (unsigned)ESP.getFreeHeap());
        ok = true;
    }
out:
    free(s.grey);
    free(pool);
    free(jpg);
    if (!ok) Serial.printf("[art] %s: couldn't decode (heap free %u, largest %u)\n", id, (unsigned)ESP.getFreeHeap(),
                           (unsigned)ESP.getMaxAllocHeap());
    return ok;
}
