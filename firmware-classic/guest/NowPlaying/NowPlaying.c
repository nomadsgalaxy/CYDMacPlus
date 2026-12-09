/* Now Playing: a classic Mac application for Tiny Mac Classic.
 *
 * Runs inside the emulated Mac Plus (System 3.2 and up, 128K is enough) and
 * reads what's playing on the real Mac, the weather and the time through the
 * ESP32 mailbox at 0xF00000. The buttons send play/pause, next and previous
 * back to the real Mac. Built with Retro68; see ../build.sh.
 *
 * The look is the first Tiny Mac's (firmware/, the LVGL app): a Now Playing
 * window with the art, the track and three buttons, a weather window named
 * after the town, the time in the menu bar and a Trash on the desktop.
 */
#include <Multiverse.h> /* Retro68's single Toolbox header */

#include "mailbox.h"

#define GENEVA 3 /* font family number */

enum { APPLE_MENU = 128, FILE_MENU = 129, EDIT_MENU = 130, TOUCH_MENU = 131 };
enum { TOUCH_CALIBRATE = 1, TOUCH_TRACKPAD = 3, TOUCH_OFFSET = 4, TOUCH_NETWORK = 6 };
#define POINTER_OFFSET 14 /* px above the finger */

static WindowPtr win, wx_win;
static Boolean quit;
static void update_touch_menu(void);
static void network_alert(void);

