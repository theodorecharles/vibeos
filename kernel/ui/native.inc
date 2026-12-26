/* Native x86-64 ELF64 VibeUI widget runtime for VIBE_CANVAS opcodes
 * VIBE_UI_BEGIN (10) through VIBE_UI_END (17).
 *
 * Draws directly into the active 640x360 canvas page (CANVAS_PAGE(canvas.page))
 * so output works identically across QEMU (VGA/VirGL) and VMware Workstation.
 * Supports hosted unit testing by defining VIBE_UI_HOST_TEST before including
 * this file. Keep all kernel static state compact (<= 16 KiB BSS). */

#ifdef VIBE_UI_HOST_TEST
#include "../x64/abi.h"
#ifndef VIBE_UI_HOST_TYPES
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int i32;
#endif
#ifndef NULL
#define NULL ((void *)0)
#endif
#ifndef CANVAS_W
#define CANVAS_W 640
#endif
#ifndef CANVAS_H
#define CANVAS_H 360
#endif
#ifndef FONT_W
#define FONT_W 8
#endif
#ifndef FONT_H
#define FONT_H 12
#endif
#ifndef RGB
#define RGB(r, g, b) ((((u32)(r)) << 16) | (((u32)(g)) << 8) | ((u32)(b)))
#endif
#ifndef KEY_ENTER
#define KEY_ENTER 1001
#define KEY_BACKSPACE 1002
#define KEY_ESC 1003
#define KEY_UP 1005
#define KEY_DOWN 1006
#define KEY_LEFT 1007
#define KEY_RIGHT 1008
#define KEY_TAB 1009
#define KEY_HOME 1021
#define KEY_END 1022
#define KEY_DELETE 1023
#define KEY_PGUP 1024
#define KEY_PGDOWN 1025
#endif
#ifndef VIBE_UI_HOST_HAS_FONT
#include "../font.inc"
#endif
#ifndef VIBE_UI_HOST_HAS_SHIFT
static int keyboard_shift;
#endif
static u32 vibe_ui_host_pages[2][CANVAS_W * CANVAS_H];
static int vibe_ui_host_active;
static int vibe_ui_host_visible;
static int vibe_ui_host_dirty;
static int vibe_ui_host_page;
static int vibe_ui_host_stop;
static unsigned vibe_ui_host_presents;
static u32 vibe_ui_host_accent = 0x1b67b2u;

static inline const u32 *vibe_ui_host_front(void)
{
    return vibe_ui_host_pages[vibe_ui_host_page ^ 1];
}
#endif

#define VIBE_UI_MAX_CONTROLS 96
#define VIBE_UI_MAX_WIDGETS  256
#define VIBE_UI_KEY_QUEUE    16
#define VIBE_UI_SLIDER_STEP  5

/* Optional flags in VIBE_UI_BEGIN argument `a` (bits 0..2: initial cols 1..4). */
#define VIBE_UI_FLAG_LIGHT    0x10u
#define VIBE_UI_FLAG_CONTRAST 0x20u

/* Optional label styles in VIBE_UI_LABEL argument `a`. */
#define VIBE_UI_LABEL_BODY    0u
#define VIBE_UI_LABEL_HEADING 1u
#define VIBE_UI_LABEL_MUTED   2u
#define VIBE_UI_LABEL_ACCENT  3u

/* Optional synthetic Shift+Tab key code (in addition to keyboard_shift + KEY_TAB). */
#define VIBE_UI_KEY_SHIFTTAB  1099

/* 640x360 canvas layout geometry. CONTENT_W = 600 divides evenly by 1, 2, 3, 4
 * columns with COL_GAP = 12 (600, 294, 192, 141 px). */
enum {
    VIBE_UI_HEADER_H   = 38,
    VIBE_UI_VIEW_Y     = 38,
    VIBE_UI_VIEW_H     = CANVAS_H - 38,
    VIBE_UI_CONTENT_X  = 20,
    VIBE_UI_CONTENT_W  = 600,
    VIBE_UI_TOP_PAD    = 14,
    VIBE_UI_BOTTOM_PAD = 14,
    VIBE_UI_COL_GAP    = 12,
    VIBE_UI_ROW_GAP    = 10,
    VIBE_UI_SCROLL_X   = CANVAS_W - 12,
    VIBE_UI_SCROLL_W   = 8,
    VIBE_UI_SCROLL_PAD = 4,
    VIBE_UI_H_LABEL    = 22,
    VIBE_UI_H_HEADING  = 26,
    VIBE_UI_H_BUTTON   = 34,
    VIBE_UI_H_CHECK    = 34,
    VIBE_UI_H_SLIDER   = 46,
    VIBE_UI_H_PROGRESS = 30
};

enum {
    VIBE_UI_CTRL_NONE   = 0,
    VIBE_UI_CTRL_BUTTON = 1,
    VIBE_UI_CTRL_CHECK  = 2,
    VIBE_UI_CTRL_SLIDER = 3
};

struct VibeUiControl {
    int y;          /* content-space Y relative to viewport top (0..) */
    short x, w, h;  /* canvas X and dimensions */
    short track_x;  /* slider track left X in canvas coords */
    short track_w;  /* slider track width in pixels */
    u8 kind;        /* VIBE_UI_CTRL_* */
    u8 pad;
};

struct VibeUiKeyEvent {
    int key;
    u8 shift;
    u8 pad[3];
};

struct VibeUiState {
    int initialized;
    int active;
    int in_frame;
    unsigned frames;
    unsigned flags;

    /* Theme colors for the current frame. */
    u32 c_bg;
    u32 c_header;
    u32 c_surface;
    u32 c_surface_hi;
    u32 c_surface_press;
    u32 c_text;
    u32 c_muted;
    u32 c_border;
    u32 c_border_hi;
    u32 c_accent;
    u32 c_accent_hi;
    u32 c_on_accent;
    u32 c_focus;
    u32 c_track;

    /* Current frame layout cursor. */
    int cols;
    int col;
    int content_y;
    int row_h;
    int content_bottom;
    int widget_count;

    /* Vertical scroll state. */
    int scroll_y;
    int prev_content_h;
    int prev_max_scroll;
    int scroll_drag;

    /* Persistent interaction state across frames. */
    int focus;
    int hovered;
    int active_slider;
    int last_drag_slider;
    int last_drag_x;

    /* Pointer tracking in 640x360 logical canvas coordinates. */
    int mouse_x;
    int mouse_y;
    int mouse_in;
    int mouse_down;
    int click_pending;
    int click_x;
    int click_y;
    int drag_end_x;
    int had_drag;

    /* Keyboard navigation & activation queue. */
    int pending_activate;
    int slider_key_target;
    int slider_key_delta;
    int slider_key_abs;
    unsigned key_head;
    unsigned key_count;
    struct VibeUiKeyEvent keys[VIBE_UI_KEY_QUEUE];

    /* Current and previous frame interactive controls. */
    int cur_count;
    int prev_count;
    struct VibeUiControl cur[VIBE_UI_MAX_CONTROLS];
    struct VibeUiControl prev[VIBE_UI_MAX_CONTROLS];
};

static struct VibeUiState vibe_ui;
_Static_assert(sizeof(vibe_ui) <= 16384u, "vibe_ui static BSS must stay <= 16 KiB");

