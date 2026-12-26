/* Freestanding i386 harness exercising the desktop's actual timing,
 * wheel integrator and rich page viewport without a display device. */
#include "../kernel/kernel.c"

/* Help can load a font atlas when visible. The harness has no mounted disk. */
int appfs_open(const char *path, AppFile *out) { (void)path; (void)out; return 0; }
int appfs_load(const AppFile *file, void *out, unsigned capacity)
{
    (void)file; (void)out; (void)capacity;
    return 0;
}

static void check(int condition, int code)
{
    if (condition) return;
    __asm__ volatile ("int $0x80" : : "a"(1), "b"(code));
    __builtin_unreachable();
}

static void page(int offset)
{
    scroll_cancel();
    windows[0].app = APP_BROWSER;
    paint_active = 1;
    paint_height = 2407;
    tab->scroll = offset / PAINT_STEP;
    tab->scroll_px = offset % PAINT_STEP;
    paint_layout(512, 400);
}

static void check_rate(unsigned hz)
{
    page(0);
    desktop_hz = hz;
    /* Span a PIT wrap and run at the configured presentation rate. */
    u32 start = 0xffffffdfu;
    pace_credit = 1000;
    pace_stamp = start;
    scroll_impulse(0, 1, start);
    int previous = 0, frames = 0, first = 0, final = 0;
    for (u32 t = 0; t < 250; ++t) {
        if (!pacing_due(start + t) || !scroll_tick(start + t)) continue;
        int y = paint_offset();
        check(y > previous && y <= 48, 1);
        if (!frames++) first = y;
        final = y - previous;
        previous = y;
    }
    check(frames >= 7 && first > final, 2);
    check(paint_offset() == 48 && !wheel_motion.remaining && tab->scroll_px == 0, 3);
    check(active_window == 1 && !scroll_tick(start + 300), 4);
}

static void check_momentum(void)
{
    page(100);
    scroll_impulse(0, 1, 10);
    check(scroll_tick(10) && tab->scroll_px, 5);
    for (u32 i = 11; i < 20; ++i) scroll_impulse(0, 1, i);
    check(scroll_tick(21) && paint_offset() > 110 && paint_offset() < 580, 6);
    check(scroll_tick(500) && paint_offset() == 580 && !scroll_tick(501), 7);

    scroll_impulse(0, 4, 520);
    scroll_tick(540);
    int turning = paint_offset();
    scroll_impulse(0, -1, 541);
    check(scroll_tick(541) && paint_offset() < turning, 8);
    check(scroll_tick(800) && paint_offset() == turning - 48, 9);

    page(2000);
    scroll_impulse(0, 1, 810);
    check(scroll_tick(850) && paint_offset() == 2007, 10);
    check(!scroll_tick(860) && !wheel_motion.remaining, 11);
    scroll_impulse(0, -128, 900);
    check(scroll_tick(1200) && !paint_offset(), 12);
}

static void check_cancel(void)
{
    page(123);
    int *flags[] = {&login_active, &lock_requested, &tray_open, &app_menu_open, &switch_count,
                    &active_window, &current_workspace, &mouse_x, &paint_active};
    for (unsigned i = 0; i < sizeof flags / sizeof flags[0]; ++i) {
        scroll_impulse(0, 3, 0);
        int old = *flags[i];
        *flags[i] = flags[i] == &mouse_x ? 780 : !old;
        check(!scroll_tick(40) && !wheel_motion.remaining, 20 + i);
        *flags[i] = old;
        check(!scroll_tick(300) && paint_offset() == 123, 30 + i);
    }
    scroll_impulse(0, 2, 400);
    tab = &tabs[1];
    check(!scroll_tick(460) && !wheel_motion.remaining && !paint_offset(), 39);
    tab = &tabs[0];
}

static void check_help(void)
{
    windows[0].app = APP_ABOUT;
    windows[0].w = 700;
    help_ready = 1;
    help_book.header.chapters = 24;
    help_history[0].anchor = -1;
    help_layout_width = help_pane(&windows[0]).width;
    help_extent = 2200;
    mouse_x = 400; mouse_y = 200;
    scroll_impulse(0, 1, 900);
    check(scroll_tick(900) && help_history[0].offset > 0 && help_history[0].offset < 21, 45);
    check(scroll_tick(1100) && help_history[0].offset == 63, 46);
    scroll_impulse(0, 4, 1110);
    mouse_x = 80;
    check(!scroll_tick(1140) && !wheel_motion.remaining && !help_side_first, 47);
    scroll_impulse(0, 1, 1200);
    check(scroll_tick(1400) && help_side_first == 3 && help_history[0].offset == 63, 48);
}

__attribute__((force_align_arg_pointer)) void _start(void)
{
    screen_w = 800; screen_h = 600;
    drag_window = -1;
    active_window = 1;
    windows[0] = (struct Window){.used=1, .x=10, .y=50, .w=640, .h=450};
    mouse_x = mouse_y = 100;
    check_rate(60);
    check_rate(120);
    check_momentum();
    check_cancel();
    paint_active = 0;
    tab->scroll = 10;
    scroll_impulse(0, 1, 0);
    check(scroll_tick(0) && tab->scroll == 11, 40);
    check(scroll_tick(200) && tab->scroll == 13, 41);
    windows[0].app = APP_TERMINAL;
    scroll_impulse(0, -1, 210);
    check(scroll_tick(500) && term_scroll_rows == 3, 42);
    windows[0].app = APP_EDITOR;
    editor_follow_cursor = 1;
    scroll_impulse(0, 2, 510);
    check(scroll_tick(800) && editor_scroll_row == 6 && !editor_follow_cursor, 43);
    windows[0].app = APP_SETTINGS;
    scroll_impulse(0, 1, 810);
    check(scroll_tick(810) && settings_selection == 1, 44);
    check_help();
    __asm__ volatile ("int $0x80" : : "a"(1), "b"(0));
    __builtin_unreachable();
}
