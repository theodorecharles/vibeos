/* Shared Multi-App Studio Window Host on windows[5] (APP_ABOUT).
 * Preserves MAX_WINDOWS == 8 and APP_ABOUT == 6.
 * When studio_current == STUDIO_ABOUT, windows[5] stays 100% pure Help
 * (kernel/help.inc). When studio_current != STUDIO_ABOUT, windows[5]
 * renders the 24px Studio tab switcher bar and hosts the active
 * productivity application below it. */

#define STUDIO_TAB_H 24

enum StudioApp {
    STUDIO_ABOUT = 0,
    STUDIO_CALC,
    STUDIO_CALENDAR,
    STUDIO_DRAW,
    STUDIO_CLOCK,
    STUDIO_TASKS,
    STUDIO_UTIL,
    STUDIO_SEARCH,
    STUDIO_COUNT
};

static int studio_current = STUDIO_ABOUT;
static int studio_opening;

static const int studio_tab_order[STUDIO_COUNT] = {
    STUDIO_CALC,
    STUDIO_CALENDAR,
    STUDIO_DRAW,
    STUDIO_CLOCK,
    STUDIO_TASKS,
    STUDIO_UTIL,
    STUDIO_SEARCH,
    STUDIO_ABOUT
};

static const char *studio_title(int which)
{
    switch (which) {
    case STUDIO_CALC:     return "Calculator";
    case STUDIO_CALENDAR: return "Calendar";
    case STUDIO_DRAW:     return "Draw";
    case STUDIO_CLOCK:    return "Clock & Timer";
    case STUDIO_TASKS:    return "Tasks";
    case STUDIO_UTIL:     return "Utilities";
    case STUDIO_SEARCH:   return "Search";
    case STUDIO_ABOUT:
    default:              return "Help";
    }
}

static const char *studio_tab_label(int which)
{
    switch (which) {
    case STUDIO_CALC:     return "Calc";
    case STUDIO_CALENDAR: return "Cal";
    case STUDIO_DRAW:     return "Draw";
    case STUDIO_CLOCK:    return "Clock";
    case STUDIO_TASKS:    return "Tasks";
    case STUDIO_UTIL:     return "Utils";
    case STUDIO_SEARCH:   return "Find";
    case STUDIO_ABOUT:
    default:              return "Help";
    }
}

static void studio_open(int which);
static void studio_reset_to_help(void);
static void studio_show_help(void);
static void draw_about_content(struct Window *w);

#include "app_calc.inc"
#include "app_calendar.inc"
#include "app_draw.inc"
#include "app_clock.inc"
#include "app_tasks.inc"
#include "app_util.inc"
#include "app_search.inc"

static void draw_about_content(struct Window *w)
{
    draw_help_content(w);
}

static void studio_client_rect(const struct Window *w, int *cx, int *cy, int *cw, int *ch)
{
    *cx = w->x + 4;
    *cy = w->y + TITLEBAR_H + STUDIO_TAB_H + 2;
    *cw = w->w - 8;
    *ch = w->h - TITLEBAR_H - STUDIO_TAB_H - 4;
    if (*cw < 0) *cw = 0;
    if (*ch < 0) *ch = 0;
}

static void studio_init(void)
{
    app_calc_init();
    app_calendar_init();
    app_draw_init();
    app_clock_init();
    app_tasks_init();
    app_util_init();
    app_search_init();
}

static void studio_load_persistent(void)
{
    app_calendar_load();
    app_tasks_load();
}

static void studio_reset_to_help(void)
{
    studio_current = STUDIO_ABOUT;
    int idx = window_for_app(APP_ABOUT);
    if (idx >= 0) {
        str_copy(windows[idx].title, "Help", (int)sizeof(windows[idx].title));
    }
}

static __attribute__((unused)) void studio_show_help(void)
{
    studio_reset_to_help();
}

static void studio_open(int which)
{
    if (which < 0) which = 0;
    if (which >= STUDIO_COUNT) which = STUDIO_COUNT - 1;
    if (which == STUDIO_ABOUT) {
        studio_reset_to_help();
        help_open();
        return;
    }
    studio_current = which;
    int idx = window_for_app(APP_ABOUT);
    if (idx >= 0) {
        str_copy(windows[idx].title, studio_title(which), (int)sizeof(windows[idx].title));
        if (!windows[idx].maximized && !windows[idx].snapped) {
            if ((windows[idx].w < 560 || windows[idx].h < 400) &&
                screen_w >= 620u && screen_h >= 460u) {
                int target_w = (int)screen_w - 40;
                int target_h = (int)screen_h - TASKBAR_H - WM_TOP - 24;
                if (target_w > 640) target_w = 640;
                if (target_h > 440) target_h = 440;
                if (windows[idx].w < target_w) windows[idx].w = target_w;
                if (windows[idx].h < target_h) windows[idx].h = target_h;
                constrain_window(&windows[idx]);
            }
        }
    }
    studio_opening = 1;
    open_app(APP_ABOUT);
    studio_opening = 0;
    if (which == STUDIO_SEARCH) {
        app_search_focus(NULL);
    }
}

