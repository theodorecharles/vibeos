/* Quick settings share the desktop's RTC, live Ethernet and mixer state.
 * The clock strip belongs to the wallpaper layer; the flyout is an overlay. */
#define TRAY_W 304
#define TRAY_Y 36
#define TRAY_COMPACT (screen_h < 286)
#ifdef SYSTEM_THEME_COUNT
#define TRAY_SHOW_STYLE (!TRAY_COMPACT && (int)screen_h >= 344)
#else
#define TRAY_SHOW_STYLE 0
#endif
#define TRAY_H (TRAY_COMPACT ? 120 : (TRAY_SHOW_STYLE ? 266 : 196))
#define TRAY_VOLUME_Y (TRAY_Y + (TRAY_COMPACT ? 35 : 111))
#define TRAY_VOLUME_W 176
#define TRAY_ACTION_Y (TRAY_Y + (TRAY_COMPACT ? 77 : 153))
#define TRAY_THEME_Y  (TRAY_Y + 198)
#define TRAY_FONT_Y   (TRAY_Y + 228)

static void sound_change(int volume, int mute);
static void session_lock(void);

enum TrayItem {
    TRAY_NONE, TRAY_TOGGLE, TRAY_SPEAKER, TRAY_DISPLAY, TRAY_MUTE,
    TRAY_LEVEL, TRAY_SETTINGS, TRAY_HELP, TRAY_LOCK
#ifdef SYSTEM_THEME_COUNT
    , TRAY_THEME, TRAY_FONT
#endif
};

static int tray_focus, tray_sliding;
static const int tray_button_left[] = {12, 124, 212, 300};
static char tray_date[8], tray_full_date[18];
static int tray_left(void)
{
    int left = (int)screen_w - 212;
    int width = FONT_W*k_strlen(account_name(account_current()));
    if (width && left - width >= 108) left -= width + 8;
    return left;
}
static int tray_x(void) { return (int)screen_w - TRAY_W - 8; }
static int tray_damage_left(void) { return tray_left() < tray_x() ? tray_left() : tray_x(); }

/* Only publish a full, consistent CMOS sample. A rollover or an RTC update
 * in progress is retried on the next tick. */