static inline int vibe_ui_clamp(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static void vibe_ui_zero(void *dst, unsigned bytes)
{
    u8 *p = (u8 *)dst;
    for (unsigned i = 0; i < bytes; ++i) p[i] = 0;
}

static int vibe_ui_strlen(const char *s)
{
    int n = 0;
    while (s[n]) ++n;
    return n;
}

static inline u32 *vibe_ui_fb(void)
{
#ifdef VIBE_UI_HOST_TEST
    return vibe_ui_host_pages[vibe_ui_host_page];
#else
    return CANVAS_PAGE(canvas.page);
#endif
}

static inline int vibe_ui_is_stopped(void)
{
#ifdef VIBE_UI_HOST_TEST
    return vibe_ui_host_stop != 0;
#else
    return canvas.stop != 0;
#endif
}

static inline int vibe_ui_is_open(void)
{
#ifdef VIBE_UI_HOST_TEST
    return vibe_ui_host_active != 0;
#else
    return canvas.active != 0;
#endif
}

static inline u32 vibe_ui_accent(void)
{
#ifdef VIBE_UI_HOST_TEST
    return vibe_ui_host_accent & 0xffffffu;
#else
    return accent_color() & 0xffffffu;
#endif
}

static inline u32 vibe_ui_mix(u32 a, u32 b, unsigned opacity)
{
    unsigned inv = 256u - opacity;
    u32 rb = (a & 0xff00ffu) * inv + (b & 0xff00ffu) * opacity;
    u32 g  = (a & 0x00ff00u) * inv + (b & 0x00ff00u) * opacity;
    return ((rb >> 8) & 0xff00ffu) | ((g >> 8) & 0x00ff00u);
}

static u32 vibe_ui_shade(u32 c, int delta)
{
    int r = (int)((c >> 16) & 0xffu) + delta;
    int g = (int)((c >> 8) & 0xffu) + delta;
    int b = (int)(c & 0xffu) + delta;
    return RGB(vibe_ui_clamp(r, 0, 255),
               vibe_ui_clamp(g, 0, 255),
               vibe_ui_clamp(b, 0, 255));
}

static void vibe_ui_fill_clip(int x, int y, int w, int h, u32 color, int cy0, int cy1)
{
    if (w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int x1 = x + w > CANVAS_W ? CANVAS_W : x + w;
    int y0 = y < cy0 ? cy0 : y;
    int y1 = y + h > cy1 ? cy1 : y + h;
    if (y0 < 0) y0 = 0;
    if (y1 > CANVAS_H) y1 = CANVAS_H;
    if (x0 >= x1 || y0 >= y1) return;
    u32 rgb = color & 0xffffffu;
    u32 *fb = vibe_ui_fb();
    for (int py = y0; py < y1; ++py) {
        u32 *row = fb + py * CANVAS_W;
        for (int px = x0; px < x1; ++px) row[px] = rgb;
    }
}

static void vibe_ui_rect_clip(int x, int y, int w, int h, u32 color, int cy0, int cy1)
{
    if (w <= 0 || h <= 0) return;
    vibe_ui_fill_clip(x, y, w, 1, color, cy0, cy1);
    if (h > 1) vibe_ui_fill_clip(x, y + h - 1, w, 1, color, cy0, cy1);
    if (h > 2) {
        vibe_ui_fill_clip(x, y + 1, 1, h - 2, color, cy0, cy1);
        if (w > 1) vibe_ui_fill_clip(x + w - 1, y + 1, 1, h - 2, color, cy0, cy1);
    }
}

static int vibe_ui_corner_inset(int row, int radius)
{
    if (row >= radius || radius <= 0) return 0;
    int x = 0;
    int dy = 2 * (radius - row) - 1;
    int rr = 4 * radius * radius;
    while (x < radius) {
        int dx = 2 * (radius - x) - 1;
        if (dx * dx + dy * dy <= rr) break;
        ++x;
    }
    return x;
}

static void vibe_ui_round_panel(int x, int y, int w, int h, int radius,
                                u32 fill, u32 border, int highlight, int cy0, int cy1)
{
    if (w <= 0 || h <= 0) return;
    if (radius * 2 > w) radius = w / 2;
    if (radius * 2 > h) radius = h / 2;
    int y0 = cy0 < 0 ? 0 : cy0;
    int y1 = cy1 > CANVAS_H ? CANVAS_H : cy1;
    u32 rgb_fill = fill & 0xffffffu;
    u32 rgb_border = border & 0xffffffu;
    u32 rgb_hi = vibe_ui_shade(rgb_fill, 14);
    u32 *fb = vibe_ui_fb();

    for (int j = 0; j < h; ++j) {
        int py = y + j;
        if (py < y0 || py >= y1) continue;
        int d = j < h / 2 ? j : h - 1 - j;
        int in = vibe_ui_corner_inset(d, radius);
        int left = x + in;
        int right = x + w - in;
        if (left >= right) continue;
        u32 *row = fb + py * CANVAS_W;

        if (j == 0 || j == h - 1) {
            int s = left < 0 ? 0 : left;
            int e = right > CANVAS_W ? CANVAS_W : right;
            for (int px = s; px < e; ++px) row[px] = rgb_border;
            continue;
        }

        int prev_d = j < h / 2 ? j - 1 : h - 2 - j;
        int prev_in = prev_d >= 0 ? vibe_ui_corner_inset(prev_d, radius) : in;
        int edge = prev_in > in ? prev_in - in : 1;
        int inner_l = left + edge;
        int inner_r = right - edge;
        if (inner_l > inner_r) {
            inner_l = left + (right - left) / 2;
            inner_r = inner_l;
        }

        u32 inner_col = (highlight && j == 1) ? rgb_hi : rgb_fill;
        int s = left < 0 ? 0 : left;
        int e = inner_l > CANVAS_W ? CANVAS_W : inner_l;
        for (int px = s; px < e; ++px) row[px] = rgb_border;

        s = inner_l < 0 ? 0 : inner_l;
        e = inner_r > CANVAS_W ? CANVAS_W : inner_r;
        for (int px = s; px < e; ++px) row[px] = inner_col;

        s = inner_r < 0 ? 0 : inner_r;
        e = right > CANVAS_W ? CANVAS_W : right;
        for (int px = s; px < e; ++px) row[px] = rgb_border;
    }
}

static void vibe_ui_draw_char_clip(int x, int y, char ch, u32 fg,
                                   int cx0, int cx1, int cy0, int cy1)
{
    u8 uc = (u8)ch;
    if (uc < 32u || uc > 126u) return;
    if (cx0 < 0) cx0 = 0;
    if (cx1 > CANVAS_W) cx1 = CANVAS_W;
    if (cy0 < 0) cy0 = 0;
    if (cy1 > CANVAS_H) cy1 = CANVAS_H;
    if (x + FONT_W <= cx0 || x >= cx1 || y + FONT_H <= cy0 || y >= cy1) return;

    const u32 *glyph = font_glyphs[uc - 32u];
    u32 *fb = vibe_ui_fb();
    u32 rgb = fg & 0xffffffu;
    for (int j = 0; j < FONT_H; ++j) {
        int py = y + j;
        if (py < cy0 || py >= cy1) continue;
        u32 bits = glyph[j];
        if (!bits) continue;
        u32 *row = fb + py * CANVAS_W;
        for (int i = 0; i < FONT_W; ++i) {
            int px = x + i;
            if (px < cx0 || px >= cx1) continue;
            unsigned ink = (bits >> (28 - 4 * i)) & 15u;
            if (ink == 15u) row[px] = rgb;
            else if (ink) row[px] = vibe_ui_mix(row[px], rgb, ink * 17u);
        }
    }
}

static void vibe_ui_draw_text_clip(int x, int y, const char *text, u32 fg,
                                   int max_w, int cy0, int cy1)
{
    if (!text || max_w < FONT_W) return;
    int len = vibe_ui_strlen(text);
    int max_chars = max_w / FONT_W;
    int cx0 = x < 0 ? 0 : x;
    int cx1 = x + max_w > CANVAS_W ? CANVAS_W : x + max_w;
    if (len <= max_chars) {
        for (int i = 0; i < len; ++i)
            vibe_ui_draw_char_clip(x + i * FONT_W, y, text[i], fg, cx0, cx1, cy0, cy1);
        return;
    }
    if (max_chars >= 3) {
        int keep = max_chars - 2;
        for (int i = 0; i < keep; ++i)
            vibe_ui_draw_char_clip(x + i * FONT_W, y, text[i], fg, cx0, cx1, cy0, cy1);
        vibe_ui_draw_char_clip(x + keep * FONT_W, y, '.', fg, cx0, cx1, cy0, cy1);
        vibe_ui_draw_char_clip(x + (keep + 1) * FONT_W, y, '.', fg, cx0, cx1, cy0, cy1);
    } else {
        for (int i = 0; i < max_chars; ++i)
            vibe_ui_draw_char_clip(x + i * FONT_W, y, text[i], fg, cx0, cx1, cy0, cy1);
    }
}

static void vibe_ui_draw_checkmark(int x, int y, u32 fg, int cy0, int cy1)
{
    /* Crisp 2px-thick checkmark inside an 18x18 checkbox at (x, y). */
    for (int i = 0; i < 4; ++i)
        vibe_ui_fill_clip(x + 4 + i, y + 9 + i, 1, 2, fg, cy0, cy1);
    for (int i = 0; i < 8; ++i)
        vibe_ui_fill_clip(x + 7 + i, y + 12 - i, 1, 2, fg, cy0, cy1);
}

static int vibe_ui_fmt_uint(char *buf, unsigned val)
{
    char tmp[12];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (val % 10u));
        val /= 10u;
    } while (val);
    for (int i = 0; i < n; ++i) buf[i] = tmp[n - 1 - i];
    buf[n] = '\0';
    return n;
}