static void draw_studio_content(struct Window *w)
{
    if (studio_current == STUDIO_ABOUT) {
        draw_about_content(w);
        return;
    }

    int bx = w->x + 2;
    int by = w->y + TITLEBAR_H;
    int bw = w->w - 4;
    int body_h = w->h - TITLEBAR_H - 2;
    if (bw <= 0 || body_h <= 0) return;

    u32 client_bg = a11y_high_contrast ? RGB(255, 255, 255) : RGB(243, 246, 247);
    u32 bar_bg = a11y_high_contrast ? RGB(236, 236, 236) : RGB(224, 232, 237);
    u32 bar_border = a11y_high_contrast ? RGB(0, 0, 0) : RGB(188, 200, 208);
    u32 div_color = a11y_high_contrast ? RGB(90, 90, 90) : RGB(198, 209, 217);
    u32 active_bg = a11y_high_contrast ? RGB(0, 0, 0) : accent_color();
    u32 active_fg = RGB(255, 255, 255);
    u32 inactive_fg = a11y_high_contrast ? RGB(0, 0, 0) : RGB(36, 54, 68);
    u32 hover_bg = RGB(234, 240, 244);

    /* Fill complete interior below titlebar (including 2px margins around client). */
    fill_rect(bx, by, bw, body_h, client_bg);

    /* 24px Studio tab switcher bar: Calc | Cal | Draw | Clock | Tasks | Utils | Find | Help. */
    fill_rect(bx, by, bw, STUDIO_TAB_H, bar_bg);
    for (int i = 0; i < STUDIO_COUNT; i++) {
        int app_id = studio_tab_order[i];
        int tx0 = bx + (i * bw) / STUDIO_COUNT;
        int tx1 = bx + ((i + 1) * bw) / STUDIO_COUNT;
        int tw = tx1 - tx0;
        if (tw <= 0) continue;
        int active = (app_id == studio_current);
        int hovered = !active && !a11y_high_contrast &&
                      point_in_rect(mouse_x, mouse_y, tx0, by, tw, STUDIO_TAB_H);
        u32 tab_bg = active ? active_bg : hovered ? hover_bg : bar_bg;
        u32 tab_fg = active ? active_fg : inactive_fg;
        fill_rect(tx0, by, tw, STUDIO_TAB_H - 1, tab_bg);
        if (active) {
            if (!a11y_high_contrast) {
                fill_rect(tx0, by, tw, 2, ui_shade(active_bg, 28));
            }
            fill_rect(tx0, by + STUDIO_TAB_H - 1, tw, 1, active_bg);
        } else {
            fill_rect(tx0, by + STUDIO_TAB_H - 1, tw, 1, bar_border);
        }
        if (i + 1 < STUDIO_COUNT && !active && studio_tab_order[i + 1] != studio_current) {
            fill_rect(tx1 - 1, by + 4, 1, STUDIO_TAB_H - 8, div_color);
        }
        const char *label = studio_tab_label(app_id);
        int text_w = k_strlen(label) * FONT_W;
        int lx = tx0 + (tw - text_w) / 2;
        if (lx < tx0 + 2) lx = tx0 + 2;
        int max_w = (tx1 - 2) - lx;
        if (max_w > 0) {
            wm_text_fit(lx, by + (STUDIO_TAB_H - FONT_H) / 2, max_w, label, tab_fg, tab_bg);
        }
    }

    int cx, cy, cw, ch;
    studio_client_rect(w, &cx, &cy, &cw, &ch);
    if (cw <= 0 || ch <= 0) return;

    switch (studio_current) {
    case STUDIO_CALC:     app_calc_draw(w, cx, cy, cw, ch); break;
    case STUDIO_CALENDAR: app_calendar_draw(w, cx, cy, cw, ch); break;
    case STUDIO_DRAW:     app_draw_draw(w, cx, cy, cw, ch); break;
    case STUDIO_CLOCK:    app_clock_draw(w, cx, cy, cw, ch); break;
    case STUDIO_TASKS:    app_tasks_draw(w, cx, cy, cw, ch); break;
    case STUDIO_UTIL: {
        int saved_y = w->y;
        int saved_h = w->h;
        w->y += STUDIO_TAB_H;
        w->h -= STUDIO_TAB_H;
        app_util_draw(w);
        w->y = saved_y;
        w->h = saved_h;
        break;
    }
    case STUDIO_SEARCH: {
        int saved_y = w->y;
        int saved_h = w->h;
        w->y += STUDIO_TAB_H;
        w->h -= STUDIO_TAB_H;
        app_search_draw(w);
        w->y = saved_y;
        w->h = saved_h;
        break;
    }
    default: break;
    }
}

