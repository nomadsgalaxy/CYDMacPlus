// Album art for the guest: the host's JPEG, decoded with the ESP32 ROM's
// TJpgDec, scaled to ART_SIZE square and dithered to 1-bit. Only the 1-bit
// result (800 bytes) is kept; the JPEG and the grey buffers are freed again.
#include <esp32/rom/tjpgd.h>
#include <mbedtls/base64.h>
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

// Error diffusion to 1 bit. Mac convention: a set bit is black.
static void dither(int16_t *g, uint8_t *bits)
{
    const int N = ART_SIZE;
    memset(bits, 0, ART_ROWBYTES * N);
    for (int y = 0; y < N; y++)
        for (int x = 0; x < N; x++) {
            int old = g[y * N + x], val = old < 128 ? 0 : 255, err = old - val;
            if (!val) bits[y * ART_ROWBYTES + x / 8] |= 0x80 >> (x & 7);
            auto add = [&](int dx, int dy, int num, int den) {
                int xx = x + dx, yy = y + dy;
                if (xx >= 0 && xx < N && yy < N) g[yy * N + xx] += err * num / den;
            };
            if (use_floyd) {
                add(1, 0, 7, 16), add(-1, 1, 3, 16), add(0, 1, 5, 16), add(1, 1, 1, 16);
            } else {  // Atkinson: 3/4 of the error, which keeps highlights clean
                add(1, 0, 1, 8), add(2, 0, 1, 8), add(-1, 1, 1, 8), add(0, 1, 1, 8), add(1, 1, 1, 8), add(0, 2, 1, 8);
            }
        }
}

bool art_load(const char *id, const char *b64, size_t b64_len)
{
    uint32_t t0 = millis();
    size_t jlen = 0;
    mbedtls_base64_decode(nullptr, 0, &jlen, (const unsigned char *)b64, b64_len);
    if (!jlen || jlen > 16 * 1024) return false;
    uint8_t *jpg = (uint8_t *)malloc(jlen);
    void *pool = malloc(4096);
    bool ok = false;
    Src s = {jpg, jlen, 0, nullptr, 0};
    int16_t *g = nullptr;
    JDEC jd;
    if (!jpg || !pool || mbedtls_base64_decode(jpg, jlen, &jlen, (const unsigned char *)b64, b64_len)) goto out;
    s.len = jlen;
    if (jd_prepare(&jd, jpg_in, pool, 4096, &s) != JDR_OK) goto out;
    {
        // Decode at the smallest 1/2^n scale that's still at least ART_SIZE.
        int scale = 0;
        while (scale < 3 && (int)(jd.width >> (scale + 1)) >= ART_SIZE && (int)(jd.height >> (scale + 1)) >= ART_SIZE)
            scale++;
        int w = (jd.width + (1 << scale) - 1) >> scale, h = (jd.height + (1 << scale) - 1) >> scale;
        s.w = w;
        s.grey = (uint8_t *)malloc(w * h);
        g = (int16_t *)malloc(sizeof(int16_t) * ART_SIZE * ART_SIZE);
        if (!s.grey || !g || jd_decomp(&jd, jpg_out, scale) != JDR_OK) goto out;
        // Box-filter the centre square down to ART_SIZE.
        int side = w < h ? w : h, ox = (w - side) / 2, oy = (h - side) / 2;
        for (int y = 0; y < ART_SIZE; y++)
            for (int x = 0; x < ART_SIZE; x++) {
                int x0 = ox + x * side / ART_SIZE, x1 = ox + (x + 1) * side / ART_SIZE;
                int y0 = oy + y * side / ART_SIZE, y1 = oy + (y + 1) * side / ART_SIZE;
                int sum = 0, n = 0;
                for (int yy = y0; yy < (y1 > y0 ? y1 : y0 + 1); yy++)
                    for (int xx = x0; xx < (x1 > x0 ? x1 : x0 + 1); xx++) sum += s.grey[yy * w + xx], n++;
                g[y * ART_SIZE + x] = sum / n;
            }
        uint8_t bits[ART_ROWBYTES * ART_SIZE];
        dither(g, bits);
        portENTER_CRITICAL(&g_state_lock);
        memcpy(g_art.bits, bits, sizeof(bits));
        snprintf(g_art.id, sizeof(g_art.id), "%s", id);
        g_art.valid = true;
        g_art.seq++;
        portEXIT_CRITICAL(&g_state_lock);
        Serial.printf("[art] %s: %ux%u JPEG (%u B) -> %dx%d %s in %u ms, heap free %u\n", id, jd.width, jd.height,
                      (unsigned)jlen, ART_SIZE, ART_SIZE, use_floyd ? "Floyd-Steinberg" : "Atkinson",
                      (unsigned)(millis() - t0), (unsigned)ESP.getFreeHeap());
        ok = true;
    }
out:
    free(g);
    free(s.grey);
    free(pool);
    free(jpg);
    if (!ok) Serial.printf("[art] %s: couldn't decode\n", id);
    return ok;
}
