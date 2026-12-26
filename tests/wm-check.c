/* Freestanding Linux/i386 harness: no multilib C runtime is required.
 * gcc -m32 -Os -ffreestanding -fno-builtin -fno-pie -no-pie -nostdlib
 *   -fno-stack-protector -ffunction-sections -fdata-sections
 *   -Wl,--gc-sections tests/wm-check.c -o /tmp/vibeos-wm-check
 */
#include "../kernel/kernel.c"

/* The focus/close harness runs outside a VM. */
void web_stop(void) {}
int doom_has_session(void) { return 0; }
void doom_request_quit(void) {}
void audio_wav_stop(void) {}
void desktop_midi_stop(void) {}
void picture_release(struct picture *image) { image->pixels = 0; }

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

static void check_glass(void)
{
    /* Exercise the widest scanline, then a partial last sample in both axes. */
    static u32 pixels[MAX_SCREEN_W * 43 + 2];
    backbuffer = pixels + 1;
    screen_h = 43;
    for (int odd = 0; odd < 2; odd++) {
        screen_w = MAX_SCREEN_W - odd;
        graphics_reset_clip();
        pixels[0] = pixels[1 + screen_w * screen_h] = 0xdeadbeef;
        int mid = (int)screen_w / 2;
        fill_rect(0, 0, mid, screen_h, 0);
        fill_rect(mid, 0, screen_w - mid, screen_h, 0xffffff);
        glass_panel(0, 0, screen_w, screen_h, 9, 9, 0, 0);
        u32 *line = backbuffer + 20 * screen_w;
        check(line[mid - 12] == 0 && line[mid + 12] == 0xffffff, 70);
        check(line[mid - 1] > 0 && line[mid] < 0xffffff && line[mid - 1] <= line[mid], 71);
        check(backbuffer[0] == 0 && backbuffer[screen_w * screen_h - 1] == 0xffffff, 72);
        check(pixels[0] == 0xdeadbeef && pixels[1 + screen_w * screen_h] == 0xdeadbeef, 73);
    }
    desktop_gpu = 1;
    fill_rect(0, 0, screen_w, screen_h, 0);
    graphics_set_clip(20, 10, 60, 20);
    glass_panel(0, 0, 95, 42, 0, 0, 0xffffff, 128);
    draw_text(24, 12, " ", 0xffffff, GLASS_TEXT);
    for (int y = 0; y < (int)screen_h; y++) {
        for (int x = 0; x < (int)screen_w; x++) {
            u32 expected = x >= 20 && x < 80 && y >= 10 && y < 30 ? GLASS_MASK | 0x7f7f7f : 0;
            check(backbuffer[y * screen_w + x] == expected, 74);
        }
    }
    glass_shadow(48, 10, 60, 20);
    check((backbuffer[20 * screen_w + 47] & 0xff000000) == GLASS_MASK, 75);
    gpu_paint_layer = 1;
    fill_rect(20, 10, 60, 20, 0xfe000000);
    glass_panel(0, 0, 95, 42, 0, 0, 0xffffff, 128);
    u32 *sample = backbuffer + 20 * screen_w + 47;
    check(*sample == 0x7f7f7f7f, 76);
    glass_span(47, 20, 1, 0x000000, 128);
    check(*sample == 0x3f3f3f3f, 77);
    glass_shadow(48, 10, 60, 20);
    check((*sample >> 24) > 0 && (*sample >> 24) < 63, 78);
    check(glass_over(0xff222222, 0xcccccc, 128) == 0x777777, 79);
    check(glass_over(0xfe000000, 0xaaaaaa, 0) == 0xfe000000, 80);
    check(glass_over(0xfe000000, 0xaaaaaa, 256) == 0xaaaaaa, 81);
    draw_char(24, 12, 'A', 0xffffff, GLASS_TEXT);
    int soft_ink = 0;
    for (int row = 12; row < 12 + FONT_H; row++) {
        for (int col = 24; col < 24 + FONT_W; col++) {
            u32 pixel = backbuffer[row * screen_w + col];
            if ((pixel >> 24) > 0 && (pixel >> 24) < 127 && (pixel & 255) > 127) soft_ink++;
        }
    }
    check(soft_ink > 0, 82);
    gpu_paint_layer = 0;
    desktop_gpu = 0;
    graphics_reset_clip();
}

void _start(void)
{
    struct MemoryRange map[] = {{.base = 0x100000, .size = 0x1ff00000, .type = 1},
                                {.base = 0x0d000000, .size = 4096, .type = 2}};
    check(memory_range_usable(map, 2, X64_ARENA, 0x0d000000), 85);
    check(!memory_range_usable(map, 2, 0x0d000000, 0x11000000), 86);
    check(!memory_range_usable(map, 65, X64_ARENA, X64_END), 87);
    map[1].size = ~0ull;
    check(!memory_range_usable(map, 2, 0x0d000000, 0x11000000), 88);
    check_glass();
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
