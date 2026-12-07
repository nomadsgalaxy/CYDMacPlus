#include "tmu_core.h"
#include <ArduinoJson.h>
#include <mbedtls/base64.h>
#include <mbedtls/pk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *tmu_err_str(tmu_err e)
{
    switch (e) {
    case TMU_OK: return "ok";
    case TMU_ERR_PARSE: return "the update file is damaged";
    case TMU_ERR_NO_TARGET: return "no update for this build";
    case TMU_ERR_SIGNATURE: return "signature check failed";
    case TMU_ERR_TARGET: return "update is for a different build";
    case TMU_ERR_OLDER: return "already up to date";
    case TMU_ERR_BOOTLOADER: return "needs a USB reflash first";
    case TMU_ERR_SIZE: return "wrong size";
    case TMU_ERR_NOT_IMAGE: return "not a firmware image";
    case TMU_ERR_HASH: return "download is corrupt";
    case TMU_ERR_SINK: return "flash write failed";
    case TMU_ERR_NET: return "download failed";
    case TMU_ERR_NOMEM: return "not enough memory";
    case TMU_ERR_AUTH: return "wrong pairing token";
    }
    return "?";
}

int tmu_version_cmp(const char *a, const char *b)
{
    if (*a == 'v') a++;
    if (*b == 'v') b++;
    while (*a || *b) {
        bool ad = *a >= '0' && *a <= '9', bd = *b >= '0' && *b <= '9';
        if (!ad || !bd) break;
        char *ea, *eb;
        unsigned long x = strtoul(a, &ea, 10), y = strtoul(b, &eb, 10);
        if (x != y) return x < y ? -1 : 1;
        a = ea, b = eb;
        if (*a == '.') a++;
        if (*b == '.') b++;
    }
    // Numbers are equal so far. A part left over wins ("1.2.1" > "1.2"),
    // a pre-release suffix loses ("1.2.0-rc1" < "1.2.0").
    bool am = *a >= '0' && *a <= '9', bm = *b >= '0' && *b <= '9';
    if (am != bm) return am ? 1 : -1;
    bool apre = *a == '-', bpre = *b == '-';
    if (apre != bpre) return apre ? -1 : 1;
    int c = strcmp(a, b);
    return c < 0 ? -1 : c > 0;
}

static bool unhex(const char *s, uint8_t *out, size_t n)
{
    if (!s || strlen(s) != n * 2) return false;
    for (size_t i = 0; i < n; i++) {
        unsigned v;
        if (sscanf(s + 2 * i, "%2x", &v) != 1) return false;
        out[i] = (uint8_t)v;
    }
    return true;
}

static bool copy_str(char *dst, size_t n, const char *src)
{
    if (!src || strlen(src) >= n) return false;
    strcpy(dst, src);
    return true;
}

tmu_err tmu_parse(const char *json, size_t len, const char *target, tmu_image *out,
                  char *notes, size_t notes_n)
{
    memset(out, 0, sizeof *out);
    JsonDocument doc;
    if (deserializeJson(doc, json, len)) return TMU_ERR_PARSE;
    JsonObject im = doc["images"][target];
    if (im.isNull()) return TMU_ERR_NO_TARGET;
    // The image entry can carry its own version; otherwise the release's.
    const char *ver = im["version"] | (const char *)(doc["version"] | (const char *)nullptr);
    long long size = im["size"] | -1LL;
    if (!copy_str(out->target, sizeof out->target, target) ||
        !copy_str(out->version, sizeof out->version, ver) ||
        size <= 0 || size > 0xFFFFFFFFLL ||
        !unhex(im["sha256"] | (const char *)nullptr, out->sha256, 32))
        return TMU_ERR_PARSE;
    out->size = (uint32_t)size;
    out->min_bootloader = doc["min_bootloader"] | 1u;
    const char *sig = im["sig"] | (const char *)nullptr;
    if (!sig || mbedtls_base64_decode(out->sig, sizeof out->sig, &out->sig_len,
                                      (const unsigned char *)sig, strlen(sig)))
        return TMU_ERR_PARSE;
    const char *url = im["url"] | "";
    if (!copy_str(out->url, sizeof out->url, url)) return TMU_ERR_PARSE;
    if (notes && notes_n) snprintf(notes, notes_n, "%s", doc["notes"] | "");
    return TMU_OK;
}