static int tray_refresh(void)
{
    static const char *last_state;
    static unsigned last_date;
    static const char *const months[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    int changed = wall_clock_refresh();
    const char *state = net_status();
    if (last_state != state) { last_state = state; changed = 1; }
    if (rtc_read(10) & 128) return changed;
    unsigned sec = rtc_read(0), day = rtc_read(7), month = rtc_read(8), year = rtc_read(9);
    if (!(rtc_read(11) & 4)) {
        day = rtc_bcd(day); month = rtc_bcd(month); year = rtc_bcd(year);
    }
    if ((rtc_read(10) & 128) || rtc_read(0) != sec || day < 1 || day > 31 ||
        month < 1 || month > 12 || year > 99) return changed;
    unsigned stamp = year * 512 + month * 32 + day;
    if (last_date == stamp) return changed;
    last_date = stamp;
    str_copy(tray_date, months[month-1], sizeof(tray_date));
    append_str(tray_date, sizeof(tray_date), " ");
    append_u32(tray_date, sizeof(tray_date), day);
    str_copy(tray_full_date, tray_date, sizeof(tray_full_date));
    append_str(tray_full_date, sizeof(tray_full_date), ", ");
    append_u32(tray_full_date, sizeof(tray_full_date), 2000 + year);
    return 1;
}

static int tray_hover(int x, int y)
{
    if (y >= 0 && y < 30 && x >= tray_left()) {
        int dx = x - tray_left();
        return dx >= 31 && dx < 57 ? TRAY_SPEAKER : TRAY_TOGGLE;
    }
    int dx = x - tray_x();
    if (!tray_open || dx < 12 || dx >= TRAY_W - 12) return TRAY_NONE;
    if (!TRAY_COMPACT && y >= TRAY_Y + 69 && y < TRAY_Y + 99) return TRAY_DISPLAY;
    if (y >= TRAY_VOLUME_Y && y < TRAY_VOLUME_Y + 32)
        return dx < 53 ? TRAY_MUTE : dx < 244 ? TRAY_LEVEL : TRAY_NONE;
    if (y >= TRAY_ACTION_Y && y < TRAY_ACTION_Y + 30)
        for (int i = 0; i < 3; i++)
            if (dx >= tray_button_left[i] && dx < tray_button_left[i+1] - 8)
                return TRAY_SETTINGS + i;
#ifdef SYSTEM_THEME_COUNT
    if (TRAY_SHOW_STYLE) {
        if (y >= TRAY_THEME_Y && y < TRAY_THEME_Y + 26) return TRAY_THEME;
        if (y >= TRAY_FONT_Y && y < TRAY_FONT_Y + 26) return TRAY_FONT;
    }
#endif
    return TRAY_NONE;
}

/* Twelve-pixel glyphs on the same grid as the UI text. */
enum TrayIcon { TI_WIRED, TI_SOUND, TI_SILENT, TI_LOCK, TI_DISPLAY, TI_SETTINGS, TI_HELP };
static void tray_icon(int x, int y, int icon, u32 color)
{
    static const u16 rows[][12] = {
        [TI_WIRED]    = {0x0f0,0x090,0x090,0x0f0,0x060,0x7fe,0x402,0x402,0xf0f,0x909,0x909,0xf0f},
        [TI_SOUND]    = {0x000,0x043,0x0c1,0x1d1,0xfc9,0xfc9,0xfc9,0xfc9,0x1d1,0x0c1,0x043,0x000},
        [TI_SILENT]   = {0x000,0x040,0x0c0,0x1d1,0xfca,0xfc4,0xfc4,0xfca,0x1d1,0x0c0,0x040,0x000},
        [TI_LOCK]     = {0x0f0,0x198,0x108,0x108,0x3fc,0x3fc,0x39c,0x39c,0x3dc,0x3fc,0x3fc,0x000},
        [TI_DISPLAY]  = {0x000,0xfff,0x801,0x801,0x801,0x801,0x801,0x801,0xfff,0x060,0x1f8,0x000},
        [TI_SETTINGS] = {0x000,0x180,0x180,0xfff,0x180,0x000,0x000,0x018,0xfff,0x018,0x018,0x000},
        [TI_HELP]     = {0x0f0,0x318,0x60c,0x00c,0x018,0x030,0x060,0x060,0x000,0x060,0x060,0x000},
    };
    for (int j = 0; j < 12; j++)
        for (int i = 0; i < 12; i++)
            if (rows[icon][j] & (0x800 >> i)) put_pixel(x+i, y+j, color);
}

static void tray_network(int x, int y)
{
    tray_icon(x, y, TI_WIRED, net_ready() ? 0x84f4ca : net_acquiring_address() ? 0xffd586 : 0xffb5a9);
}

static void tray_speaker(int x, int y)
{
    int silent = audio_muted() || !audio_volume();
    tray_icon(x, y, silent ? TI_SILENT : TI_SOUND, !audio_available() ? 0xbacbe2 :
              silent ? 0xffc0b2 : 0xf4faff);
}

static void tray_draw_bar(void)
{
    int x = tray_left();
    int right = (int)screen_w - 6;
    int hot = !session_dialog && tray_hover(ui_hover_x, ui_hover_y);
    char clock[8]; format_clock(clock, sizeof(clock));
    if (hot || tray_open)
        glass_button(x, 3, right-x, 24, 8, tray_open ? accent_color() : 0xdcf1ff, tray_open ? 186 : 45);
    tray_network(x+12, 9);
    tray_speaker(x+38, 9);
    tray_icon(x+64, 9, TI_LOCK, 0xd5e7ff);
    if (right-x > 206) draw_text(x+84, 9, account_name(account_current()), 0xf0f7ff, GLASS_TEXT);
    fill_rect(right-119, 9, 1, 12, 0x7f9ec2);
    draw_text(right-108, 9, tray_date, 0xd5e7ff, GLASS_TEXT);
    draw_text(right-53, 9, clock, 0xffffff, GLASS_TEXT);
}

#ifdef SYSTEM_THEME_COUNT
static u32 tray_on_accent(u32 c)
{
    u32 lum = (((c >> 16) & 0xffu) * 3u + ((c >> 8) & 0xffu) * 6u + (c & 0xffu)) / 10u;
    return lum >= 150u ? 0x101822u : 0xffffffu;
}
#endif

static void tray_draw_panel(void)
{
    if (!tray_open) return;
    int x = tray_x(), y = TRAY_Y;
    int hover = tray_hover(ui_hover_x, ui_hover_y);
    int selected = tray_focus ? tray_focus : hover;
    char value[32] = "";
    glass_dialog(x, y, TRAY_W, TRAY_H);
    if (!TRAY_COMPACT) {
        draw_text(x+17, y+15, "Quick settings", 0xffffff, GLASS_TEXT);
        draw_text(x+TRAY_W-17-FONT_W*k_strlen(tray_full_date), y+15, tray_full_date, 0xc8dffa, GLASS_TEXT);
        glass_span(x+16, y+36, TRAY_W-32, 0xcde7ff, 55);
    }
    int row = y + (TRAY_COMPACT ? 12 : 47);
    tray_network(x+22, row);
    wm_text_fit(x+45, row, TRAY_W-59, net_status(), 0xe4f4ff, GLASS_TEXT);
    if (!TRAY_COMPACT) {
        glass_button(x+12, y+69, TRAY_W-24, 30, 8, selected == TRAY_DISPLAY ? accent_color() : 0xbcdcff,
                     selected == TRAY_DISPLAY ? 232 : 31);
        tray_icon(x+22, y+78, TI_DISPLAY, 0xcdefff);
        display_label(value, sizeof(value));
        draw_text(x+45, y+78, value, 0xffffff, GLASS_TEXT);
        draw_text(x+207, y+78, "Display >", 0xd9ecff, GLASS_TEXT);
    }
    int top = TRAY_VOLUME_Y;
    glass_button(x+12, top, 36, 32, 9, selected == TRAY_MUTE ? accent_color() : 0xd0e8ff,
                 selected == TRAY_MUTE ? 236 : 43);
    tray_speaker(x+24, top+10);
    int track = x+60, level = audio_volume()*TRAY_VOLUME_W/100;
    int muted = audio_muted();
    glass_button(track, top+13, TRAY_VOLUME_W, 6, 3, 0xccdefb, 61);
    if (level) glass_button(track, top+13, level, 6, 2, muted ? 0xabbed5 : 0x68dcfb, 250);
    int radius = selected == TRAY_LEVEL ? 8 : 6;
    glass_button(track+level-radius, top+16-radius, 2*radius, 2*radius, radius, 0xffffff, 256);
    value[0] = 0;
    if (muted) str_copy(value, "Mute", sizeof(value));
    else { append_u32(value, sizeof(value), audio_volume()); append_str(value, sizeof(value), "%"); }
    draw_text(x+TRAY_W-17-FONT_W*k_strlen(value), top+10, value, 0xffffff, GLASS_TEXT);

    static const char *const labels[] = {"Settings", "Help", "Lock"};
    static const int icons[] = {TI_SETTINGS, TI_HELP, TI_LOCK};
    for (int i = 0; i < 3; i++) {
        int left = x+tray_button_left[i], active = selected == TRAY_SETTINGS+i;
        int w = tray_button_left[i+1] - tray_button_left[i] - 8;
        glass_button(left, TRAY_ACTION_Y, w, 30, 8, active ? accent_color() : 0xbcdcff, active ? 236 : 48);
        int start = left + (w - FONT_W*k_strlen(labels[i]) - 16)/2;
        tray_icon(start, TRAY_ACTION_Y+9, icons[i], 0xd2efff);
        draw_text(start+16, TRAY_ACTION_Y+9, labels[i], 0xffffff, GLASS_TEXT);
    }
#ifdef SYSTEM_THEME_COUNT
    if (TRAY_SHOW_STYLE) {
        const struct SystemTheme *th = theme_active();
        u32 acc = accent_color();
        u32 acc_fg = tray_on_accent(acc);
        glass_span(x+16, TRAY_Y+191, TRAY_W-32, 0xcde7ff, 55);

        /* Theme Cycle Row: swatch + "Theme: <name>" + [Next] */
        int th_hot = (selected == TRAY_THEME);
        u32 th_fg = th_hot ? acc_fg : 0xffffffu;
        glass_button(x+12, TRAY_THEME_Y, TRAY_W-24, 26, 7,
                     th_hot ? acc : 0xbcdcff, th_hot ? 232 : 34);
        fill_rect(x+20, TRAY_THEME_Y+8, 10, 10, th->accent);
        draw_rect(x+19, TRAY_THEME_Y+7, 12, 12, 0xffffff);
        value[0] = 0;
        append_str(value, sizeof(value), "Theme: ");
        append_str(value, sizeof(value), th->name);
        wm_text_fit(x+37, TRAY_THEME_Y+7, TRAY_W-108, value, th_fg, GLASS_TEXT);
        glass_button(x+TRAY_W-64, TRAY_THEME_Y+4, 46, 18, 5,
                     th_hot ? 0x101c30 : acc, th_hot ? 120 : 210);
        draw_text(x+TRAY_W-57, TRAY_THEME_Y+7, "Next",
                  th_hot ? 0xffffff : acc_fg, GLASS_TEXT);

        /* Font Cycle Row: "Aa" + "Font: <name>" + [Next] */
        int fn_hot = (selected == TRAY_FONT);
        u32 fn_fg = fn_hot ? acc_fg : 0xffffffu;
        glass_button(x+12, TRAY_FONT_Y, TRAY_W-24, 26, 7,
                     fn_hot ? acc : 0xbcdcff, fn_hot ? 232 : 34);
        draw_text(x+19, TRAY_FONT_Y+7, "Aa", fn_hot ? acc_fg : 0xcdefff, GLASS_TEXT);
        value[0] = 0;
        append_str(value, sizeof(value), "Font: ");
        append_str(value, sizeof(value), system_font_name(system_font_current()));
        wm_text_fit(x+39, TRAY_FONT_Y+7, TRAY_W-110, value, fn_fg, GLASS_TEXT);
        glass_button(x+TRAY_W-64, TRAY_FONT_Y+4, 46, 18, 5,
                     fn_hot ? 0x101c30 : acc, fn_hot ? 120 : 210);
        draw_text(x+TRAY_W-57, TRAY_FONT_Y+7, "Next",
                  fn_hot ? 0xffffff : acc_fg, GLASS_TEXT);
    }
#endif
}

static void tray_toggle(int keyboard)
{
    app_menu_open = 0;
    tray_open = !tray_open;
    tray_focus = keyboard && tray_open ? TRAY_MUTE : TRAY_NONE;
    damage_all();
}

static void tray_volume(int value)
{
    if (value > 100) value = 100;
    if (value < 0) value = 0;
    if (audio_muted() || value != audio_volume()) sound_change(value, 0);
}

static void tray_activate(int item)
{
    if (item == TRAY_MUTE || item == TRAY_LEVEL) {
        sound_change(audio_volume(), !audio_muted());
        return;
    }
#ifdef SYSTEM_THEME_COUNT
    if (item == TRAY_THEME) {
        theme_next();
        damage_all();
        return;
    }
    if (item == TRAY_FONT) {
        int next = (system_font_current() + 1) % SYSTEM_FONT_COUNT;
        system_font_set(next);
        theme_save_cfg();
        damage_all();
        return;
    }
#endif
    tray_open = 0;
    if (item == TRAY_DISPLAY) display_choose();
    if (item == TRAY_SETTINGS) open_app(APP_SETTINGS);
    if (item == TRAY_HELP) help_open();
    if (item == TRAY_LOCK) session_lock();
}

/* Update the mixer while dragging. Commit just once on button release, even
 * if the pointer has left the panel or a keyboard command closed it. */
static int tray_drag(int x, int down)
{
    if (!tray_sliding) return 0;
    if (tray_open) {
        int dx = x-tray_x()-60;
        audio_set_master((dx*100 + TRAY_VOLUME_W/2)/TRAY_VOLUME_W, 0);
    }
    if (!down) {
        tray_sliding = 0;
        sound_change(audio_volume(), audio_muted());
    }
    return 1;
}

static int tray_click(int x, int y)
{
    /* A lock screen or disconnection may have consumed the last release. */
    tray_sliding = 0;
    int hit = tray_hover(x,y);
    if (hit == TRAY_TOGGLE || hit == TRAY_SPEAKER) { tray_toggle(0); return 1; }
    if (!tray_open) return 0;
    tray_focus = TRAY_NONE;
    if (hit == TRAY_LEVEL) {
        tray_sliding = 1;
        return tray_drag(x,1);
    }
    if (hit) tray_activate(hit);
    else if (!point_in_rect(x,y,tray_x(),TRAY_Y,TRAY_W,TRAY_H)) tray_open = 0;
    return 1;
}

static int tray_scroll(int x, int y, int steps)
{
    int hit = tray_hover(x,y);
    if (hit == TRAY_SPEAKER || hit == TRAY_MUTE || hit == TRAY_LEVEL) {
        tray_volume(audio_volume()-steps*5);
        return 1;
    }
    return tray_open;
}

static int tray_key(int key)
{
    if (keyboard_alt && !keyboard_ctrl && (key == 'q' || key == 'Q')) { tray_toggle(1); return 1; }
    if (!tray_open) return 0;
    if (key == KEY_ESC) { tray_open = 0; return 1; }
    if (keyboard_alt || keyboard_ctrl || key == KEY_F1 || (key >= KEY_F2 && key <= KEY_CLOSE)) {
        tray_open = 0;
        return 0;
    }
    if (key == 'm' || key == 'M') tray_activate(TRAY_MUTE);
    else if (key == '+' || key == '=' || key == '-') tray_volume(audio_volume() + (key == '-' ? -5 : 5));
    else if ((key == KEY_LEFT || key == KEY_RIGHT) && tray_focus == TRAY_LEVEL)
        tray_volume(audio_volume() + (key == KEY_LEFT ? -5 : 5));
    else if (key == KEY_ENTER || key == ' ') tray_activate(tray_focus ? tray_focus : TRAY_MUTE);
    else if (key == KEY_TAB || key == KEY_UP || key == KEY_DOWN || key == KEY_LEFT || key == KEY_RIGHT) {
        int first = TRAY_COMPACT ? TRAY_MUTE : TRAY_DISPLAY;
#ifdef SYSTEM_THEME_COUNT
        int last = TRAY_SHOW_STYLE ? TRAY_FONT : TRAY_LOCK;
#else
        int last = TRAY_LOCK;
#endif
        int previous = key == KEY_UP || key == KEY_LEFT || (key == KEY_TAB && keyboard_shift);
        if (tray_focus == TRAY_NONE) tray_focus = previous ? last : first;
        else if (previous) tray_focus = tray_focus == first ? last : tray_focus-1;
        else tray_focus = tray_focus == last ? first : tray_focus+1;
    }
    return 1;
}
