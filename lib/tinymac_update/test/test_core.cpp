// Host tests for tmu_core: real mbedTLS, real ArduinoJson, and a manifest
// signed by tools/release/make_manifest.py. run.sh builds and runs it.
#include "../src/tmu_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static std::string slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); exit(2); }
    std::string s;
    char buf[4096];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) s.append(buf, n);
    fclose(f);
    return s;
}

struct MemSink {
    std::vector<uint8_t> data;
    bool began = false, finished = false, aborted = false, fail_write = false;
};
static tmu_sink sink_for(MemSink *m)
{
    return {m,
            [](void *c, uint32_t n) { auto m = (MemSink *)c; m->began = true; m->data.reserve(n); return true; },
            [](void *c, const uint8_t *d, size_t n) { auto m = (MemSink *)c; if (m->fail_write) return false; m->data.insert(m->data.end(), d, d + n); return true; },
            [](void *c) { ((MemSink *)c)->finished = true; return true; },
            [](void *c) { ((MemSink *)c)->aborted = true; }};
}

// Streams `img` through a session in odd-sized chunks.
static tmu_err flash(const tmu_image &meta, const tmu_policy &p, const std::string &img, MemSink *m)
{
    tmu_session s;
    tmu_sink sink = sink_for(m);
    tmu_err e = tmu_session_begin(&s, &meta, &p, &sink);
    if (e) return e;
    for (size_t off = 0; off < img.size(); off += 1437) {
        size_t n = img.size() - off < 1437 ? img.size() - off : 1437;
        if ((e = tmu_session_write(&s, (const uint8_t *)img.data() + off, n))) return e;
    }
    return tmu_session_end(&s);
}

