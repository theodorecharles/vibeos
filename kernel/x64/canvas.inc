/* The Terminal process can paint a bounded surface inside its own window.
 * These two images are kernel-only physical memory below the ELF64 arena.
 * The browser's service table never contains a canvas callback. */
#include "abi.h"
#define CANVAS_W 640
#define CANVAS_H 360
#define CANVAS_PAGE(i) ((u32 *)(0x07c00000u + (unsigned)(i) * 0x100000u))
_Static_assert(CANVAS_W * CANVAS_H * sizeof(u32) <= 0x100000, "canvas extent");
struct CanvasPoint { int x, y; };
static struct {
    int active, visible, dirty, page, stop;
    unsigned draws, color, key_in, key_out, click_in, click_out;
    u8 keys[32];
    struct CanvasPoint clicks[16], last;
} canvas;

static void canvas_ui_reset(void);
static void canvas_reset(void)
{
    k_memset(&canvas, 0, sizeof canvas);
    canvas_ui_reset();
}

static void canvas_span(int x, int y, int end)
{
    if (x < 0) x = 0;
    if (end > CANVAS_W) end = CANVAS_W;
    if (x >= end || (unsigned)y >= CANVAS_H) return;
    u32 *row = CANVAS_PAGE(canvas.page) + y * CANVAS_W;
    for (int i = x; i < end; ++i) row[i] = canvas.color;
}

/* Binary search the circle edge at each visible scanline. Radius and
 * coordinates have been range-checked as unsigned 16-bit arguments. */
static void canvas_circle(int x, int y, unsigned radius)
{
    for (int row = 0; row < CANVAS_H; ++row) {
        unsigned dy = row < y ? y - row : row - y;
        if (dy > radius) continue;
        unsigned limit = radius * radius - dy * dy;
        unsigned lo = 0, hi = radius;
        while (lo < hi) {
            unsigned mid = (hi + lo + 1) / 2;
            if (mid * mid > limit) hi = mid - 1;
            else lo = mid;
        }
        canvas_span(x - (int)lo, row, x + (int)lo + 1);
    }
}

static void canvas_label(unsigned x, unsigned y, const char *text)
{
    for (; *text && x < CANVAS_W; ++text, x += FONT_W) {
        if ((u8)*text < 32 || (u8)*text > 126) continue;
#ifdef SYSTEM_FONT_COUNT
        const u32 *glyph = system_font_glyph((unsigned)(u8)*text);
#else
        const u32 *glyph = font_glyphs[*text - 32];
#endif
        for (unsigned j = 0; j < FONT_H && y + j < CANVAS_H; ++j) {
            u32 *dst = CANVAS_PAGE(canvas.page) + (y + j) * CANVAS_W + x;
            for (unsigned i = 0; i < FONT_W && x + i < CANVAS_W; ++i) {
                unsigned ink = (glyph[j] >> (28 - 4*i)) & 15;
                if (ink) dst[i] = glass_over(dst[i], canvas.color, ink * 17) & 0xffffffu;
            }
        }
    }
}

#include "../ui/native.inc"

static int canvas_call(unsigned op, unsigned a, unsigned b, unsigned c, const char *text)
{
    if (op == VIBE_CANVAS_OPEN) {
        if (canvas.active) return -VIBE_EINVAL;
        if (!memory_usable(0x07c00000u, 0x07e00000u)) return -VIBE_ENOMEM;
        canvas_reset();
        canvas.active = 1;
        canvas.color = 0xffffff;
        k_memset(CANVAS_PAGE(0), 0, CANVAS_W * CANVAS_H * 4);
        return 0;
    }
    if (op >= VIBE_UI_BEGIN && op <= VIBE_UI_END)
        return canvas_ui_op(op, a, b, c, text);
    if (!canvas.active || canvas.stop) return -VIBE_EINVAL;
    switch (op) {
    case VIBE_CANVAS_COLOR: canvas.color = a & 0xffffffu; break;
    case VIBE_CANVAS_RECT:
    case VIBE_CANVAS_CIRCLE:
    case VIBE_CANVAS_TEXT:
        if (canvas.draws >= 512) return -VIBE_ENOSPC;
        canvas.draws++;
        if (op == VIBE_CANVAS_RECT) {
            for (unsigned y = b; y < CANVAS_H && y < b + (c >> 16); ++y)
                canvas_span(a, y, a + (c & 0xffff));
        } else if (op == VIBE_CANVAS_CIRCLE) canvas_circle(a, b, c);
        else canvas_label(a, b, text);
        break;
    case VIBE_CANVAS_SHOW:
        if (!canvas.visible) serial_puts("Canvas: 640x360\n");
        canvas.visible = canvas.dirty = 1;
        canvas.page ^= 1;
        canvas.draws = 0;
        k_memset(CANVAS_PAGE(canvas.page), 0, CANVAS_W * CANVAS_H * 4);
        break;
    case VIBE_CANVAS_KEY:
        return canvas.key_out == canvas.key_in ? 0 : canvas.keys[canvas.key_out++ % 32];
    case VIBE_CANVAS_CLICK:
        if (canvas.click_in == canvas.click_out) return 0;
        canvas.last = canvas.clicks[canvas.click_out++ % 16];
        return 1;
    case VIBE_CANVAS_MOUSE_X: return canvas.last.x;
    case VIBE_CANVAS_MOUSE_Y: return canvas.last.y;
    case VIBE_CANVAS_BLIT: {
        unsigned x = a & 0xffffu, y = a >> 16;
        unsigned w = b & 0xffffu, h = b >> 16;
        const u32 *src = (const u32 *)text;
        if (!src || !w || !h || w > CANVAS_W || h > CANVAS_H ||
            x > CANVAS_W - w || y > CANVAS_H - h) return -VIBE_EINVAL;
        u32 *dst = CANVAS_PAGE(canvas.page) + y * CANVAS_W + x;
        for (unsigned row = 0; row < h; ++row) {
            for (unsigned col = 0; col < w; ++col)
                dst[col] = src[col] & 0xffffffu;
            dst += CANVAS_W;
            src += w;
        }
        break;
    }
    default: return -VIBE_EINVAL;
    }
    return 0;
}

