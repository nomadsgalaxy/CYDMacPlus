// Tiny Mac: screens, state and the Mac protocol. Plain LVGL, no hardware.
//
// Protocol: one JSON object per line, both directions (docs/protocol.md).
#include "app.h"
#include "art.h"
#include "icons.h"
#include <ArduinoJson.h>
#include <lvgl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static const uint32_t BOOT_ICON_MS = 2400;     // grey screen with the smiling computer
static const uint32_t WELCOME_MS = 2200;       // "Welcome to Tiny Mac." box
static const uint32_t LINK_TIMEOUT_MS = 15000; // no line from the Mac for this long = disconnected
static const uint32_t SAVER_AFTER_MS = 120000; // nothing playing and no touch for 2 minutes

static Settings S;

enum Mode { MODE_BOOT, MODE_WELCOME, MODE_MAIN, MODE_SAVER };
static Mode mode = MODE_BOOT;
static uint32_t mode_ms = 0;

static struct {
    char title[128], artist[96], album[96], art_id[48];
    float pos = 0, dur = 0;
    bool playing = false;
    uint32_t at_ms = 0;
} trk;
static char loaded_art_id[48] = "";
static char asked_art_id[48] = "";
static uint32_t asked_art_ms = 0;

static uint32_t last_rx_ms = 0;
static bool ever_rx = false;
static uint32_t last_play_ms = 0;
static uint32_t swallow_click_until = 0;

static int64_t clock_epoch = 0;   // unix seconds when time_rx_ms was taken
static int32_t clock_offset = 0;  // seconds east of UTC
static uint32_t clock_rx_ms = 0;
static bool have_time = false;

static struct {
    char place[48] = "";
    int temp = 0, hi = 0, lo = 0, code = -1;
    bool day = true;
    char unit = 'F';
} wx;

// ---- objects ----
static const lv_image_dsc_t *img_desktop, *img_stripes, *img_apple, *img_prev, *img_next,
    *img_play, *img_pause, *img_note, *img_trash, *img_wx[7], *img_asleep;
static lv_obj_t *scr_main, *scr_saver, *scr_boot;
static lv_obj_t *lbl_clock, *lbl_title, *lbl_artist, *lbl_album, *lbl_elapsed, *lbl_remain;
static lv_obj_t *bar_fill, *art_img, *note_img, *play_icon, *np_window;
static lv_obj_t *wx_title, *wx_icon, *wx_temp, *wx_desc, *wx_hilo;
static lv_obj_t *about_box, *about_text;
static lv_obj_t *saver_group, *saver_time, *saver_date, *saver_z[3];
static lv_obj_t *welcome_fill;
static int saver_dx = 1, saver_dy = 1;
static const int BAR_W = 156;

static lv_color_t BLACK, WHITE;

// ---------------------------------------------------------------------------
// helpers

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, lv_color_t bg, int border = 0)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, bg, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    if (border) {
        lv_obj_set_style_border_color(o, BLACK, 0);
        lv_obj_set_style_border_width(o, border, 0);
    }
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, int x, int y, int w, const char *text,
                       lv_color_t color)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, color, 0);
    lv_obj_set_pos(l, x, y);
    if (w > 0) {
        lv_obj_set_width(l, w);
        lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
        lv_obj_set_height(l, lv_font_get_line_height(font));
    }
    lv_label_set_text(l, text);
    return l;
}

static lv_obj_t *image(lv_obj_t *parent, const lv_image_dsc_t *src, int x, int y)
{
    lv_obj_t *i = lv_image_create(parent);
    lv_image_set_src(i, src);
    lv_obj_set_pos(i, x, y);
    return i;
}

static void set_text_if_changed(lv_obj_t *l, const char *text)
{
    if (strcmp(lv_label_get_text(l), text) != 0) lv_label_set_text(l, text);
}