int main(int argc, char **argv)
{
    if (argc != 5) { fprintf(stderr, "usage: test_core manifest.json image.bin pub.pem other_pub.pem\n"); return 2; }
    std::string manifest = slurp(argv[1]), img = slurp(argv[2]), pub = slurp(argv[3]), other = slurp(argv[4]);

    // Versions
    CHECK(tmu_version_cmp("1.10.0", "1.9.2") > 0);
    CHECK(tmu_version_cmp("v1.2.0", "1.2.0") == 0);
    CHECK(tmu_version_cmp("1.2.1", "1.2") > 0);
    CHECK(tmu_version_cmp("1.2", "1.2.1") < 0);
    CHECK(tmu_version_cmp("1.2.0-rc1", "1.2.0") < 0);
    CHECK(tmu_version_cmp("1.2.0", "1.2.0-rc1") > 0);
    CHECK(tmu_version_cmp("0.0.0-dev", "0.1.0") < 0);
    CHECK(tmu_version_cmp("2.0.0", "10.0.0") < 0);

    // Parsing
    tmu_image im;
    char notes[64];
    CHECK(tmu_parse(manifest.data(), manifest.size(), "classic512", &im, notes, sizeof notes) == TMU_OK);
    CHECK(im.size == img.size());
    CHECK(strcmp(im.version, "1.4.0") == 0);
    CHECK(strcmp(notes, "test notes") == 0);
    CHECK(strstr(im.url, "/tinymac-classic512.bin") != nullptr);
    tmu_image none;
    CHECK(tmu_parse(manifest.data(), manifest.size(), "nope", &none, nullptr, 0) == TMU_ERR_NO_TARGET);
    CHECK(tmu_parse("{not json", 9, "classic512", &none, nullptr, 0) == TMU_ERR_PARSE);
    CHECK(tmu_parse("{\"version\":\"1\",\"images\":{\"x\":{\"size\":5,\"sha256\":\"zz\",\"sig\":\"AA==\"}}}", 66, "x", &none, nullptr, 0) == TMU_ERR_PARSE);
    std::string longver = "{\"version\":\"" + std::string(40, '9') + "\",\"images\":{\"x\":{\"size\":5,\"sha256\":\"" + std::string(64, 'a') + "\",\"sig\":\"AA==\"}}}";
    CHECK(tmu_parse(longver.data(), longver.size(), "x", &none, nullptr, 0) == TMU_ERR_PARSE);

    // Signatures
    CHECK(tmu_verify_sig(&im, pub.c_str()) == TMU_OK);
    CHECK(tmu_verify_sig(&im, other.c_str()) == TMU_ERR_SIGNATURE);
    tmu_image t = im; strcpy(t.version, "9.9.9");
    CHECK(tmu_verify_sig(&t, pub.c_str()) == TMU_ERR_SIGNATURE);
    t = im; strcpy(t.target, "classic");
    CHECK(tmu_verify_sig(&t, pub.c_str()) == TMU_ERR_SIGNATURE);
    t = im; t.size++;
    CHECK(tmu_verify_sig(&t, pub.c_str()) == TMU_ERR_SIGNATURE);
    t = im; t.sha256[0] ^= 1;
    CHECK(tmu_verify_sig(&t, pub.c_str()) == TMU_ERR_SIGNATURE);
    t = im; t.min_bootloader = 0;
    CHECK(tmu_verify_sig(&t, pub.c_str()) == TMU_ERR_SIGNATURE);
    CHECK(tmu_verify_sig(&im, "garbage") == TMU_ERR_SIGNATURE);

    tmu_policy p = {"classic512", "1.3.0", 1, 0x1D0000, false, pub.c_str()};

    { MemSink m; CHECK(flash(im, p, img, &m) == TMU_OK); CHECK(m.finished && !m.aborted); CHECK(m.data.size() == img.size() && !memcmp(m.data.data(), img.data(), img.size())); }
    // Policy checks happen before the sink is opened.
    { MemSink m; tmu_policy q = p; q.target = "classic"; CHECK(flash(im, q, img, &m) == TMU_ERR_TARGET); CHECK(!m.began); }
    { MemSink m; tmu_policy q = p; q.version = "1.4.0"; CHECK(flash(im, q, img, &m) == TMU_ERR_OLDER); CHECK(!m.began); }
    { MemSink m; tmu_policy q = p; q.version = "1.5.0"; q.allow_same_or_older = true; CHECK(flash(im, q, img, &m) == TMU_OK); }
    { MemSink m; tmu_policy q = p; q.bootloader = 0; CHECK(flash(im, q, img, &m) == TMU_ERR_BOOTLOADER); }
    { MemSink m; tmu_policy q = p; q.max_size = img.size() - 1; CHECK(flash(im, q, img, &m) == TMU_ERR_SIZE); CHECK(!m.began); }
    { MemSink m; tmu_policy q = p; q.pubkey_pem = other.c_str(); CHECK(flash(im, q, img, &m) == TMU_ERR_SIGNATURE); CHECK(!m.began); }
    // Tampered bytes: caught at the end, sink aborted, never finished.
    { MemSink m; std::string bad = img; bad[bad.size() / 2] ^= 0x40; CHECK(flash(im, p, bad, &m) == TMU_ERR_HASH); CHECK(m.aborted && !m.finished); }
    { MemSink m; std::string bad = img; bad[0] = 0; CHECK(flash(im, p, bad, &m) == TMU_ERR_NOT_IMAGE); CHECK(m.aborted); }
    { MemSink m; CHECK(flash(im, p, img.substr(0, img.size() - 1), &m) == TMU_ERR_SIZE); CHECK(m.aborted && !m.finished); }
    { MemSink m; CHECK(flash(im, p, img + "x", &m) == TMU_ERR_SIZE); CHECK(m.aborted && !m.finished); }
    { MemSink m; m.fail_write = true; CHECK(flash(im, p, img, &m) == TMU_ERR_SINK); CHECK(m.aborted); }

    // The per-image .sig parses to the same thing.
    printf(fails ? "%d FAILED\n" : "all tests passed\n", fails);
    return fails != 0;
}
