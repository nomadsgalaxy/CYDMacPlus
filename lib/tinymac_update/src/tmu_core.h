// The part of the updater that doesn't touch hardware: reading a manifest or
// a .sig file, checking the signature, and streaming an image through SHA-256
// into a sink. tinymac_update.cpp plugs the ESP32 OTA slot in as the sink;
// test/host plugs in a memory buffer. Builds against mbedTLS 2.28 and
// ArduinoJson 7, which is what the ESP32 Arduino core and the firmware ship.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <mbedtls/md.h>

// One signed firmware image for one board build. The signature covers every
// field below except url and notes (see tmu_signed_message).
struct tmu_image {
    char target[24];          // "classic512", "classic", "main"
    char version[24];         // "1.4.0"
    uint32_t size;
    uint8_t sha256[32];
    uint32_t min_bootloader;  // bootloader generation the image needs
    uint8_t sig[96];          // DER ECDSA P-256 over SHA-256 of the signed message
    size_t sig_len;
    char url[256];            // only in a manifest
};

enum tmu_err {
    TMU_OK = 0,
    TMU_ERR_PARSE,       // manifest or .sig isn't what we expect
    TMU_ERR_NO_TARGET,   // nothing for this board build in it
    TMU_ERR_SIGNATURE,   // signature doesn't verify against the built-in key
    TMU_ERR_TARGET,      // signed for a different build
    TMU_ERR_OLDER,       // not newer than what's running (OTA only)
    TMU_ERR_BOOTLOADER,  // needs a newer bootloader: reflash over USB
    TMU_ERR_SIZE,        // image bigger than the slot, or the length is wrong
    TMU_ERR_NOT_IMAGE,   // doesn't start like an ESP32 app image
    TMU_ERR_HASH,        // the bytes don't match the signed SHA-256
    TMU_ERR_SINK,        // the flash write failed
    TMU_ERR_NET,         // download or connection failed
    TMU_ERR_NOMEM,       // not enough heap for TLS right now
    TMU_ERR_AUTH,        // wrong pairing token
};
const char *tmu_err_str(tmu_err e);

// Compares dotted versions numerically ("1.10.0" > "1.9.2"). A "-suffix"
// sorts before the same version without one, and a leading "v" is ignored.
int tmu_version_cmp(const char *a, const char *b);

// Reads manifest.json or a .sig file (same shape, see docs/updating.md) and
// fills `out` with the entry for `target`. notes may be null.
tmu_err tmu_parse(const char *json, size_t len, const char *target, tmu_image *out,
                  char *notes, size_t notes_n);

// The exact bytes that get signed. Returns the length written.
size_t tmu_signed_message(const tmu_image *img, char *buf, size_t n);

// Checks the signature with a PEM public key.
tmu_err tmu_verify_sig(const tmu_image *img, const char *pubkey_pem);

// Where the image bytes go. finish() runs only after the hash checked out.
struct tmu_sink {
    void *ctx;
    bool (*begin)(void *ctx, uint32_t size);
    bool (*write)(void *ctx, const uint8_t *data, size_t len);
    bool (*finish)(void *ctx);
    void (*abort)(void *ctx);
};

struct tmu_policy {
    const char *target;         // this build
    const char *version;        // running version
    uint32_t bootloader;        // this board's bootloader generation
    uint32_t max_size;          // size of the slot we write into
    bool allow_same_or_older;   // SD and LAN push: yes; automatic OTA: no
    const char *pubkey_pem;
};

struct tmu_session {
    tmu_image img;
    tmu_sink sink;
    mbedtls_md_context_t md;
    uint32_t got;
    bool open;
};

// Checks signature, target, version, bootloader and size before a single byte
// is written, then opens the sink.
tmu_err tmu_session_begin(tmu_session *s, const tmu_image *img, const tmu_policy *p,
                          const tmu_sink *sink);
tmu_err tmu_session_write(tmu_session *s, const uint8_t *data, size_t len);
// Checks length and SHA-256, then calls sink.finish. Closes the session either way.
tmu_err tmu_session_end(tmu_session *s);
void tmu_session_abort(tmu_session *s);