static void desktop_bg(lv_obj_t *scr)
{
    lv_obj_remove_style_all(scr);
    lv_obj_set_style_bg_color(scr, WHITE, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_image_src(scr, img_desktop, 0);
    lv_obj_set_style_bg_image_tiled(scr, true, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
}

// A System 7 document window: 1px frame, 1px drop shadow, striped title bar
// with a close box and a centered title. Children go below y = 19.
static lv_obj_t *window(lv_obj_t *parent, int x, int y, int w, int h, const char *title, lv_obj_t **title_out)
{
    box(parent, x + 1, y + 1, w, h, BLACK);  // shadow
    lv_obj_t *win = box(parent, x, y, w, h, WHITE, 1);
    const int iw = w - 2;
    box(win, 0, 18, iw, 1, BLACK);
    lv_obj_t *stripes = box(win, 1, 3, iw - 2, 11, WHITE);
    lv_obj_set_style_bg_image_src(stripes, img_stripes, 0);
    lv_obj_set_style_bg_image_tiled(stripes, true, 0);
    box(win, 7, 2, 15, 13, WHITE);
    box(win, 8, 3, 13, 11, WHITE, 1);
    lv_obj_t *t = label(win, &chicago_16, 0, 0, 0, title, BLACK);
    lv_obj_set_style_bg_color(t, WHITE, 0);
    lv_obj_set_style_bg_opa(t, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(t, 6, 0);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 0);
    if (title_out) *title_out = t;
    return win;
}

static lv_obj_t *push_button(lv_obj_t *parent, int x, int y, int w, int h, const lv_image_dsc_t *icon,
                             lv_obj_t **icon_out, bool is_default)
{
    lv_obj_t *b = box(parent, x, y, w, h, WHITE, 1);
    lv_obj_set_style_radius(b, 6, 0);
    lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
    // Pressed: invert, like the real thing.
    lv_obj_set_style_bg_color(b, BLACK, LV_STATE_PRESSED);
    lv_obj_set_style_image_recolor(b, WHITE, LV_STATE_PRESSED);
    lv_obj_set_style_image_recolor_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    if (is_default) {
        lv_obj_set_style_outline_color(b, BLACK, 0);
        lv_obj_set_style_outline_width(b, 2, 0);
        lv_obj_set_style_outline_pad(b, 1, 0);
    }
    lv_obj_t *i = image(b, icon, 0, 0);
    lv_obj_align(i, LV_ALIGN_CENTER, 0, 0);
    lv_obj_add_flag(i, LV_OBJ_FLAG_EVENT_BUBBLE);
    if (icon_out) *icon_out = i;
    return b;
}

static int64_t local_now()
{
    return clock_epoch + clock_offset + (int64_t)((plat_millis() - clock_rx_ms) / 1000);
}

static void local_tm(struct tm *out)
{
    time_t t = (time_t)local_now();
    gmtime_r(&t, out);
}

static void fmt_time(char *buf, size_t n, const struct tm &tm)
{
    int h = tm.tm_hour % 12;
    snprintf(buf, n, "%d:%02d %s", h ? h : 12, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
}

static void fmt_mmss(char *buf, size_t n, float secs, bool minus)
{
    if (secs < 0) secs = 0;
    int s = (int)secs;
    snprintf(buf, n, "%s%d:%02d", minus ? "-" : "", s / 60, s % 60);
}

static const char *DAYS[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
static const char *MONTHS[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                               "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};

// ---------------------------------------------------------------------------
// commands to the Mac

static void send_cmd(const char *cmd)
{
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"type\":\"cmd\",\"cmd\":\"%s\"}", cmd);
    plat_send_line(buf);
}

static void update_track_ui();

static void do_playpause()
{
    send_cmd("playpause");
    if (trk.title[0]) {  // flip right away so the button feels instant; the Mac confirms within a second
        trk.pos = trk.pos + (trk.playing ? (plat_millis() - trk.at_ms) / 1000.0f : 0);
        trk.at_ms = plat_millis();
        trk.playing = !trk.playing;
        if (trk.playing) last_play_ms = plat_millis();
        update_track_ui();
    }
}

static void on_prev(lv_event_t *) { send_cmd("prev"); }
static void on_next(lv_event_t *) { send_cmd("next"); }
static void on_play(lv_event_t *) { do_playpause(); }

static void on_art_click(lv_event_t *)
{
    if (plat_millis() < swallow_click_until) return;
    do_playpause();
}

static void apply_art();

static void on_art_long(lv_event_t *)
{
    S.color_art = !S.color_art;
    plat_save_settings(S);
    if (art_loaded()) art_rerender(S.color_art);
    apply_art();
}

static void on_gesture(lv_event_t *e)
{
    lv_dir_t dir = lv_indev_get_gesture_dir(lv_indev_active());
    if (dir == LV_DIR_LEFT) send_cmd("next");
    else if (dir == LV_DIR_RIGHT) send_cmd("prev");
    else return;
    swallow_click_until = plat_millis() + 400;
    (void)e;
}

static void update_about();

static void on_apple(lv_event_t *)
{
    if (lv_obj_has_flag(about_box, LV_OBJ_FLAG_HIDDEN)) {
        update_about();
        lv_obj_remove_flag(about_box, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(about_box, LV_OBJ_FLAG_HIDDEN);
    }
}

static void on_about_close(lv_event_t *) { lv_obj_add_flag(about_box, LV_OBJ_FLAG_HIDDEN); }

static void show_main();
static void on_saver_touch(lv_event_t *) { show_main(); }

// ---------------------------------------------------------------------------
// screens

static void build_main()
{
    scr_main = lv_obj_create(nullptr);
    desktop_bg(scr_main);

    // Menu bar
    lv_obj_t *mb = box(scr_main, 0, 0, SCREEN_W, 19, WHITE);
    box(scr_main, 0, 19, SCREEN_W, 1, BLACK);
    lv_obj_t *apple_hit = box(mb, 0, 0, 30, 19, WHITE);
    lv_obj_add_flag(apple_hit, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(apple_hit, on_apple, LV_EVENT_CLICKED, nullptr);
    image(apple_hit, img_apple, 10, 2);
    label(mb, &chicago_16, 36, 1, 0, "File", BLACK);
    label(mb, &chicago_16, 76, 1, 0, "Edit", BLACK);
    lbl_clock = label(mb, &chicago_16, 0, 1, 0, "", BLACK);
    lv_obj_align(lbl_clock, LV_ALIGN_TOP_RIGHT, -8, 1);

    // Now Playing window
    np_window = window(scr_main, 6, 25, 308, 156, "Now Playing", nullptr);
    lv_obj_add_flag(np_window, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(np_window, LV_OBJ_FLAG_GESTURE_BUBBLE);  // swipes stop here, not at the screen
    lv_obj_add_event_cb(np_window, on_gesture, LV_EVENT_GESTURE, nullptr);

    lv_obj_t *frame = box(np_window, 8, 25, 122, 122, WHITE, 1);
    lv_obj_add_flag(frame, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(frame, on_art_click, LV_EVENT_SHORT_CLICKED, nullptr);
    lv_obj_add_event_cb(frame, on_art_long, LV_EVENT_LONG_PRESSED, nullptr);
    art_img = image(frame, art_image(), 0, 0);
    note_img = image(frame, img_note, 0, 0);
    lv_obj_align(note_img, LV_ALIGN_CENTER, 0, 0);

    const int cx = 140, cw = BAR_W + 2;
    lbl_title = label(np_window, &chicago_16, cx, 24, cw, "", BLACK);
    lv_obj_set_height(lbl_title, 2 * lv_font_get_line_height(&chicago_16));
    lbl_artist = label(np_window, &chicago_12, cx, 62, cw, "", BLACK);
    lbl_album = label(np_window, &chicago_12, cx, 78, cw, "", BLACK);
    lv_obj_t *bar = box(np_window, cx, 98, cw, 9, WHITE, 1);
    bar_fill = box(bar, 0, 0, 0, 7, BLACK);
    lbl_elapsed = label(np_window, &chicago_12, cx, 109, 0, "", BLACK);
    lbl_remain = label(np_window, &chicago_12, 0, 109, 0, "", BLACK);
    lv_obj_align(lbl_remain, LV_ALIGN_TOP_RIGHT, -(306 - cx - cw), 109);

    lv_obj_t *b = push_button(np_window, cx, 126, 46, 21, img_prev, nullptr, false);
    lv_obj_add_event_cb(b, on_prev, LV_EVENT_CLICKED, nullptr);
    b = push_button(np_window, cx + 56, 126, 46, 21, img_play, &play_icon, true);
    lv_obj_add_event_cb(b, on_play, LV_EVENT_CLICKED, nullptr);
    b = push_button(np_window, cx + cw - 46, 126, 46, 21, img_next, nullptr, false);
    lv_obj_add_event_cb(b, on_next, LV_EVENT_CLICKED, nullptr);

    // Weather window
    lv_obj_t *w = window(scr_main, 6, 186, 214, 51, "Weather", &wx_title);
    wx_icon = image(w, img_wx[2], 8, 26);
    wx_temp = label(w, &chicago_16, 30, 25, 0, "--", BLACK);
    wx_desc = label(w, &chicago_12, 74, 21, 130, "", BLACK);
    wx_hilo = label(w, &chicago_12, 74, 34, 130, "", BLACK);

    // Trash, just for the look of it.
    image(scr_main, img_trash, 274, 190);
    lv_obj_t *tl = label(scr_main, &chicago_12, 0, 216, 0, "Trash", BLACK);
    lv_obj_set_style_bg_color(tl, WHITE, 0);
    lv_obj_set_style_bg_opa(tl, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_hor(tl, 2, 0);
    lv_obj_align(tl, LV_ALIGN_TOP_LEFT, 266, 216);

    // About box (tap the apple). One clickable layer holds the shadow and the box.
    about_box = lv_obj_create(scr_main);
    lv_obj_remove_style_all(about_box);
    lv_obj_set_pos(about_box, 50, 44);
    lv_obj_set_size(about_box, 221, 149);
    lv_obj_remove_flag(about_box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(about_box, on_about_close, LV_EVENT_CLICKED, nullptr);
    box(about_box, 1, 1, 220, 148, BLACK);
    lv_obj_t *ab = box(about_box, 0, 0, 220, 148, WHITE, 1);
    box(ab, 2, 2, 214, 142, WHITE, 2);
    image(ab, img_apple, 14, 11);
    label(ab, &chicago_16, 34, 11, 0, "Tiny Mac", BLACK);
    about_text = label(ab, &chicago_12, 14, 36, 0, "", BLACK);
    lv_obj_set_style_text_line_space(about_text, 2, 0);
    lv_obj_t *hint = label(ab, &chicago_12, 0, 0, 0, "Tap to close", BLACK);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_RIGHT, -10, -8);
    lv_obj_add_flag(about_box, LV_OBJ_FLAG_HIDDEN);
}

static void build_saver()
{
    scr_saver = lv_obj_create(nullptr);
    lv_obj_remove_style_all(scr_saver);
    lv_obj_set_style_bg_color(scr_saver, BLACK, 0);
    lv_obj_set_style_bg_opa(scr_saver, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr_saver, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_event_cb(scr_saver, on_saver_touch, LV_EVENT_PRESSED, nullptr);

    saver_group = lv_obj_create(scr_saver);
    lv_obj_remove_style_all(saver_group);
    lv_obj_set_size(saver_group, 150, 128);
    lv_obj_remove_flag(saver_group, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(saver_group, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_t *icon = image(saver_group, img_asleep, 0, 0);
    lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 8);
    static const int zx[3] = {104, 113, 123}, zy[3] = {30, 17, 2};
    for (int i = 0; i < 3; i++) {
        saver_z[i] = label(saver_group, i == 2 ? &chicago_16 : &chicago_12, zx[i], zy[i], 0, i == 2 ? "Z" : "z", WHITE);
        lv_obj_add_flag(saver_z[i], LV_OBJ_FLAG_HIDDEN);
    }
    saver_time = label(saver_group, &chicago_32, 0, 0, 0, "", WHITE);
    lv_obj_align(saver_time, LV_ALIGN_TOP_MID, 0, 78);
    saver_date = label(saver_group, &chicago_12, 0, 0, 0, "", WHITE);
    lv_obj_align(saver_date, LV_ALIGN_TOP_MID, 0, 112);
    lv_obj_set_pos(saver_group, 20, 30);
}

static void build_boot()
{
    scr_boot = lv_obj_create(nullptr);
    desktop_bg(scr_boot);
    const lv_image_dsc_t *happy = icon_make(ICON_COMPUTER_HAPPY, 2);
    lv_obj_t *i = image(scr_boot, happy, 0, 0);
    lv_obj_align(i, LV_ALIGN_CENTER, 0, -4);
    lv_obj_set_user_data(scr_boot, (void *)happy);
}

static void show_welcome()
{
    lv_obj_clean(scr_boot);
    icon_free((const lv_image_dsc_t *)lv_obj_get_user_data(scr_boot));
    lv_obj_set_user_data(scr_boot, nullptr);
    box(scr_boot, 51, 85, 220, 72, BLACK);
    lv_obj_t *w = box(scr_boot, 50, 84, 220, 72, WHITE, 1);
    lv_obj_t *t = label(w, &chicago_16, 0, 0, 0, "Welcome to Tiny Mac.", BLACK);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 8, 16);
    lv_obj_t *apple = image(w, img_apple, 0, 0);
    lv_obj_align_to(apple, t, LV_ALIGN_OUT_LEFT_MID, -6, -1);
    lv_obj_t *bar = box(w, 40, 46, 136, 9, WHITE, 1);
    welcome_fill = box(bar, 0, 0, 0, 7, BLACK);
}

static void free_boot()
{
    if (!scr_boot) return;
    lv_obj_delete(scr_boot);
    scr_boot = nullptr;
}

static void show_main()
{
    if (mode == MODE_MAIN) return;
    mode = MODE_MAIN;
    mode_ms = plat_millis();
    lv_screen_load(scr_main);
    free_boot();
}

static void show_saver()
{
    mode = MODE_SAVER;
    mode_ms = plat_millis();
    lv_obj_add_flag(about_box, LV_OBJ_FLAG_HIDDEN);
    lv_screen_load(scr_saver);
}

// ---------------------------------------------------------------------------
// state -> UI

static bool linked() { return ever_rx && plat_millis() - last_rx_ms < LINK_TIMEOUT_MS; }

static float track_pos()
{
    float p = trk.pos;
    if (trk.playing) p += (plat_millis() - trk.at_ms) / 1000.0f;
    if (trk.dur > 0 && p > trk.dur) p = trk.dur;
    return p;
}

static void apply_art()
{
    bool show = art_loaded() && trk.title[0] && strcmp(loaded_art_id, trk.art_id) == 0;
    if (show) {
        lv_obj_invalidate(art_img);
        lv_obj_remove_flag(art_img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(note_img, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(art_img, LV_OBJ_FLAG_HIDDEN);
        lv_obj_remove_flag(note_img, LV_OBJ_FLAG_HIDDEN);
    }
}

static void update_progress()
{
    char a[16], b[16];
    if (!trk.title[0] || trk.dur <= 0) {
        lv_obj_set_width(bar_fill, 0);
        set_text_if_changed(lbl_elapsed, "");
        set_text_if_changed(lbl_remain, "");
        return;
    }
    float p = track_pos();
    int w = (int)(BAR_W * p / trk.dur);
    if (lv_obj_get_width(bar_fill) != w) lv_obj_set_width(bar_fill, w);
    fmt_mmss(a, sizeof(a), p, false);
    fmt_mmss(b, sizeof(b), trk.dur - p, true);
    set_text_if_changed(lbl_elapsed, a);
    set_text_if_changed(lbl_remain, b);
}

static void update_track_ui()
{
    if (trk.title[0]) {
        set_text_if_changed(lbl_title, trk.title);
        set_text_if_changed(lbl_artist, trk.artist);
        set_text_if_changed(lbl_album, trk.album);
    } else if (linked()) {
        set_text_if_changed(lbl_title, "Nothing playing");
        set_text_if_changed(lbl_artist, "Start something in Music");
        set_text_if_changed(lbl_album, "or Spotify.");
    } else {
        set_text_if_changed(lbl_title, "Waiting for your Mac\xE2\x80\xA6");
        set_text_if_changed(lbl_artist, "Open the Tiny Mac app");
        set_text_if_changed(lbl_album, "and plug in the cable.");
    }
    lv_image_set_src(play_icon, trk.playing ? img_pause : img_play);
    apply_art();
    update_progress();
}

static int wx_kind(int code, bool day)
{
    // 0 sun, 1 moon, 2 cloud, 3 rain, 4 snow, 5 storm, 6 fog (WMO codes)
    if (code <= 1) return day ? 0 : 1;
    if (code <= 3) return 2;
    if (code == 45 || code == 48) return 6;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return 4;
    if (code >= 95) return 5;
    return 3;
}

static const char *wx_text(int code)
{
    if (code == 0) return "Clear";
    if (code == 1) return "Mostly clear";
    if (code == 2) return "Partly cloudy";
    if (code == 3) return "Cloudy";
    if (code == 45 || code == 48) return "Fog";
    if (code >= 51 && code <= 57) return "Drizzle";
    if (code >= 61 && code <= 67) return "Rain";
    if (code >= 71 && code <= 77) return "Snow";
    if (code >= 80 && code <= 82) return "Showers";
    if (code == 85 || code == 86) return "Snow showers";
    if (code >= 95) return "Thunderstorms";
    return "";
}

static void update_weather_ui()
{
    char buf[48];
    lv_label_set_text(wx_title, wx.place[0] ? wx.place : "Weather");
    lv_obj_align(wx_title, LV_ALIGN_TOP_MID, 0, 0);
    if (wx.code < 0) return;
    lv_image_set_src(wx_icon, img_wx[wx_kind(wx.code, wx.day)]);
    snprintf(buf, sizeof(buf), "%d\xC2\xB0", wx.temp);
    lv_label_set_text(wx_temp, buf);
    lv_label_set_text(wx_desc, wx_text(wx.code));
    snprintf(buf, sizeof(buf), "H %d\xC2\xB0  L %d\xC2\xB0", wx.hi, wx.lo);
    lv_label_set_text(wx_hilo, buf);
}

static void update_about()
{
    char buf[200];
    char link[48];
    if (linked()) snprintf(link, sizeof(link), "Connected over %s", plat_link());
    else snprintf(link, sizeof(link), "Waiting for the Mac");
    snprintf(buf, sizeof(buf), "Version " TINYMAC_FW_VERSION "\n%s\nFree memory: %u KB\nArt in %s.\nHold the art to switch.",
             link, (unsigned)(plat_free_heap() / 1024), S.color_art ? "colour" : "black & white");
    lv_label_set_text(about_text, buf);
}

static void update_clock()
{
    char buf[40];
    struct tm tm;
    if (!have_time) return;
    local_tm(&tm);
    char t[16];
    fmt_time(t, sizeof(t), tm);
    snprintf(buf, sizeof(buf), "%s %s %d  %s", DAYS[tm.tm_wday], MONTHS[tm.tm_mon], tm.tm_mday, t);
    set_text_if_changed(lbl_clock, buf);
    set_text_if_changed(saver_time, t);
    snprintf(buf, sizeof(buf), "%s, %s %d", DAYS[tm.tm_wday], MONTHS[tm.tm_mon], tm.tm_mday);
    set_text_if_changed(saver_date, buf);
}

static uint8_t current_brightness = 0;

static void update_brightness()
{
    uint8_t want = S.day_brightness;
    if (have_time) {
        struct tm tm;
        local_tm(&tm);
        int h = tm.tm_hour;
        bool night = S.night_from > S.night_to ? (h >= S.night_from || h < S.night_to)
                                               : (h >= S.night_from && h < S.night_to);
        if (night) want = S.night_brightness;
    }
    if (mode == MODE_SAVER && want > 20) want = want / 2;  // the screensaver doesn't need full blast
    if (want != current_brightness) {
        current_brightness = want;
        plat_set_backlight(want);
    }
}

static void saver_step()
{
    int x = lv_obj_get_x(saver_group) + saver_dx;
    int y = lv_obj_get_y(saver_group) + saver_dy;
    if (x <= 0 || x >= SCREEN_W - 150) saver_dx = -saver_dx;
    if (y <= 0 || y >= SCREEN_H - 128) saver_dy = -saver_dy;
    lv_obj_set_pos(saver_group, x, y);
    int phase = (int)((plat_millis() / 700) % 4);  // z, zz, zzZ, (blank)
    for (int i = 0; i < 3; i++) {
        if (i < phase) lv_obj_remove_flag(saver_z[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(saver_z[i], LV_OBJ_FLAG_HIDDEN);
    }
}

// ---------------------------------------------------------------------------
// protocol

static void send_hello()
{
    char buf[200];
    snprintf(buf, sizeof(buf),
             "{\"type\":\"hello\",\"name\":\"Tiny Mac\",\"fw\":\"" TINYMAC_FW_VERSION
             "\",\"heap\":%u,\"min_heap\":%u,\"lv_free\":%u,\"art\":\"%s\"}",
             (unsigned)plat_free_heap(), (unsigned)plat_min_free_heap(), (unsigned)app_lv_free(), loaded_art_id);
    plat_send_line(buf);
}

static void copy_str(char *dst, size_t n, const char *src)
{
    snprintf(dst, n, "%s", src ? src : "");
}

static void maybe_ask_for_art()
{
    if (!trk.art_id[0] || strcmp(trk.art_id, loaded_art_id) == 0) return;
    uint32_t now = plat_millis();
    if (strcmp(asked_art_id, trk.art_id) == 0 && now - asked_art_ms < 5000) return;
    copy_str(asked_art_id, sizeof(asked_art_id), trk.art_id);
    asked_art_ms = now;
    char buf[96];
    snprintf(buf, sizeof(buf), "{\"type\":\"need_art\",\"id\":\"%s\"}", trk.art_id);
    plat_send_line(buf);
}

static void handle_art(JsonDocument &doc, char *line)
{
    // The base64 string can be 15 KB, so we decode it straight out of the
    // line buffer instead of letting ArduinoJson copy it.
    char *p = strstr(line, "\"jpeg\":\"");
    if (!p) return;
    p += 8;
    char *end = strchr(p, '"');
    if (!end) return;
    *end = 0;
    const char *id = doc["id"] | "";
    if (art_load(p, S.color_art)) copy_str(loaded_art_id, sizeof(loaded_art_id), id);
    else loaded_art_id[0] = 0;
    apply_art();
}

void app_handle_line(char *line, size_t len)
{
    (void)len;
    JsonDocument filter;
    filter["jpeg"] = false;
    for (const char *k : {"type", "id", "title", "artist", "album", "pos", "dur", "playing", "art", "epoch", "offset",
                          "place", "temp", "hi", "lo", "code", "day", "unit", "day_brightness", "night_brightness",
                          "night_from", "night_to", "color_art", "ssid", "pass"})
        filter[k] = true;
    JsonDocument doc;
    if (deserializeJson(doc, (const char *)line, DeserializationOption::Filter(filter))) return;
    const char *type = doc["type"] | "";
    const bool was_linked = linked();
    last_rx_ms = plat_millis();
    ever_rx = true;

    if (!strcmp(type, "hello")) {
        send_hello();
    } else if (!strcmp(type, "time")) {
        clock_epoch = doc["epoch"].as<int64_t>();
        clock_offset = doc["offset"] | 0;
        clock_rx_ms = plat_millis();
        have_time = true;
        update_clock();
        update_brightness();
    } else if (!strcmp(type, "now")) {
        copy_str(trk.title, sizeof(trk.title), doc["title"] | "");
        copy_str(trk.artist, sizeof(trk.artist), doc["artist"] | "");
        copy_str(trk.album, sizeof(trk.album), doc["album"] | "");
        copy_str(trk.art_id, sizeof(trk.art_id), doc["art"] | "");
        trk.pos = doc["pos"] | 0.0f;
        trk.dur = doc["dur"] | 0.0f;
        trk.playing = doc["playing"] | false;
        trk.at_ms = plat_millis();
        if (trk.playing) last_play_ms = plat_millis();
        update_track_ui();
        maybe_ask_for_art();
        if (trk.playing && mode == MODE_SAVER) show_main();
    } else if (!strcmp(type, "art")) {
        handle_art(doc, line);
    } else if (!strcmp(type, "weather")) {
        copy_str(wx.place, sizeof(wx.place), doc["place"] | "");
        wx.temp = doc["temp"] | 0;
        wx.hi = doc["hi"] | 0;
        wx.lo = doc["lo"] | 0;
        wx.code = doc["code"] | -1;
        wx.day = doc["day"] | true;
        update_weather_ui();
    } else if (!strcmp(type, "config")) {
        bool old_color = S.color_art;
        S.day_brightness = doc["day_brightness"] | S.day_brightness;
        S.night_brightness = doc["night_brightness"] | S.night_brightness;
        S.night_from = doc["night_from"] | S.night_from;
        S.night_to = doc["night_to"] | S.night_to;
        S.color_art = doc["color_art"] | S.color_art;
        if (S.day_brightness < 5) S.day_brightness = 5;  // never fully dark: he'd think it's broken
        if (S.night_brightness < 2) S.night_brightness = 2;
        plat_save_settings(S);
        if (old_color != S.color_art && art_loaded()) {
            art_rerender(S.color_art);
            apply_art();
        }
        update_brightness();
    } else if (!strcmp(type, "wifi")) {
        plat_set_wifi(doc["ssid"] | "", doc["pass"] | "");
        plat_send_line("{\"type\":\"wifi\",\"ok\":true}");
    }
    if (!was_linked) update_track_ui();
}

// ---------------------------------------------------------------------------

uint32_t app_lv_free()
{
    lv_mem_monitor_t m;
    lv_mem_monitor(&m);
    return (uint32_t)m.free_size;
}

void app_start(const Settings &s)
{
    S = s;
    art_init();  // without the buffers we still run, just without album art
    BLACK = lv_color_black();
    WHITE = lv_color_white();
    static const uint8_t desk_bits[4] = {1, 0, 0, 1};  // 50% grey checkerboard
    static const uint8_t stripe_bits[2] = {1, 0};
    img_desktop = tile_make(2, 2, desk_bits);
    img_stripes = tile_make(1, 2, stripe_bits);
    img_apple = icon_make(ICON_APPLE, 1);
    img_prev = icon_make(ICON_PREV, 1);
    img_next = icon_make(ICON_NEXT, 1);
    img_play = icon_make(ICON_PLAY, 1);
    img_pause = icon_make(ICON_PAUSE, 1);
    img_note = icon_make(ICON_NOTE, 3);
    img_trash = icon_make(ICON_TRASH, 1);
    img_asleep = icon_make(ICON_COMPUTER_ASLEEP, 2);
    const char *const *wx_art[7] = {ICON_SUN, ICON_MOON, ICON_CLOUD, ICON_RAIN, ICON_SNOW, ICON_STORM, ICON_FOG};
    for (int i = 0; i < 7; i++) img_wx[i] = icon_make(wx_art[i], 1);

    build_main();
    build_saver();
    build_boot();
    update_track_ui();
    lv_screen_load(scr_boot);
    mode = MODE_BOOT;
    mode_ms = plat_millis();
    update_brightness();
}

void app_tick()
{
    const uint32_t now = plat_millis();
    static uint32_t last_ui = 0, last_saver = 0, last_link_check = 0;
    static bool last_linked = false;

    switch (mode) {
        case MODE_BOOT:
            if (now - mode_ms >= BOOT_ICON_MS) {
                mode = MODE_WELCOME;
                mode_ms = now;
                show_welcome();
            }
            return;
        case MODE_WELCOME: {
            uint32_t t = now - mode_ms;
            lv_obj_set_width(welcome_fill, (int)(134 * (t > WELCOME_MS ? WELCOME_MS : t) / WELCOME_MS));
            if (t >= WELCOME_MS + 300) {
                last_play_ms = now;
                show_main();
            }
            return;
        }
        case MODE_MAIN:
            if (now - last_ui >= 250) {
                last_ui = now;
                update_progress();
                update_clock();
                update_brightness();
            }
            if (!trk.playing && now - last_play_ms > SAVER_AFTER_MS &&
                lv_display_get_inactive_time(nullptr) > SAVER_AFTER_MS) {
                show_saver();
                update_brightness();
            }
            break;
        case MODE_SAVER:
            if (now - last_saver >= 90) {
                last_saver = now;
                saver_step();
            }
            if (now - last_ui >= 1000) {
                last_ui = now;
                update_clock();
                update_brightness();
            }
            break;
    }
    if (now - last_link_check >= 1000) {
        last_link_check = now;
        bool l = linked();
        if (l != last_linked) {
            last_linked = l;
            if (!l) trk.playing = false;
            update_track_ui();
        }
    }
}