static void vibe_ui_setup_palette(unsigned flags)
{
    u32 acc = vibe_ui_accent();
    if (flags & VIBE_UI_FLAG_CONTRAST) {
        vibe_ui.c_bg            = 0x000000u;
        vibe_ui.c_header        = 0x000000u;
        vibe_ui.c_surface       = 0x000000u;
        vibe_ui.c_surface_hi    = 0x003b66u;
        vibe_ui.c_surface_press = 0xffff00u;
        vibe_ui.c_text          = 0xffffffu;
        vibe_ui.c_muted         = 0xe5e5e5u;
        vibe_ui.c_border        = 0xffffffu;
        vibe_ui.c_border_hi     = 0xffff00u;
        vibe_ui.c_accent        = 0xffff00u;
        vibe_ui.c_accent_hi     = 0xffff80u;
        vibe_ui.c_on_accent     = 0x000000u;
        vibe_ui.c_focus         = 0x00ffffu;
        vibe_ui.c_track         = 0x262626u;
    } else if (flags & VIBE_UI_FLAG_LIGHT) {
        vibe_ui.c_bg            = 0xf3f6f7u;
        vibe_ui.c_header        = 0xe6edf2u;
        vibe_ui.c_surface       = 0xffffffu;
        vibe_ui.c_surface_hi    = 0xe2eef8u;
        vibe_ui.c_surface_press = acc;
        vibe_ui.c_text          = 0x142a3au;
        vibe_ui.c_muted         = 0x506172u;
        vibe_ui.c_border        = 0xb6c6d4u;
        vibe_ui.c_border_hi     = vibe_ui_shade(acc, -12);
        vibe_ui.c_accent        = acc;
        vibe_ui.c_accent_hi     = vibe_ui_shade(acc, 28);
        vibe_ui.c_on_accent     = 0xffffffu;
        vibe_ui.c_focus         = vibe_ui_mix(acc, 0x00d0ffu, 72u);
        vibe_ui.c_track         = 0xd5dfe8u;
    } else {
        /* Default dark VibeUI theme matching kernel/ui/core.inc VUI_DARK. */
        vibe_ui.c_bg            = 0x101c30u;
        vibe_ui.c_header        = 0x16243cu;
        vibe_ui.c_surface       = 0x202f49u;
        vibe_ui.c_surface_hi    = 0x2c4061u;
        vibe_ui.c_surface_press = acc;
        vibe_ui.c_text          = 0xf4f8ffu;
        vibe_ui.c_muted         = 0xb7c9dfu;
        vibe_ui.c_border        = 0x526884u;
        vibe_ui.c_border_hi     = vibe_ui_mix(acc, 0xffffffu, 72u);
        vibe_ui.c_accent        = acc;
        vibe_ui.c_accent_hi     = vibe_ui_mix(acc, 0xffffffu, 96u);
        vibe_ui.c_on_accent     = 0xffffffu;
        vibe_ui.c_focus         = vibe_ui_mix(acc, 0x99e8ffu, 148u);
        vibe_ui.c_track         = 0x132035u;
    }
}

static void canvas_ui_reset(void)
{
    vibe_ui_zero(&vibe_ui, sizeof(vibe_ui));
    vibe_ui.initialized       = 1;
    vibe_ui.cols              = 1;
    vibe_ui.focus             = -1;
    vibe_ui.hovered           = -1;
    vibe_ui.active_slider     = -1;
    vibe_ui.last_drag_slider  = -1;
    vibe_ui.pending_activate  = -1;
    vibe_ui.slider_key_target = -1;
    vibe_ui.slider_key_abs    = -1;
#ifdef VIBE_UI_HOST_TEST
    vibe_ui_host_active   = 0;
    vibe_ui_host_visible  = 0;
    vibe_ui_host_dirty    = 0;
    vibe_ui_host_page     = 0;
    vibe_ui_host_stop     = 0;
    vibe_ui_host_presents = 0;
    vibe_ui_zero(vibe_ui_host_pages, sizeof(vibe_ui_host_pages));
#endif
}

static inline int canvas_ui_active(void)
{
    return vibe_ui.initialized && vibe_ui.active;
}

static int canvas_ui_scroll(int delta)
{
    if (!vibe_ui.initialized) canvas_ui_reset();
    if (!vibe_ui.active || vibe_ui.prev_max_scroll <= 0) return 0;
    int old = vibe_ui.scroll_y;
    int next = vibe_ui_clamp(old + delta, 0, vibe_ui.prev_max_scroll);
    vibe_ui.scroll_y = next;
    return next != old;
}

static void vibe_ui_ensure_visible(int idx)
{
    if (idx < 0 || idx >= vibe_ui.prev_count || vibe_ui.prev_max_scroll <= 0) return;
    int cy = vibe_ui.prev[idx].y;
    int ch = vibe_ui.prev[idx].h;
    if (cy - VIBE_UI_TOP_PAD < vibe_ui.scroll_y)
        vibe_ui.scroll_y = cy - VIBE_UI_TOP_PAD;
    else if (cy + ch + VIBE_UI_BOTTOM_PAD > vibe_ui.scroll_y + VIBE_UI_VIEW_H)
        vibe_ui.scroll_y = cy + ch + VIBE_UI_BOTTOM_PAD - VIBE_UI_VIEW_H;
    vibe_ui.scroll_y = vibe_ui_clamp(vibe_ui.scroll_y, 0, vibe_ui.prev_max_scroll);
}