static int studio_key(int key)
{
    if (studio_current == STUDIO_ABOUT) {
        return handle_help_key(key);
    }
    if (keyboard_alt && key >= '1' && key <= '8') {
        studio_open(studio_tab_order[key - '1']);
        return 1;
    }
    switch (studio_current) {
    case STUDIO_CALC:     return app_calc_key(key);
    case STUDIO_CALENDAR: return app_calendar_key(key);
    case STUDIO_DRAW:     return app_draw_key(key);
    case STUDIO_CLOCK:    return app_clock_key(key);
    case STUDIO_TASKS:    return app_tasks_key(key);
    case STUDIO_UTIL:     return app_util_key(key);
    case STUDIO_SEARCH:   return app_search_key(key);
    default:              return 0;
    }
}

static int studio_click(struct Window *w, int mx, int my)
{
    if (studio_current == STUDIO_ABOUT) {
        return help_click(w, mx, my);
    }
    int bx = w->x + 2;
    int by = w->y + TITLEBAR_H;
    int bw = w->w - 4;
    if (my >= by && my < by + STUDIO_TAB_H && bw > 0 && mx >= bx && mx < bx + bw) {
        int t = ((mx - bx) * STUDIO_COUNT) / bw;
        if (t < 0) t = 0;
        if (t >= STUDIO_COUNT) t = STUDIO_COUNT - 1;
        studio_open(studio_tab_order[t]);
        return 1;
    }
    int cx, cy, cw, ch;
    studio_client_rect(w, &cx, &cy, &cw, &ch);
    if (cw <= 0 || ch <= 0) return 0;
    switch (studio_current) {
    case STUDIO_CALC:     return app_calc_click(w, cx, cy, cw, ch, mx, my);
    case STUDIO_CALENDAR: return app_calendar_click(w, cx, cy, cw, ch, mx, my);
    case STUDIO_DRAW: {
        int r = app_draw_click(w, cx, cy, cw, ch, mx, my);
        if (r == 2) {
            drag_window = (int)(w - windows);
            drag_mode = 4;
        }
        return r != 0;
    }
    case STUDIO_CLOCK:    return app_clock_click(w, cx, cy, cw, ch, mx, my);
    case STUDIO_TASKS:    return app_tasks_click(w, cx, cy, cw, ch, mx, my);
    case STUDIO_UTIL: {
        struct Window sub = *w;
        sub.y += STUDIO_TAB_H;
        sub.h -= STUDIO_TAB_H;
        return app_util_click(&sub, mx, my);
    }
    case STUDIO_SEARCH: {
        struct Window sub = *w;
        sub.y += STUDIO_TAB_H;
        sub.h -= STUDIO_TAB_H;
        return app_search_click(&sub, mx, my);
    }
    default:              return 0;
    }
}

static void studio_drag(struct Window *w, int mx, int my)
{
    if (studio_current == STUDIO_DRAW) {
        int cx, cy, cw, ch;
        studio_client_rect(w, &cx, &cy, &cw, &ch);
        if (cw > 0 && ch > 0) {
            app_draw_drag(w, cx, cy, cw, ch, mx, my);
        }
    }
}

static void studio_release(struct Window *w, int mx, int my)
{
    (void)w;
    (void)mx;
    (void)my;
    if (studio_current == STUDIO_DRAW) {
        app_draw_release();
    }
}

static int studio_tick(u32 now)
{
    int changed = app_clock_tick(now);
    if (changed >= 2) {
        return 1;
    }
    if (changed && studio_current == STUDIO_CLOCK) {
        int idx = window_for_app(APP_ABOUT);
        if (idx >= 0 && window_visible(&windows[idx])) {
            return 1;
        }
    }
    return 0;
}

/* Aliases requested for kernel/ui/clients.inc registry integration. */
static void draw_studio_or_help(struct Window *w) { draw_studio_content(w); }
static int studio_or_help_click(struct Window *w, int x, int y) { return studio_click(w, x, y); }
static int studio_or_help_key(int key) { return studio_key(key); }
