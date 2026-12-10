/* hostbench: the Tiny Mac's Mac Plus (umac + Musashi, built the way the board
 * builds them) on the laptop, with the board's paged RAM modelled, so page
 * cache and core changes can be compared without the board.
 *
 *   ./build.sh && ./hostbench ROM DISK [--frames N] [--pinned N] [--rd MS] [--wr MS]
 *                                     [--ceiling PCT] [--shots DIR]
 *
 * It boots to Now Playing, measures it, quits to the Finder (Command-Q),
 * measures the Finder idle, then opens and closes the disk's window. For each
 * phase it prints guest seconds, host CPU time, page faults, card reads and
 * writes, and a modelled board speed: the guest's time over (its time at the
 * board's fault-free speed, --ceiling, plus the card time at --rd/--wr ms a
 * page). The paging policy below is a copy of src/paging.cpp's; keep them
 * in step.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <time.h>
#include "machw.h"
#include "umac.h"
#include "disc.h"
#include "rom.h"
#include "keymap.h"

#define PAGE (1 << RAM_PAGE_SHIFT)

/* ---------------------------------------------------------------- paging model (src/paging.cpp) */

static uint8_t *card;               /* the scratch partition */
static uint8_t **frame;
static int16_t *frame_page;
static uint8_t *frame_pinned;
static int nframes, hand;
static uint16_t frame0;
static uint8_t on_card[RAM_SIZE_MAX / PAGE / 8], dirty_bits[RAM_SIZE_MAX / PAGE / 8];
static struct { unsigned long faults, soft, reads, writes, same; } st;
static uint32_t (*frame_sum)[2];

static void page_sum(const uint8_t *m, uint32_t out[2])
{
        const uint32_t *w = (const uint32_t *)m;
        uint32_t a = 2166136261u, b = 0x9E3779B9u;
        for (int i = 0; i < PAGE / 4; i++) {
                a = (a ^ w[i]) * 16777619u;
                b = ((b + w[i]) * 0x85EBCA6Bu);
                b = b << 13 | b >> 19;
        }
        out[0] = a, out[1] = b;
}
static uint16_t frames_used;

static int has_bit(const uint8_t *b, int p) { return b[p >> 3] & (1 << (p & 7)); }
static void set_bit(uint8_t *b, int p, int v)
{
        if (v) b[p >> 3] |= 1 << (p & 7);
        else b[p >> 3] &= ~(1 << (p & 7));
}
static void unmap(int p) { umac_ram_map[p] &= RAM_MAP_FRAME; }

static int victim(void)
{
        umac_pc_flush();
        for (;;) {
                int f = hand;
                hand = (hand + 1) % nframes;
                if (frame_pinned[f]) continue;
                int p = frame_page[f];
                if (p < 0) return f;
                if (umac_ram_map[p] & RAM_MAP_R) {
                        unmap(p);
                        continue;
                }
                if (has_bit(dirty_bits, p)) {
                        uint32_t now[2];
                        page_sum(frame[f], now);
                        if (now[0] == frame_sum[f][0] && now[1] == frame_sum[f][1]) {
                                st.same++;
                                set_bit(dirty_bits, p, 0);
                        }
                }
                if (has_bit(dirty_bits, p)) {
                        memcpy(card + p * PAGE, frame[f], PAGE);
                        st.writes++;
                        set_bit(on_card, p, 1);
                        set_bit(dirty_bits, p, 0);
                }
                umac_ram_map[p] = 0;
                frame_page[f] = -1;
                return f;
        }
}

uint8_t *umac_ram_fault(uint32_t p)
{
        unsigned e = umac_ram_map[p];
        if (e & RAM_MAP_FRAME) {
                st.soft++;
                umac_ram_map[p] = e | RAM_MAP_R;
                return umac_ram_frames[e & RAM_MAP_FRAME];
        }
        int f = victim();
        if (has_bit(on_card, p)) {
                memcpy(frame[f], card + p * PAGE, PAGE);
                st.reads++;
        } else {
                memset(frame[f], 0, PAGE);
        }
        st.faults++;
        frame_page[f] = p;
        umac_ram_map[p] = (frame0 + f) | RAM_MAP_R;
        return frame[f];
}

uint8_t *umac_ram_wfault(uint32_t p)
{
        uint8_t *m = ram_page(p);
        if (!has_bit(dirty_bits, p)) {
                int f = (umac_ram_map[p] & RAM_MAP_FRAME) - frame0;
                if (f >= 0 && f < nframes && !frame_pinned[f]) page_sum(m, frame_sum[f]);
        }
        set_bit(dirty_bits, p, 1);
        umac_ram_map[p] |= RAM_MAP_W;
        return m;
}

static uint16_t add_frame(uint8_t *p)
{
        umac_ram_frames[++frames_used] = p;
        return frames_used;
}

