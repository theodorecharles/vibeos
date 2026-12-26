/* One resident texture per window and one for overlays. Smaller machines
 * can also use the post-processing path with a single desktop texture. */
#include "constants.h"
#include "scanout.h"
#include "transport.h"

static int gpu_turn;
static u32 gpu_turn_start;
static u32 cursor_pixels[64 * 64], last_cursor[64 * 64];
static int gpu_cursor_visible, gpu_cursor_soft;
#define GPU_STAGING ((u32 *)0x07000000u)
static struct gpu_layer gpu_stack[GPU_LAYER_COUNT];
static unsigned gpu_stack_count;
static int gpu_cached_x[MAX_WINDOWS], gpu_cached_y[MAX_WINDOWS];
static int gpu_layered;

static void gpu_fallback(void)
{
    desktop_gpu = gpu_turn = gpu_layered = gpu_stack_count = 0;
    frame_invalid = 1;
    serial_puts("GPU: VGA fallback (");
    serial_puts(gpu_error());
    serial_puts(")\n");
}

static void gpu_start(void)
{
    gpu_cursor_visible = gpu_cursor_soft = 0;
    gpu_stack_count = gpu_layered = 0;
    desktop_gpu = gpu_init(screen_w, screen_h, backbuffer);
    if (desktop_gpu && gpu_staging_ready) {
        gpu_layered = gpu_layers_init(GPU_STAGING);
        if (gpu_layered) serial_puts("GPU: per-window textures ready\n");
        else {
            serial_puts("GPU: window texture allocation failed, trying single texture\n");
            desktop_gpu = gpu_init(screen_w, screen_h, backbuffer);
        }
    }
    if (!desktop_gpu) gpu_fallback();
    else serial_puts("GPU: VirGL initialized\n");
}

/* Reuse the last uploaded texture throughout the turn. No repaint or DMA
 * is needed between animation frames unless another event changes a window. */
static float gpu_tilt(void)
{
    unsigned now = platform_ticks_ms();
    if (gpu_turn) {
        u32 dt = now - gpu_turn_start;
        if (dt < 320) {
            float t = 1.f - dt / 320.f;
            return gpu_turn * t * t;
        }
        gpu_turn = 0;
    }
    if (pacing_bench_active()) {
        float t = (int)(now % 2000) / 500.f - 2.f;
        if (t < 0) t = -t;
        t -= 1.f;
        return t * (1.5f - 0.5f*t*t) * 0.45f;
    }
    return 0.f;
}

static int gpu_flip(int x, int y, int w, int h, float tilt)
{
    unsigned uniforms[VIRGL_CONSTANT_WORDS];
    unsigned count = virgl_constants(uniforms, VIRGL_CONSTANT_WORDS, screen_w, screen_h);
    __builtin_memcpy(uniforms + 4, &tilt, sizeof tilt);
    int ok = gpu_stack_count ?
        gpu_layers_present(x, y, w, h, gpu_stack, gpu_stack_count, uniforms, count) :
        gpu_present(x, y, w, h, uniforms, count);
    if (ok) {
        presented_kib += (unsigned)(w * h) >> 8;
        return 1;
    }
    gpu_fallback();
    return 0;
}

static void gpu_pointer_pixel(int x, int y, u32 color)
{
    int u = x - mouse_x + 9, v = y - mouse_y + 9;
    if ((unsigned)u < 22 && (unsigned)v < 26)
        cursor_pixels[v * 64 + u] = 0xff000000u | color;
}

static void draw_cursor(void);
static void term_println(const char *s);

/* Hardware cursor updates use a separate virtqueue. On adapters without
 * cursor support, overlay the sprite only while the GPU samples our buffer.
 * Restore the original pixels so partial damage never bakes a pointer into
 * a window or a blurred panel. */
static int gpu_desktop_frame(int repaint)
{
    int old_x = cursor_drawn_x, old_y = cursor_drawn_y;
    int x = repaint == 1 ? paint_x : 0, y = repaint == 1 ? paint_y : 0;
    int w = repaint == 1 ? paint_right - paint_x : 0;
    int h = repaint == 1 ? paint_bottom - paint_y : 0;
    float tilt = gpu_tilt();
    if (w <= 0 || h <= 0) x = y = w = h = 0;
    k_memset(cursor_pixels, 0, sizeof cursor_pixels);
    draw_cursor();
    if (!gpu_cursor_soft) {
        if ((repaint || tilt || gpu_turn_start) && !gpu_flip(x, y, w, h, tilt))
            return 0;
        if (!gpu_turn) gpu_turn_start = 0;
        int changed = !gpu_cursor_visible;
        for (int i = 0; !changed && i < 26 * 64; i++)
            changed = last_cursor[i] != cursor_pixels[i];
        if ((!changed && old_x == mouse_x && old_y == mouse_y) ||
            (vgpu_cursor(mouse_x, mouse_y, 1, changed ? cursor_pixels : NULL))) {
            if (changed) k_memcpy(last_cursor, cursor_pixels, sizeof cursor_pixels);
            gpu_cursor_visible = 1;
            return 1;
        }
        gpu_cursor_soft = 1;
        serial_puts("GPU: using composited pointer\n");
        if (gpu_layered) {
            gpu_layered = gpu_stack_count = 0;
            frame_invalid = 1;
            return 0;
        }
    }

    u32 under[26 * 22];
    for (int v = 0; v < 26; v++) for (int u = 0; u < 22; u++) {
        unsigned px = mouse_x + u - 9, py = mouse_y + v - 9;
        if (px >= screen_w || py >= screen_h) continue;
        unsigned offset = py * screen_w + px;
        under[v * 22 + u] = backbuffer[offset];
        if (cursor_pixels[v * 64 + u]) backbuffer[offset] = cursor_pixels[v * 64 + u];
    }
    int ok = gpu_flip(0, 0, screen_w, screen_h, tilt);
    for (int v = 0; v < 26; v++) for (int u = 0; u < 22; u++) {
        unsigned px = mouse_x + u - 9, py = mouse_y + v - 9;
        if (px < screen_w && py < screen_h)
            backbuffer[py * screen_w + px] = under[v * 22 + u];
    }
    return ok;
}

static void gpu_snapshot(void)
{
    if (desktop_gpu &&
        gpu_readback((u32 *)SHADOWBUFFER_ADDR, screen_w * screen_h)) {
        term_println("GPU readback ready");
    } else {
        if (desktop_gpu && !gpu_active()) gpu_fallback();
        term_println("GPU readback failed");
    }
}