static void canvas_ui_mouse(int x, int y, int buttons)
{
    if (!vibe_ui.initialized) canvas_ui_reset();
    int down = (buttons & 1) ? 1 : 0;
    int prev_down = vibe_ui.mouse_down;

    vibe_ui.mouse_x = x;
    vibe_ui.mouse_y = y;
    vibe_ui.mouse_in = (x >= 0 && x < CANVAS_W && y >= 0 && y < CANVAS_H);
    vibe_ui.mouse_down = down;

    if (down && !prev_down) {
        vibe_ui.click_pending    = 1;
        vibe_ui.click_x          = x;
        vibe_ui.click_y          = y;
        vibe_ui.drag_end_x       = x;
        vibe_ui.had_drag         = 0;
        vibe_ui.last_drag_slider = -1;
    } else if (down && prev_down) {
        if (x != vibe_ui.click_x || y != vibe_ui.click_y)
            vibe_ui.had_drag = 1;
        vibe_ui.drag_end_x = x;
    } else if (!down && prev_down) {
        vibe_ui.drag_end_x = x;
        if (vibe_ui.active_slider >= 0) {
            vibe_ui.last_drag_slider = vibe_ui.active_slider;
            vibe_ui.last_drag_x      = x;
            vibe_ui.active_slider    = -1;
        }
        vibe_ui.scroll_drag = 0;
    }
}

static int canvas_ui_key(int key)
{
    if (!vibe_ui.initialized) canvas_ui_reset();
    if (!vibe_ui.active) return 0;

    int shift = keyboard_shift ? 1 : 0;
    if (key == VIBE_UI_KEY_SHIFTTAB) {
        key = KEY_TAB;
        shift = 1;
    } else if (key == '\t') {
        key = KEY_TAB;
    } else if (key == '\n' || key == '\r') {
        key = KEY_ENTER;
    }

    switch (key) {
    case KEY_TAB:
    case KEY_UP:
    case KEY_DOWN:
    case KEY_LEFT:
    case KEY_RIGHT:
    case KEY_ENTER:
    case ' ':
    case KEY_HOME:
    case KEY_END:
    case KEY_PGUP:
    case KEY_PGDOWN:
        if (vibe_ui.key_count < VIBE_UI_KEY_QUEUE) {
            unsigned slot = (vibe_ui.key_head + vibe_ui.key_count) % VIBE_UI_KEY_QUEUE;
            vibe_ui.keys[slot].key = key;
            vibe_ui.keys[slot].shift = (u8)shift;
            vibe_ui.key_count++;
        }
        return 1;
    default:
        return 0;
    }
}

static void vibe_ui_scroll_from_y(int my)
{
    if (vibe_ui.prev_max_scroll <= 0 || vibe_ui.prev_content_h <= VIBE_UI_VIEW_H) return;
    int track_y = VIBE_UI_VIEW_Y + VIBE_UI_SCROLL_PAD;
    int track_h = VIBE_UI_VIEW_H - 2 * VIBE_UI_SCROLL_PAD;
    int thumb_h = track_h * VIBE_UI_VIEW_H / vibe_ui.prev_content_h;
    thumb_h = vibe_ui_clamp(thumb_h, 24, track_h);
    int avail = track_h - thumb_h;
    if (avail <= 0) {
        vibe_ui.scroll_y = 0;
        return;
    }
    int rel = vibe_ui_clamp(my - (track_y + thumb_h / 2), 0, avail);
    vibe_ui.scroll_y = (rel * vibe_ui.prev_max_scroll + avail / 2) / avail;
}

static void vibe_ui_step_focus(int dir)
{
    int n = vibe_ui.prev_count;
    if (n <= 0) {
        vibe_ui.focus = -1;
        return;
    }
    if (dir > 0) {
        if (vibe_ui.focus < 0 || vibe_ui.focus >= n - 1) vibe_ui.focus = 0;
        else vibe_ui.focus++;
    } else {
        if (vibe_ui.focus <= 0 || vibe_ui.focus >= n) vibe_ui.focus = n - 1;
        else vibe_ui.focus--;
    }
    vibe_ui_ensure_visible(vibe_ui.focus);
}

static void vibe_ui_process_keys(void)
{
    /* Wait until at least one frame has registered controls before consuming
     * focus/activation keys, so keys queued before frame 1 are never dropped. */
    if (vibe_ui.frames == 0) return;

    while (vibe_ui.key_count > 0) {
        struct VibeUiKeyEvent ev = vibe_ui.keys[vibe_ui.key_head];
        int k = ev.key;
        int sh = ev.shift;

        /* Preserve a second activation or a different slider adjustment for
         * the next frame instead of overwriting pending state. */
        if ((k == KEY_ENTER || k == ' ') && vibe_ui.pending_activate >= 0) break;
        if ((k == KEY_LEFT || k == KEY_RIGHT || k == KEY_HOME || k == KEY_END) &&
            vibe_ui.focus >= 0 && vibe_ui.focus < vibe_ui.prev_count &&
            vibe_ui.prev[vibe_ui.focus].kind == VIBE_UI_CTRL_SLIDER &&
            vibe_ui.slider_key_target >= 0 && vibe_ui.slider_key_target != vibe_ui.focus) {
            break;
        }

        vibe_ui.key_head = (vibe_ui.key_head + 1u) % VIBE_UI_KEY_QUEUE;
        vibe_ui.key_count--;

        if (vibe_ui.prev_count <= 0) {
            if (k == KEY_UP) canvas_ui_scroll(-28);
            else if (k == KEY_DOWN) canvas_ui_scroll(28);
            else if (k == KEY_PGUP) canvas_ui_scroll(-(VIBE_UI_VIEW_H - 40));
            else if (k == KEY_PGDOWN) canvas_ui_scroll(VIBE_UI_VIEW_H - 40);
            else if (k == KEY_HOME) vibe_ui.scroll_y = 0;
            else if (k == KEY_END) vibe_ui.scroll_y = vibe_ui.prev_max_scroll;
            continue;
        }

        int focused_slider = (vibe_ui.focus >= 0 && vibe_ui.focus < vibe_ui.prev_count &&
                              vibe_ui.prev[vibe_ui.focus].kind == VIBE_UI_CTRL_SLIDER);

        switch (k) {
        case KEY_TAB:
            vibe_ui_step_focus(sh ? -1 : 1);
            break;
        case KEY_UP:
            vibe_ui_step_focus(-1);
            break;
        case KEY_DOWN:
            vibe_ui_step_focus(1);
            break;
        case KEY_LEFT:
        case KEY_RIGHT:
            if (focused_slider) {
                int step = sh ? 1 : VIBE_UI_SLIDER_STEP;
                vibe_ui.slider_key_target = vibe_ui.focus;
                vibe_ui.slider_key_delta += (k == KEY_RIGHT) ? step : -step;
            } else {
                vibe_ui_step_focus(k == KEY_RIGHT ? 1 : -1);
            }
            break;
        case KEY_ENTER:
        case ' ':
            if (vibe_ui.focus >= 0 && vibe_ui.focus < vibe_ui.prev_count) {
                u8 kind = vibe_ui.prev[vibe_ui.focus].kind;
                if (kind == VIBE_UI_CTRL_BUTTON || kind == VIBE_UI_CTRL_CHECK) {
                    vibe_ui.pending_activate = vibe_ui.focus;
                    return;
                }
            }
            break;
        case KEY_HOME:
            if (focused_slider) {
                vibe_ui.slider_key_target = vibe_ui.focus;
                vibe_ui.slider_key_abs    = 0;
                vibe_ui.slider_key_delta  = 0;
            } else {
                vibe_ui.scroll_y = 0;
                vibe_ui.focus = 0;
            }
            break;
        case KEY_END:
            if (focused_slider) {
                vibe_ui.slider_key_target = vibe_ui.focus;
                vibe_ui.slider_key_abs    = 100;
                vibe_ui.slider_key_delta  = 0;
            } else {
                vibe_ui.scroll_y = vibe_ui.prev_max_scroll;
                vibe_ui.focus = vibe_ui.prev_count - 1;
            }
            break;
        case KEY_PGUP:
            canvas_ui_scroll(-(VIBE_UI_VIEW_H - 40));
            break;
        case KEY_PGDOWN:
            canvas_ui_scroll(VIBE_UI_VIEW_H - 40);
            break;
        default:
            break;
        }
    }
}

