/* Now Playing: a classic Mac application for Tiny Mac Classic.
 *
 * Runs inside the emulated Mac Plus (System 3.2 and up, 128K is enough) and
 * reads what's playing on the real Mac, the weather and the time through the
 * ESP32 mailbox at 0xF00000. The buttons send play/pause, next and previous
 * back to the real Mac. Built with Retro68; see ../build.sh.
 */
#include <Multiverse.h> /* Retro68's single Toolbox header */

#include "mailbox.h"

#define GENEVA 3 /* font family number */

enum { APPLE_MENU = 128, FILE_MENU = 129, TOUCH_MENU = 130 };
enum { TOUCH_CALIBRATE = 1, TOUCH_TRACKPAD = 3, TOUCH_OFFSET = 4, TOUCH_NETWORK = 6 };
#define POINTER_OFFSET 14 /* px above the finger */

static WindowPtr win;
static ControlHandle btn_prev, btn_play, btn_next;
static Boolean quit;
static void update_touch_menu(void);
static void network_alert(void);

static struct {
    unsigned char seq, playing;
    unsigned short pos, dur;
    Str63 title, artist, album;
} now;
static struct {
    unsigned char seq, valid, day, code;
    short temp, hi, lo;
    Str63 place;
} wx;
static Boolean host_up, have_now, have_wx;
static unsigned char want_art_seq; /* from GET_NOW: 0 = no art for this track */
static unsigned long last_secs;

/* ---------------------------------------------------------------- mailbox */

static void read_pstr(unsigned char *dst, short max, short *off)
{
    short n = mb_byte(*off), i;
    (*off)++;
    if (n > max) n = max;
    dst[0] = n;
    for (i = 0; i < n; i++) dst[1 + i] = mb_byte((*off)++);
}

static Boolean poll_now(void)
{
    short off = 6;
    unsigned char old_seq = now.seq, old_playing = now.playing;
    unsigned short old_pos = now.pos;
    if (mb_call(MB_GET_NOW, 0, 0) != 0) return false;
    now.seq = mb_byte(0);
    now.playing = mb_byte(1);
    now.pos = mb_word(2);
    now.dur = mb_word(4);
    read_pstr(now.title, 63, &off);
    read_pstr(now.artist, 63, &off);
    read_pstr(now.album, 63, &off);
    want_art_seq = mb_byte(off);
    if (!have_now) {
        have_now = true;
        return true;
    }
    return now.seq != old_seq || now.playing != old_playing || now.pos != old_pos;
}

static Boolean poll_weather(void)
{
    short off = 10;
    unsigned char old = wx.seq;
    if (mb_call(MB_GET_WEATHER, 0, 0) != 0) return false;
    wx.seq = mb_byte(0);
    wx.valid = mb_byte(1);
    wx.day = mb_byte(2);
    wx.code = mb_byte(3);
    wx.temp = (short)mb_word(4);
    wx.hi = (short)mb_word(6);
    wx.lo = (short)mb_word(8);
    read_pstr(wx.place, 47, &off);
    if (!have_wx) {
        have_wx = true;
        return true;
    }
    return wx.seq != old;
}

/* Set the Mac's clock from the real Mac once, if the host has sent the time. */
static void sync_clock(void)
{
    unsigned long secs;
    if (mb_call(MB_GET_TIME, 0, 0) != 0 || !mb_byte(0)) return;
    secs = ((unsigned long)mb_word(1) << 16) | mb_word(3);
    SetDateTime(secs);
    /* umac has no real clock chip, so also set Time (low memory 0x20C), which
     * the 1 Hz interrupt counts up from. */
    *(unsigned long *)0x20C = secs;
}

static void send_cmd(unsigned char c) { mb_call(MB_HOST_CMD, 1, &c); }

/* ---------------------------------------------------------------- layout */

/* Two layouts: one for the stock 512x342 Mac (which Tiny Mac shows shrunk to
 * 0.625, so it uses bigger fonts) and one for the native 320x240 build. */
typedef struct {
    short w, h, art, tx, title_y, artist_y, album_y;
    short s_title, s_artist, s_album, s_small, s_place, s_cond;
    short bar_top, bar_bot, times_y, btn_top, btn_bot, btn_w, line_y, place_y, cond_y, clock_y;
} Layout;

static const Layout BIG = {500, 298, 128, 156, 34, 58, 80, 18, 14, 12, 12, 18, 14,
                           100, 112, 132, 150, 178, 104, 194, 224, 250, 284};
static const Layout SMALL = {314, 198, 80, 98, 22, 40, 56, 12, 10, 9, 9, 12, 10,
                             66, 74, 86, 98, 118, 70, 128, 148, 166, 188};