static struct {
    unsigned char seq, playing;
    unsigned short pos, dur;
    Str63 title, artist, album;
} now;
static struct {
    unsigned char seq, valid, day, code, ndays;
    short temp, hi, lo;
    Str63 place;
    struct {
        unsigned char code;
        short hi, lo;
    } days[3];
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
    short off = 10, i, len;
    unsigned char old = wx.seq;
    if (mb_call(MB_GET_WEATHER, 0, 0) != 0) return false;
    len = MB_BASE[1];
    wx.seq = mb_byte(0);
    wx.valid = mb_byte(1);
    wx.day = mb_byte(2);
    wx.code = mb_byte(3);
    wx.temp = (short)mb_word(4);
    wx.hi = (short)mb_word(6);
    wx.lo = (short)mb_word(8);
    read_pstr(wx.place, 47, &off);
    /* The forecast came in 0.1.15; older firmware ends the reply at the place. */
    wx.ndays = off < len ? mb_byte(off++) : 0;
    if (wx.ndays > 3) wx.ndays = 3;
    for (i = 0; i < wx.ndays; i++, off += 5) {
        wx.days[i].code = mb_byte(off);
        wx.days[i].hi = (short)mb_word(off + 1);
        wx.days[i].lo = (short)mb_word(off + 3);
    }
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

/* Two layouts. The native 320x240 build uses the first Tiny Mac's numbers as
 * they were. The stock 512x342 Mac is squeezed onto the panel 0.625 across
 * and 0.70 down, so its numbers are those times 1.6 and 1.425: that's why the
 * art and the icons are wider than they are tall here, and look square on the
 * glass. Window rects are global content rects; the rest is window-local. */
typedef struct {
    Rect np, wxr;              /* the two windows */
    Rect art;                  /* the frame around the art */
    short tx, tr;              /* the text column */
    short title1, title2, artist_y, album_y;
    short bar_top, bar_bot, times_y;
    short btn_top, btn_bot, btn_w, glyph; /* glyph: height of the button symbols */
    short f_title, f_meta, f_temp, f_small; /* Geneva sizes; f_title is bold */
    short pen;                 /* 2 on the squeezed screen, so lines survive */
    Rect icon;                 /* the big weather icon */
    short temp_x, temp_y, cond_y, hilo_y;
    short fc_x, fc_w, fc_day_y, fc_icon_top, fc_icon_w, fc_icon_h, fc_temp_y;
    Rect trash;
    short trash_label_y;
    short dot_w, dot_h;        /* one placeholder pixel, in 20ths: 2x2 on the glass */
} Layout;

static const Layout BIG = {
    {46, 11, 240, 501}, {276, 11, 338, 401},
    {9, 11, 183, 206},
    222, 475,
    26, 51, 75, 97,
    113, 125, 142,
    152, 182, 74, 13,
    20, 14, 24, 12,
    2,
    {11, 8, 51, 53},
    62, 42, 26, 46,
    218, 57, 14, 18, 30, 25, 57,
    {266, 438, 300, 470},
    316,
    64, 57,
};
static const Layout SMALL = {
    {44, 7, 180, 313}, {205, 7, 236, 247},
    {6, 7, 128, 129},
    139, 297,
    18, 35, 52, 66,
    79, 88, 99,
    107, 128, 46, 9,
    12, 12, 18, 9,
    1,
    {6, 4, 24, 24},
    30, 22, 13, 26,
    132, 36, 9, 10, 18, 14, 29,
    {190, 274, 214, 294},
    224,
    40, 40,
};
static const Layout *L;

static void font(short size)
{
    /* Chicago (the system font) only comes in 12; everything else is Geneva. */
    TextFont(size == 0 ? systemFont : GENEVA);
    TextSize(size == 0 ? 12 : size);
    TextFace(0);
}

/* ---------------------------------------------------------------- drawing
 *
 * Only what changed gets drawn: the play/pause symbol only when the state
 * flips, the progress bar only by the slice that moved, the times once a
 * second, the clock once a minute. */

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

/* Up to two lines, broken at a space; the second ends in an ellipsis if it
 * still doesn't fit. */
static void draw_wrap(const unsigned char *s, short x, short y1, short y2, short w)
{
    Str255 rest;
    short n = s[0], cut;
    if (StringWidth(s) <= w) {
        MoveTo(x, y1);
        DrawString(s);
        return;
    }
    while (n > 1 && TextWidth((Ptr)s, 1, n) > w) n--;
    for (cut = n; cut > 1 && s[cut + 1] != ' '; cut--) {
    }
    if (cut > 1) n = cut; /* else one long word: break it where it fills the line */
    MoveTo(x, y1);
    DrawText((Ptr)s, 1, n);
    while (n < s[0] && s[n + 1] == ' ') n++;
    rest[0] = s[0] - n;
    BlockMove(s + 1 + n, rest + 1, rest[0]);
    draw_fit(rest, x, y2, w);
}

static void mmss(unsigned short secs, unsigned char *out, Boolean minus)
{
    Str15 m;
    NumToString(secs / 60, m);
    out[0] = 0;
    if (minus) out[++out[0]] = '-';
    BlockMove(m + 1, out + 1 + out[0], m[0]);
    out[0] += m[0];
    out[++out[0]] = ':';
    out[++out[0]] = '0' + (secs % 60) / 10;
    out[++out[0]] = '0' + secs % 10;
}

static const unsigned char *wmo_text(unsigned char c)
{
    if (c == 0) return wx.day ? "\pSunny" : "\pClear";
    if (c == 1) return "\pMostly clear";
    if (c == 2) return "\pPartly cloudy";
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

/* ---------------------------------------------------------------- pictures
 *
 * Drawn with QuickDraw into any rect, so one set serves the big icon, the
 * forecast and both screen sizes. Pixel-exact 1-bit, like the System's own. */

static short lerp(short a, short b, short num, short den) { return a + (long)(b - a) * num / den; }

static void sub_rect(const Rect *r, short l, short t, short rr, short b, Rect *out)
{   /* a part of r, in 16ths */
    SetRect(out, lerp(r->left, r->right, l, 16), lerp(r->top, r->bottom, t, 16), lerp(r->left, r->right, rr, 16),
            lerp(r->top, r->bottom, b, 16));
}

static void sun(const Rect *r, Boolean rays)
{
    Rect d;
    short i, cx = (r->left + r->right) / 2, cy = (r->top + r->bottom) / 2;
    static const signed char dx[8] = {0, 5, 7, 5, 0, -5, -7, -5}, dy[8] = {-7, -5, 0, 5, 7, 5, 0, -5};
    sub_rect(r, 4, 4, 12, 12, &d);
    if (!rays) sub_rect(r, 2, 2, 14, 14, &d);
    PaintOval(&d);
    if (!rays) return;
    for (i = 0; i < 8; i++) { /* from 0.6 to 0.95 of the way out */
        short w = r->right - r->left, h = r->bottom - r->top;
        MoveTo(cx + (long)dx[i] * w * 6 / 140, cy + (long)dy[i] * h * 6 / 140);
        LineTo(cx + (long)dx[i] * w * 9 / 140 - (dx[i] > 0 ? L->pen - 1 : 0),
               cy + (long)dy[i] * h * 9 / 140 - (dy[i] > 0 ? L->pen - 1 : 0));
    }
}

static void moon(const Rect *r)
{
    Rect d;
    sub_rect(r, 2, 2, 14, 14, &d);
    PaintOval(&d);
    OffsetRect(&d, (r->right - r->left) / 4, -(r->bottom - r->top) / 6);
    EraseOval(&d);
}

/* A cloud filling r: three puffs on a flat base, white inside. */
static void cloud(const Rect *r)
{
    RgnHandle rgn = NewRgn(), part = NewRgn();
    Rect p;
    short i;
    static const unsigned char puff[3][4] = {{0, 6, 8, 16}, {3, 0, 12, 12}, {8, 4, 16, 16}};
    for (i = 0; i < 3; i++) {
        sub_rect(r, puff[i][0], puff[i][1], puff[i][2], puff[i][3], &p);
        OpenRgn();
        FrameOval(&p);
        CloseRgn(part);
        UnionRgn(rgn, part, rgn);
    }
    sub_rect(r, 3, 10, 13, 16, &p);
    RectRgn(part, &p);
    UnionRgn(rgn, part, rgn);
    EraseRgn(rgn);
    FrameRgn(rgn);
    DisposeRgn(part);
    DisposeRgn(rgn);
}

/* 0 sun, 1 moon, 2 cloud, 3 rain, 4 snow, 5 storm, 6 fog, 7 sun and cloud, 8 moon and cloud (WMO codes) */
static short wx_kind(unsigned char code, Boolean day)
{
    if (code == 0) return day ? 0 : 1;
    if (code <= 2) return day ? 7 : 8;
    if (code == 3) return 2;
    if (code == 45 || code == 48) return 6;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return 4;
    if (code >= 95) return 5;
    return 3;
}

static void draw_icon(const Rect *r, short kind)
{
    Rect c, s;
    short i, w = r->right - r->left, h = r->bottom - r->top;
    PenSize(L->pen, L->pen);
    EraseRect(r);
    switch (kind) {
    case 0: sun(r, true); break;
    case 1: moon(r); break;
    case 2: sub_rect(r, 0, 2, 16, 14, &c); cloud(&c); break;
    case 7:
    case 8:
        sub_rect(r, 0, 0, 11, 11, &s);
        if (kind == 7) sun(&s, true);
        else moon(&s);
        sub_rect(r, 3, 6, 16, 16, &c);
        cloud(&c);
        break;
    case 6:
        for (i = 0; i < 4; i++) {
            MoveTo(r->left + (i & 1 ? w / 6 : 0), r->top + h * (3 + 3 * i) / 16);
            LineTo(r->right - 1 - (i & 1 ? 0 : w / 6), r->top + h * (3 + 3 * i) / 16);
        }
        break;
    default: /* a cloud with something under it */
        sub_rect(r, 0, 0, 16, 10, &c);
        cloud(&c);
        for (i = 0; i < 3; i++) {
            short x = r->left + w * (3 + 5 * i) / 16, y = r->top + h * 11 / 16;
            if (kind == 3) { /* rain */
                MoveTo(x + w / 16, y);
                LineTo(x - w / 16, r->bottom - L->pen);
            } else if (kind == 4) { /* snow: little crosses */
                MoveTo(x - w / 16, y + h / 8);
                LineTo(x + w / 16, y + h / 8);
                MoveTo(x, y + h / 32);
                LineTo(x, y + h * 7 / 32);
            }
        }
        if (kind == 5) { /* lightning */
            PolyHandle bolt = OpenPoly();
            MoveTo(lerp(r->left, r->right, 9, 16), lerp(r->top, r->bottom, 9, 16));
            LineTo(lerp(r->left, r->right, 5, 16), lerp(r->top, r->bottom, 13, 16));
            LineTo(lerp(r->left, r->right, 8, 16), lerp(r->top, r->bottom, 13, 16));
            LineTo(lerp(r->left, r->right, 6, 16), r->bottom);
            LineTo(lerp(r->left, r->right, 11, 16), lerp(r->top, r->bottom, 11, 16));
            LineTo(lerp(r->left, r->right, 8, 16), lerp(r->top, r->bottom, 11, 16));
            LineTo(lerp(r->left, r->right, 10, 16), lerp(r->top, r->bottom, 9, 16));
            ClosePoly();
            PaintPoly(bolt);
            KillPoly(bolt);
        }
        break;
    }
    PenNormal();
}

/* The Trash, on the desktop, as on the first Tiny Mac. Only the desktop's
 * part of the screen is touched, and only while our windows are in front. */
static void draw_trash(void)
{
    GrafPtr old, wm;
    RgnHandle clip;
    Rect r = L->trash, b;
    short w = r.right - r.left, h = r.bottom - r.top, i, x;
    WindowPtr f = FrontWindow();
    if (f != win && f != wx_win) return;
    GetPort(&old);
    GetWMgrPort(&wm);
    SetPort(wm);
    clip = NewRgn();
    GetClip(clip);
    SetRect(&b, r.left - 10, r.top, r.right + 10, L->trash_label_y + 4);
    ClipRect(&b);
    PenSize(L->pen, L->pen);
    SetRect(&b, r.left + w * 3 / 8, r.top, r.right - w * 3 / 8, r.top + h / 6); /* handle */
    EraseRect(&b);
    FrameRect(&b);
    SetRect(&b, r.left, r.top + h / 8, r.right, r.top + h / 4); /* lid */
    EraseRect(&b);
    FrameRect(&b);
    SetRect(&b, r.left + w / 16, r.top + h / 4 - L->pen, r.right - w / 16, r.bottom); /* can */
    EraseRect(&b);
    FrameRect(&b);
    for (i = 1; i <= 3; i++) {
        x = r.left + w * i / 4 - L->pen / 2;
        MoveTo(x, r.top + h * 3 / 8);
        LineTo(x, r.bottom - h / 8);
    }
    PenNormal();
    font(L->f_small);
    x = (r.left + r.right) / 2 - StringWidth("\pTrash") / 2;
    SetRect(&b, x - 2, L->trash_label_y - L->f_small + 2, x + StringWidth("\pTrash") + 2, L->trash_label_y + 3);
    EraseRect(&b);
    MoveTo(x, L->trash_label_y);
    DrawString("\pTrash");
    SetClip(clip);
    DisposeRgn(clip);
    SetPort(old);
}

/* ---------------------------------------------------------------- Now Playing window */

static void art_rect(Rect *r)
{
    *r = L->art;
    InsetRect(r, 1, 1);
}

/* For when there's no art: a record, one char per pixel, drawn at 2x2 panel
 * pixels and centred in the frame. */
static const char *const RECORD[] = {
    "............#######............",
    ".........#############.........",
    ".......#################.......",
    "......######.############......",
    ".....#####..##############.....",
    "....####..#################....",
    "...####.####################...",
    "..####.####..################..",
    "..###.###..##################..",
    ".####.##.#####################.",
    ".###.###.####.....############.",
    ".###.##.####.......###########.",
    "###.###.###.........###########",
    "##########...........##########",
    "##########.....#.....##########",
    "##########....###....##########",
    "##########.....#.....##########",
    "##########...........##########",
    "###########.........###.###.###",
    ".###########.......####.##.###.",
    ".############.....####.###.###.",
    ".#####################.##.####.",
    "..##################..###.###..",
    "..################..####.####..",
    "...####################.####...",
    "....#################..####....",
    ".....##############..#####.....",
    "......############.######......",
    ".......#################.......",
    ".........#############.........",
    "............#######............",
};
#define RECORD_W 31
#define RECORD_H 31

static void draw_placeholder(void)
{
    Rect r, d;
    short x, y, w = RECORD_W * L->dot_w / 20, h = RECORD_H * L->dot_h / 20, x0, y0;
    art_rect(&r);
    InsetRect(&r, L->pen - 1, L->pen - 1); /* keep the whole frame, as draw_art does */
    EraseRect(&r);
    x0 = (r.left + r.right - w) / 2;
    y0 = (r.top + r.bottom - h) / 2;
    for (y = 0; y < RECORD_H; y++)
        for (x = 0; x < RECORD_W; x++)
            if (RECORD[y][x] == '#') {
                SetRect(&d, x0 + lerp(0, w, x, RECORD_W), y0 + lerp(0, h, y, RECORD_H), x0 + lerp(0, w, x + 1, RECORD_W),
                        y0 + lerp(0, h, y + 1, RECORD_H));
                PaintRect(&d);
            }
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
    PenSize(L->pen, L->pen);
    FrameRect(&L->art);
    PenNormal();
    if (!want_art_seq) {
        draw_placeholder();
        return;
    }
    fetch_art();
    if (!art_size || art_rowbytes * 8 < art_size) {
        draw_placeholder();
        return;
    }
    bm.baseAddr = (Ptr)art_bits;
    bm.rowBytes = art_rowbytes;
    SetRect(&bm.bounds, 0, 0, art_size, art_size);
    art_rect(&r);
    InsetRect(&r, L->pen - 1, L->pen - 1);
    /* Stretched to the frame: on the squeezed screen that's 1.5 x 1.34 here,
     * which the panel takes back down, so the art ends up about 1:1. */
    CopyBits(&bm, &win->portBits, &bm.bounds, &r, srcCopy, 0);
}

static void draw_progress(Boolean all)
{
    Rect r;
    short fill;
    Str15 a, b;
    SetRect(&r, L->tx, L->bar_top, L->tr, L->bar_bot);
    if (all) {
        EraseRect(&r);
        PenSize(L->pen, L->pen);
        FrameRect(&r);
        PenNormal();
        bar_fill = r.left + L->pen;
    }
    InsetRect(&r, L->pen, L->pen);
    fill = r.left;
    if (now.dur && now.title[0]) fill += (long)(r.right - r.left) * (now.pos > now.dur ? now.dur : now.pos) / now.dur;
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
    font(0);
    SetRect(&r, L->tx, L->bar_bot + 1, L->tr, L->times_y + 4);
    EraseRect(&r);
    if (now.title[0] && host_up) {
        mmss(now.pos, a, false);
        mmss(now.dur > now.pos ? now.dur - now.pos : 0, b, true);
        MoveTo(L->tx, L->times_y);
        DrawString(a);
        MoveTo(L->tr - StringWidth(b), L->times_y);
        DrawString(b);
    }
}

/* The three buttons: rounded, like the System's, with a symbol instead of
 * a word. The middle one has the default ring. */
enum { BTN_PREV, BTN_PLAY, BTN_NEXT };

static void btn_rect(short i, Rect *r)
{
    short x = i == BTN_PREV ? L->tx : i == BTN_NEXT ? L->tr - L->btn_w : (L->tx + L->tr - L->btn_w) / 2;
    SetRect(r, x, L->btn_top, x + L->btn_w, L->btn_bot);
}

/* A right-pointing triangle, h tall, its left edge at x, centred on y. */
static void triangle(short x, short y, short h, Boolean left)
{
    PolyHandle p = OpenPoly();
    short w = h * 9 / 10;
    if (L == &BIG) w = w * 3 / 2; /* squeezed screen: wider to look the same */
    MoveTo(left ? x + w : x, y - h / 2);
    LineTo(left ? x : x + w, y);
    LineTo(left ? x + w : x, y - h / 2 + h);
    ClosePoly();
    PaintPoly(p);
    KillPoly(p);
}

static void draw_button(short i, Boolean pressed)
{
    Rect r, g;
    short cx, cy, h = L->glyph, tw = h * 9 / 10 * (L == &BIG ? 3 : 2) / 2, bar = L->pen + 1;
    btn_rect(i, &r);
    cx = (r.left + r.right) / 2;
    cy = (r.top + r.bottom) / 2;
    EraseRoundRect(&r, 14, 12);
    PenSize(L->pen, L->pen);
    FrameRoundRect(&r, 14, 12);
    if (i == BTN_PLAY) {
        g = r;
        InsetRect(&g, -2 * L->pen - 1, -2 * L->pen - 1);
        PenSize(L->pen + 1, L->pen + 1);
        FrameRoundRect(&g, 20, 18);
    }
    PenNormal();
    if (i == BTN_PREV) {
        SetRect(&g, cx - tw - bar, cy - h / 2, cx - tw, cy - h / 2 + h);
        PaintRect(&g);
        triangle(cx - tw, cy, h, true);
        triangle(cx, cy, h, true);
    } else if (i == BTN_NEXT) {
        triangle(cx - tw, cy, h, false);
        triangle(cx, cy, h, false);
        SetRect(&g, cx + tw, cy - h / 2, cx + tw + bar, cy - h / 2 + h);
        PaintRect(&g);
    } else if (now.playing) {
        SetRect(&g, cx - tw / 2 - 1, cy - h / 2, cx - tw / 6, cy - h / 2 + h);
        PaintRect(&g);
        OffsetRect(&g, tw / 2 + tw / 6 + 1, 0);
        PaintRect(&g);
    } else {
        triangle(cx - tw / 2, cy, h, false);
    }
    if (pressed) {
        InsetRect(&r, L->pen, L->pen);
        InvertRoundRect(&r, 12, 10);
    }
}

static void draw_play_title(void)
{
    if (shown_playing == now.playing) return;
    shown_playing = now.playing;
    draw_button(BTN_PLAY, false);
}

/* Press, slide off to change your mind, let go: the Control Manager's way. */
static void track_button(short i)
{
    Rect r;
    Point p;
    Boolean in = true, was = true;
    btn_rect(i, &r);
    while (StillDown()) {
        GetMouse(&p);
        in = PtInRect(p, &r);
        if (in != was) draw_button(i, in);
        was = in;
    }
    GetMouse(&p);
    in = PtInRect(p, &r);
    draw_button(i, false);
    if (!in) return;
    if (i == BTN_PREV) send_cmd(MB_CMD_PREV);
    else if (i == BTN_NEXT) send_cmd(MB_CMD_NEXT);
    else {
        send_cmd(MB_CMD_PLAYPAUSE);
        if (now.title[0]) { /* flip now so it feels instant; the host confirms within a second */
            now.playing = !now.playing;
            draw_play_title();
        }
    }
}

/* The menu bar clock, right-aligned: "Tue Dec 8  2:48 PM". */
static void draw_clock(void)
{
    static const char days[] = "SunMonTueWedThuFriSat", months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    GrafPtr old, wm;
    Rect r;
    Str63 t;
    Str15 n;
    DateTimeRec d;
    RgnHandle clip;
    unsigned long secs;
    GetDateTime(&secs);
    last_secs = secs;
    GetPort(&old);
    GetWMgrPort(&wm);
    SetPort(wm);
    clip = NewRgn();
    GetClip(clip); /* the desktop's: it leaves out the menu bar */
    ClipRect(&qd.screenBits.bounds);
    font(0);
    r = qd.screenBits.bounds;
    SetRect(&r, r.right - 190, 1, r.right, 19);
    EraseRect(&r);
    if (secs >= 3029529600UL) { /* from 2000 on: somebody has set the clock */
        SecondsToDate(secs, &d);
        t[0] = 0;
        BlockMove(days + 3 * (d.dayOfWeek - 1), t + 1, 3);
        t[4] = ' ';
        BlockMove(months + 3 * (d.month - 1), t + 5, 3);
        t[8] = ' ';
        t[0] = 8;
        NumToString(d.day, n);
        BlockMove(n + 1, t + 1 + t[0], n[0]);
        t[0] += n[0];
        t[++t[0]] = ' ';
        t[++t[0]] = ' ';
        IUTimeString(secs, false, n);
        BlockMove(n + 1, t + 1 + t[0], n[0]);
        t[0] += n[0];
        MoveTo(r.right - 12 - StringWidth(t), 14);
        DrawString(t);
    }
    SetClip(clip);
    DisposeRgn(clip);
    SetPort(old);
}

static void draw_track(void)
{
    Rect r;
    short tw = L->tr - L->tx;
    SetRect(&r, L->tx, 0, L->tr + 4, L->bar_top - 1);
    EraseRect(&r);
    TextFont(GENEVA);
    TextSize(L->f_title);
    TextFace(bold);
    if (!host_up) {
        draw_wrap("\pWaiting for your Mac", L->tx, L->title1, L->title2, tw);
        font(L->f_small);
        draw_fit("\pOpen the Tiny Mac app on your computer.", L->tx, L->artist_y, tw);
        draw_fit("\pNo app yet? See tinymac.local", L->tx, L->album_y, tw);
    } else if (!now.title[0]) {
        draw_wrap("\pNothing playing", L->tx, L->title1, L->title2, tw);
    } else {
        draw_wrap(now.title, L->tx, L->title1, L->title2, tw);
        font(L->f_meta);
        draw_fit(now.artist, L->tx, L->artist_y, tw);
        draw_fit(now.album, L->tx, L->album_y, tw);
    }
    TextFace(0);
}

static void draw_np(void)
{
    short i;
    SetPort(win);
    draw_art();
    draw_track();
    draw_progress(true);
    for (i = 0; i < 3; i++) draw_button(i, false);
    shown_playing = now.playing;
}

/* ---------------------------------------------------------------- weather window */

static void draw_weather(void)
{
    Rect r;
    short x, i, cw, dow = 0;
    unsigned long secs;
    SetPort(wx_win);
    SetWTitle(wx_win, wx.valid && wx.place[0] ? wx.place : (unsigned char *)"\pWeather");
    EraseRect(&wx_win->portRect);
    if (!wx.valid) {
        font(L->f_small);
        MoveTo(L->icon.left, L->cond_y);
        DrawString("\pNo weather yet. Set your town at tinymac.local.");
        return;
    }
    draw_icon(&L->icon, wx_kind(wx.code, wx.day));
    TextFont(GENEVA);
    TextSize(L->f_temp);
    TextFace(bold);
    MoveTo(L->temp_x, L->temp_y);
    {   /* the font's degree sign sits too far off at this size: draw a ring */
        Str15 t;
        Point pen;
        short d = L->f_temp / 4;
        NumToString(wx.temp, t);
        DrawString(t);
        GetPen(&pen);
        SetRect(&r, pen.h + 2, L->temp_y - L->f_temp * 2 / 3, pen.h + 2 + d, L->temp_y - L->f_temp * 2 / 3 + d * 9 / 10);
        PenSize(L->pen, L->pen);
        FrameOval(&r);
        PenNormal();
        x = r.right + L->f_temp / 3;
    }
    font(L->f_small);
    TextFace(bold);
    draw_fit(wmo_text(wx.code), x, L->cond_y, (wx.ndays ? L->fc_x : wx_win->portRect.right) - x - 6);
    TextFace(0);
    MoveTo(x, L->hilo_y);
    DrawString("\pH ");
    draw_temp(wx.hi);
    DrawString("\p  L ");
    draw_temp(wx.lo);

    if (!wx.ndays) return;
    PenPat(&qd.gray); /* a dotted divider */
    MoveTo(L->fc_x - 4, 4);
    LineTo(L->fc_x - 4, wx_win->portRect.bottom - 5);
    PenNormal();
    GetDateTime(&secs);
    if (secs >= 3029529600UL) {
        DateTimeRec d;
        SecondsToDate(secs, &d);
        dow = d.dayOfWeek; /* 1 = Sunday */
    }
    for (i = 0; i < wx.ndays; i++) {
        static const char days[] = "SunMonTueWedThuFriSat";
        Str15 s;
        short cx = L->fc_x + L->fc_w * i + L->fc_w / 2;
        font(L->f_small);
        if (dow) {
            TextFace(bold);
            cw = TextWidth((Ptr)days, 3 * ((dow + i) % 7), 3);
            MoveTo(cx - cw / 2, L->fc_day_y);
            DrawText((Ptr)days, 3 * ((dow + i) % 7), 3);
            TextFace(0);
        }
        SetRect(&r, cx - L->fc_icon_w / 2, L->fc_icon_top, cx - L->fc_icon_w / 2 + L->fc_icon_w,
                L->fc_icon_top + L->fc_icon_h);
        draw_icon(&r, wx_kind(wx.days[i].code, true));
        NumToString(wx.days[i].hi, s);
        cw = StringWidth(s) + CharWidth(0xA1) + CharWidth('/');
        NumToString(wx.days[i].lo, s);
        cw += StringWidth(s) + CharWidth(0xA1);
        MoveTo(cx - cw / 2, L->fc_temp_y);
        draw_temp(wx.days[i].hi);
        DrawChar('/');
        draw_temp(wx.days[i].lo);
    }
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
    } else if (menu == EDIT_MENU) {
        SystemEdit(item - 1); /* for desk accessories */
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
    draw_clock();
}

static void do_mouse(EventRecord *e)
{
    WindowPtr w;
    Point p;
    short i;
    Rect r;
    switch (FindWindow(e->where, &w)) {
    case inMenuBar: do_menu(MenuSelect(e->where)); break;
    case inSysWindow: SystemClick(e, w); break;
    case inGoAway:
        if (w == win && TrackGoAway(w, e->where)) quit = true;
        break;
    case inDrag:
    case inContent:
        /* The two windows stay put, the way the first Tiny Mac had them. */
        if (w != win && w != wx_win) break;
        if (FrontWindow() != win && FrontWindow() != wx_win) {
            SelectWindow(win);
            break;
        }
        if (w != win) break;
        SetPort(win);
        p = e->where;
        GlobalToLocal(&p);
        for (i = 0; i < 3; i++) {
            btn_rect(i, &r);
            if (PtInRect(p, &r)) {
                draw_button(i, true);
                track_button(i);
            }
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
    m = NewMenu(EDIT_MENU, "\pEdit");
    AppendMenu(m, "\pUndo/Z;(-;Cut/X;Copy/C;Paste/V;Clear");
    InsertMenu(m, 0);
    if (mb_present()) {
        m = NewMenu(TOUCH_MENU, "\pTouch");
        AppendMenu(m, "\pCalibrate Touch\311;(-;Trackpad Mode;Pointer Above Finger;(-;Network\311");
        InsertMenu(m, 0);
        update_touch_menu();
    }
    DrawMenuBar();
    draw_clock();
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

    /* Weather first, so Now Playing is in front; both keep a striped title bar. */
    r = qd.screenBits.bounds;
    L = r.right - r.left >= 512 ? &BIG : &SMALL;
    wx_win = NewWindow(0, &L->wxr, "\pWeather", true, noGrowDocProc, (WindowPtr)-1, false, 0);
    win = NewWindow(0, &L->np, "\pNow Playing", true, noGrowDocProc, (WindowPtr)-1, true, 0);
    HiliteWindow(wx_win, true);
    SetPort(win);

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
                    draw_np();
                    EndUpdate(win);
                } else if ((WindowPtr)e.message == wx_win) {
                    BeginUpdate(wx_win);
                    poll_weather();
                    draw_weather();
                    EndUpdate(wx_win);
                }
                draw_trash();
                break;
            case activateEvt:
                if ((WindowPtr)e.message == win) HiliteWindow(wx_win, (e.modifiers & activeFlag) != 0);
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
            draw_progress(host_up != was_up);
            if (poll_weather()) draw_weather();
            SetPort(win);
            GetDateTime(&secs);
            if (secs / 60 != last_secs / 60) draw_clock();
            draw_trash();
            font(0);
        }
    }
    return 0;
}
