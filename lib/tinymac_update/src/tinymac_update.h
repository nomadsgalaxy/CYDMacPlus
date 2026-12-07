// Firmware updates for the Tiny Mac: from GitHub Releases over HTTPS, from a
// microSD card at boot, and pushed over the LAN. Every image has to carry a
// valid ECDSA signature from the release key before a byte of it is written,
// and a new image that doesn't call tmu_mark_healthy() in time is rolled back.
// How it fits together: docs/updating.md and lib/tinymac_update/README.md.
#pragma once
#include <Arduino.h>
#include "tmu_core.h"

// Set by the release build (tools/release/build.sh); these defaults are for
// local builds, which will take any signed image for their target.
#ifndef TINYMAC_FW_VERSION
#define TINYMAC_FW_VERSION "0.0.0-dev"
#endif
#ifndef TINYMAC_FW_TARGET
#define TINYMAC_FW_TARGET "classic512"
#endif
#ifndef TMU_DEFAULT_MANIFEST_URL
#define TMU_DEFAULT_MANIFEST_URL \
    "https://github.com/nomadsgalaxy/CYDMacPlus/releases/download/update-channel/manifest.json"
// (Not releases/latest: GitHub's "latest" skips pre-releases. Every tagged
// release copies its manifest to the update-channel release; see release.yml.)
#endif
// The bootloader generation this firmware was released with. A release that
// needs a newer bootloader can't be installed over the air.
#define TMU_BOOTLOADER_REV 1

enum tmu_state {
    TMU_IDLE,
    TMU_CHECKING,
    TMU_UP_TO_DATE,
    TMU_AVAILABLE,    // check() found a newer version
    TMU_WRITING,      // downloading or copying into the spare slot
    TMU_INSTALLED,    // next boot runs the new image
    TMU_FAILED,
};

struct tmu_status {
    tmu_state state;
    tmu_err err;
    uint32_t done, total;   // bytes, while writing
    char latest[24];        // the version the last check found
    char notes[160];
    const char *source;     // "github", "sd" or "lan"
};

typedef void (*tmu_progress_fn)(const tmu_status &st);

struct tmu_config {
    const char *manifest_url = TMU_DEFAULT_MANIFEST_URL;
    uint32_t health_timeout_s = 120;  // a new image has this long to call tmu_mark_healthy()
    tmu_progress_fn progress = nullptr;  // runs in whichever task is doing the work
    void (*pause)(bool paused) = nullptr;  // stop the emulator around a flash write
    int8_t sd_sck = 18, sd_miso = 19, sd_mosi = 23, sd_cs = 5;  // the CYD's card slot
};

// Call early in setup(), before the touch controller takes the SPI host,
// since the SD check borrows it. Starts the rollback timer if this is a new
// image, and installs /update/tinymac.bin from the card if it's there (that
// restarts the board).
void tmu_begin(const tmu_config &cfg);

// The new image works: keep it. Call once the emulator has booted and the
// screen and touch respond. Harmless on a board that isn't on probation.
void tmu_mark_healthy();

// GitHub: check() fetches the manifest. install() downloads and installs
// what check() found, then restarts. TLS needs about 45 KB of heap, which the
// board doesn't have with the emulator running, so the usual path is
// tmu_request_update(): it restarts, and at the next boot, before the guest
// RAM is allocated, tmu_take_request() returns true and the firmware brings
// up Wi-Fi and calls tmu_install().
tmu_err tmu_check();
tmu_err tmu_install();
void tmu_request_update();
bool tmu_take_request();  // true once after tmu_request_update()

const tmu_status &tmu_get_status();

// LAN push, for whatever server the firmware runs. sig is the .sig file the
// release ships next to each .bin. On success, restart to boot the new image.
tmu_err tmu_push_begin(const char *sig_json, size_t len);
tmu_err tmu_push_write(const uint8_t *data, size_t len);
tmu_err tmu_push_end();
void tmu_push_abort();

// Or let the library do it on an Arduino WebServer: POST /update, multipart
// file upload, "Authorization: Bearer <token>" and "X-Tinymac-Sig: <base64 of
// the .sig>". This replaces the server's collectHeaders() list, and token
// has to stay valid for as long as the server runs.
class WebServer;
void tmu_serve(WebServer &srv, const char *token);