static const Layout *L;
#define M 10 /* margin */

static void font(short size)
{
    /* Chicago (the system font) only comes in 12; everything else is Geneva. */
    if (size == 12 && L == &SMALL) TextFont(systemFont);
    else TextFont(GENEVA);
    TextSize(size);
}

/* ---------------------------------------------------------------- drawing
 *
 * Only what changed gets drawn: the play/pause title only when the state
 * flips (setting a control's title makes it erase and redraw itself, which
 * was the flashing), the progress bar only by the slice that moved, the
 * times once a second, the clock once a minute. */

static unsigned char art_bits[128 / 8 * 128]; /* matches the firmware's ART_SIZE */
static short art_size, art_rowbytes;
static unsigned char shown_art_seq = 0xFF;
static short bar_fill = -1;
static unsigned short shown_pos = 0xFFFF;
static short shown_playing = -1;

static void draw_fit(const unsigned char *s, short x, short y, short w)
{
    Str255 t;
    short n = s[0];
    BlockMove(s, t, n + 1);
    if (StringWidth(t) > w) {
        while (n > 0 && TextWidth(t, 1, n) + CharWidth(0xC9) > w) n--;
        t[n + 1] = 0xC9; /* ellipsis */
        t[0] = n + 1;
    }
    MoveTo(x, y);
    DrawString(t);
}

static void mmss(unsigned short secs, unsigned char *out)
{
    Str15 m;
    NumToString(secs / 60, m);
    BlockMove(m, out, m[0] + 1);
    out[++out[0]] = ':';
    out[++out[0]] = '0' + (secs % 60) / 10;
    out[++out[0]] = '0' + secs % 10;
}

static const unsigned char *wmo_text(unsigned char c)
{
    if (c == 0) return wx.day ? "\pSunny" : "\pClear";
    if (c <= 2) return "\pPartly cloudy";
    if (c == 3) return "\pCloudy";
    if (c <= 48) return "\pFog";
    if (c <= 57) return "\pDrizzle";
    if (c <= 67) return "\pRain";
    if (c <= 77) return "\pSnow";
    if (c <= 82) return "\pShowers";
    if (c <= 86) return "\pSnow showers";
    return "\pThunderstorms";
}

static void draw_temp(short t)
{
    Str15 s;
    NumToString(t, s);
    DrawString(s);
    DrawChar(0xA1); /* degree sign */
}

static void art_rect(Rect *r) { SetRect(r, M, M, M + L->art, M + L->art); }

/* A drawn music note for when there's no art. */
static void draw_placeholder(void)
{
    Rect r, h;
    short u = L->art / 16;
    art_rect(&r);
    EraseRect(&r);
    FrameRect(&r);
    SetRect(&h, r.left + 4 * u, r.top + 10 * u, r.left + 7 * u, r.top + 12 * u);
    PaintOval(&h);
    OffsetRect(&h, 5 * u, -u);
    PaintOval(&h);
    SetRect(&h, r.left + 7 * u - 1, r.top + 4 * u, r.left + 7 * u + 1, r.top + 11 * u);
    PaintRect(&h);
    SetRect(&h, r.left + 12 * u - 1, r.top + 3 * u, r.left + 12 * u + 1, r.top + 10 * u);
    PaintRect(&h);
    SetRect(&h, r.left + 7 * u - 1, r.top + 3 * u, r.left + 12 * u + 1, r.top + 5 * u);
    PaintRect(&h);
}

static void fetch_art(void)
{
    short chunk, n = 1, i, got = 0;
    for (chunk = 0; chunk < n; chunk++) {
        unsigned char c = chunk;
        short len;
        if (mb_call(MB_GET_ART, 1, &c) != 0) return;
        art_size = mb_byte(1);
        art_rowbytes = mb_byte(2);
        n = mb_byte(3);
        len = MB_BASE[1] - 4;
        if ((long)art_rowbytes * art_size > (long)sizeof(art_bits)) return;
        for (i = 0; i < len; i++) art_bits[got++] = mb_byte(4 + i);
    }
}

static void draw_art(void)
{
    Rect r;
    BitMap bm;
    shown_art_seq = want_art_seq;
    if (!want_art_seq) {
        draw_placeholder();
        return;
    }
    fetch_art();
    if (art_size != L->art) { /* a firmware built for the other screen size */
        draw_placeholder();
        return;
    }
    bm.baseAddr = (Ptr)art_bits;
    bm.rowBytes = art_rowbytes;
    SetRect(&bm.bounds, 0, 0, art_size, art_size);
    art_rect(&r);
    CopyBits(&bm, &win->portBits, &bm.bounds, &r, srcCopy, 0);
}