static void vibe_ui_finish_row(void)
{
    if (vibe_ui.col > 0) {
        vibe_ui.content_y += vibe_ui.row_h + VIBE_UI_ROW_GAP;
        vibe_ui.col = 0;
        vibe_ui.row_h = 0;
    }
}

static void vibe_ui_alloc_cell(int h, int *out_x, int *out_cy, int *out_w)
{
    int cols = vibe_ui.cols;
    int col_w = (VIBE_UI_CONTENT_W - (cols - 1) * VIBE_UI_COL_GAP) / cols;
    int x = VIBE_UI_CONTENT_X + vibe_ui.col * (col_w + VIBE_UI_COL_GAP);
    int cy = vibe_ui.content_y;

    *out_x = x;
    *out_cy = cy;
    *out_w = col_w;

    if (h > vibe_ui.row_h) vibe_ui.row_h = h;
    if (cy + h > vibe_ui.content_bottom) vibe_ui.content_bottom = cy + h;

    vibe_ui.col++;
    if (vibe_ui.col >= cols) {
        vibe_ui.content_y += vibe_ui.row_h + VIBE_UI_ROW_GAP;
        vibe_ui.col = 0;
        vibe_ui.row_h = 0;
    }
}

static int vibe_ui_hit_visible(int px, int py, int rx, int sy, int rw, int rh)
{
    int vis_y0 = sy < VIBE_UI_VIEW_Y ? VIBE_UI_VIEW_Y : sy;
    int vis_y1 = sy + rh > CANVAS_H ? CANVAS_H : sy + rh;
    if (vis_y0 >= vis_y1) return 0;
    return px >= rx && px < rx + rw && py >= vis_y0 && py < vis_y1;
}

static int vibe_ui_slider_from_x(int mx, int track_x, int track_w)
{
    if (track_w <= 1) return 0;
    int rel = mx - track_x;
    if (rel <= 0) return 0;
    if (rel >= track_w - 1) return 100;
    return (rel * 100 + (track_w - 1) / 2) / (track_w - 1);
}

static void vibe_ui_draw_header(const char *title)
{
    vibe_ui_fill_clip(0, 0, CANVAS_W, VIBE_UI_HEADER_H, vibe_ui.c_header, 0, VIBE_UI_HEADER_H);
    vibe_ui_fill_clip(0, 0, CANVAS_W, 2, vibe_ui.c_accent, 0, VIBE_UI_HEADER_H);
    vibe_ui_fill_clip(0, VIBE_UI_HEADER_H - 1, CANVAS_W, 1, vibe_ui.c_border, 0, VIBE_UI_HEADER_H);
    vibe_ui_fill_clip(14, 10, 4, 18, vibe_ui.c_accent, 0, VIBE_UI_HEADER_H);

    int tag_w = 6 * FONT_W;
    int tag_x = CANVAS_W - 14 - tag_w;
    int title_max = tag_x - 36;
    if (title && title[0]) {
        vibe_ui_draw_text_clip(26, 13, title, vibe_ui.c_text, title_max, 0, VIBE_UI_HEADER_H);
    } else {
        vibe_ui_draw_text_clip(26, 13, "VibeUI", vibe_ui.c_muted, title_max, 0, VIBE_UI_HEADER_H);
    }
    if (title && title[0]) {
        vibe_ui_draw_text_clip(tag_x, 13, "VibeUI", vibe_ui.c_muted, tag_w, 0, VIBE_UI_HEADER_H);
    }
}

static void vibe_ui_draw_focus_ring(void)
{
    int f = vibe_ui.focus;
    if (f < 0 || f >= vibe_ui.cur_count) return;
    const struct VibeUiControl *c = &vibe_ui.cur[f];
    int sy = VIBE_UI_VIEW_Y + c->y - vibe_ui.scroll_y;
    if (sy + c->h <= VIBE_UI_VIEW_Y || sy >= CANVAS_H) return;

    vibe_ui_rect_clip(c->x - 2, sy - 2, c->w + 4, c->h + 4,
                      vibe_ui.c_focus, VIBE_UI_VIEW_Y, CANVAS_H);
    vibe_ui_rect_clip(c->x - 1, sy - 1, c->w + 2, c->h + 2,
                      vibe_ui.c_focus, VIBE_UI_VIEW_Y, CANVAS_H);
}

static void vibe_ui_draw_scrollbar(int content_h, int max_scroll)
{
    if (max_scroll <= 0 || content_h <= VIBE_UI_VIEW_H) return;
    int track_x = VIBE_UI_SCROLL_X;
    int track_y = VIBE_UI_VIEW_Y + VIBE_UI_SCROLL_PAD;
    int track_w = VIBE_UI_SCROLL_W;
    int track_h = VIBE_UI_VIEW_H - 2 * VIBE_UI_SCROLL_PAD;
    int thumb_h = track_h * VIBE_UI_VIEW_H / content_h;
    thumb_h = vibe_ui_clamp(thumb_h, 24, track_h);
    int thumb_y = track_y;
    if (track_h > thumb_h)
        thumb_y += (track_h - thumb_h) * vibe_ui.scroll_y / max_scroll;

    int hot = vibe_ui.scroll_drag ||
              (vibe_ui.mouse_in && vibe_ui.mouse_x >= CANVAS_W - 16 &&
               vibe_ui.mouse_y >= VIBE_UI_VIEW_Y);
    u32 thumb_col = vibe_ui.scroll_drag ? vibe_ui.c_accent
                  : hot ? vibe_ui.c_accent_hi : vibe_ui.c_border;

    vibe_ui_round_panel(track_x, track_y, track_w, track_h, 3,
                        vibe_ui.c_track, vibe_ui.c_border, 0,
                        VIBE_UI_VIEW_Y, CANVAS_H);
    vibe_ui_round_panel(track_x + 1, thumb_y, track_w - 2, thumb_h, 2,
                        thumb_col, thumb_col, 0,
                        VIBE_UI_VIEW_Y, CANVAS_H);
}

