// Runs the firmware's own touch mapping, touch tracking and keyboard
// (src/touch_math.h, src/keyboard.cpp) on a PC. touchsim.py writes commands
// on stdin:
//   L                               print the layout: "K <page> <x> <y> <w> <h> <kind> <ch>" per key
//   R <secret>                      new trial: an empty keyboard
//   N                               new trial: just the touch tracker (taps on buttons and lists)
//   P <settle> <lift> <z_keep> <release> <bias_y> <z_down>   tuning
//   S <ms> <z> <rx> <ry>            one raw reading (z 0: no touch)
//   Q                               print "Q <page> <shift> <caps> <ended> <length>" (what the keyboard shows)
//   E                               end of trial: "T <hex text> <done>", or for N the taps "U x,y x,y ..."
#include <stdio.h>
#include <string.h>
#include "../../firmware-classic/src/keyboard.h"
#include "../../firmware-classic/src/touch_math.h"

int main()
{
    static Keyboard k;
    static TouchTrack t;
    static char taps[8192];
    TouchCal cal = touch_default_cal(1);
    const int edge = 10;  // touch_edge's default
    bool nav = false, ended = false;
    int done = 0;
    char cmd[128];
    while (fgets(cmd, sizeof(cmd), stdin)) {
        int a, b, c, d, e, f;
        unsigned ms;
        if (cmd[0] == 'L') {
            for (int p = 0; p < 3; p++) {
                kb_begin(k, "", true);
                k.page = p;
                const KbKey *keys;
                int n = kb_keys(k, &keys);
                for (int i = 0; i < n; i++)
                    printf("K %d %d %d %d %d %d %d\n", p, keys[i].x, keys[i].y, keys[i].w, keys[i].h, keys[i].kind,
                           keys[i].ch);
            }
            printf("END\n");
            fflush(stdout);
        } else if (cmd[0] == 'R' && sscanf(cmd + 1, "%d", &a) == 1) {
            kb_begin(k, "", a), done = 0, nav = ended = false;
        } else if (cmd[0] == 'N') {
            memset(&t, 0, sizeof(t)), taps[0] = 0, nav = true;
        } else if (cmd[0] == 'P' && sscanf(cmd + 1, "%d %d %d %d %d %d", &a, &b, &c, &d, &e, &f) == 6) {
            kb_tuning = {a, b, c, d, e, f};
        } else if (cmd[0] == 'S' && sscanf(cmd + 1, "%u %d %d %d", &ms, &a, &b, &c) == 4) {
            int sx = 0, sy = 0, x, y;
            bool ok = a == 0 || touch_apply(cal, edge, b, c, &sx, &sy);
            if (nav) {
                if (tt_feed(t, a, sx, sy, ok, &x, &y) == TT_UP && strlen(taps) < sizeof(taps) - 16)
                    snprintf(taps + strlen(taps), 16, " %d,%d", x, y);
            } else if (!ended) {  // the wizard leaves the keyboard at the first Join or Cancel
                KbEvent ev = kb_feed(k, a, sx, sy, ok, ms);
                done += ev == KB_DONE;
                ended = ev == KB_DONE || ev == KB_CANCELLED;
            }
        } else if (cmd[0] == 'Q') {
            printf("Q %d %d %d %d %d\n", k.page, k.shift, k.caps, ended, k.len);
            fflush(stdout);
        } else if (cmd[0] == 'E') {
            if (nav) {
                printf("U%s\n", taps);
            } else {
                printf("T ");
                for (int i = 0; i < k.len; i++) printf("%02x", (unsigned char)k.text[i]);
                printf("%s %d\n", k.len ? "" : "-", done);
            }
            fflush(stdout);
        }
    }
}
