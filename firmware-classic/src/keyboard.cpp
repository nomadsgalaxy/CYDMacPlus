#include "keyboard.h"
#include <stdlib.h>
#include <string.h>
#include "touch_math.h"

// Fitted with tools/touchsim/ against Anthony's recorded taps.
KbTuning kb_tuning = {2, 0, 50, 3, 0, 280};

static const int W = TOUCH_W, R0 = KB_KEYS_Y, RH = KB_ROW_H;

// Three pages, each: the top bar, then four rows of keys that tile the
// screen edge to edge (32 x 50 px letter keys). The punctuation in row 3 is
// on both symbol pages, as on a phone.
static KbKey (*pages)[40];  // on the heap only while a keyboard is up (kb_free): the Mac needs the RAM later
static int counts[3];

static void add(int p, int x, int y, int w, KbKind kind, char ch, const char *label, int h = RH)
{
    pages[p][counts[p]++] = {(int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h, kind, ch, label};
}

static void row(int p, int y, const char *chars, int x0, int w)
{
    for (int i = 0; chars[i]; i++) add(p, x0 + i * w, y, w, KB_CHAR, chars[i], nullptr);
}

static void build()
{
    if (pages) return;
    pages = (KbKey(*)[40])calloc(3, sizeof(*pages));
    counts[0] = counts[1] = counts[2] = 0;
    static const char *row0[3] = {"qwertyuiop", "1234567890", "[]{}#%^*+="};
    static const char *row1[3] = {"asdfghjkl", "-/:;()$&@", "\\|~<>`"};
    static const char *page_key[3] = {"#+=", "#+=", "123"};
    for (int p = 0; p < 3; p++) {
        add(p, 0, KB_BAR_Y, 64, KB_CANCEL, 0, "Cancel", KB_BAR_H);
        add(p, W - 64, KB_BAR_Y, 64, KB_SHOW, 0, "Hide", KB_BAR_H);
        row(p, R0, row0[p], 0, 32);
        int n1 = strlen(row1[p]), w1 = n1 == 9 ? 32 : 48;
        row(p, R0 + RH, row1[p], (W - n1 * w1) / 2, w1);
        if (p == 0) add(p, 0, R0 + 2 * RH, 48, KB_SHIFT, 0, "shift");
        else add(p, 0, R0 + 2 * RH, 48, KB_PAGE, p == 1 ? 2 : 1, page_key[p]);
        row(p, R0 + 2 * RH, p == 0 ? "zxcvbnm" : ".,?!'\"_", 48, 32);
        add(p, W - 48, R0 + 2 * RH, 48, KB_DEL, 0, "del");
        add(p, 0, R0 + 3 * RH, 64, KB_PAGE, p == 0 ? 1 : 0, p == 0 ? "123" : "abc");
        add(p, 64, R0 + 3 * RH, 160, KB_SPACE, ' ', "space");
        add(p, 224, R0 + 3 * RH, 96, KB_OK, 0, nullptr);
    }
}

void kb_begin(Keyboard &k, const char *text, bool secret)
{
    build();
    memset(&k, 0, sizeof(k));
    strncpy(k.text, text, sizeof(k.text) - 1);
    k.len = strlen(k.text);
    k.secret = secret;
    k.show = true;  // visible by default: a typo you can see is a typo you can fix
    k.preview = k.last_key = -1;
}

void kb_free()
{
    free(pages);
    pages = nullptr;
}

int kb_keys(const Keyboard &k, const KbKey **keys)
{
    build();
    *keys = pages[k.page];
    return counts[k.page];
}

int kb_hit(const Keyboard &k, int x, int y)
{
    const KbKey *keys;
    int n = kb_keys(k, &keys);
    // The top bar: only its buttons count, by their boxes, and not their
    // bottom edge, so a finger that lands a little high on q or p types it
    // instead of cancelling.
    if (y < KB_BAR_Y + KB_BAR_H - 2) {
        for (int i = 0; i < n; i++) {
            const KbKey &c = keys[i];
            if (c.y >= KB_KEYS_Y || (c.kind == KB_SHOW && !k.secret)) continue;
            if (x >= c.x && x < c.x + c.w) return i;
        }
        return -1;
    }
    y -= kb_tuning.bias_y;
    int best = -1;
    long best_d = 0;
    for (int i = 0; i < n; i++) {  // nearest centre, measured in key sizes so wide keys get their share
        const KbKey &c = keys[i];
        if (c.y < KB_KEYS_Y) continue;
        long dx = (2 * x - (2 * c.x + c.w)) * 1000L / c.w, dy = (2 * y - (2 * c.y + c.h)) * 1000L / c.h;
        long d = dx * dx + dy * dy;
        if (best < 0 || d < best_d) best = i, best_d = d;
    }
    return best;
}

// Where the finger was: the median of the readings left after dropping the
// landing and the lift, and any taken at well under the touch's full pressure.
static bool estimate(const TouchTrack &k, bool final, int *x, int *y)
{
    int n = k.n < 16 ? k.n : 16, first = k.n - n;  // ring holds readings first..k.n-1
    int lo = first, hi = k.n;
    if (k.n > kb_tuning.settle && lo < kb_tuning.settle) lo = kb_tuning.settle;  // short touches keep everything
    if (final && hi - kb_tuning.lift > lo) hi -= kb_tuning.lift;
    int zmax = 0;
    for (int i = lo; i < hi; i++) zmax = k.zs[i % 16] > zmax ? k.zs[i % 16] : zmax;
    int16_t vx[16], vy[16];
    int m = 0;
    for (int i = lo; i < hi; i++)
        if (k.zs[i % 16] * 100 >= zmax * kb_tuning.z_keep) vx[m] = k.xs[i % 16], vy[m] = k.ys[i % 16], m++;
    if (!m) return false;
    for (int i = 1; i < m; i++)  // insertion sort: m <= 16
        for (int j = i; j > 0 && vx[j] < vx[j - 1]; j--) {
            int16_t t = vx[j];
            vx[j] = vx[j - 1], vx[j - 1] = t;
        }
    for (int i = 1; i < m; i++)
        for (int j = i; j > 0 && vy[j] < vy[j - 1]; j--) {
            int16_t t = vy[j];
            vy[j] = vy[j - 1], vy[j - 1] = t;
        }
    *x = m % 2 ? vx[m / 2] : (vx[m / 2 - 1] + vx[m / 2]) / 2;  // an even count: the middle two's mean
    *y = m % 2 ? vy[m / 2] : (vy[m / 2 - 1] + vy[m / 2]) / 2;
    return true;
}

static KbEvent press(Keyboard &k, int key, uint32_t now)
{
    const KbKey *keys;
    kb_keys(k, &keys);
    const KbKey &c = keys[key];
    k.last_key = key;
    switch (c.kind) {
    case KB_OK: return KB_DONE;
    case KB_CANCEL: return KB_CANCELLED;
    case KB_SHOW: k.show = !k.show; break;
    case KB_PAGE: k.page = c.ch; break;
    case KB_SHIFT:  // tap: next letter upper case; tap twice quickly: caps lock; tap again: off
        if (k.caps) k.caps = k.shift = false;
        else if (k.shift && now - k.shift_ms < 500) k.caps = true;
        else k.shift = !k.shift;
        k.shift_ms = now;
        break;
    case KB_DEL:
        if (k.len) k.text[--k.len] = 0;
        break;
    case KB_CHAR:
    case KB_SPACE:
        if (k.len < (int)sizeof(k.text) - 1) {
            char ch = c.ch;
            if (k.page == 0 && (k.shift || k.caps) && ch >= 'a' && ch <= 'z') ch -= 32;
            k.text[k.len++] = ch;
            k.text[k.len] = 0;
        }
        if (!k.caps) k.shift = false;
        break;
    }
    return KB_TYPED;
}

TtEvent tt_feed(TouchTrack &t, int z, int sx, int sy, bool ok, int *x, int *y)
{
    *x = *y = -1;
    if (!ok) return t.contact ? TT_DOWN : TT_NONE;  // a reading off the panel neither starts nor ends a touch
    if (!t.contact) {
        if (z <= kb_tuning.z_down) return TT_NONE;
        t.contact = true, t.n = t.below = 0;
    }
    if (z > TOUCH_Z_UP) {
        t.xs[t.n % 16] = sx, t.ys[t.n % 16] = sy, t.zs[t.n % 16] = z;
        t.n++, t.below = 0;
        if (t.n > kb_tuning.settle) estimate(t, false, x, y);
        return TT_DOWN;
    }
    if (++t.below < kb_tuning.release) return TT_DOWN;
    t.contact = false;
    estimate(t, true, x, y);
    return TT_UP;
}

KbEvent kb_feed(Keyboard &k, int z, int sx, int sy, bool ok, uint32_t now)
{
    int x, y;
    TtEvent e = tt_feed(k.touch, z, sx, sy, ok, &x, &y);
    if (e == TT_NONE) return KB_NONE;
    int key = x < 0 ? -1 : kb_hit(k, x, y);
    if (e == TT_DOWN) {
        if (x < 0 || key == k.preview) return KB_NONE;
        k.preview = key;
        return KB_PREVIEW;
    }
    k.preview = -1;
    if (key < 0) return KB_PREVIEW;  // slid off the keys: nothing typed, the preview goes
    return press(k, key, now);
}