static int vibe_ui_begin(unsigned a, const char *title)
{
    if (!title) return -VIBE_EINVAL;
    if (!vibe_ui.initialized) canvas_ui_reset();
    if (vibe_ui_is_stopped()) return -VIBE_EINVAL;

    if (!vibe_ui_is_open()) {
#ifdef VIBE_UI_HOST_TEST
        canvas_ui_reset();
        vibe_ui_host_active = 1;
#else
        if (!memory_usable(0x07c00000u, 0x07e00000u)) return -VIBE_ENOMEM;
        canvas_reset();
        canvas.active = 1;
        canvas.color = 0xffffffu;
#endif
    }

    vibe_ui.active = 1;
    vibe_ui.in_frame = 1;
    vibe_ui.flags = a;
    vibe_ui_setup_palette(a);

    /* Scrollbar click/drag handling before painting this frame. */
    if (vibe_ui.prev_max_scroll > 0) {
        if (vibe_ui.click_pending &&
            vibe_ui.click_x >= CANVAS_W - 16 && vibe_ui.click_x < CANVAS_W &&
            vibe_ui.click_y >= VIBE_UI_VIEW_Y && vibe_ui.click_y < CANVAS_H) {
            vibe_ui.click_pending = 0;
            vibe_ui.scroll_drag = vibe_ui.mouse_down ? 1 : 0;
            vibe_ui_scroll_from_y(vibe_ui.mouse_down ? vibe_ui.mouse_y : vibe_ui.click_y);
        } else if (vibe_ui.scroll_drag && vibe_ui.mouse_down) {
            vibe_ui_scroll_from_y(vibe_ui.mouse_y);
        }
    } else {
        vibe_ui.scroll_drag = 0;
    }

    vibe_ui_process_keys();

    /* Clear canvas surface and paint fixed header bar. */
    vibe_ui_fill_clip(0, 0, CANVAS_W, CANVAS_H, vibe_ui.c_bg, 0, CANVAS_H);
    vibe_ui_draw_header(title);

    /* Reset frame layout cursor. */
    unsigned col_arg = a & 0x7u;
    vibe_ui.cols = (col_arg >= 1u && col_arg <= 4u) ? (int)col_arg : 1;
    vibe_ui.col = 0;
    vibe_ui.content_y = VIBE_UI_TOP_PAD;
    vibe_ui.row_h = 0;
    vibe_ui.content_bottom = VIBE_UI_TOP_PAD;
    vibe_ui.widget_count = 0;
    vibe_ui.cur_count = 0;
    vibe_ui.hovered = -1;
    return 0;
}

static int vibe_ui_label(unsigned style, const char *text)
{
    if (!text) return -VIBE_EINVAL;
    if (vibe_ui.widget_count >= VIBE_UI_MAX_WIDGETS) return -VIBE_ENOSPC;
    vibe_ui.widget_count++;

    int h = (style == VIBE_UI_LABEL_HEADING) ? VIBE_UI_H_HEADING : VIBE_UI_H_LABEL;
    int rx, cy, rw;
    vibe_ui_alloc_cell(h, &rx, &cy, &rw);
    int sy = VIBE_UI_VIEW_Y + cy - vibe_ui.scroll_y;
    if (sy + h <= VIBE_UI_VIEW_Y || sy >= CANVAS_H) return 0;

    u32 fg = vibe_ui.c_text;
    if (style == VIBE_UI_LABEL_MUTED) fg = vibe_ui.c_muted;
    else if (style == VIBE_UI_LABEL_ACCENT) fg = vibe_ui.c_accent_hi;

    int ty = sy + (h - FONT_H) / 2;
    vibe_ui_draw_text_clip(rx + 2, ty, text, fg, rw - 4, VIBE_UI_VIEW_Y, CANVAS_H);
    if (style == VIBE_UI_LABEL_HEADING) {
        vibe_ui_draw_text_clip(rx + 3, ty, text, fg, rw - 5, VIBE_UI_VIEW_Y, CANVAS_H);
        vibe_ui_fill_clip(rx, sy + h - 2, rw, 1, vibe_ui.c_border, VIBE_UI_VIEW_Y, CANVAS_H);
    }
    return 0;
}

static int vibe_ui_button(const char *text)
{
    if (!text) return -VIBE_EINVAL;
    if (vibe_ui.cur_count >= VIBE_UI_MAX_CONTROLS ||
        vibe_ui.widget_count >= VIBE_UI_MAX_WIDGETS)
        return -VIBE_ENOSPC;

    int idx = vibe_ui.cur_count++;
    vibe_ui.widget_count++;

    int rx, cy, rw;
    int rh = VIBE_UI_H_BUTTON;
    vibe_ui_alloc_cell(rh, &rx, &cy, &rw);
    vibe_ui.cur[idx] = (struct VibeUiControl){
        cy, (short)rx, (short)rw, (short)rh, 0, 0, VIBE_UI_CTRL_BUTTON, 0
    };

    int sy = VIBE_UI_VIEW_Y + cy - vibe_ui.scroll_y;
    int hovered = (vibe_ui.mouse_in && vibe_ui.active_slider < 0 && !vibe_ui.scroll_drag &&
                   vibe_ui_hit_visible(vibe_ui.mouse_x, vibe_ui.mouse_y, rx, sy, rw, rh));
    if (hovered) vibe_ui.hovered = idx;

    int activated = 0;
    if (vibe_ui.click_pending &&
        vibe_ui_hit_visible(vibe_ui.click_x, vibe_ui.click_y, rx, sy, rw, rh)) {
        activated = 1;
        vibe_ui.click_pending = 0;
        vibe_ui.focus = idx;
    } else if (vibe_ui.pending_activate == idx) {
        activated = 1;
        vibe_ui.pending_activate = -1;
    }

    if (sy + rh > VIBE_UI_VIEW_Y && sy < CANVAS_H) {
        int pressed = activated || (hovered && vibe_ui.mouse_down);
        u32 bg = pressed ? vibe_ui.c_surface_press
               : hovered ? vibe_ui.c_surface_hi : vibe_ui.c_surface;
        u32 border = pressed ? vibe_ui.c_accent_hi
                   : (hovered || vibe_ui.focus == idx) ? vibe_ui.c_border_hi : vibe_ui.c_border;
        u32 fg = pressed ? vibe_ui.c_on_accent : vibe_ui.c_text;
        int hi = !(vibe_ui.flags & VIBE_UI_FLAG_CONTRAST);

        vibe_ui_round_panel(rx, sy, rw, rh, 4, bg, border, hi, VIBE_UI_VIEW_Y, CANVAS_H);

        int text_max = rw - 16;
        int len = vibe_ui_strlen(text);
        int tw = len * FONT_W;
        if (tw > text_max) tw = text_max;
        int tx = rx + (rw - tw) / 2;
        if (tx < rx + 8) tx = rx + 8;
        int ty = sy + (rh - FONT_H) / 2;
        vibe_ui_draw_text_clip(tx, ty, text, fg, text_max, VIBE_UI_VIEW_Y, CANVAS_H);
    }

    return activated;
}

