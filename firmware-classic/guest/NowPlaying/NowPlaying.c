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

enum { APPLE_MENU = 128, FILE_MENU = 129 };

static WindowPtr win;
static ControlHandle btn_prev, btn_play, btn_next;
static Boolean quit;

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
}

static void send_cmd(unsigned char c) { mb_call(MB_HOST_CMD, 1, &c); }

/* ---------------------------------------------------------------- drawing */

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

#define W 296
static const Rect progress_r = {66, 10, 74, W - 10};

static void draw_progress(void)
{
    Rect r = progress_r, fill;
    Str15 a, b;
    FrameRect(&r);
    InsetRect(&r, 1, 1);
    fill = r;
    if (now.dur) fill.right = r.left + (long)(r.right - r.left) * (now.pos > now.dur ? now.dur : now.pos) / now.dur;
    else fill.right = r.left;
    FillRect(&fill, &qd.black);
    r.left = fill.right;
    EraseRect(&r);

    SetRect(&r, 0, 76, W, 90);
    EraseRect(&r);
    TextFont(GENEVA);
    TextSize(9);
    if (now.title[0]) {
        mmss(now.pos, a);
        mmss(now.dur, b);
        MoveTo(10, 87);
        DrawString(a);
        MoveTo(W - 10 - StringWidth(b), 87);
        DrawString(b);
    }
}

static void draw_clock(void)
{
    Rect r;
    Str63 t;
    unsigned long secs;
    GetDateTime(&secs);
    last_secs = secs;
    SetRect(&r, 0, 176, W, 192);
    EraseRect(&r);
    TextFont(GENEVA);
    TextSize(9);
    IUDateString(secs, abbrevDate, t);
    MoveTo(10, 188);
    DrawString(t);
    IUTimeString(secs, false, t);
    MoveTo(W - 10 - StringWidth(t), 188);
    DrawString(t);
}

static void draw_all(void)
{
    Rect r;
    SetPort(win);
    SetRect(&r, 0, 0, W, 62);
    EraseRect(&r);

    TextFont(systemFont);
    TextSize(12);
    if (!host_up) {
        draw_fit("\pWaiting for your Mac", 10, 20, W - 20);
        TextFont(GENEVA);
        TextSize(9);
        draw_fit("\pOpen Tiny Mac on the Mac it's plugged into.", 10, 38, W - 20);
    } else if (!now.title[0]) {
        draw_fit("\pNothing playing", 10, 20, W - 20);
    } else {
        draw_fit(now.title, 10, 20, W - 20);
        TextFont(GENEVA);
        TextSize(10);
        draw_fit(now.artist, 10, 37, W - 20);
        TextSize(9);
        draw_fit(now.album, 10, 52, W - 20);
    }
    draw_progress();
    SetControlTitle(btn_play, now.playing ? "\pPause" : "\pPlay");

    MoveTo(10, 128);
    LineTo(W - 10, 128);
    SetRect(&r, 0, 130, W, 174);
    EraseRect(&r);
    if (wx.valid) {
        TextFont(systemFont);
        TextSize(12);
        draw_fit(wx.place, 10, 148, W - 20);
        TextFont(GENEVA);
        TextSize(10);
        MoveTo(10, 166);
        draw_temp(wx.temp);
        DrawString("\p  ");
        DrawString(wmo_text(wx.code));
        DrawString("\p   H ");
        draw_temp(wx.hi);
        DrawString("\p  L ");
        draw_temp(wx.lo);
    } else {
        TextFont(GENEVA);
        TextSize(10);
        MoveTo(10, 150);
        DrawString("\pNo weather yet");
    }
    draw_clock();
    TextFont(systemFont);
    TextSize(12);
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

static void setup_menus(void)
{
    MenuHandle m = NewMenu(APPLE_MENU, "\p\024"); /* the apple */
    AppendMenu(m, "\pAbout Now Playing\311;(-");
    AppendResMenu(m, 'DRVR');
    InsertMenu(m, 0);
    m = NewMenu(FILE_MENU, "\pFile");
    AppendMenu(m, "\pQuit/Q");
    InsertMenu(m, 0);
    DrawMenuBar();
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
    FlushEvents(everyEvent, 0);
    setup_menus();

    /* Fits the 320x240 Tiny Mac screen; centred on a 512x342 one. */
    r = qd.screenBits.bounds;
    OffsetRect(&r, -r.left, -r.top);
    SetRect(&r, (r.right - W) / 2, 40, (r.right - W) / 2 + W, 40 + 194);
    win = NewWindow(0, &r, "\pNow Playing", true, noGrowDocProc, (WindowPtr)-1, true, 0);
    SetPort(win);
    SetRect(&r, 40, 98, 100, 118);
    btn_prev = NewControl(win, &r, "\p\311 Prev", true, 0, 0, 1, pushButProc, 0);
    SetRect(&r, 118, 98, 178, 118);
    btn_play = NewControl(win, &r, "\pPlay", true, 0, 0, 1, pushButProc, 0);
    SetRect(&r, 196, 98, 256, 118);
    btn_next = NewControl(win, &r, "\pNext \311", true, 0, 0, 1, pushButProc, 0);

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
        if (TickCount() >= next_poll) {
            Boolean was_up = host_up, changed_text;
            unsigned char seq = now.seq, playing = now.playing;
            unsigned long secs;
            next_poll = TickCount() + 30;
            host_up = mb_host_seen();
            if (host_up && !was_up) sync_clock();
            changed_text = poll_now() && (now.seq != seq || now.playing != playing || !was_up);
            changed_text |= poll_weather();
            changed_text |= host_up != was_up;
            SetPort(win);
            if (changed_text) {
                draw_all();
                DrawControls(win);
            } else {
                draw_progress();
                GetDateTime(&secs);
                if (secs / 60 != last_secs / 60) draw_clock();
            }
        }
    }
    return 0;
}