static void draw_progress(Boolean all)
{
    Rect r;
    short fill;
    Str15 a, b;
    SetRect(&r, L->tx, L->bar_top, L->w - M, L->bar_bot);
    if (all) {
        EraseRect(&r);
        FrameRect(&r);
        bar_fill = r.left + 1;
    }
    InsetRect(&r, 1, 1);
    fill = r.left;
    if (now.dur) fill += (long)(r.right - r.left) * (now.pos > now.dur ? now.dur : now.pos) / now.dur;
    if (fill > bar_fill) { /* only the slice that moved */
        SetRect(&r, bar_fill, r.top, fill, r.bottom);
        PaintRect(&r);
    } else if (fill < bar_fill) {
        SetRect(&r, fill, r.top, bar_fill, r.bottom);
        EraseRect(&r);
    }
    bar_fill = fill;

    if (!all && now.pos == shown_pos) return;
    shown_pos = now.pos;
    font(L->s_small);
    SetRect(&r, L->tx, L->bar_bot + 1, L->w - M, L->times_y + 4);
    EraseRect(&r);
    if (now.title[0]) {
        mmss(now.pos, a);
        mmss(now.dur, b);
        MoveTo(L->tx, L->times_y);
        DrawString(a);
        MoveTo(L->w - M - StringWidth(b), L->times_y);
        DrawString(b);
    }
}

static void draw_play_title(void)
{
    if (shown_playing == now.playing) return;
    shown_playing = now.playing;
    SetControlTitle(btn_play, now.playing ? "\pPause" : "\pPlay");
}

static void draw_clock(void)
{
    Rect r;
    Str63 t;
    unsigned long secs;
    GetDateTime(&secs);
    last_secs = secs;
    font(L->s_cond);
    SetRect(&r, 0, L->clock_y - L->s_cond, L->w, L->clock_y + 4);
    EraseRect(&r);
    MoveTo(M, L->clock_y);
    if (secs < 3029529600UL) {  /* before 2000: nobody has set the clock (no Wi-Fi, no computer yet) */
        DrawString("\pNo clock yet");
        return;
    }
    IUDateString(secs, abbrevDate, t);
    DrawString(t);
    IUTimeString(secs, false, t);
    MoveTo(L->w - M - StringWidth(t), L->clock_y);
    DrawString(t);
}

static void draw_track(void)
{
    Rect r;
    short tw = L->w - L->tx - M;
    SetRect(&r, L->tx, 0, L->w, L->bar_top - 1);
    EraseRect(&r);
    font(L->s_title);
    if (!host_up) {
        draw_fit("\pWaiting for your Mac", L->tx, L->title_y, tw);
        font(L->s_album);
        draw_fit("\pOpen the Tiny Mac app on your computer.", L->tx, L->artist_y, tw);
        draw_fit("\pInstall the Mac app: see tinymac.local", L->tx, L->album_y, tw);
    } else if (!now.title[0]) {
        draw_fit("\pNothing playing", L->tx, L->title_y, tw);
    } else {
        draw_fit(now.title, L->tx, L->title_y, tw);
        font(L->s_artist);
        draw_fit(now.artist, L->tx, L->artist_y, tw);
        font(L->s_album);
        draw_fit(now.album, L->tx, L->album_y, tw);
    }
}

static void draw_weather(void)
{
    Rect r;
    SetRect(&r, 0, L->line_y + 1, L->w, L->cond_y + 6);
    EraseRect(&r);
    if (wx.valid) {
        font(L->s_place);
        draw_fit(wx.place, M, L->place_y, L->w - 2 * M);
        font(L->s_cond);
        MoveTo(M, L->cond_y);
        draw_temp(wx.temp);
        DrawString("\p  ");
        DrawString(wmo_text(wx.code));
        DrawString("\p   H ");
        draw_temp(wx.hi);
        DrawString("\p  L ");
        draw_temp(wx.lo);
    } else {
        font(L->s_cond);
        MoveTo(M, L->place_y);
        DrawString("\pNo weather yet");
    }
}

/* The whole window, for update events. */
static void draw_all(void)
{
    SetPort(win);
    draw_art();
    draw_track();
    draw_progress(true);
    MoveTo(M, L->line_y);
    LineTo(L->w - M, L->line_y);
    draw_weather();
    draw_clock();
    font(12);
}

/* ---------------------------------------------------------------- events */