static int vibe_ui_check(unsigned a, const char *text)
{
    if (!text) return -VIBE_EINVAL;
    if (vibe_ui.cur_count >= VIBE_UI_MAX_CONTROLS ||
        vibe_ui.widget_count >= VIBE_UI_MAX_WIDGETS)
        return -VIBE_ENOSPC;

    int idx = vibe_ui.cur_count++;
    vibe_ui.widget_count++;

    int checked = ((i32)a != 0) ? 1 : 0;
    int rx, cy, rw;
    int rh = VIBE_UI_H_CHECK;
    vibe_ui_alloc_cell(rh, &rx, &cy, &rw);
    vibe_ui.cur[idx] = (struct VibeUiControl){
        cy, (short)rx, (short)rw, (short)rh, 0, 0, VIBE_UI_CTRL_CHECK, 0
    };

    int sy = VIBE_UI_VIEW_Y + cy - vibe_ui.scroll_y;
    int hovered = (vibe_ui.mouse_in && vibe_ui.active_slider < 0 && !vibe_ui.scroll_drag &&
                   vibe_ui_hit_visible(vibe_ui.mouse_x, vibe_ui.mouse_y, rx, sy, rw, rh));
    if (hovered) vibe_ui.hovered = idx;

    if (vibe_ui.click_pending &&
        vibe_ui_hit_visible(vibe_ui.click_x, vibe_ui.click_y, rx, sy, rw, rh)) {
        checked ^= 1;
        vibe_ui.click_pending = 0;
        vibe_ui.focus = idx;
    } else if (vibe_ui.pending_activate == idx) {
        checked ^= 1;
        vibe_ui.pending_activate = -1;
    }

    if (sy + rh > VIBE_UI_VIEW_Y && sy < CANVAS_H) {
        u32 row_bg = hovered ? vibe_ui.c_surface_hi : vibe_ui.c_surface;
        u32 row_bd = (hovered || vibe_ui.focus == idx) ? vibe_ui.c_border_hi : vibe_ui.c_border;
        int hi = !(vibe_ui.flags & VIBE_UI_FLAG_CONTRAST);
        vibe_ui_round_panel(rx, sy, rw, rh, 4, row_bg, row_bd, hi, VIBE_UI_VIEW_Y, CANVAS_H);

        int bx = rx + 10;
        int by = sy + (rh - 18) / 2;
        u32 box_bg = checked ? vibe_ui.c_accent : vibe_ui.c_track;
        u32 box_bd = checked ? vibe_ui.c_accent_hi : vibe_ui.c_border;
        vibe_ui_round_panel(bx, by, 18, 18, 3, box_bg, box_bd, 0, VIBE_UI_VIEW_Y, CANVAS_H);
        if (checked)
            vibe_ui_draw_checkmark(bx, by, vibe_ui.c_on_accent, VIBE_UI_VIEW_Y, CANVAS_H);

        int tx = bx + 26;
        int ty = sy + (rh - FONT_H) / 2;
        vibe_ui_draw_text_clip(tx, ty, text, vibe_ui.c_text, rx + rw - tx - 10,
                               VIBE_UI_VIEW_Y, CANVAS_H);
    }

    return checked;
}

static int vibe_ui_slider(unsigned a, const char *text)
{
    if (!text) return -VIBE_EINVAL;
    if (vibe_ui.cur_count >= VIBE_UI_MAX_CONTROLS ||
        vibe_ui.widget_count >= VIBE_UI_MAX_WIDGETS)
        return -VIBE_ENOSPC;

    int idx = vibe_ui.cur_count++;
    vibe_ui.widget_count++;

    int val = vibe_ui_clamp((i32)a, 0, 100);
    int rx, cy, rw;
    int rh = VIBE_UI_H_SLIDER;
    vibe_ui_alloc_cell(rh, &rx, &cy, &rw);
    int track_x = rx + 12;
    int track_w = rw - 24;
    if (track_w < 16) track_w = 16;

    vibe_ui.cur[idx] = (struct VibeUiControl){
        cy, (short)rx, (short)rw, (short)rh, (short)track_x, (short)track_w,
        VIBE_UI_CTRL_SLIDER, 0
    };

    int sy = VIBE_UI_VIEW_Y + cy - vibe_ui.scroll_y;
    int hovered = (vibe_ui.mouse_in && !vibe_ui.scroll_drag &&
                   (vibe_ui.active_slider < 0 || vibe_ui.active_slider == idx) &&
                   vibe_ui_hit_visible(vibe_ui.mouse_x, vibe_ui.mouse_y, rx, sy, rw, rh));
    if (hovered) vibe_ui.hovered = idx;

    /* Mouse click, ongoing drag, or release-frame drag completion. */
    if (vibe_ui.click_pending &&
        vibe_ui_hit_visible(vibe_ui.click_x, vibe_ui.click_y, rx, sy, rw, rh)) {
        vibe_ui.click_pending = 0;
        vibe_ui.focus = idx;
        if (vibe_ui.mouse_down) vibe_ui.active_slider = idx;
        int target_x = vibe_ui.mouse_down ? vibe_ui.mouse_x
                     : (vibe_ui.had_drag ? vibe_ui.drag_end_x : vibe_ui.click_x);
        val = vibe_ui_slider_from_x(target_x, track_x, track_w);
    } else if (vibe_ui.active_slider == idx && vibe_ui.mouse_down) {
        val = vibe_ui_slider_from_x(vibe_ui.mouse_x, track_x, track_w);
    } else if (vibe_ui.last_drag_slider == idx) {
        val = vibe_ui_slider_from_x(vibe_ui.last_drag_x, track_x, track_w);
        vibe_ui.last_drag_slider = -1;
    }

    /* Keyboard Left/Right/Home/End adjustment when focused. */
    if (vibe_ui.slider_key_target == idx) {
        if (vibe_ui.slider_key_abs >= 0) val = vibe_ui.slider_key_abs;
        val = vibe_ui_clamp(val + vibe_ui.slider_key_delta, 0, 100);
        vibe_ui.slider_key_target = -1;
        vibe_ui.slider_key_delta  = 0;
        vibe_ui.slider_key_abs    = -1;
    }

    if (sy + rh > VIBE_UI_VIEW_Y && sy < CANVAS_H) {
        int dragging = (vibe_ui.active_slider == idx);
        u32 card_bg = (hovered || dragging) ? vibe_ui.c_surface_hi : vibe_ui.c_surface;
        u32 card_bd = (hovered || dragging || vibe_ui.focus == idx)
                    ? vibe_ui.c_border_hi : vibe_ui.c_border;
        int hi = !(vibe_ui.flags & VIBE_UI_FLAG_CONTRAST);
        vibe_ui_round_panel(rx, sy, rw, rh, 4, card_bg, card_bd, hi, VIBE_UI_VIEW_Y, CANVAS_H);

        char vbuf[16];
        int vlen = vibe_ui_fmt_uint(vbuf, (unsigned)val);
        int vw = vlen * FONT_W;
        int vx = rx + rw - 12 - vw;
        int label_max = vx - (rx + 12) - 8;
        vibe_ui_draw_text_clip(rx + 12, sy + 6, text, vibe_ui.c_text,
                               label_max, VIBE_UI_VIEW_Y, CANVAS_H);
        vibe_ui_draw_text_clip(vx, sy + 6, vbuf, vibe_ui.c_accent_hi,
                               vw, VIBE_UI_VIEW_Y, CANVAS_H);

        int track_y = sy + 28;
        int track_h = 8;
        vibe_ui_round_panel(track_x, track_y, track_w, track_h, 3,
                            vibe_ui.c_track, vibe_ui.c_border, 0,
                            VIBE_UI_VIEW_Y, CANVAS_H);

        int knob_cx = track_x + (val * (track_w - 1) + 50) / 100;
        int fill_w = knob_cx - track_x;
        if (fill_w > 0) {
            vibe_ui_round_panel(track_x, track_y, fill_w + 1, track_h, 3,
                                vibe_ui.c_accent, vibe_ui.c_accent, 0,
                                VIBE_UI_VIEW_Y, CANVAS_H);
        }

        int thumb_w = 14;
        int thumb_h = 18;
        int thumb_x = vibe_ui_clamp(knob_cx - thumb_w / 2, track_x - 2,
                                    track_x + track_w - thumb_w + 2);
        int thumb_y = track_y + track_h / 2 - thumb_h / 2;
        u32 thumb_bg = dragging ? vibe_ui.c_accent_hi
                     : (hovered || vibe_ui.focus == idx) ? vibe_ui.c_text : vibe_ui.c_muted;
        u32 thumb_bd = dragging ? vibe_ui.c_on_accent : vibe_ui.c_accent;
        vibe_ui_round_panel(thumb_x, thumb_y, thumb_w, thumb_h, 4,
                            thumb_bg, thumb_bd, 0, VIBE_UI_VIEW_Y, CANVAS_H);
    }

    return val;
}

