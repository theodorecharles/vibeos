/* Paint each damaged window once at its own location in the shared staging
 * buffer. Its texture remains resident on the GPU until the next upload.
 * An extra surface carries the taskbar, launcher, dialogs and snap preview. */
_Static_assert(MAX_WINDOWS + 1 == GPU_LAYER_COUNT, "window textures");

static int gpu_layer_push(int index, int x, int y, int w, int h)
{
    int right = x + w, bottom = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (right > (int)screen_w) right = screen_w;
    if (bottom > (int)screen_h) bottom = screen_h;
    if (right <= x || bottom <= y) return 1;
    struct gpu_layer *layer = &gpu_stack[gpu_stack_count++];
    *layer = (struct gpu_layer){index, x, y, right - x, bottom - y, 0, 0};
    fill_rect(x, y, layer->w, layer->h, 0xfe000000u);
    if (index < MAX_WINDOWS) {
        struct Window *win = &windows[index];
        gpu_cached_x[index] = win->x;
        gpu_cached_y[index] = win->y;
        draw_window(win);
    } else draw_overlays();
    if (!gpu_layer_upload(index, x, y, layer->w, layer->h)) return 0;
    presented_kib += (layer->w * layer->h) >> 8;
    return 1;
}

static int gpu_upload_windows(const int *order, int count)
{
    u32 *background = backbuffer;
    int ok = 1;
    backbuffer = GPU_STAGING;
    gpu_paint_layer = 1;
    gpu_stack_count = 0;
    for (int i = 0; ok && i < count; i++) {
        struct Window *w = &windows[order[i]];
        if (window_visible(w))
            ok = gpu_layer_push(order[i], w->x - GLASS_SHADOW, w->y - GLASS_SHADOW,
                                w->w + 2 * GLASS_SHADOW, w->h + 2 * GLASS_SHADOW + GLASS_DROP);
    }
    if (ok) {
        unsigned y = app_menu_open || tray_open || snap_preview || session_dialog ? 0 : screen_h - TASKBAR_H;
        ok = gpu_layer_push(MAX_WINDOWS, 0, y, screen_w, screen_h - y);
    }
    gpu_paint_layer = 0;
    backbuffer = background;
    if (!ok) gpu_fallback();
    return ok;
}

/* Dragging and the animation benchmark can translate cached surfaces without
 * re-rasterizing them or transferring the whole desktop. Any concurrent
 * non-motion event forces a fresh paint before the next presentation. */
static void gpu_place_windows(u32 now)
{
    for (unsigned i = 0; i < gpu_stack_count; i++) {
        struct gpu_layer *layer = &gpu_stack[i];
        int index = layer->index;
        if (index == MAX_WINDOWS) continue;
        struct Window *w = &windows[index];
        int x = w->x;
        if (pacing_bench_active() && index == active_window && !w->maximized &&
            !w->snapped && drag_window < 0 && !session_dialog)
            x = bench_position(w, now);
        layer->dx = x - gpu_cached_x[index];
        layer->dy = w->y - gpu_cached_y[index];
    }
}