static uint8_t *ram_setup(int cache_frames, int pinned)
{
        uint32_t fb_first = FB_START >> RAM_PAGE_SHIFT, fb_pages = RAM_PAGES - fb_first;
        umac_ram_map = calloc(RAM_PAGES, 2);
        umac_ram_frames = calloc(1 + fb_pages + cache_frames, sizeof(uint8_t *));
        uint8_t *fb_region = calloc(fb_pages, PAGE);
        for (uint32_t i = 0; i < fb_pages; i++)
                umac_ram_map[fb_first + i] = add_frame(fb_region + i * PAGE) | RAM_MAP_R | RAM_MAP_W;
        card = calloc(RAM_SIZE, 1);
        nframes = cache_frames;
        frame = calloc(nframes, sizeof(uint8_t *));
        frame_page = malloc(nframes * sizeof(int16_t));
        frame_pinned = calloc(nframes, 1);
        uint8_t *blk = calloc(nframes, PAGE);
        for (int f = 0; f < nframes; f++) {
                frame[f] = blk + f * PAGE;
                frame_page[f] = -1;
                uint16_t i = add_frame(frame[f]);
                if (!f) frame0 = i;
        }
        for (int p = 0; p < pinned; p++) {
                frame_pinned[p] = 1;
                frame_page[p] = p;
                umac_ram_map[p] = (frame0 + p) | RAM_MAP_R | RAM_MAP_W;
        }
        return fb_region + (FB_START - (fb_first << RAM_PAGE_SHIFT));
}

/* ---------------------------------------------------------------- board stand-ins */

uint8_t umac_ipc_read(uint8_t offset) { return offset == 0 ? 0xFF : 0; }  /* every mailbox command: unknown */
void umac_ipc_write(uint8_t offset, uint8_t value) { (void)offset; (void)value; }

static uint8_t *disk;
static int disk_read(void *ctx, uint8_t *data, unsigned int off, unsigned int len)
{
        (void)ctx;
        memcpy(data, disk + off, len);
        return 0;
}
static int disk_write(void *ctx, uint8_t *data, unsigned int off, unsigned int len)
{
        (void)ctx;
        memcpy(disk + off, data, len);
        return 0;
}

static uint8_t *load(const char *path, long *n)
{
        FILE *f = fopen(path, "rb");
        if (!f) { perror(path); exit(1); }
        fseek(f, 0, SEEK_END);
        *n = ftell(f);
        fseek(f, 0, SEEK_SET);
        uint8_t *b = malloc(*n);
        if (fread(b, 1, *n, f) != (size_t)*n) exit(1);
        fclose(f);
        return b;
}

/* ---------------------------------------------------------------- the run */

static uint64_t emu_us, next_vsync = 16667, next_1hz = 1000000;
static uint8_t keys[64];
static int nkeys, kpos;
static int mouse_x = -1, mouse_y, mouse_btn = -1, mouse_hold;
static uint8_t *fb;

static void step(void)  /* 5 ms of the Mac's time, like the board's loop() */
{
        if (kpos < nkeys && !umac_kbd_busy()) {
                uint8_t k = keys[kpos++];
                umac_kbd_event(k & 0x7f, !(k & 0x80));
        }
        umac_loop();
        emu_us += UMAC_EXECLOOP_QUANTUM;
        if (emu_us >= next_vsync) {
                next_vsync += 16667;
                umac_vsync_event();
                if (mouse_hold) mouse_hold--;
                else {
                        if (mouse_x >= 0) {
                                RAM_WR16(0x828, mouse_y); RAM_WR16(0x82A, mouse_x);
                                RAM_WR16(0x82C, mouse_y); RAM_WR16(0x82E, mouse_x);
                                RAM_WR8(0x8CE, RAM_RD8(0x8CF));
                                mouse_x = -1;
                        }
                        if (mouse_btn >= 0) {
                                umac_mouse(0, 0, mouse_btn);
                                mouse_btn = -1;
                                mouse_hold = 1;
                        }
                }
        }
        if (emu_us >= next_1hz) {
                next_1hz += 1000000;
                umac_1hz_event();
        }
}

static void run(double secs)
{
        uint64_t end = emu_us + (uint64_t)(secs * 1e6);
        while (emu_us < end) step();
}

static void app(char *name)
{
        uint8_t len = RAM_RD8(0x910);
        if (len > 31) len = 0;
        for (int i = 0; i < len; i++) name[i] = RAM_RD8(0x911 + i);
        name[len] = 0;
}

static int run_until_app(const char *want, double max_secs)
{
        char name[32];
        uint64_t end = emu_us + (uint64_t)(max_secs * 1e6);
        while (emu_us < end) {
                run(0.1);
                app(name);
                if (!strcmp(name, want)) return 1;
        }
        return 0;
}

static void type(const uint8_t *k, int n)
{
        for (int i = 0; i < n; i++) keys[nkeys++] = k[i];
}

static void click(int x, int y, int dbl)  /* the pointer there, then one or two clicks */
{
        mouse_x = x, mouse_y = y;
        run(0.1);
        for (int i = 0; i < (dbl ? 2 : 1); i++) {
                mouse_btn = 1; run(0.05);
                mouse_btn = 0; run(0.1);
        }
}

static double rd_ms = 0.91, wr_ms = 3.5, ceiling = 75;
static const char *shots;

static double now_s(void)
{
        struct timespec t;
        clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &t);
        return t.tv_sec + t.tv_nsec / 1e9;
}