struct CanvasViewport { int x, y, w, h; };
static struct CanvasViewport canvas_view(const struct Window *w)
{
    int width = w->w - 20, height = w->h - TITLEBAR_H - 32;
    int cw = width < CANVAS_W ? width : CANVAS_W;
    if (cw * CANVAS_H > height * CANVAS_W) cw = height * CANVAS_W / CANVAS_H;
    int ch = cw * CANVAS_H / CANVAS_W;
    return (struct CanvasViewport){w->x + 10 + (width-cw)/2,
        w->y + TITLEBAR_H + 6 + (height-ch)/2, cw, ch};
}

static void canvas_draw(struct Window *w)
{
    struct CanvasViewport box = canvas_view(w);
    const u32 *frame = CANVAS_PAGE(canvas.page ^ 1);
    if (box.w < 1 || box.h < 1) return;
    int left = box.x < clip_x ? clip_x - box.x : 0;
    int right = box.x + box.w > clip_right ? clip_right - box.x : box.w;
    if (right > left) for (int j = 0; j < box.h; ++j) {
        if (box.y + j < clip_y || box.y + j >= clip_bottom) continue;
        const u32 *src = frame + (j * CANVAS_H / box.h) * CANVAS_W;
        u32 *dst = backbuffer + (box.y + j) * screen_w + (box.x + left);
        if (box.w == CANVAS_W) k_memcpy(dst, src+left, (right-left)*4);
        else for (int i = left; i < right; ++i) *dst++ = src[i * CANVAS_W / box.w];
    }
    wm_text_fit(w->x + 12, w->y + w->h - 20, w->w - 24,
        "Native app    640 x 360     Esc  Stop and return to Terminal", 0xbde8ff, GLASS_TEXT);
}

static void canvas_pointer(struct Window *w, int x, int y, int buttons)
{
    struct CanvasViewport box = canvas_view(w);
    if (box.w <= 0 || box.h <= 0) return;
    canvas_ui_mouse((x - box.x) * CANVAS_W / box.w,
                    (y - box.y) * CANVAS_H / box.h, buttons);
}

static void canvas_click(struct Window *w, int x, int y)
{
    canvas_pointer(w, x, y, 1);
    struct CanvasViewport box = canvas_view(w);
    if (canvas.click_in - canvas.click_out < 16 && box.w > 0 && box.h > 0 &&
        point_in_rect(x, y, box.x, box.y, box.w, box.h)) {
        canvas.clicks[canvas.click_in++ % 16] = (struct CanvasPoint){
            (x - box.x) * CANVAS_W / box.w, (y - box.y) * CANVAS_H / box.h};
    }
}

static int canvas_key(int key)
{
    if (key == KEY_ESC || (key == 3 && keyboard_ctrl)) { canvas.stop = 1; return 1; }
    if (canvas_ui_key(key)) return 1;
    if (key == KEY_ENTER) key = '\n';
    else if (key == KEY_BACKSPACE) key = '\b';
    else if (key == KEY_TAB) key = '\t';
    else if (key >= 127) return 0;
    if (!canvas.stop && key > 0 && canvas.key_in - canvas.key_out < 32)
        canvas.keys[canvas.key_in++ % 32] = key;
    return 1;
}