static int vibe_ui_progress(unsigned a)
{
    if (vibe_ui.widget_count >= VIBE_UI_MAX_WIDGETS) return -VIBE_ENOSPC;
    vibe_ui.widget_count++;

    int val = vibe_ui_clamp((i32)a, 0, 100);
    int rx, cy, rw;
    int rh = VIBE_UI_H_PROGRESS;
    vibe_ui_alloc_cell(rh, &rx, &cy, &rw);
    int sy = VIBE_UI_VIEW_Y + cy - vibe_ui.scroll_y;
    if (sy + rh <= VIBE_UI_VIEW_Y || sy >= CANVAS_H) return 0;

    int show_pct = (rw >= 76);
    int bar_w = show_pct ? rw - 44 : rw;
    int bar_y = sy + 7;
    int bar_h = 16;

    vibe_ui_round_panel(rx, bar_y, bar_w, bar_h, 4,
                        vibe_ui.c_track, vibe_ui.c_border, 0,
                        VIBE_UI_VIEW_Y, CANVAS_H);

    int inner_w = bar_w - 2;
    int fill_w = (val == 0) ? 0 : (val == 100) ? inner_w : (inner_w * val + 50) / 100;
    if (val > 0 && fill_w < 2) fill_w = inner_w < 2 ? inner_w : 2;
    if (fill_w > 0) {
        int hi = !(vibe_ui.flags & VIBE_UI_FLAG_CONTRAST);
        vibe_ui_round_panel(rx + 1, bar_y + 1, fill_w, bar_h - 2, 3,
                            vibe_ui.c_accent, vibe_ui.c_accent, hi,
                            VIBE_UI_VIEW_Y, CANVAS_H);
    }

    if (show_pct) {
        char pbuf[16];
        int plen = vibe_ui_fmt_uint(pbuf, (unsigned)val);
        pbuf[plen++] = '%';
        pbuf[plen] = '\0';
        int pw = plen * FONT_W;
        vibe_ui_draw_text_clip(rx + rw - pw, sy + 9, pbuf, vibe_ui.c_muted,
                               pw, VIBE_UI_VIEW_Y, CANVAS_H);
    }

    return 0;
}

static int vibe_ui_row(unsigned a)
{
    vibe_ui_finish_row();
    vibe_ui.cols = vibe_ui_clamp((i32)a, 1, 4);
    return 0;
}

static int vibe_ui_end(void)
{
    vibe_ui_finish_row();

    int content_h = vibe_ui.content_bottom + VIBE_UI_BOTTOM_PAD;
    int max_scroll = content_h > VIBE_UI_VIEW_H ? content_h - VIBE_UI_VIEW_H : 0;
    vibe_ui.prev_content_h = content_h;
    vibe_ui.prev_max_scroll = max_scroll;
    vibe_ui.scroll_y = vibe_ui_clamp(vibe_ui.scroll_y, 0, max_scroll);

    /* Validate persistent focus/hover/drag IDs against this frame's controls. */
    if (vibe_ui.cur_count == 0) {
        vibe_ui.focus = -1;
        vibe_ui.hovered = -1;
        vibe_ui.active_slider = -1;
    } else {
        if (vibe_ui.focus >= vibe_ui.cur_count) vibe_ui.focus = vibe_ui.cur_count - 1;
        if (vibe_ui.hovered >= vibe_ui.cur_count) vibe_ui.hovered = -1;
        if (vibe_ui.active_slider >= vibe_ui.cur_count ||
            (vibe_ui.active_slider >= 0 &&
             vibe_ui.cur[vibe_ui.active_slider].kind != VIBE_UI_CTRL_SLIDER))
            vibe_ui.active_slider = -1;
    }

    /* Snapshot interactive controls for next frame's keyboard & scroll logic. */
    vibe_ui.prev_count = vibe_ui.cur_count;
    for (int i = 0; i < vibe_ui.cur_count; ++i)
        vibe_ui.prev[i] = vibe_ui.cur[i];

    /* Overlay crisp focus ring and vertical scrollbar when overflowing. */
    vibe_ui_draw_focus_ring();
    vibe_ui_draw_scrollbar(content_h, max_scroll);

    /* Clear consumed single-frame input latches. */
    vibe_ui.click_pending     = 0;
    vibe_ui.had_drag          = 0;
    vibe_ui.pending_activate  = -1;
    vibe_ui.slider_key_target = -1;
    vibe_ui.slider_key_delta  = 0;
    vibe_ui.slider_key_abs    = -1;
    vibe_ui.last_drag_slider  = -1;
    vibe_ui.in_frame          = 0;
    vibe_ui.frames++;

    /* Present completed frame and flip canvas page. */
#ifdef VIBE_UI_HOST_TEST
    vibe_ui_host_visible = 1;
    vibe_ui_host_dirty = 1;
    vibe_ui_host_page ^= 1;
    vibe_ui_host_presents++;
    vibe_ui_zero(vibe_ui_host_pages[vibe_ui_host_page],
                 CANVAS_W * CANVAS_H * (unsigned)sizeof(u32));
#else
    if (!canvas.visible) serial_puts("Canvas: 640x360\n");
    canvas.visible = 1;
    canvas.dirty = 1;
    canvas.page ^= 1;
    canvas.draws = 0;
    k_memset(CANVAS_PAGE(canvas.page), 0, CANVAS_W * CANVAS_H * 4);
#endif
    return 0;
}

static int canvas_ui_op(unsigned op, unsigned a, unsigned b, unsigned c, const char *text)
{
    (void)b;
    (void)c;
    if (op == VIBE_UI_BEGIN) return vibe_ui_begin(a, text);
    if (!vibe_ui.initialized || !vibe_ui_is_open() || vibe_ui_is_stopped() || !vibe_ui.in_frame)
        return -VIBE_EINVAL;

    switch (op) {
    case VIBE_UI_LABEL:    return vibe_ui_label(a, text);
    case VIBE_UI_BUTTON:   return vibe_ui_button(text);
    case VIBE_UI_CHECK:    return vibe_ui_check(a, text);
    case VIBE_UI_SLIDER:   return vibe_ui_slider(a, text);
    case VIBE_UI_PROGRESS: return vibe_ui_progress(a);
    case VIBE_UI_ROW:      return vibe_ui_row(a);
    case VIBE_UI_END:      return vibe_ui_end();
    default:               return -VIBE_EINVAL;
    }
}
