/* Wheel travel belongs to the window under the pointer without moving
 * focus. A notch advances three rows, or one item for selection lists.
 * A rich page moves in pixels so paint and hit tests share the same top. */
enum { SCROLL_MS = 160, SCROLL_LIMIT = 256 * 3 * PAINT_STEP };
static struct {
    int window, focus, workspace, units;
    struct browser_tab *owner;
    int distance, remaining;
    u32 start, last;
} wheel_motion;

static void scroll_cancel(void)
{
    wheel_motion.remaining = 0;
}

static int scroll_units(int index)
{
    if (index < 0 || login_active || lock_requested || session_dialog || app_menu_open ||
        tray_open || switch_count || drag_window >= 0 || pacing_bench_active()) return 0;
    switch (windows[index].app) {
    case APP_BROWSER: return chrome_panel ? 0 : paint_active ? 3 * PAINT_STEP : 3;
    case APP_EDITOR: return editor_pending == EDITOR_NO_ACTION ? 3 : 0;
    case APP_FILES: return files_action == FILES_BROWSE ? 3 : 0;
    case APP_ABOUT: return help_scroll_units(&windows[index]);
    case APP_TERMINAL: return canvas.visible ? (canvas_ui_active() ? 36 : 0) : 3;
    case APP_SETTINGS: case APP_SYSTEM: return 1;
    default: return 0;
    }
}

static int scroll_target_valid(void)
{
    int i = wheel_motion.window;
    return active_window == wheel_motion.focus && current_workspace == wheel_motion.workspace &&
        top_window_at(mouse_x, mouse_y) == i && scroll_units(i) == wheel_motion.units &&
        (windows[i].app != APP_BROWSER || tab == wheel_motion.owner);
}

/* Keep the unspent displacement when another same-direction pulse arrives.
 * Anchor to the previous sample so a stream of sub-frame events cannot
 * keep pushing the start time forward. Input packets contain signed bytes. */
static void scroll_impulse(int index, int steps, u32 now)
{
    int units = scroll_units(index);
    if (!units) { scroll_cancel(); return; }
    if (!wheel_motion.remaining || (steps < 0) != (wheel_motion.remaining < 0) ||
        index != wheel_motion.window || !scroll_target_valid()) {
        wheel_motion.window = index;
        wheel_motion.focus = active_window;
        wheel_motion.workspace = current_workspace;
        wheel_motion.owner = tab;
        wheel_motion.units = units;
        wheel_motion.remaining = 0;
        wheel_motion.last = now - 8; /* respond even on the first frame */
    }
    int distance = wheel_motion.remaining + steps * units;
    if (distance > SCROLL_LIMIT) distance = SCROLL_LIMIT;
    if (distance < -SCROLL_LIMIT) distance = -SCROLL_LIMIT;
    wheel_motion.distance = wheel_motion.remaining = distance;
    wheel_motion.start = wheel_motion.last;
}

/* Popup menus and the volume control have discrete, immediate actions. */
static int mouse_scroll(int steps)
{
    int index = top_window_at(mouse_x, mouse_y);
    if (login_active || lock_requested || session_dialog) { scroll_cancel(); return 0; }
    if (tray_scroll(mouse_x, mouse_y, steps) ||
        (!app_menu_open && index >= 0 && windows[index].app == APP_BROWSER && chrome_wheel(steps))) {
        scroll_cancel();
        return 1;
    }
    scroll_impulse(index, steps, platform_ticks_ms());
    return 0;
}

/* Sample a constant-deceleration trajectory on presentation deadlines.
 * Subtract successive integer remainders to avoid accumulated rounding
 * error at both 60 and 120 Hz. A late wake consumes the final delta once. */
static int scroll_tick(u32 now)
{
    if (!wheel_motion.remaining) return 0;
    if (!scroll_target_valid()) { scroll_cancel(); return 0; }
    u32 elapsed = now - wheel_motion.start;
    int t = elapsed >= SCROLL_MS ? 0 : SCROLL_MS - elapsed;
    int left = wheel_motion.distance * t * t / (SCROLL_MS * SCROLL_MS);
    int delta = wheel_motion.remaining - left;
    wheel_motion.remaining = left;
    wheel_motion.last = now;
    if (!delta) return 0;
    struct Window *w = &windows[wheel_motion.window];
    switch (w->app) {
    case APP_EDITOR:
        editor_scroll_row += delta;
        editor_follow_cursor = 0;
        break;
    case APP_TERMINAL:
        if (canvas.visible) {
            if (!canvas_ui_scroll(delta)) { scroll_cancel(); return 0; }
        } else term_scroll_rows -= delta;
        break;
    case APP_SYSTEM: system_scroll(delta); break;
    case APP_ABOUT: help_scroll(w, delta); break;
    case APP_BROWSER:
        if (paint_active) {
            if (!paint_scroll_pixels(delta)) { scroll_cancel(); return 0; }
        } else tab->scroll += delta;
        break;
    case APP_SETTINGS:
        settings_selection += delta;
        if (settings_selection < 0) settings_selection = 0;
        if (settings_selection >= WM_SETTINGS_COUNT) settings_selection = WM_SETTINGS_COUNT - 1;
        break;
    case APP_FILES: {
        int count = fs_child_count(files_dir);
        files_selection += delta;
        if (files_selection >= count) files_selection = count - 1;
        if (files_selection < 0) files_selection = 0;
        break;
    }
    }
    damage_rect(w->x, w->y, w->w, w->h);
    return 1;
}
