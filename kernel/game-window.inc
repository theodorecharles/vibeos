/* Fullscreen and windowed presentation share one live engine. The window
 * keeps its last frame while suspended, and only the focused game gets raw
 * scancodes. All other windows continue through the ordinary compositor. */
struct GameViewport { int x, y, w, h; };

static struct GameViewport game_viewport(struct Window *w)
{
    int width = w->w - 8, height = w->h - TITLEBAR_H - 23;
    if (width < 1 || height < 1) return (struct GameViewport){0};
    int dw = width, dh = (dw * DOOM_HEIGHT) / DOOM_WIDTH;
    if (dh > height) { dh = height; dw = dh * DOOM_WIDTH / DOOM_HEIGHT; }
    return (struct GameViewport){w->x + 4 + (width - dw) / 2,
        w->y + TITLEBAR_H + 2 + (height - dh) / 2, dw, dh};
}

static void game_paint_pixels(struct GameViewport v)
{
    const u32 *source = doom_framebuffer();
    if (!source || v.w <= 0 || v.h <= 0) return;
    int x0 = v.x > clip_x ? v.x : clip_x, x1 = v.x + v.w;
    int y0 = v.y > clip_y ? v.y : clip_y, y1 = v.y + v.h;
    if (x1 > clip_right) x1 = clip_right;
    if (y1 > clip_bottom) y1 = clip_bottom;
    if (x0 >= x1 || y0 >= y1) return;
    unsigned step = ((unsigned)DOOM_WIDTH << 16) / v.w;
    for (int y = y0; y < y1; y++) {
        const u32 *src = source + ((y - v.y) * DOOM_HEIGHT / v.h) * DOOM_WIDTH;
        u32 *dst = backbuffer + y * screen_w + x0;
        unsigned col = (x0 - v.x) * step;
        for (int x = x0; x < x1; x++, col += step) *dst++ = src[col >> 16];
    }
}

static void draw_game_window(struct Window *w)
{
    u32 bg = RGB(9, 16, 22);
    fill_rect(w->x + 2, w->y + TITLEBAR_H, w->w - 4, w->h - TITLEBAR_H - 2, bg);
    game_paint_pixels(game_viewport(w));
    wm_text_fit(w->x + 6, w->y + w->h - 18, w->w - 16,
        doom_is_running() ? "F11 Fullscreen  F12 Desktop" : "Paused / focus to resume", RGB(208,224,232), bg);
}

static int game_receives_keys(void)
{
    return active_window >= 0 && windows[active_window].app == APP_DOOM &&
        window_visible(&windows[active_window]) && doom_has_session() && !app_menu_open && !tray_open && !session_dialog;
}

static int game_desktop_shortcut(int key)
{
    return key == KEY_CLOSE || (keyboard_alt && (key == KEY_TAB || key == 'q' || key == 'Q')) ||
        (keyboard_ctrl && keyboard_alt && (key == KEY_LEFT || key == KEY_RIGHT || key == 19));
}

static void game_set_windowed(int enabled)
{
    int index = window_for_app(APP_DOOM);
    doom_windowed = enabled;
    if (enabled) {
        bring_to_front(index);
        serial_puts("DOOM windowed\n");
    } else {
        minimize_window(index);
        if (!doom_is_running() && doom_has_session()) { doom_suspended = 0; doom_start(); }
        serial_puts("DOOM fullscreen\n");
    }
    doom_view_transition = frame_invalid = 1;
}

static void game_suspend_to_desktop(void)
{
    doom_stop();
    doom_suspended = 1;
    minimize_window(window_for_app(APP_DOOM));
    doom_view_transition = frame_invalid = 1;
    serial_puts("DOOM suspended\n");
}

static void game_closed(void)
{
    int index = window_for_app(APP_DOOM);
    if (index >= 0) { windows[index].closed = 1; minimize_window(index); }
    doom_suspended = 0;
    doom_view_transition = frame_invalid = 1;
    term_println(doom_status());
    activity_note(doom_status());
}

static void game_count_frame(void)
{
    doom_frame_count++;
    u32 elapsed = platform_ticks_ms() - doom_sample_ms;
    if (elapsed >= 1000) {
        doom_fps = (doom_frame_count - doom_sample_frames) * 1000 / elapsed;
        doom_sample_ms = platform_ticks_ms();
        doom_sample_frames = doom_frame_count;
    }
}

static void game_window_tick(int *pending, u32 *last_doom)
{
    if (!doom_has_session()) return;
    int index = window_for_app(APP_DOOM);
    if (!game_receives_keys() || drag_window >= 0) {
        if (doom_windowed && doom_is_running()) {
            doom_stop(); doom_suspended = 1;
            damage_all(); *pending |= DIRTY_FULL;
            serial_puts("DOOM window paused\n");
        }
        return;
    }
    struct Window *w = &windows[index];
    doom_windowed = 1;
    if (!doom_is_running()) {
        doom_suspended = 0;
        if (!doom_start()) { game_closed(); *pending |= DIRTY_FULL; return; }
        serial_puts("DOOM window resumed\n");
        damage_rect(w->x, w->y, w->w, w->h); *pending |= DIRTY_FULL;
    }
    doom_tick();
    if (!doom_has_session()) { game_closed(); damage_all(); *pending |= DIRTY_FULL; return; }
    if (doom_frame_number() == *last_doom) return;
    *last_doom = doom_frame_number();
    game_count_frame();
    struct GameViewport view = game_viewport(w);
    if (desktop_gpu || (*pending & DIRTY_FULL) || frame_invalid) {
        damage_rect(view.x, view.y, view.w, view.h);
        *pending |= DIRTY_FULL;
        return;
    }
    /* Focused game is topmost, with no menu/dialog/drag over it. Flush its
     * viewport directly and mirror it into the compositor's shadow so later
     * uncover/minimize operations cannot leave stale game pixels behind. */
    game_paint_pixels(view);
    present_rect(view.x, view.y, view.w, view.h);
    for (int row = 0; row < view.h; row++) {
        u32 offset = (view.y + row) * screen_w + view.x;
        k_memcpy((u32 *)SHADOWBUFFER_ADDR + offset, backbuffer + offset, (u32)view.w * 4);
    }
    presented_kib += (unsigned)view.w * view.h * bytes_per_pixel / 1024;
    update_cursor_only();
}