static void do_menu(long choice)
{
    short menu = HiWord(choice), item = LoWord(choice);
    if (menu == APPLE_MENU) {
        if (item == 1) {
            NoteAlert(128, 0);
        } else {
            Str255 name;
            GetMenuItemText(GetMenuHandle(APPLE_MENU), item, name);
            OpenDeskAcc(name);
            SetPort(win);
        }
    } else if (menu == FILE_MENU && item == 1) {
        quit = true;
    } else if (menu == TOUCH_MENU) {
        unsigned char set[2];
        if (item == TOUCH_CALIBRATE) {
            mb_call(MB_TOUCH_CALIBRATE, 0, 0);
        } else if (item == TOUCH_NETWORK) {
            network_alert();
        } else if (mb_call(MB_TOUCH_GET, 0, 0) == 0) {
            set[0] = mb_byte(0);
            set[1] = mb_byte(1);
            if (item == TOUCH_TRACKPAD) set[0] = !set[0];
            if (item == TOUCH_OFFSET) set[1] = set[1] ? 0 : POINTER_OFFSET;
            mb_call(MB_TOUCH_SET, 2, set);
        }
        update_touch_menu();
    }
    HiliteMenu(0);
}

static void do_mouse(EventRecord *e)
{
    WindowPtr w;
    ControlHandle c;
    Point p;
    switch (FindWindow(e->where, &w)) {
    case inMenuBar: do_menu(MenuSelect(e->where)); break;
    case inSysWindow: SystemClick(e, w); break;
    case inDrag: DragWindow(w, e->where, &qd.screenBits.bounds); break;
    case inGoAway:
        if (TrackGoAway(w, e->where)) quit = true;
        break;
    case inContent:
        if (w != FrontWindow()) {
            SelectWindow(w);
            break;
        }
        SetPort(w);
        p = e->where;
        GlobalToLocal(&p);
        if (FindControl(p, w, &c) && TrackControl(c, p, 0)) {
            if (c == btn_prev) send_cmd(MB_CMD_PREV);
            else if (c == btn_play) send_cmd(MB_CMD_PLAYPAUSE);
            else if (c == btn_next) send_cmd(MB_CMD_NEXT);
        }
        break;
    }
}

/* Network status from the firmware, with buttons to rerun the Wi-Fi wizard
 * (the board restarts into it) or forget the network. */
static void network_alert(void)
{
    Str255 name, addr, sig;
    short n, i, item;
    if (mb_call(MB_NET_STATUS, 0, 0) != 0) return;
    n = mb_byte(6);
    if (n > 32) n = 32;
    name[0] = n;
    for (i = 0; i < n; i++) name[1 + i] = mb_byte(7 + i);
    if (!n) BlockMove("\pNot set up (USB only)", name, 22);
    if (mb_byte(0) == 2) {
        Str15 part;
        addr[0] = 0;
        for (i = 0; i < 4; i++) {
            NumToString(mb_byte(2 + i), part);
            BlockMove(part + 1, addr + 1 + addr[0], part[0]);
            addr[0] += part[0];
            if (i < 3) addr[++addr[0]] = '.';
        }
        NumToString((signed char)mb_byte(1), sig);
        sig[++sig[0]] = ' ';
        sig[++sig[0]] = 'd';
        sig[++sig[0]] = 'B';
        sig[++sig[0]] = 'm';
    } else {
        BlockMove(mb_byte(0) == 1 ? "\pJoining\311" : "\pOff", addr, 12);
        sig[0] = 0;
    }
    ParamText(name, addr, sig, "\p");
    item = Alert(129, 0);
    if (item == 2) mb_call(MB_NET_SETUP, 0, 0);
    else if (item == 3) mb_call(MB_NET_FORGET, 0, 0);
}

/* Check marks show the firmware's current touch settings. */
static void update_touch_menu(void)
{
    MenuHandle m = GetMenuHandle(TOUCH_MENU);
    if (!m || mb_call(MB_TOUCH_GET, 0, 0) != 0) return;
    CheckItem(m, TOUCH_TRACKPAD, mb_byte(0) == 1);
    CheckItem(m, TOUCH_OFFSET, mb_byte(1) != 0);
}

static void setup_menus(void)
{
    MenuHandle m = NewMenu(APPLE_MENU, "\p\024"); /* the apple */
    AppendMenu(m, "\pAbout Now Playing\311;(-");
    AppendResMenu(m, 'DRVR');
    InsertMenu(m, 0);
    m = NewMenu(FILE_MENU, "\pFile");
    AppendMenu(m, "\pQuit/Q");
    InsertMenu(m, 0);
    if (mb_present()) {
        m = NewMenu(TOUCH_MENU, "\pTouch");
        AppendMenu(m, "\pCalibrate Touch\311;(-;Trackpad Mode;Pointer Above Finger;(-;Network\311");
        InsertMenu(m, 0);
        update_touch_menu();
    }
    DrawMenuBar();
}