size_t tmu_signed_message(const tmu_image *img, char *buf, size_t n)
{
    char hex[65];
    for (int i = 0; i < 32; i++) snprintf(hex + 2 * i, 3, "%02x", img->sha256[i]);
    int w = snprintf(buf, n, "tinymac-fw1\n%s\n%s\n%lu\n%s\n%lu\n", img->target, img->version,
                     (unsigned long)img->size, hex, (unsigned long)img->min_bootloader);
    return w < 0 || (size_t)w >= n ? 0 : (size_t)w;
}

tmu_err tmu_verify_sig(const tmu_image *img, const char *pubkey_pem)
{
    char msg[200];
    size_t len = tmu_signed_message(img, msg, sizeof msg);
    uint8_t hash[32];
    if (!len || mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const uint8_t *)msg,
                           len, hash))
        return TMU_ERR_SIGNATURE;
    mbedtls_pk_context pk;
    mbedtls_pk_init(&pk);
    int r = mbedtls_pk_parse_public_key(&pk, (const uint8_t *)pubkey_pem, strlen(pubkey_pem) + 1);
    if (!r && !mbedtls_pk_can_do(&pk, MBEDTLS_PK_ECDSA)) r = -1;  // only the key type we sign with
    if (!r) r = mbedtls_pk_verify(&pk, MBEDTLS_MD_SHA256, hash, 32, img->sig, img->sig_len);
    mbedtls_pk_free(&pk);
    return r ? TMU_ERR_SIGNATURE : TMU_OK;
}

tmu_err tmu_session_begin(tmu_session *s, const tmu_image *img, const tmu_policy *p,
                          const tmu_sink *sink)
{
    memset(s, 0, sizeof *s);
    if (tmu_verify_sig(img, p->pubkey_pem)) return TMU_ERR_SIGNATURE;
    if (strcmp(img->target, p->target)) return TMU_ERR_TARGET;
    if (!p->allow_same_or_older && tmu_version_cmp(img->version, p->version) <= 0)
        return TMU_ERR_OLDER;
    if (img->min_bootloader > p->bootloader) return TMU_ERR_BOOTLOADER;
    if (img->size > p->max_size || img->size < 256) return TMU_ERR_SIZE;
    s->img = *img;
    s->sink = *sink;
    mbedtls_md_init(&s->md);
    if (mbedtls_md_setup(&s->md, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0) ||
        mbedtls_md_starts(&s->md)) {
        mbedtls_md_free(&s->md);
        return TMU_ERR_NOMEM;
    }
    if (!s->sink.begin(s->sink.ctx, img->size)) {
        mbedtls_md_free(&s->md);
        return TMU_ERR_SINK;
    }
    s->open = true;
    return TMU_OK;
}

void tmu_session_abort(tmu_session *s)
{
    if (!s->open) return;
    s->sink.abort(s->sink.ctx);
    mbedtls_md_free(&s->md);
    s->open = false;
}

tmu_err tmu_session_write(tmu_session *s, const uint8_t *data, size_t len)
{
    if (!s->open) return TMU_ERR_SINK;
    tmu_err e = TMU_OK;
    if (len > s->img.size - s->got) e = TMU_ERR_SIZE;
    else if (s->got == 0 && len && data[0] != 0xE9) e = TMU_ERR_NOT_IMAGE;  // ESP_IMAGE_HEADER_MAGIC
    else if (mbedtls_md_update(&s->md, data, len)) e = TMU_ERR_HASH;
    else if (!s->sink.write(s->sink.ctx, data, len)) e = TMU_ERR_SINK;
    if (e) {
        tmu_session_abort(s);
        return e;
    }
    s->got += len;
    return TMU_OK;
}

tmu_err tmu_session_end(tmu_session *s)
{
    if (!s->open) return TMU_ERR_SINK;
    uint8_t hash[32];
    tmu_err e = TMU_OK;
    if (s->got != s->img.size) e = TMU_ERR_SIZE;
    else if (mbedtls_md_finish(&s->md, hash) || memcmp(hash, s->img.sha256, 32)) e = TMU_ERR_HASH;
    if (e) {
        tmu_session_abort(s);
        return e;
    }
    mbedtls_md_free(&s->md);
    s->open = false;
    return s->sink.finish(s->sink.ctx) ? TMU_OK : TMU_ERR_SINK;
}
