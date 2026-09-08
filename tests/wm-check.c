/* Freestanding Linux/i386 harness: no multilib C runtime is required.
 * gcc -m32 -Os -ffreestanding -fno-builtin -fno-pie -no-pie -nostdlib
 *   -fno-stack-protector -ffunction-sections -fdata-sections
 *   -Wl,--gc-sections tests/wm-check.c -o /tmp/vibeos-wm-check
 */
#include "../kernel/kernel.c"

static void check(int condition, int code)
{
    if (!condition) {
        __asm__ volatile("int $0x80" : : "a"(1), "b"(code));
        __builtin_unreachable();
    }
}

static int intersects(struct Window *a, struct Window *b)
{
    return a->x < b->x + b->w && a->x + a->w > b->x &&
        a->y < b->y + b->h && a->y + a->h > b->y;
}

void _start(void)
{
    static const int widths[] = {320, 640, 800, 1024, 1280, 1920};
    static const int heights[] = {200, 480, 600, 768, 800, 1080};
    for (int size = 0; size < 6; size++) {
        screen_w = widths[size]; screen_h = heights[size];
        wm_init();
        check(wm_menu_height() + TASKBAR_H + 4 <= (int)screen_h, 2 + size);
        for (int i = 0; i < MAX_WINDOWS; i++) {
            struct Window *w = &windows[i];
            check(w->x >= 0 && w->y >= 0 && w->x + w->w <= (int)screen_w &&
                w->y + w->h <= (int)screen_h - TASKBAR_H, 10 + size);
            bring_to_front(i);
        }
        wm_tile();
        for (int i = 0; i < MAX_WINDOWS; i++) {
            struct Window *w = &windows[i];
            check(w->w > 0 && w->h > TITLEBAR_H && w->x >= 0 && w->y >= WM_TOP &&
                w->x + w->w <= (int)screen_w && w->y + w->h <= (int)screen_h - TASKBAR_H, 20 + size);
            for (int j = i + 1; j < MAX_WINDOWS; j++) check(!intersects(w, &windows[j]), 30 + size);
        }
        wm_cascade();
        for (int i = 0; i < MAX_WINDOWS; i++) {
            check(windows[i].x >= 0 && windows[i].y >= 0 && windows[i].x + windows[i].w <= (int)screen_w &&
                windows[i].y + windows[i].h <= (int)screen_h - TASKBAR_H, 40 + size);
        }
    }
    screen_w = 1280; screen_h = 800; wm_init();
    int original_x = windows[0].x, original_y = windows[0].y;
    int original_w = windows[0].w, original_h = windows[0].h;
    wm_snap_active(-1);
    check(windows[0].snapped == 1 && windows[0].x == WM_GAP, 50);
    wm_snap_active(1);
    check(windows[0].snapped == 2 && windows[0].x > (int)screen_w / 2, 51);
    wm_snap_active(0);
    check(windows[0].x == original_x && windows[0].y == original_y && windows[0].w == original_w && windows[0].h == original_h, 52);
    toggle_maximize(0); toggle_maximize(0);
    check(windows[0].x == original_x && windows[0].y == original_y && windows[0].w == original_w && windows[0].h == original_h, 53);
    bring_to_front(1); bring_to_front(0); minimize_window(0);
    check(active_window == 1, 54);
    close_window(1);
    check(windows[1].closed && windows[1].minimized && active_window == 4, 55);
    open_app(APP_FILES);
    check(active_window == 1 && !windows[1].closed && !windows[1].minimized, 56);
    for (int i = 0; i < 10000; i++) bring_to_front(i % MAX_WINDOWS);
    for (int i = 0; i < MAX_WINDOWS; i++) {
        check(windows[i].z >= 1 && windows[i].z <= MAX_WINDOWS, 57);
        for (int j = i + 1; j < MAX_WINDOWS; j++) check(windows[i].z != windows[j].z, 58);
    }
    wm_show_desktop();
    check(active_window == -1, 59);
    for (int i = 0; i < MAX_WINDOWS; i++) check(windows[i].minimized, 60);
    wm_show_desktop();
    check(active_window >= 0, 61);
    for (int i = 0; i < MAX_WINDOWS; i++) check(!windows[i].minimized, 62);

    bring_to_front(0);
    drag_window = 0; drag_mode = 2; drag_edges = WM_RESIZE_LEFT | WM_RESIZE_TOP;
    drag_start_x = windows[0].x; drag_start_y = windows[0].y;
    drag_start_w = windows[0].w; drag_start_h = windows[0].h;
    drag_origin_x = drag_start_x; drag_origin_y = drag_start_y;
    mouse_drag(drag_origin_x + 30, drag_origin_y + 25);
    check(windows[0].x == original_x + 30 && windows[0].y == original_y + 25 &&
        windows[0].w == original_w - 30 && windows[0].h == original_h - 25, 63);
    drag_mode = 1;
    drag_origin_x = 100; drag_origin_y = 100;
    wm_finish_drag(1, 100);
    check(windows[0].snapped == 1, 64);
    __asm__ volatile("int $0x80" : : "a"(1), "b"(0));
    __builtin_unreachable();
}