/* The Finder's Set Startup is a small patch in the System heap that swaps any
 * launch of the Finder for the startup app, named in a 32-byte record (a
 * length byte, then the name padded with spaces). Once we're up, rename that
 * record to "Finder" so Quit and the close box really reach the Finder; the
 * disk still says NowPlaying for the next boot. */
static void disarm_startup_patch(void)
{
    static const char name[] = "NowPlaying                     "; /* 31 chars */
    static const char finder[] = "Finder                         ";
    unsigned char *p = *(unsigned char **)0x2A6;   /* SysZone */
    unsigned char *end = *(unsigned char **)0x2AA; /* ApplZone: the system heap ends here */
    for (; p + 32 <= end; p++) {
        short i;
        if (p[0] != 10 || p[1] != 'N') continue;
        for (i = 0; i < 31 && p[1 + i] == (unsigned char)name[i]; i++) {
        }
        if (i == 31) {
            p[0] = 6;
            BlockMove(finder, p + 1, 31);
        }
    }
}

int main(void)
{
    EventRecord e;
    Rect r;
    long next_poll = 0;

    InitGraf(&qd.thePort);
    InitFonts();
    InitWindows();
    InitMenus();
    TEInit();
    InitDialogs(0);
    InitCursor();
    /* Tiny Mac boots straight into this app (it's the startup "shell" in the
     * disk's boot blocks), so point FinderName (low memory 0x2E0) back at the
     * Finder: Quit, the close box and every other app's Quit then go to the
     * Finder as usual. */
    BlockMove("\pFinder", (Ptr)0x2E0, 7);
    disarm_startup_patch();
    FlushEvents(everyEvent, 0);
    setup_menus();

    /* The window fills the screen under the menu bar. */
    r = qd.screenBits.bounds;
    L = r.right - r.left >= 512 ? &BIG : &SMALL;
    SetRect(&r, (r.right - r.left - L->w) / 2, 38, (r.right - r.left - L->w) / 2 + L->w, 38 + L->h);
    win = NewWindow(0, &r, "\pNow Playing", true, noGrowDocProc, (WindowPtr)-1, true, 0);
    SetPort(win);
    SetRect(&r, L->w / 4 - L->btn_w / 2, L->btn_top, L->w / 4 + L->btn_w / 2, L->btn_bot);
    btn_prev = NewControl(win, &r, "\p\307 Prev", true, 0, 0, 1, pushButProc, 0);
    OffsetRect(&r, L->w / 4, 0);
    btn_play = NewControl(win, &r, "\pPlay", true, 0, 0, 1, pushButProc, 0);
    OffsetRect(&r, L->w / 4, 0);
    btn_next = NewControl(win, &r, "\pNext \310", true, 0, 0, 1, pushButProc, 0);

    host_up = mb_present();
    sync_clock();

    while (!quit) {
        SystemTask();
        if (GetNextEvent(everyEvent, &e)) {
            switch (e.what) {
            case mouseDown: do_mouse(&e); break;
            case keyDown:
            case autoKey:
                if (e.modifiers & cmdKey) do_menu(MenuKey(e.message & charCodeMask));
                break;
            case updateEvt:
                if ((WindowPtr)e.message == win) {
                    BeginUpdate(win);
                    draw_all();
                    DrawControls(win);
                    EndUpdate(win);
                }
                break;
            case activateEvt:
                if ((WindowPtr)e.message == win) {
                    short h = (e.modifiers & activeFlag) ? 0 : 255;
                    HiliteControl(btn_prev, h);
                    HiliteControl(btn_play, h);
                    HiliteControl(btn_next, h);
                }
                break;
            }
        }
        if (TickCount() >= next_poll && bar_fill >= 0) { /* after the first update */
            Boolean was_up = host_up;
            unsigned char seq = now.seq;
            unsigned long secs;
            next_poll = TickCount() + 30;
            host_up = mb_host_seen();
            if (host_up && !was_up) sync_clock();
            SetPort(win);
            poll_now();
            if (now.seq != seq || host_up != was_up) draw_track();
            if (want_art_seq != shown_art_seq) draw_art();
            draw_play_title();
            draw_progress(false);
            if (poll_weather()) draw_weather();
            GetDateTime(&secs);
            if (secs / 60 != last_secs / 60) draw_clock();
            font(12);
        }
    }
    return 0;
}