static void shot(const char *name)
{
        if (!shots) return;
        char path[256];
        snprintf(path, sizeof(path), "%s/%s.pbm", shots, name);
        FILE *f = fopen(path, "wb");
        if (!f) return;
        fprintf(f, "P4\n%d %d\n", DISP_WIDTH, DISP_HEIGHT);
        fwrite(fb, 1, DISP_WIDTH * DISP_HEIGHT / 8, f);
        fclose(f);
}

struct phase { uint64_t us; double cpu; unsigned long faults, soft, reads, writes, same; };
static struct phase begin_phase(void)
{
        return (struct phase){emu_us, now_s(), st.faults, st.soft, st.reads, st.writes, st.same};
}
static void end_phase(const char *name, struct phase p)
{
        double g = (emu_us - p.us) / 1e6, cpu = now_s() - p.cpu;
        unsigned long r = st.reads - p.reads, w = st.writes - p.writes, same = st.same - p.same;
        double card_s = (r * rd_ms + w * wr_ms) / 1000;
        double board = g / (g / (ceiling / 100) + card_s) * 100;
        printf("%-15s guest %5.1f s  host %6.3f s (%5.0fx)  faults %5.1f/s  card reads %5.1f/s  writes %5.1f/s  "
               "(%5.1f/s unchanged)  soft %6.1f/s  card %4.0f ms/s  board ~%3.0f%%\n",
               name, g, cpu, g / cpu, (st.faults - p.faults) / g, r / g, w / g, same / g, (st.soft - p.soft) / g,
               card_s / g * 1000, board);
        fflush(stdout);
        shot(name);
}

int main(int argc, char **argv)
{
        int frames = 20, pinned = 4;
        if (argc < 3) {
                fprintf(stderr, "usage: hostbench ROM DISK [--frames N] [--pinned N] [--rd MS] [--wr MS] "
                                "[--ceiling PCT] [--shots DIR]\n");
                return 2;
        }
        for (int i = 3; i + 1 < argc; i += 2) {
                if (!strcmp(argv[i], "--frames")) frames = atoi(argv[i + 1]);
                else if (!strcmp(argv[i], "--pinned")) pinned = atoi(argv[i + 1]);
                else if (!strcmp(argv[i], "--rd")) rd_ms = atof(argv[i + 1]);
                else if (!strcmp(argv[i], "--wr")) wr_ms = atof(argv[i + 1]);
                else if (!strcmp(argv[i], "--ceiling")) ceiling = atof(argv[i + 1]);
                else if (!strcmp(argv[i], "--shots")) shots = argv[i + 1];
        }
        umac_ram_size = 2048 * 1024;
        long n;
        uint8_t *rom = load(argv[1], &n);
        if (n < ROM_SIZE || rom_patch(rom)) { fprintf(stderr, "bad ROM\n"); return 1; }
        disk = load(argv[2], &n);
        disc_descr_t discs[DISC_NUM_DRIVES] = {{0}};
        discs[0] = (disc_descr_t){.base = NULL, .size = (unsigned)n, .read_only = 0, .op_read = disk_read, .op_write = disk_write};
        fb = ram_setup(frames, pinned);
        frame_sum = calloc(frames, sizeof(*frame_sum));
        printf("frames %d (%d pinned), card %.2f ms a page in, %.2f out, fault-free speed %.0f%%\n",
               frames, pinned, rd_ms, wr_ms, ceiling);
        umac_init(umac_ram_frames[umac_ram_map[0] & RAM_MAP_FRAME], rom, fb, discs);

        struct phase p = begin_phase();
        if (!run_until_app("NowPlaying", 120)) { printf("Now Playing never came up\n"); shot("stuck"); return 1; }
        end_phase("boot", p);
        run(5);
        p = begin_phase();
        run(20);
        end_phase("nowplaying", p);

        static const uint8_t cmd_q[] = {MKC_Command << 1 | 1, MKC_Q << 1 | 1, MKC_Q << 1 | 0x81, MKC_Command << 1 | 0x81};
        type(cmd_q, sizeof(cmd_q));
        p = begin_phase();
        if (!run_until_app("Finder", 60)) { printf("the Finder never came up\n"); shot("stuck"); return 1; }
        end_phase("to-finder", p);
        run(10);
        p = begin_phase();
        run(20);
        end_phase("finder-idle", p);

        static const uint8_t cmd_w[] = {MKC_Command << 1 | 1, MKC_W << 1 | 1, MKC_W << 1 | 0x81, MKC_Command << 1 | 0x81};
        p = begin_phase();
        for (int i = 0; i < 4; i++) {
                click(DISP_WIDTH - 40, 30, 1);  /* the disk's icon, top right */
                click(DISP_WIDTH - 40, 30, 1);
                type((const uint8_t[]){MKC_Command << 1 | 1, MKC_O << 1 | 1, MKC_O << 1 | 0x81, MKC_Command << 1 | 0x81}, 4);
                run(4);
                if (i == 0) shot("window");
                type(cmd_w, sizeof(cmd_w));
                run(2);
        }
        end_phase("finder-windows", p);
        return 0;
}
