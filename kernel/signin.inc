/* Keep the desktop and all user tasks quiescent until authentication. */
#include "login-ui.inc"

static void login_present(void)
{
    gpu_stack_count = gpu_turn = 0;
    damage_all();
    paint_x = paint_y = 0;
    paint_right = screen_w;
    paint_bottom = screen_h;
    graphics_reset_clip();
    login_draw();
    if (!desktop_gpu || !gpu_desktop_frame(1)) {
        present_frame();
        update_cursor_only();
    }
    frame_invalid = 0;
    cursor_dirty_x = mouse_x;
    cursor_dirty_y = mouse_y;
}

static void session_lock(void)
{
    app_menu_open = tray_open = 0;
    lock_requested = 1;
}

static void login_loop(int mode)
{
    lock_requested = 0;
    if (mode) {
        if (pacing_bench_active()) bench_stop();
        codex_reset();
        drag_window = -1;
        snap_preview = drag_mode = switch_count = 0;
    }
    login_begin(mode);
    login_present();
    login_announce();
    u32 last = platform_ticks_ms();
    while (login_active) {
        if (mode) codex_poll();
        int changed = mouse_poll();
        for (int i = 0; login_active && i < 64; ++i) {
            u8 status = inb(0x64);
            if (!(status & 1) || (status & 0x20)) break;
            int old_caps = keyboard_caps;
            int key = keyboard_decode(inb(0x60));
            if (key != KEY_NONE) login_key(key);
            if (key != KEY_NONE || old_caps != keyboard_caps) changed |= DIRTY_FULL;
        }
        if (!login_active) break;
        if (platform_ticks_ms() - last >= 1000) {
            last = platform_ticks_ms();
            if (tray_refresh()) changed |= DIRTY_FULL;
        }
        if (changed & DIRTY_FULL) login_present();
        else if (changed) update_cursor_only();
        __asm__ volatile ("hlt");
    }
    keyboard_shift = keyboard_ctrl = keyboard_extended = keyboard_alt = 0;
    frame_invalid = 1;
    damage_all();
}
