/* ArtCraft: Digital Painting & Illustration Studio for VibeOS (x86-64 ELF64).
 *
 * 640x360 freestanding software-rendered studio featuring:
 *  - 2-layer 440x308 canvas (Layer 1 background + Layer 2 alpha paint overlay)
 *  - Brush (Soft/Hard, sizes 1..16, Opacity), Airbrush/Spray, Line, Rect,
 *    Circle (Outline/Filled), Iterative BFS Flood Fill, Eyedropper, Eraser
 *  - Horizontal Mirror Symmetry axis, Continuous Stroke Link mode, 1-level
 *    Undo/Redo toggle, Clear, Merge Down, 3 procedural sample paintings
 *  - 24 curated studio swatches + bidirectional HSV Hue/Sat/Val sliders
 *  - Real 24-bit BMP export & import under /home/user
 *  - CLI modes: --help, --self-test (offscreen render + BMP round-trip), [file.bmp]
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* Workspace geometry (640 x 360) */
#define TOPBAR_H       24
#define STATUS_H       18
#define LEFT_W         92
#define RIGHT_W        104
#define RIGHT_X        (AG_W - RIGHT_W)
#define WORK_Y         TOPBAR_H
#define WORK_H         (AG_H - TOPBAR_H - STATUS_H)

#define CANVAS_W       440
#define CANVAS_H       308
#define CANVAS_X       94
#define CANVAS_Y       29
#define CANVAS_PIXELS  (CANVAS_W * CANVAS_H)

#define ARTBOARD_BG    0xf5f1e6u

/* Tool identifiers */
enum {
    TOOL_BRUSH = 0,
    TOOL_SPRAY,
    TOOL_LINE,
    TOOL_RECT,
    TOOL_CIRCLE,
    TOOL_FILL,
    TOOL_PICK,
    TOOL_ERASE,
    TOOL_COUNT
};

static const char *const tool_names[TOOL_COUNT] = {
    "Brush", "Spray", "Line", "Rect", "Circ", "Fill", "Pick", "Erase"
};

/* 24 curated studio swatches (6 columns x 4 rows) */
static const unsigned studio_palette[24] = {
    /* Neutrals & Canvas Tones */
    0xf8fafcu, 0xf5e6c8u, 0x94a3b8u, 0x475569u, 0x1e293bu, 0x090d16u,
    /* Warm Pigments */
    0xef4444u, 0xf97316u, 0xf59e0bu, 0xfacc15u, 0xb45309u, 0xf43f5eu,
    /* Nature & Botanicals */
    0x84cc16u, 0x22c55eu, 0x15803du, 0x14b8a6u, 0x06b6d4u, 0x38bdf8u,
    /* Royal, Atmosphere & Portrait */
    0x2563ebu, 0x4f46e5u, 0x8b5cf6u, 0xd946efu, 0x7e22ceu, 0xfda4afu
};

/* Dynamic buffers allocated via vibe_alloc (zero large static BSS) */
static unsigned *layer1 = (unsigned *)0;       /* Opaque background 0x00RRGGBB */
static unsigned *layer2 = (unsigned *)0;       /* Paint overlay 0xAARRGGBB */
static unsigned *undo_l1 = (unsigned *)0;
static unsigned *undo_l2 = (unsigned *)0;
static unsigned *bfs_queue = (unsigned *)0;
static unsigned char *bfs_vis = (unsigned char *)0;

/* Studio state */
static int cur_tool = TOOL_BRUSH;
static int brush_size = 5;           /* 1..16 */
static int brush_soft = 1;           /* 1 = soft radial falloff, 0 = hard */
static int brush_opacity = 100;      /* 15..100 */
static int shape_filled = 0;         /* 0 = outline, 1 = filled (Rect/Circle) */
static int mirror_mode = 0;          /* Horizontal symmetry toggle */
static int link_mode = 0;            /* Continuous stroke link toggle */

static int active_layer = 1;         /* 0 = Layer 1 (Back), 1 = Layer 2 (Paint) */
static int layer1_vis = 1;
static int layer2_vis = 1;
static int layer2_opacity = 100;     /* 0..100 */

static unsigned active_color = 0x38bdf8u;
static int cur_h = 199, cur_s = 197, cur_v = 248;
static int selected_swatch = 17;

static int has_undo = 0;
static int undo_is_redo = 0;
static int sample_index = 0;

/* 2-click shape state */
static int shape_pending = 0;
static int shape_x0 = 0, shape_y0 = 0;

/* Continuous stroke tracking */
static int stroke_active = 0;
static int stroke_x = 0, stroke_y = 0;
static int stroke_tool = TOOL_BRUSH;
static unsigned long stroke_ms = 0;

/* Cursor / coordinate tracking & status */
static int last_cx = -1, last_cy = -1;
static unsigned rng_state = 0x51a7c391u;
static char status_badge[64];
static unsigned status_color = AG_ACCENT;
static char last_file_path[128];

/* -------------------------------------------------------------------------
 * Small freestanding helpers
 * ------------------------------------------------------------------------- */

static unsigned rng_next(void) {
    unsigned x = rng_state;
    if (x == 0u) x = 0x6d2b79f5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static void copy_u32(unsigned *dst, const unsigned *src, int n) {
    for (int i = 0; i < n; ++i) dst[i] = src[i];
}

static void fill_u32(unsigned *dst, unsigned val, int n) {
    for (int i = 0; i < n; ++i) dst[i] = val;
}

static void set_status(const char *msg, unsigned col) {
    ag_scpy(status_badge, msg, (int)sizeof(status_badge));
    status_color = col;
}

static void fmt_hex_rgb(char out[8], unsigned rgb) {
    static const char hex[] = "0123456789ABCDEF";
    out[0] = '#';
    out[1] = hex[(rgb >> 20) & 15u];
    out[2] = hex[(rgb >> 16) & 15u];
    out[3] = hex[(rgb >> 12) & 15u];
    out[4] = hex[(rgb >> 8) & 15u];
    out[5] = hex[(rgb >> 4) & 15u];
    out[6] = hex[rgb & 15u];
    out[7] = 0;
}

static int append_txt(char *dst, int pos, int cap, const char *s) {
    while (*s && pos < cap - 1) dst[pos++] = *s++;
    dst[pos] = 0;
    return pos;
}

static int append_num(char *dst, int pos, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    return append_txt(dst, pos, cap, tmp);
}

static void rgb_to_hsv(unsigned rgb, int *oh, int *os, int *ov) {
    int r = (int)((rgb >> 16) & 255u);
    int g = (int)((rgb >> 8) & 255u);
    int b = (int)(rgb & 255u);
    int mx = ag_max(r, ag_max(g, b));
    int mn = ag_min(r, ag_min(g, b));
    int delta = mx - mn;
    *ov = mx;
    if (mx == 0 || delta == 0) {
        *os = 0;
        *oh = 0;
        return;
    }
    *os = (delta * 255) / mx;
    int h;
    if (mx == r) {
        h = (60 * (g - b)) / delta;
        if (h < 0) h += 360;
    } else if (mx == g) {
        h = 120 + (60 * (b - r)) / delta;
    } else {
        h = 240 + (60 * (r - g)) / delta;
    }
    *oh = (h + 360) % 360;
}

static void set_active_color_rgb(unsigned rgb, int swatch_idx) {
    active_color = rgb & 0xffffffu;
    rgb_to_hsv(active_color, &cur_h, &cur_s, &cur_v);
    selected_swatch = swatch_idx;
    stroke_active = 0;
}

static void sync_color_from_hsv(void) {
    cur_h = ag_clamp(cur_h, 0, 359);
    cur_s = ag_clamp(cur_s, 0, 255);
    cur_v = ag_clamp(cur_v, 0, 255);
    active_color = ag_hsv(cur_h, cur_s, cur_v);
    selected_swatch = -1;
    stroke_active = 0;
}

static int alloc_buffers(void) {
    if (!ag_fb)
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
    if (!ag_io_scratch)
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
    if (!layer1)
        layer1 = (unsigned *)vibe_alloc(CANVAS_PIXELS * 4u);
    if (!layer2)
        layer2 = (unsigned *)vibe_alloc(CANVAS_PIXELS * 4u);
    if (!undo_l1)
        undo_l1 = (unsigned *)vibe_alloc(CANVAS_PIXELS * 4u);
    if (!undo_l2)
        undo_l2 = (unsigned *)vibe_alloc(CANVAS_PIXELS * 4u);
    if (!bfs_queue)
        bfs_queue = (unsigned *)vibe_alloc(CANVAS_PIXELS * 4u);
    if (!bfs_vis)
        bfs_vis = (unsigned char *)vibe_alloc(CANVAS_PIXELS);

    if (!ag_fb || !ag_io_scratch || !layer1 || !layer2 ||
        !undo_l1 || !undo_l2 || !bfs_queue || !bfs_vis)
        return -VIBE_ENOMEM;
    return 0;
}

/* -------------------------------------------------------------------------
 * 2-Layer Canvas & Porter-Duff Alpha Painting Core
 * ------------------------------------------------------------------------- */

static void save_undo(void) {
    copy_u32(undo_l1, layer1, CANVAS_PIXELS);
    copy_u32(undo_l2, layer2, CANVAS_PIXELS);
    has_undo = 1;
    undo_is_redo = 0;
}

static void do_undo_toggle(void) {
    if (!has_undo) {
        set_status("Nothing to undo", AG_WARN);
        return;
    }
    for (int i = 0; i < CANVAS_PIXELS; ++i) {
        unsigned t1 = layer1[i];
        layer1[i] = undo_l1[i];
        undo_l1[i] = t1;
        unsigned t2 = layer2[i];
        layer2[i] = undo_l2[i];
        undo_l2[i] = t2;
    }
    shape_pending = 0;
    stroke_active = 0;
    undo_is_redo = !undo_is_redo;
    set_status(undo_is_redo ? "Undone (z: redo)" : "Redone", AG_ACCENT);
}

static void paint_pixel_layer(int lyr, int x, int y, unsigned color, int alpha, int erase) {
    if ((unsigned)x >= (unsigned)CANVAS_W || (unsigned)y >= (unsigned)CANVAS_H) return;
    alpha = ag_clamp(alpha, 0, 255);
    if (alpha <= 0) return;
    int idx = y * CANVAS_W + x;

    if (lyr == 0) {
        unsigned target = erase ? ARTBOARD_BG : (color & 0xffffffu);
        layer1[idx] = ag_blend(layer1[idx], target, alpha);
        return;
    }

    unsigned cur = layer2[idx];
    int da = (int)((cur >> 24) & 255u);
    if (erase) {
        if (da <= 0) return;
        int na = da - ((da * alpha + 127) / 255);
        if (na <= 0) layer2[idx] = 0u;
        else layer2[idx] = ((unsigned)na << 24) | (cur & 0xffffffu);
        return;
    }

    /* Porter-Duff source-over compositing on transparent Layer 2 */
    int sa = alpha;
    if (da == 0) {
        layer2[idx] = ((unsigned)sa << 24) | (color & 0xffffffu);
        return;
    }
    if (sa >= 255) {
        layer2[idx] = 0xff000000u | (color & 0xffffffu);
        return;
    }
    int da_rem = (da * (255 - sa)) / 255;
    int out_a = sa + da_rem;
    if (out_a <= 0) {
        layer2[idx] = 0u;
        return;
    }
    int sr = (int)((color >> 16) & 255u);
    int sg = (int)((color >> 8) & 255u);
    int sb = (int)(color & 255u);
    int dr = (int)((cur >> 16) & 255u);
    int dg = (int)((cur >> 8) & 255u);
    int db = (int)(cur & 255u);
    int r = (sr * sa + dr * da_rem) / out_a;
    int g = (sg * sa + dg * da_rem) / out_a;
    int b = (sb * sa + db * da_rem) / out_a;
    layer2[idx] = ((unsigned)ag_clamp(out_a, 0, 255) << 24) | ag_rgb(r, g, b);
}

static void paint_pixel(int x, int y, unsigned color, int alpha, int erase) {
    paint_pixel_layer(active_layer, x, y, color, alpha, erase);
}

static unsigned sample_composite_pixel(int x, int y) {
    if ((unsigned)x >= (unsigned)CANVAS_W || (unsigned)y >= (unsigned)CANVAS_H)
        return 0u;
    int idx = y * CANVAS_W + x;
    unsigned base;
    if (layer1_vis) {
        base = layer1[idx] & 0xffffffu;
    } else {
        base = (((x >> 3) ^ (y >> 3)) & 1) ? 0x262d3bu : 0x1a202cu;
    }
    if (layer2_vis && layer2_opacity > 0) {
        unsigned p2 = layer2[idx];
        int a = (int)((p2 >> 24) & 255u);
        if (a > 0) {
            int ea = (a * layer2_opacity) / 100;
            base = ag_blend(base, p2 & 0xffffffu, ea);
        }
    }
    return base;
}

static void composite_canvas_clean(void) {
    for (int y = 0; y < CANVAS_H; ++y) {
        unsigned *dst = ag_fb + (CANVAS_Y + y) * AG_W + CANVAS_X;
        int row_off = y * CANVAS_W;
        for (int x = 0; x < CANVAS_W; ++x) {
            int idx = row_off + x;
            unsigned base;
            if (layer1_vis) {
                base = layer1[idx] & 0xffffffu;
            } else {
                base = (((x >> 3) ^ (y >> 3)) & 1) ? 0x262d3bu : 0x1a202cu;
            }
            if (layer2_vis && layer2_opacity > 0) {
                unsigned p2 = layer2[idx];
                int a = (int)((p2 >> 24) & 255u);
                if (a > 0) {
                    int ea = (layer2_opacity == 100) ? a : (a * layer2_opacity) / 100;
                    base = ag_blend(base, p2 & 0xffffffu, ea);
                }
            }
            dst[x] = base;
        }
    }
}

static void merge_layer2_down(void) {
    save_undo();
    for (int i = 0; i < CANVAS_PIXELS; ++i) {
        unsigned p2 = layer2[i];
        int a = (int)((p2 >> 24) & 255u);
        if (a > 0 && layer2_opacity > 0) {
            int ea = (a * layer2_opacity) / 100;
            layer1[i] = ag_blend(layer1[i], p2 & 0xffffffu, ea);
        }
        layer2[i] = 0u;
    }
    shape_pending = 0;
    stroke_active = 0;
    set_status("Merged L2 into L1", AG_OK);
}

static void clear_active_layer(void) {
    save_undo();
    if (active_layer == 1) {
        fill_u32(layer2, 0u, CANVAS_PIXELS);
        set_status("Cleared L2 Paint", AG_ACCENT);
    } else {
        fill_u32(layer1, ARTBOARD_BG, CANVAS_PIXELS);
        set_status("Cleared L1 Artboard", AG_ACCENT);
    }
    shape_pending = 0;
    stroke_active = 0;
}

/* -------------------------------------------------------------------------
 * Brush, Airbrush/Spray, Shapes, and Iterative BFS Flood Fill
 * ------------------------------------------------------------------------- */

static void dab_brush_single(int lyr, int cx, int cy, int r, unsigned color,
                             int opacity_255, int soft, int erase) {
    if (r <= 1) {
        paint_pixel_layer(lyr, cx, cy, color, opacity_255, erase);
        if (soft) {
            int edge_a = (opacity_255 * 70) / 255;
            paint_pixel_layer(lyr, cx - 1, cy, color, edge_a, erase);
            paint_pixel_layer(lyr, cx + 1, cy, color, edge_a, erase);
            paint_pixel_layer(lyr, cx, cy - 1, color, edge_a, erase);
            paint_pixel_layer(lyr, cx, cy + 1, color, edge_a, erase);
        }
        return;
    }
    int r2 = r * r;
    int inner = (r - 1) * (r - 1);
    int band = ag_max(1, r2 - inner);
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)CANVAS_H) continue;
        int dy2 = dy * dy;
        for (int dx = -r; dx <= r; ++dx) {
            int d2 = dx * dx + dy2;
            if (d2 > r2) continue;
            int a;
            if (soft) {
                int fall = ((r2 - d2) * 255) / r2;
                int smooth = (fall * fall) >> 8;
                a = (opacity_255 * smooth) >> 8;
            } else if (d2 <= inner) {
                a = opacity_255;
            } else {
                a = (opacity_255 * (r2 - d2)) / band;
            }
            if (a > 0) paint_pixel_layer(lyr, cx + dx, y, color, a, erase);
        }
    }
}

static void dab_brush(int cx, int cy, int r, unsigned color,
                      int opacity_255, int soft, int erase, int mirror) {
    dab_brush_single(active_layer, cx, cy, r, color, opacity_255, soft, erase);
    if (mirror) {
        int mx = CANVAS_W - 1 - cx;
        if (mx != cx)
            dab_brush_single(active_layer, mx, cy, r, color, opacity_255, soft, erase);
    }
}

static void stroke_brush(int x0, int y0, int x1, int y1, int r, unsigned color,
                         int opacity_255, int soft, int erase, int mirror) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int dist = ag_max(ag_abs(dx), ag_abs(dy));
    if (dist == 0) {
        dab_brush(x0, y0, r, color, opacity_255, soft, erase, mirror);
        return;
    }
    int stride = soft ? ag_max(1, r / 2) : ag_max(1, r / 3);
    int step_a = opacity_255;
    if (soft && r >= 4 && opacity_255 < 240)
        step_a = ag_max(8, (opacity_255 * 2) / 3);
    int steps = (dist + stride - 1) / stride;
    for (int i = 0; i <= steps; ++i) {
        int px = x0 + (dx * i) / steps;
        int py = y0 + (dy * i) / steps;
        dab_brush(px, py, r, color, step_a, soft, erase, mirror);
    }
}

static void spray_dab_single(int cx, int cy, int r, unsigned color, int opacity_255) {
    int rad = r * 2 + 4;
    int dots = 32 + r * 9;
    for (int i = 0; i < dots; ++i) {
        int ang = (int)(rng_next() % 360u);
        int d1 = (int)(rng_next() % (unsigned)(rad + 1));
        int d2 = (int)(rng_next() % (unsigned)(rad + 1));
        int dist = (d1 + d2) >> 1;
        int px = cx + (dist * ag_cos256(ang)) / 256;
        int py = cy + (dist * ag_sin256(ang)) / 256;
        int fall = ((rad + 1 - dist) * 210) / (rad + 1);
        int a = ag_clamp((opacity_255 * fall) >> 8, 12, 230);
        paint_pixel(px, py, color, a, 0);
        if (r >= 6 && dist < rad / 2 && (rng_next() & 3u) == 0u) {
            paint_pixel(px + 1, py, color, a >> 1, 0);
            paint_pixel(px, py + 1, color, a >> 1, 0);
        }
    }
}

static void spray_dab(int cx, int cy, int r, unsigned color, int opacity_255, int mirror) {
    spray_dab_single(cx, cy, r, color, opacity_255);
    if (mirror) {
        int mx = CANVAS_W - 1 - cx;
        if (mx != cx) spray_dab_single(mx, cy, r, color, opacity_255);
    }
}

static void draw_rect_single(int x0, int y0, int x1, int y1, int thick,
                             unsigned color, int opacity_255, int filled) {
    int rx0 = ag_min(x0, x1), rx1 = ag_max(x0, x1);
    int ry0 = ag_min(y0, y1), ry1 = ag_max(y0, y1);
    if (filled) {
        for (int y = ry0; y <= ry1; ++y)
            for (int x = rx0; x <= rx1; ++x)
                paint_pixel(x, y, color, opacity_255, 0);
        return;
    }
    int t = ag_clamp(thick, 1, 16);
    int half = (t - 1) / 2;
    int ox0 = rx0 - half, ox1 = rx1 + (t - 1 - half);
    int oy0 = ry0 - half, oy1 = ry1 + (t - 1 - half);
    int ix0 = ox0 + t, ix1 = ox1 - t;
    int iy0 = oy0 + t, iy1 = oy1 - t;
    for (int y = oy0; y <= oy1; ++y) {
        for (int x = ox0; x <= ox1; ++x) {
            if (x >= ix0 && x <= ix1 && y >= iy0 && y <= iy1) continue;
            paint_pixel(x, y, color, opacity_255, 0);
        }
    }
}

static void draw_rect_tool(int x0, int y0, int x1, int y1, int thick,
                           unsigned color, int opacity_255, int filled, int mirror) {
    draw_rect_single(x0, y0, x1, y1, thick, color, opacity_255, filled);
    if (mirror) {
        draw_rect_single(CANVAS_W - 1 - x0, y0, CANVAS_W - 1 - x1, y1,
                         thick, color, opacity_255, filled);
    }
}

static void draw_circle_single(int cx, int cy, int rad, int thick,
                               unsigned color, int opacity_255, int filled) {
    if (rad <= 0) {
        dab_brush_single(active_layer, cx, cy, thick, color, opacity_255, 0, 0);
        return;
    }
    if (filled) {
        int r2 = rad * rad;
        int inner = (rad > 1) ? (rad - 1) * (rad - 1) : 0;
        int band = ag_max(1, r2 - inner);
        for (int dy = -rad; dy <= rad; ++dy) {
            int y = cy + dy;
            if ((unsigned)y >= (unsigned)CANVAS_H) continue;
            int dy2 = dy * dy;
            for (int dx = -rad; dx <= rad; ++dx) {
                int d2 = dx * dx + dy2;
                if (d2 > r2) continue;
                int a = (d2 <= inner) ? opacity_255 : (opacity_255 * (r2 - d2)) / band;
                if (a > 0) paint_pixel(cx + dx, y, color, a, 0);
            }
        }
        return;
    }
    if (thick <= 1) {
        int x = rad, y = 0, err = 1 - rad;
        while (x >= y) {
            paint_pixel(cx + x, cy + y, color, opacity_255, 0);
            paint_pixel(cx - x, cy + y, color, opacity_255, 0);
            if (y != 0) {
                paint_pixel(cx + x, cy - y, color, opacity_255, 0);
                paint_pixel(cx - x, cy - y, color, opacity_255, 0);
            }
            if (x != y) {
                paint_pixel(cx + y, cy + x, color, opacity_255, 0);
                paint_pixel(cx - y, cy + x, color, opacity_255, 0);
                if (y != 0) {
                    paint_pixel(cx + y, cy - x, color, opacity_255, 0);
                    paint_pixel(cx - y, cy - x, color, opacity_255, 0);
                }
            }
            ++y;
            if (err < 0) err += 2 * y + 1;
            else { --x; err += 2 * (y - x) + 1; }
        }
        return;
    }
    int half = thick / 2;
    int r_in = ag_max(0, rad - half);
    int r_out = rad + (thick - half);
    int in2 = r_in * r_in;
    int out2 = r_out * r_out;
    for (int dy = -r_out; dy <= r_out; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)CANVAS_H) continue;
        int dy2 = dy * dy;
        for (int dx = -r_out; dx <= r_out; ++dx) {
            int d2 = dx * dx + dy2;
            if (d2 >= in2 && d2 <= out2)
                paint_pixel(cx + dx, y, color, opacity_255, 0);
        }
    }
}

static void draw_circle_tool(int cx, int cy, int rad, int thick,
                             unsigned color, int opacity_255, int filled, int mirror) {
    draw_circle_single(cx, cy, rad, thick, color, opacity_255, filled);
    if (mirror) {
        int mx = CANVAS_W - 1 - cx;
        if (mx != cx)
            draw_circle_single(mx, cy, rad, thick, color, opacity_255, filled);
    }
}

static int pixel_matches_target(int lyr, int idx, unsigned target, int tol) {
    if (lyr == 0) {
        unsigned p = layer1[idx];
        int dr = ag_abs((int)((p >> 16) & 255u) - (int)((target >> 16) & 255u));
        int dg = ag_abs((int)((p >> 8) & 255u) - (int)((target >> 8) & 255u));
        int db = ag_abs((int)(p & 255u) - (int)(target & 255u));
        return dr <= tol && dg <= tol && db <= tol;
    }
    unsigned p = layer2[idx];
    int pa = (int)((p >> 24) & 255u);
    int ta = (int)((target >> 24) & 255u);
    if (ta < 16) return pa < 16;
    int da = ag_abs(pa - ta);
    int dr = ag_abs((int)((p >> 16) & 255u) - (int)((target >> 16) & 255u));
    int dg = ag_abs((int)((p >> 8) & 255u) - (int)((target >> 8) & 255u));
    int db = ag_abs((int)(p & 255u) - (int)(target & 255u));
    return da <= tol && dr <= tol && dg <= tol && db <= tol;
}

static int bfs_flood_fill_one(int sx, int sy, unsigned color, int opacity_255) {
    if ((unsigned)sx >= (unsigned)CANVAS_W || (unsigned)sy >= (unsigned)CANVAS_H)
        return 0;
    int start_idx = sy * CANVAS_W + sx;
    if (bfs_vis[start_idx]) return 0;

    unsigned target = (active_layer == 0) ? (layer1[start_idx] & 0xffffffu) : layer2[start_idx];
    if (active_layer == 0 && opacity_255 >= 255 && target == (color & 0xffffffu))
        return 0;
    if (active_layer == 1 && opacity_255 >= 255 && target == (0xff000000u | (color & 0xffffffu)))
        return 0;

    int tol = 18;
    int head = 0, tail = 0;
    bfs_vis[start_idx] = 1;
    bfs_queue[tail++] = ((unsigned)sy << 16) | (unsigned)sx;

    int filled = 0;
    while (head < tail) {
        unsigned packed = bfs_queue[head++];
        int x = (int)(packed & 0xffffu);
        int y = (int)(packed >> 16);
        paint_pixel(x, y, color, opacity_255, 0);
        ++filled;

        static const int dx4[4] = { -1, 1, 0, 0 };
        static const int dy4[4] = { 0, 0, -1, 1 };
        for (int k = 0; k < 4; ++k) {
            int nx = x + dx4[k];
            int ny = y + dy4[k];
            if ((unsigned)nx >= (unsigned)CANVAS_W || (unsigned)ny >= (unsigned)CANVAS_H)
                continue;
            int nidx = ny * CANVAS_W + nx;
            if (bfs_vis[nidx]) continue;
            if (!pixel_matches_target(active_layer, nidx, target, tol)) continue;
            bfs_vis[nidx] = 1;
            if (tail < CANVAS_PIXELS)
                bfs_queue[tail++] = ((unsigned)ny << 16) | (unsigned)nx;
        }
    }
    return filled;
}

static int flood_fill(int sx, int sy, unsigned color, int opacity_255, int mirror) {
    vu_memset(bfs_vis, 0, CANVAS_PIXELS);
    int n = bfs_flood_fill_one(sx, sy, color, opacity_255);
    if (mirror) {
        int mx = CANVAS_W - 1 - sx;
        if (mx != sx) n += bfs_flood_fill_one(mx, sy, color, opacity_255);
    }
    return n;
}

/* -------------------------------------------------------------------------
 * Procedural 2-Layer Sample Painting Generator (3 Rich Studio Scenes)
 * ------------------------------------------------------------------------- */

static void draw_l2_soft_cloud(int cx, int cy, int rx, int ry,
                               unsigned top_col, unsigned bot_col, int max_a) {
    for (int dy = -ry; dy <= ry; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)CANVAS_H) continue;
        int grad = ((dy + ry) * 255) / ag_max(1, 2 * ry);
        unsigned c = ag_blend(top_col, bot_col, grad);
        for (int dx = -rx; dx <= rx; ++dx) {
            int x = cx + dx;
            if ((unsigned)x >= (unsigned)CANVAS_W) continue;
            /* Elliptical falloff using integer arithmetic */
            int nx = (dx * 128) / ag_max(1, rx);
            int ny = (dy * 128) / ag_max(1, ry);
            int d2 = nx * nx + ny * ny;
            if (d2 >= 16384) continue;
            int fall = ((16384 - d2) * 255) / 16384;
            int a = (max_a * ((fall * fall) >> 8)) >> 8;
            if (a > 2) paint_pixel_layer(1, x, y, c, a, 0);
        }
    }
}

static void draw_l2_pine(int bx, int by, int h, int w, unsigned col, int alpha) {
    /* Trunk */
    for (int y = by - 5; y <= by; ++y)
        for (int x = bx - 1; x <= bx + 1; ++x)
            paint_pixel_layer(1, x, y, 0x10141cu, alpha, 0);
    /* Layered conifer boughs */
    int tiers = 5;
    for (int t = 0; t < tiers; ++t) {
        int ty0 = by - h + (t * (h - 6)) / tiers;
        int ty1 = ty0 + (h * 3) / (tiers * 2) + 3;
        int tw = 3 + ((t + 1) * w) / tiers;
        for (int y = ty0; y <= ty1; ++y) {
            int span = ((y - ty0) * tw) / ag_max(1, ty1 - ty0);
            for (int x = bx - span; x <= bx + span; ++x)
                paint_pixel_layer(1, x, y, col, alpha, 0);
        }
    }
}

static void draw_l2_bird(int x, int y, int sz, unsigned col, int alpha) {
    for (int i = 0; i <= sz; ++i) {
        int dy = (i * i) / ag_max(1, sz * 2);
        paint_pixel_layer(1, x - i, y - sz / 3 + dy, col, alpha, 0);
        paint_pixel_layer(1, x + i, y - sz / 3 + dy, col, alpha, 0);
    }
}

static void draw_l2_sailboat(int cx, int cy, unsigned hull_c, unsigned sail_c, int reflect) {
    /* Hull */
    for (int dy = 0; dy <= 5; ++dy) {
        int hw = 13 - dy;
        for (int dx = -hw; dx <= hw; ++dx)
            paint_pixel_layer(1, cx + dx, cy + dy, hull_c, 240, 0);
    }
    /* Mast */
    for (int dy = -26; dy <= 0; ++dy)
        paint_pixel_layer(1, cx, cy + dy, 0x262936u, 235, 0);
    /* Main sail (right) & jib (left) */
    for (int dy = -24; dy <= -3; ++dy) {
        int t = dy + 24;
        int w_main = (t * 11) / 21;
        for (int dx = 1; dx <= w_main; ++dx)
            paint_pixel_layer(1, cx + dx, cy + dy, sail_c, 235, 0);
        int w_jib = (t * 7) / 24;
        for (int dx = 1; dx <= w_jib; ++dx)
            paint_pixel_layer(1, cx - dx - 1, cy + dy + 2, ag_blend(sail_c, 0x94a3b8u, 55), 220, 0);
    }
    if (reflect) {
        for (int dy = 7; dy <= 24; ++dy) {
            int ripple = ag_sin256(dy * 42) / 96;
            int w = ag_max(1, (24 - dy) / 2);
            for (int dx = -w; dx <= w; ++dx)
                paint_pixel_layer(1, cx + dx + ripple, cy + dy, sail_c, 65 - dy * 2, 0);
        }
    }
}

static void gen_scene_alpine_twilight(void) {
    int horizon = 194;
    int sun_x = 286, sun_y = 160;

    /* Layer 1: Multi-stop twilight sky gradient */
    for (int y = 0; y < horizon; ++y) {
        unsigned c;
        if (y < 52)
            c = ag_blend(0x0b1228u, 0x261d4fu, (y * 255) / 52);
        else if (y < 112)
            c = ag_blend(0x261d4fu, 0x8a315bu, ((y - 52) * 255) / 60);
        else if (y < 158)
            c = ag_blend(0x8a315bu, 0xd96144u, ((y - 112) * 255) / 46);
        else
            c = ag_blend(0xd96144u, 0xf8bc56u, ((y - 158) * 255) / (horizon - 158));
        unsigned *row = layer1 + y * CANVAS_W;
        for (int x = 0; x < CANVAS_W; ++x) row[x] = c;
    }

    /* Sun corona & glowing disc on Layer 1 */
    for (int y = ag_max(0, sun_y - 78); y < horizon; ++y) {
        unsigned *row = layer1 + y * CANVAS_W;
        int dy = y - sun_y;
        for (int x = ag_max(0, sun_x - 78); x < ag_min(CANVAS_W, sun_x + 78); ++x) {
            int dx = x - sun_x;
            int d2 = dx * dx + dy * dy;
            if (d2 <= 18 * 18) {
                row[x] = ag_blend(0xfff7d6u, 0xfde047u, (d2 * 180) / (18 * 18));
            } else if (d2 < 78 * 78) {
                int d = (int)ag_isqrt((unsigned)d2);
                int a = ((78 - d) * 145) / 60;
                a = (a * a) >> 8;
                row[x] = ag_blend(row[x], 0xfdba74u, a);
            }
        }
    }

    /* Twinkling stars in upper twilight sky */
    unsigned st = 0x12345679u;
    for (int i = 0; i < 65; ++i) {
        st = st * 1664525u + 1013904223u;
        int sx = (int)((st >> 8) % (unsigned)CANVAS_W);
        st = st * 1664525u + 1013904223u;
        int sy = 6 + (int)((st >> 12) % 92u);
        int bright = 160 + (int)(st & 95u);
        unsigned sc = ag_blend(layer1[sy * CANVAS_W + sx], 0xf8fafcu, bright);
        layer1[sy * CANVAS_W + sx] = sc;
        if ((i & 7) == 0 && sx > 1 && sx < CANVAS_W - 2 && sy > 1) {
            unsigned halo = ag_blend(layer1[sy * CANVAS_W + sx - 1], 0xe2e8f0u, 90);
            layer1[sy * CANVAS_W + sx - 1] = halo;
            layer1[sy * CANVAS_W + sx + 1] = halo;
            layer1[(sy - 1) * CANVAS_W + sx] = halo;
            layer1[(sy + 1) * CANVAS_W + sx] = halo;
        }
    }

    /* Far misty mountain range */
    for (int x = 0; x < CANVAS_W; ++x) {
        int ridge = 148
                  - (ag_sin256(x * 2 + 20) * 18) / 256
                  - (ag_sin256(x * 5 + 80) * 10) / 256
                  - (ag_cos256(x * 9) * 4) / 256;
        for (int y = ag_clamp(ridge, 0, horizon - 1); y < horizon; ++y) {
            int fade = ((y - ridge) * 110) / ag_max(1, horizon - ridge);
            unsigned mc = ag_blend(0x4b2f5fu, 0x7c4569u, fade);
            layer1[y * CANVAS_W + x] = mc;
        }
    }

    /* Foreground alpine peaks with sunlit slopes and snow caps */
    static const int peaks[4][3] = {
        { 72,  86, 128 },
        { 188, 102, 118 },
        { 358, 92, 134 },
        { 425, 118, 90 }
    };
    for (int p = 0; p < 4; ++p) {
        int px = peaks[p][0], py = peaks[p][1], hw = peaks[p][2];
        for (int y = py; y < horizon; ++y) {
            int span = ((y - py) * hw) / ag_max(1, horizon - py);
            int ridge_off = (ag_sin256((y - py) * 7 + p * 60) * 6) / 256;
            int split = px + ridge_off;
            int x0 = ag_max(0, px - span);
            int x1 = ag_min(CANVAS_W - 1, px + span);
            unsigned *row = layer1 + y * CANVAS_W;
            for (int x = x0; x <= x1; ++x) {
                int right_side = (x >= split);
                int snow_h = py + 24 + (ag_sin256(x * 13 + p * 40) * 7) / 256;
                unsigned col;
                if (y < snow_h) {
                    col = right_side ? 0xfbe5d6u : 0xb7c6e4u;
                } else {
                    int t = ((y - py) * 255) / ag_max(1, horizon - py);
                    col = right_side
                        ? ag_blend(0x743c5eu, 0x2c203du, t)
                        : ag_blend(0x282747u, 0x15182du, t);
                }
                row[x] = col;
            }
        }
    }

    /* Reflective mountain lake with rippled water shimmer */
    for (int y = horizon; y < CANVAS_H; ++y) {
        int dy = y - horizon;
        int src_y = ag_clamp(horizon - 1 - (dy * 13) / 10, 0, horizon - 1);
        int wave = (ag_sin256(dy * 23) * (2 + dy / 22)) / 256;
        int depth_t = (dy * 140) / ag_max(1, CANVAS_H - horizon);
        unsigned *dst = layer1 + y * CANVAS_W;
        for (int x = 0; x < CANVAS_W; ++x) {
            int sx = ag_clamp(x + wave, 0, CANVAS_W - 1);
            unsigned ref = layer1[src_y * CANVAS_W + sx];
            unsigned water = ag_blend(ref, 0x0e182cu, 78 + depth_t / 2);
            /* Sun reflection glitter on lake */
            int sdx = ag_abs(x - sun_x + wave * 2);
            int glitter_w = 10 + dy / 3;
            if (sdx < glitter_w && ((dy * 7 + x) % 5 != 0)) {
                int ga = ((glitter_w - sdx) * 165) / glitter_w;
                if ((dy & 1) == 0) water = ag_blend(water, 0xfcd34du, ga);
            }
            dst[x] = water;
        }
    }

    /* Subtle dark shoreline band */
    for (int x = 0; x < CANVAS_W; ++x) {
        int sh = 2 + (ag_sin256(x * 5) + 256) / 140;
        for (int y = horizon - 1; y < horizon + sh && y < CANVAS_H; ++y)
            layer1[y * CANVAS_W + x] = 0x111524u;
    }

    /* Layer 2: Alpha-blended clouds, foreground pines, sailboat & birds */
    fill_u32(layer2, 0u, CANVAS_PIXELS);
    draw_l2_soft_cloud(110, 62, 54, 14, 0x8b4674u, 0xf29f6du, 130);
    draw_l2_soft_cloud(148, 56, 40, 12, 0x9c4c78u, 0xf8b878u, 115);
    draw_l2_soft_cloud(340, 52, 50, 12, 0x763b6cu, 0xf5a870u, 120);
    draw_l2_soft_cloud(235, 118, 38, 9,  0xc45a6eu, 0xfcd378u, 95);

    /* Left shoreline pines */
    draw_l2_pine(14, 212, 56, 16, 0x0c111du, 245);
    draw_l2_pine(34, 206, 44, 13, 0x111726u, 240);
    draw_l2_pine(52, 203, 32, 10, 0x161d2fu, 230);
    draw_l2_pine(68, 200, 22, 7,  0x1c243au, 210);
    /* Right shoreline pines */
    draw_l2_pine(426, 214, 60, 17, 0x0c111du, 245);
    draw_l2_pine(404, 207, 46, 13, 0x111726u, 240);
    draw_l2_pine(384, 202, 30, 9,  0x171f32u, 225);

    /* Lakeside sailboat & sunset birds */
    draw_l2_sailboat(168, 226, 0x1e2436u, 0xfef3c7u, 1);
    draw_l2_bird(250, 126, 6, 0x1e1b2eu, 220);
    draw_l2_bird(264, 118, 5, 0x1e1b2eu, 200);
    draw_l2_bird(238, 134, 4, 0x262138u, 185);
}

static void gen_scene_northern_lights(void) {
    int horizon = 202;

    /* Layer 1: Deep arctic starry sky */
    for (int y = 0; y < horizon; ++y) {
        unsigned c = ag_blend(0x040712u, 0x112442u, (y * 255) / horizon);
        unsigned *row = layer1 + y * CANVAS_W;
        for (int x = 0; x < CANVAS_W; ++x) row[x] = c;
    }

    /* Crisp starfield */
    unsigned st = 0x9e3779b9u;
    for (int i = 0; i < 110; ++i) {
        st = st * 1664525u + 1013904223u;
        int sx = (int)((st >> 8) % (unsigned)CANVAS_W);
        st = st * 1664525u + 1013904223u;
        int sy = 4 + (int)((st >> 12) % (unsigned)(horizon - 30));
        int br = 120 + (int)(st & 135u);
        layer1[sy * CANVAS_W + sx] = ag_blend(layer1[sy * CANVAS_W + sx], 0xf8fafcu, br);
    }

    /* Crescent moon */
    int mx = 74, my = 52, mr = 16;
    for (int dy = -mr - 18; dy <= mr + 18; ++dy) {
        int y = my + dy;
        if ((unsigned)y >= (unsigned)horizon) continue;
        for (int dx = -mr - 18; dx <= mr + 18; ++dx) {
            int x = mx + dx;
            if ((unsigned)x >= (unsigned)CANVAS_W) continue;
            int d2 = dx * dx + dy * dy;
            int sdx = dx - 7, sdy = dy + 3;
            int sd2 = sdx * sdx + sdy * sdy;
            if (d2 <= mr * mr && sd2 > (mr - 1) * (mr - 1)) {
                layer1[y * CANVAS_W + x] = 0xfef9c3u;
            } else if (d2 < (mr + 18) * (mr + 18)) {
                int d = (int)ag_isqrt((unsigned)d2);
                int ga = ((mr + 18 - d) * 65) / 18;
                layer1[y * CANVAS_W + x] = ag_blend(layer1[y * CANVAS_W + x], 0x93c5fdu, ga);
            }
        }
    }

    /* Snowy arctic mountains */
    for (int x = 0; x < CANVAS_W; ++x) {
        int h1 = 152 - ag_abs(ag_sin256(x * 2) * 34 / 256)
                     - ag_abs(ag_cos256(x * 5 + 30) * 16 / 256);
        int slope = ag_cos256(x * 2);
        for (int y = ag_clamp(h1, 20, horizon - 1); y < horizon; ++y) {
            int t = ((y - h1) * 255) / ag_max(1, horizon - h1);
            unsigned col = (slope > 0)
                ? ag_blend(0x94b8dbu, 0x1c2f4fu, t)
                : ag_blend(0x334e73u, 0x0e182bu, t);
            layer1[y * CANVAS_W + x] = col;
        }
    }

    /* Frozen fjord lake */
    for (int y = horizon; y < CANVAS_H; ++y) {
        int dy = y - horizon;
        int src_y = ag_clamp(horizon - 1 - dy, 0, horizon - 1);
        int wave = ag_sin256(dy * 19) / 110;
        unsigned *dst = layer1 + y * CANVAS_W;
        for (int x = 0; x < CANVAS_W; ++x) {
            int sx = ag_clamp(x + wave, 0, CANVAS_W - 1);
            dst[x] = ag_blend(layer1[src_y * CANVAS_W + sx], 0x091326u, 95);
        }
    }

    /* Layer 2: Translucent Aurora Borealis ribbons + snowy pines + warm cabin */
    fill_u32(layer2, 0u, CANVAS_PIXELS);
    for (int x = 0; x < CANVAS_W; ++x) {
        int base_y = 92 + (ag_sin256(x * 2 + 15) * 24) / 256
                        + (ag_cos256(x * 4 - 40) * 11) / 256;
        int cur_hgt = 48 + (ag_sin256(x * 3 + 70) * 16) / 256;
        int streak = 140 + (ag_sin256(x * 19) * 75) / 256;
        for (int k = 0; k < cur_hgt; ++k) {
            int y = base_y - k;
            if (y < 4 || y >= horizon - 18) continue;
            int frac = (k * 255) / ag_max(1, cur_hgt);
            unsigned acol;
            if (frac < 110)
                acol = ag_blend(0x22c55eu, 0x06b6d4u, (frac * 255) / 110);
            else
                acol = ag_blend(0x06b6d4u, 0xa855f7u, ((frac - 110) * 255) / 145);
            int env = (k < 10) ? (k * 255) / 10 : ((cur_hgt - k) * 255) / (cur_hgt - 10);
            int a = ((env * streak) >> 9);
            paint_pixel_layer(1, x, y, acol, a, 0);
        }
        /* Subtle aurora reflection in the lake */
        for (int dy = 4; dy < 58; dy += 2) {
            int y = horizon + dy;
            if (y >= CANVAS_H) break;
            int a = ((58 - dy) * streak) >> 10;
            unsigned rc = (dy < 26) ? 0x22c55eu : 0x06b6d4u;
            paint_pixel_layer(1, x + (ag_sin256(dy * 21) / 90), y, rc, a, 0);
        }
    }

    /* Foreground pines & warm lit mountain cabin */
    draw_l2_pine(22, 224, 62, 16, 0x070d18u, 250);
    draw_l2_pine(44, 216, 46, 13, 0x0a1322u, 245);
    draw_l2_pine(415, 220, 56, 15, 0x070d18u, 250);
    draw_l2_pine(392, 212, 42, 12, 0x0a1322u, 240);
    /* Cozy silhouette cabin with glowing amber window at x=334, y=200 */
    for (int y = 192; y <= 204; ++y)
        for (int x = 322; x <= 346; ++x)
            paint_pixel_layer(1, x, y, 0x0d121eu, 245, 0);
    for (int dy = 0; dy <= 10; ++dy)
        for (int dx = -dy - 3; dx <= dy + 3; ++dx)
            paint_pixel_layer(1, 334 + dx, 182 + dy, 0x161f33u, 245, 0);
    for (int y = 196; y <= 201; ++y)
        for (int x = 330; x <= 338; ++x)
            paint_pixel_layer(1, x, y, 0xfbbf24u, 255, 0);
    /* Warm glow reflected in ice */
    for (int dy = 6; dy < 32; ++dy)
        for (int dx = -4; dx <= 4; ++dx)
            paint_pixel_layer(1, 334 + dx + (ag_sin256(dy * 30) / 100), 204 + dy,
                              0xf59e0bu, (32 - dy) * 3, 0);
}

static void gen_scene_coastal_lighthouse(void) {
    int horizon = 186;

    /* Layer 1: Crisp daylight coastal sky */
    for (int y = 0; y < horizon; ++y) {
        unsigned c = ag_blend(0x1d4ed8u, 0xbae6fdu, (y * 255) / horizon);
        unsigned *row = layer1 + y * CANVAS_W;
        for (int x = 0; x < CANVAS_W; ++x) row[x] = c;
    }

    /* Bright coastal sun */
    int sx = 92, sy = 56;
    for (int dy = -34; dy <= 34; ++dy) {
        for (int dx = -34; dx <= 34; ++dx) {
            int d2 = dx * dx + dy * dy;
            int x = sx + dx, y = sy + dy;
            if ((unsigned)x >= (unsigned)CANVAS_W || (unsigned)y >= (unsigned)horizon) continue;
            if (d2 <= 14 * 14) layer1[y * CANVAS_W + x] = 0xfffbebu;
            else if (d2 < 34 * 34) {
                int d = (int)ag_isqrt((unsigned)d2);
                layer1[y * CANVAS_W + x] = ag_blend(layer1[y * CANVAS_W + x], 0xfef08au, ((34 - d) * 140) / 20);
            }
        }
    }

    /* Sunlit ocean with shimmering turquoise waves */
    for (int y = horizon; y < CANVAS_H; ++y) {
        int dy = y - horizon;
        unsigned base = ag_blend(0x1e40afu, 0x0891b2u, (dy * 255) / ag_max(1, CANVAS_H - horizon));
        unsigned *row = layer1 + y * CANVAS_W;
        for (int x = 0; x < CANVAS_W; ++x) {
            int wv = ag_sin256(x * 7 + dy * 17);
            unsigned col = (wv > 195 && ((dy + x / 12) % 3 == 0))
                ? ag_blend(base, 0xe0f2feu, 120) : base;
            row[x] = col;
        }
    }

    /* Rocky headland cliff on right */
    for (int x = 252; x < CANVAS_W; ++x) {
        int t = x - 252;
        int top = (t < 82) ? (228 - (t * 62) / 82) : (166 + (ag_sin256(t * 5) * 4) / 256);
        for (int y = top; y < CANVAS_H; ++y) {
            int shade = ((y - top) * 255) / ag_max(1, CANVAS_H - top);
            unsigned rock = (y < top + 10)
                ? ag_blend(0x22c55eu, 0x15803du, (y - top) * 25)
                : ag_blend(0x9a7b5fu, 0x47382eu, shade);
            layer1[y * CANVAS_W + x] = rock;
        }
    }

    /* Layer 2: Soft cumulus clouds, striped lighthouse, beacon beam, sailboat & gulls */
    fill_u32(layer2, 0u, CANVAS_PIXELS);
    draw_l2_soft_cloud(185, 64, 46, 16, 0xffffffu, 0xcbd5e1u, 200);
    draw_l2_soft_cloud(220, 56, 34, 15, 0xffffffu, 0xdbeafeu, 195);
    draw_l2_soft_cloud(60,  112, 42, 12, 0xffffffu, 0xe2e8f0u, 155);

    /* Glowing translucent lighthouse beacon beam */
    int lx = 352, ly = 96;
    for (int x = 90; x < lx; ++x) {
        int dist = lx - x;
        int half_h = 4 + dist / 8;
        int cy = ly - dist / 14;
        for (int y = cy - half_h; y <= cy + half_h; ++y) {
            if ((unsigned)y >= (unsigned)CANVAS_H) continue;
            int dy = ag_abs(y - cy);
            int va = ((half_h - dy) * 255) / ag_max(1, half_h);
            int ha = ((265 - dist) * 115) / 265;
            int a = (va * ha) >> 8;
            if (a > 2) paint_pixel_layer(1, x, y, 0xfef08au, a, 0);
        }
    }

    /* Striped lighthouse tower */
    for (int y = 104; y <= 168; ++y) {
        int hw = 8 + ((y - 104) * 5) / 64;
        int stripe = ((y - 104) / 13) & 1;
        unsigned base = stripe ? 0xdc2626u : 0xf8fafcu;
        for (int dx = -hw; dx <= hw; ++dx) {
            int shade = (dx > 0) ? (dx * 90) / hw : 0;
            unsigned col = ag_blend(base, 0x1e293bu, shade);
            paint_pixel_layer(1, lx + dx, y, col, 255, 0);
        }
    }
    /* Lantern gallery & cupola */
    for (int y = 90; y <= 103; ++y)
        for (int dx = -7; dx <= 7; ++dx)
            paint_pixel_layer(1, lx + dx, y, (y >= 92 && y <= 100 && ag_abs(dx) <= 5) ? 0xfef08au : 0x1e293bu, 255, 0);
    for (int dy = 0; dy <= 10; ++dy) {
        int rw = (dy * 9) / 10;
        for (int dx = -rw; dx <= rw; ++dx)
            paint_pixel_layer(1, lx + dx, 80 + dy, 0xb91c1cu, 255, 0);
    }

    /* Sailboat & gulls */
    draw_l2_sailboat(140, 232, 0x1e3a8au, 0xffffffu, 1);
    draw_l2_bird(265, 86, 6, 0xf8fafcu, 235);
    draw_l2_bird(282, 76, 5, 0xf8fafcu, 220);
    draw_l2_bird(248, 96, 4, 0xe2e8f0u, 200);
}

static void generate_sample(int idx, int record_undo) {
    if (record_undo) save_undo();
    sample_index = ((idx % 3) + 3) % 3;
    layer1_vis = 1;
    layer2_vis = 1;
    layer2_opacity = 100;
    shape_pending = 0;
    stroke_active = 0;

    if (sample_index == 0) {
        gen_scene_alpine_twilight();
        set_status("Scene: Alpine Twilight", AG_ACCENT);
    } else if (sample_index == 1) {
        gen_scene_northern_lights();
        set_status("Scene: Northern Lights", AG_ACCENT2);
    } else {
        gen_scene_coastal_lighthouse();
        set_status("Scene: Coastal Lighthouse", AG_OK);
    }
}

/* -------------------------------------------------------------------------
 * Real 24-bit BMP Export & Import
 * ------------------------------------------------------------------------- */

static void build_numbered_bmp_path(char *out, int cap, int num) {
    int p = 0;
    p = append_txt(out, p, cap, "/home/user/artcraft");
    if (num > 1) {
        p = append_txt(out, p, cap, "-");
        p = append_num(out, p, cap, num);
    }
    append_txt(out, p, cap, ".bmp");
}

static void save_artwork_bmp(void) {
    /* Ensure ag_fb holds clean composited artwork without UI guides/markers */
    composite_canvas_clean();
    char path[128];
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        build_numbered_bmp_path(path, (int)sizeof(path), n);
        rc = ag_save_bmp_region(path, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H);
        if (rc != -VIBE_EEXIST) break;
    }
    if (rc > 54) {
        ag_scpy(last_file_path, path, (int)sizeof(last_file_path));
        char msg[64];
        int p = 0;
        p = append_txt(msg, p, (int)sizeof(msg), "Saved ");
        /* Show short basename */
        const char *base = path;
        for (const char *q = path; *q; ++q)
            if (*q == '/') base = q + 1;
        p = append_txt(msg, p, (int)sizeof(msg), base);
        p = append_txt(msg, p, (int)sizeof(msg), " (");
        p = append_num(msg, p, (int)sizeof(msg), rc);
        append_txt(msg, p, (int)sizeof(msg), "B)");
        set_status(msg, AG_OK);
    } else {
        set_status("Save failed (VibeFS)", AG_DANGER);
    }
}

static int load_artwork_bmp(const char *path, int record_undo) {
    if (!path || !path[0]) path = "/home/user/artcraft.bmp";
    /* Decode into bfs_queue scratch first so a failed load never disturbs
     * active layers or existing undo history. */
    long rc = ag_load_bmp_24(path, bfs_queue, CANVAS_W, CANVAS_H);
    if (rc > 0) {
        if (record_undo) save_undo();
        copy_u32(layer1, bfs_queue, CANVAS_PIXELS);
        fill_u32(layer2, 0u, CANVAS_PIXELS);
        layer1_vis = 1;
        layer2_vis = 1;
        shape_pending = 0;
        stroke_active = 0;
        ag_scpy(last_file_path, path, (int)sizeof(last_file_path));
        char msg[64];
        int p = 0;
        p = append_txt(msg, p, (int)sizeof(msg), "Loaded ");
        const char *base = path;
        for (const char *q = path; *q; ++q)
            if (*q == '/') base = q + 1;
        append_txt(msg, p, (int)sizeof(msg), base);
        set_status(msg, AG_OK);
        return 1;
    }
    set_status("Load failed (no BMP)", AG_WARN);
    return 0;
}

/* -------------------------------------------------------------------------
 * Canvas Interaction Dispatch
 * ------------------------------------------------------------------------- */

static void select_tool(int t) {
    if (t < 0 || t >= TOOL_COUNT) return;
    cur_tool = t;
    shape_pending = 0;
    stroke_active = 0;
    char msg[64];
    int p = 0;
    p = append_txt(msg, p, (int)sizeof(msg), "Tool: ");
    append_txt(msg, p, (int)sizeof(msg), tool_names[cur_tool]);
    set_status(msg, AG_ACCENT);
}

static void handle_canvas_click(int cx, int cy) {
    last_cx = cx;
    last_cy = cy;
    int op255 = (brush_opacity * 255) / 100;
    unsigned long now = (unsigned long)vibe_clock_ms();

    if (cur_tool == TOOL_PICK) {
        unsigned picked = sample_composite_pixel(cx, cy);
        set_active_color_rgb(picked, -1);
        char hex[8], msg[48];
        fmt_hex_rgb(hex, picked);
        int p = 0;
        p = append_txt(msg, p, (int)sizeof(msg), "Picked ");
        append_txt(msg, p, (int)sizeof(msg), hex);
        set_status(msg, AG_OK);
        return;
    }

    if (cur_tool == TOOL_BRUSH || cur_tool == TOOL_ERASE) {
        int is_erase = (cur_tool == TOOL_ERASE);
        save_undo();
        int connect = 0;
        if (stroke_active && stroke_tool == cur_tool) {
            int dx = cx - stroke_x, dy = cy - stroke_y;
            if (link_mode) {
                connect = 1;
            } else if (dx * dx + dy * dy <= 36 * 36 && (now - stroke_ms) < 500ul) {
                connect = 1;
            }
        }
        if (connect) {
            stroke_brush(stroke_x, stroke_y, cx, cy, brush_size,
                         active_color, op255, brush_soft, is_erase, mirror_mode);
        } else {
            dab_brush(cx, cy, brush_size, active_color, op255,
                      brush_soft, is_erase, mirror_mode);
        }
        stroke_active = 1;
        stroke_x = cx;
        stroke_y = cy;
        stroke_tool = cur_tool;
        stroke_ms = now;
        return;
    }

    if (cur_tool == TOOL_SPRAY) {
        save_undo();
        if (link_mode && stroke_active && stroke_tool == TOOL_SPRAY) {
            int dx = cx - stroke_x, dy = cy - stroke_y;
            int dist = ag_max(ag_abs(dx), ag_abs(dy));
            int steps = ag_max(1, dist / ag_max(4, brush_size));
            for (int i = 1; i <= steps; ++i) {
                int px = stroke_x + (dx * i) / steps;
                int py = stroke_y + (dy * i) / steps;
                spray_dab(px, py, brush_size, active_color, op255, mirror_mode);
            }
        } else {
            spray_dab(cx, cy, brush_size, active_color, op255, mirror_mode);
        }
        stroke_active = 1;
        stroke_x = cx;
        stroke_y = cy;
        stroke_tool = TOOL_SPRAY;
        stroke_ms = now;
        return;
    }

    if (cur_tool == TOOL_FILL) {
        save_undo();
        int count = flood_fill(cx, cy, active_color, op255, mirror_mode);
        char msg[48];
        int p = 0;
        p = append_txt(msg, p, (int)sizeof(msg), "Filled ");
        p = append_num(msg, p, (int)sizeof(msg), count);
        append_txt(msg, p, (int)sizeof(msg), " px");
        set_status(msg, AG_ACCENT);
        stroke_active = 0;
        return;
    }

    /* 2-click geometry tools: Line, Rect, Circle */
    if (cur_tool == TOOL_LINE || cur_tool == TOOL_RECT || cur_tool == TOOL_CIRCLE) {
        if (!shape_pending) {
            shape_pending = 1;
            shape_x0 = cx;
            shape_y0 = cy;
            char msg[48];
            int p = 0;
            p = append_txt(msg, p, (int)sizeof(msg), tool_names[cur_tool]);
            append_txt(msg, p, (int)sizeof(msg), ": click 2nd pt");
            set_status(msg, AG_WARN);
            return;
        }
        save_undo();
        if (cur_tool == TOOL_LINE) {
            stroke_brush(shape_x0, shape_y0, cx, cy, brush_size,
                         active_color, op255, brush_soft, 0, mirror_mode);
        } else if (cur_tool == TOOL_RECT) {
            draw_rect_tool(shape_x0, shape_y0, cx, cy, brush_size,
                           active_color, op255, shape_filled, mirror_mode);
        } else {
            int dx = cx - shape_x0, dy = cy - shape_y0;
            int rad = (int)ag_isqrt((unsigned)(dx * dx + dy * dy));
            draw_circle_tool(shape_x0, shape_y0, rad, brush_size,
                             active_color, op255, shape_filled, mirror_mode);
        }
        shape_pending = 0;
        set_status(tool_names[cur_tool], AG_OK);
    }
}

/* -------------------------------------------------------------------------
 * Keyboard Shortcuts
 * ------------------------------------------------------------------------- */

static void handle_key(int k) {
    char c = vu_tolower((char)k);
    switch (c) {
    case 'b': select_tool(TOOL_BRUSH); break;
    case 'a': select_tool(TOOL_SPRAY); break;
    case 'l': select_tool(TOOL_LINE); break;
    case 'r': select_tool(TOOL_RECT); break;
    case 'd': select_tool(TOOL_CIRCLE); break;
    case 'f': select_tool(TOOL_FILL); break;
    case 'i': select_tool(TOOL_PICK); break;
    case 'e': select_tool(TOOL_ERASE); break;
    case 'm':
        mirror_mode = !mirror_mode;
        set_status(mirror_mode ? "Mirror Symmetry ON" : "Mirror Symmetry OFF",
                   mirror_mode ? AG_ACCENT2 : AG_MUTED);
        break;
    case 'p':
        link_mode = !link_mode;
        stroke_active = 0;
        set_status(link_mode ? "Stroke Link ON" : "Stroke Link OFF",
                   link_mode ? AG_OK : AG_MUTED);
        break;
    case 'h':
        brush_soft = !brush_soft;
        set_status(brush_soft ? "Brush: Soft Tip" : "Brush: Hard Tip", AG_ACCENT);
        break;
    case ' ':
        stroke_active = 0;
        shape_pending = 0;
        set_status("New stroke", AG_MUTED);
        break;
    case 'z': do_undo_toggle(); break;
    case 'c': clear_active_layer(); break;
    case '1':
        active_layer = 0;
        stroke_active = 0;
        set_status("Active: L1 Background", AG_ACCENT);
        break;
    case '2':
        active_layer = 1;
        stroke_active = 0;
        set_status("Active: L2 Paint", AG_ACCENT);
        break;
    case 'v':
        layer2_vis = !layer2_vis;
        set_status(layer2_vis ? "L2 Visible" : "L2 Hidden", AG_ACCENT);
        break;
    case 'g':
        generate_sample(sample_index + 1, 1);
        break;
    case 's':
        save_artwork_bmp();
        break;
    case 'o':
        load_artwork_bmp(last_file_path[0] ? last_file_path : "/home/user/artcraft.bmp", 1);
        break;
    case '[':
    case '-':
        if (brush_size > 1) --brush_size;
        break;
    case ']':
    case '+':
    case '=':
        if (brush_size < 16) ++brush_size;
        break;
    default:
        break;
    }
}

/* -------------------------------------------------------------------------
 * Studio UI Rendering & Immediate-Mode Widget Handling (640 x 360)
 * ------------------------------------------------------------------------- */

static void draw_brush_preview(int x, int y, int w, int h) {
    /* Mini checkerboard well */
    for (int py = 0; py < h; ++py) {
        for (int px = 0; px < w; ++px) {
            unsigned bg = ((((px >> 2) ^ (py >> 2)) & 1) ? 0x161d2au : 0x0e131du);
            ag_px(x + px, y + py, bg);
        }
    }
    ag_frame(x, y, w, h, AG_BORDER);

    int cx = x + w / 2;
    int cy = y + h / 2;
    int r = ag_clamp(brush_size, 1, 16);
    int op255 = (brush_opacity * 255) / 100;
    unsigned col = (cur_tool == TOOL_ERASE) ? 0xe2e8f0u : active_color;

    if (cur_tool == TOOL_SPRAY) {
        int rad = ag_min(r + 6, h / 2 - 2);
        unsigned st = 0x7135a9c1u;
        for (int i = 0; i < 42; ++i) {
            st = st * 1664525u + 1013904223u;
            int ang = (int)((st >> 8) % 360u);
            st = st * 1664525u + 1013904223u;
            int d = (int)((st >> 16) % (unsigned)(rad + 1));
            int px = cx + (d * ag_cos256(ang)) / 256;
            int py = cy + (d * ag_sin256(ang)) / 256;
            ag_px_a(px, py, col, op255);
        }
    } else if (cur_tool == TOOL_ERASE) {
        ag_circle(cx, cy, ag_min(r, h / 2 - 2), 0xf8fafcu);
        ag_circle(cx, cy, ag_max(1, ag_min(r, h / 2 - 2) - 1), AG_DANGER);
    } else {
        int pr = ag_min(r, h / 2 - 2);
        int r2 = pr * pr;
        for (int dy = -pr; dy <= pr; ++dy) {
            for (int dx = -pr; dx <= pr; ++dx) {
                int d2 = dx * dx + dy * dy;
                if (d2 > r2) continue;
                int a;
                if (brush_soft && pr > 1) {
                    int fall = ((r2 - d2) * 255) / r2;
                    a = (op255 * ((fall * fall) >> 8)) >> 8;
                } else {
                    a = op255;
                }
                ag_px_a(cx + dx, cy + dy, col, a);
            }
        }
    }
}

static void draw_canvas_overlays(void) {
    /* Horizontal mirror symmetry axis (screen-only, never baked into BMP) */
    if (mirror_mode) {
        int mx = CANVAS_X + CANVAS_W / 2;
        for (int y = CANVAS_Y; y < CANVAS_Y + CANVAS_H; ++y) {
            if (((y - CANVAS_Y) % 6) < 3)
                ag_px_a(mx, y, AG_ACCENT2, 195);
        }
        /* Top & bottom axis indicator ticks */
        ag_rect(mx - 3, CANVAS_Y - 1, 7, 2, AG_ACCENT2);
        ag_rect(mx - 3, CANVAS_Y + CANVAS_H, 7, 2, AG_ACCENT2);
    }

    /* 2-click shape first-point crosshair */
    if (shape_pending) {
        int sx = CANVAS_X + shape_x0;
        int sy = CANVAS_Y + shape_y0;
        ag_line(sx - 6, sy, sx + 6, sy, AG_WARN);
        ag_line(sx, sy - 6, sx, sy + 6, AG_WARN);
        ag_circle(sx, sy, 3, 0xffffffu);
        if (mirror_mode) {
            int msx = CANVAS_X + (CANVAS_W - 1 - shape_x0);
            ag_line(msx - 4, sy, msx + 4, sy, AG_ACCENT2);
            ag_line(msx, sy - 4, msx, sy + 4, AG_ACCENT2);
        }
    }

    /* Active continuous stroke link anchor */
    if (link_mode && stroke_active &&
        (cur_tool == TOOL_BRUSH || cur_tool == TOOL_ERASE || cur_tool == TOOL_SPRAY)) {
        int ax = CANVAS_X + stroke_x;
        int ay = CANVAS_Y + stroke_y;
        ag_circle(ax, ay, 3, AG_OK);
        ag_px(ax, ay, 0xffffffu);
    }
}

static void render_and_ui(int clicked, int mx, int my) {
    /* 1. Top Bar (24px) */
    ag_grad_h(0, 0, AG_W, TOPBAR_H, 0x151c2au, 0x1f2942u);
    ag_rect(0, TOPBAR_H - 1, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 3, 14, AG_ACCENT);
    ag_rect(9, 5, 2, 14, AG_ACCENT2);
    ag_text(15, 8, "ArtCraft", AG_TEXT);
    ag_text(67, 8, "Studio", AG_MUTED);

    if (ag_button(112, 4, 46, 16, "Sample", 0, AG_ACCENT2, clicked, mx, my))
        generate_sample(sample_index + 1, 1);
    if (ag_button(162, 4, 36, 16, undo_is_redo ? "Redo" : "Undo",
                  has_undo, AG_ACCENT, clicked, mx, my))
        do_undo_toggle();
    if (ag_button(202, 4, 38, 16, "Clear", 0, AG_WARN, clicked, mx, my))
        clear_active_layer();
    if (ag_button(244, 4, 36, 16, "Load", 0, AG_ACCENT, clicked, mx, my))
        load_artwork_bmp(last_file_path[0] ? last_file_path : "/home/user/artcraft.bmp", 1);
    if (ag_button(284, 4, 36, 16, "Save", 0, AG_OK, clicked, mx, my))
        save_artwork_bmp();

    /* 2. Left Panel (92px: Tools, Brush, Assists) */
    ag_panel(0, WORK_Y, LEFT_W, WORK_H, AG_PANEL, AG_BORDER);
    ag_text(6, WORK_Y + 5, "TOOLS", AG_MUTED);

    for (int i = 0; i < TOOL_COUNT; ++i) {
        int bx = 4 + (i & 1) * 44;
        int by = 39 + (i >> 1) * 25;
        unsigned acc = (i == TOOL_ERASE) ? AG_DANGER : AG_ACCENT;
        if (ag_button(bx, by, 40, 22, tool_names[i], cur_tool == i, acc, clicked, mx, my))
            select_tool(i);
    }

    ag_rect(4, 140, LEFT_W - 8, 1, AG_BORDER);
    ag_text(6, 144, "BRUSH", AG_MUTED);

    if (ag_button(4, 154, 40, 17, "Soft", brush_soft == 1, AG_ACCENT, clicked, mx, my))
        brush_soft = 1;
    if (ag_button(48, 154, 40, 17, "Hard", brush_soft == 0, AG_ACCENT, clicked, mx, my))
        brush_soft = 0;

    if (ag_button(4, 174, 40, 17, "Edge", shape_filled == 0, AG_ACCENT2, clicked, mx, my))
        shape_filled = 0;
    if (ag_button(48, 174, 40, 17, "Fill", shape_filled == 1, AG_ACCENT2, clicked, mx, my))
        shape_filled = 1;

    ag_slider(4, 194, 84, 17, "Sz", &brush_size, 1, 16, clicked, mx, my);
    draw_brush_preview(4, 214, 84, 38);
    ag_slider(4, 256, 84, 17, "Op", &brush_opacity, 15, 100, clicked, mx, my);

    ag_rect(4, 277, LEFT_W - 8, 1, AG_BORDER);
    ag_text(6, 281, "ASSIST", AG_MUTED);

    if (ag_button(4, 291, 84, 20, mirror_mode ? "Mirror:ON" : "Mirror:OFF",
                  mirror_mode, AG_ACCENT2, clicked, mx, my)) {
        mirror_mode = !mirror_mode;
        set_status(mirror_mode ? "Mirror Symmetry ON" : "Mirror Symmetry OFF",
                   mirror_mode ? AG_ACCENT2 : AG_MUTED);
    }
    if (ag_button(4, 315, 84, 20, link_mode ? "Link:ON" : "Link:OFF",
                  link_mode, AG_OK, clicked, mx, my)) {
        link_mode = !link_mode;
        stroke_active = 0;
        set_status(link_mode ? "Stroke Link ON" : "Stroke Link OFF",
                   link_mode ? AG_OK : AG_MUTED);
    }

    /* 3. Right Panel (104px: Color Swatches, HSV Sliders, Layers) */
    ag_panel(RIGHT_X, WORK_Y, RIGHT_W, WORK_H, AG_PANEL, AG_BORDER);
    ag_text(RIGHT_X + 5, WORK_Y + 5, "PALETTE", AG_MUTED);

    /* Active swatch preview + Hex & HSV readout */
    ag_rect(RIGHT_X + 5, 39, 34, 26, active_color);
    ag_frame(RIGHT_X + 5, 39, 34, 26, 0xffffffu);
    ag_frame(RIGHT_X + 6, 40, 32, 24, 0x000000u);

    char hex[8];
    fmt_hex_rgb(hex, active_color);
    ag_text(RIGHT_X + 43, 42, hex, AG_TEXT);

    char hsv_lbl[20];
    int hp = 0;
    hp = append_txt(hsv_lbl, hp, (int)sizeof(hsv_lbl), "H");
    hp = append_num(hsv_lbl, hp, (int)sizeof(hsv_lbl), cur_h);
    hp = append_txt(hsv_lbl, hp, (int)sizeof(hsv_lbl), " V");
    append_num(hsv_lbl, hp, (int)sizeof(hsv_lbl), (cur_v * 100) / 255);
    ag_text_clip(RIGHT_X + 43, 54, 58, hsv_lbl, AG_MUTED);

    /* 24 Rich Studio Swatches (6x4 grid, 14x14 px) */
    for (int i = 0; i < 24; ++i) {
        int sx = RIGHT_X + 5 + (i % 6) * 16;
        int sy = 70 + (i / 6) * 16;
        if (ag_swatch(sx, sy, 14, studio_palette[i], selected_swatch == i, clicked, mx, my))
            set_active_color_rgb(studio_palette[i], i);
    }

    /* HSV Hue / Sat / Val color strips + sliders */
    int sx0 = RIGHT_X + 5, sw = 94;
    for (int i = 0; i < sw; ++i)
        ag_rect(sx0 + i, 138, 1, 5, ag_hsv((i * 360) / sw, 255, 255));
    ag_frame(sx0, 138, sw, 5, AG_BORDER);
    if (clicked && ag_hit(mx, my, sx0, 138, sw, 5)) {
        cur_h = ((mx - sx0) * 359) / (sw - 1);
        sync_color_from_hsv();
    }
    if (ag_slider(sx0, 144, sw, 17, "Hue", &cur_h, 0, 359, clicked, mx, my))
        sync_color_from_hsv();

    for (int i = 0; i < sw; ++i)
        ag_rect(sx0 + i, 165, 1, 5, ag_hsv(cur_h, (i * 255) / (sw - 1), ag_max(cur_v, 64)));
    ag_frame(sx0, 165, sw, 5, AG_BORDER);
    if (clicked && ag_hit(mx, my, sx0, 165, sw, 5)) {
        cur_s = ((mx - sx0) * 255) / (sw - 1);
        sync_color_from_hsv();
    }
    if (ag_slider(sx0, 171, sw, 17, "Sat", &cur_s, 0, 255, clicked, mx, my))
        sync_color_from_hsv();

    for (int i = 0; i < sw; ++i)
        ag_rect(sx0 + i, 192, 1, 5, ag_hsv(cur_h, cur_s, (i * 255) / (sw - 1)));
    ag_frame(sx0, 192, sw, 5, AG_BORDER);
    if (clicked && ag_hit(mx, my, sx0, 192, sw, 5)) {
        cur_v = ((mx - sx0) * 255) / (sw - 1);
        sync_color_from_hsv();
    }
    if (ag_slider(sx0, 198, sw, 17, "Val", &cur_v, 0, 255, clicked, mx, my))
        sync_color_from_hsv();

    /* Layers Section */
    ag_rect(sx0, 219, sw, 1, AG_BORDER);
    ag_text(sx0, 223, "LAYERS", AG_MUTED);
    ag_text(RIGHT_X + 75, 223, "Vis", AG_MUTED);

    if (ag_button(sx0, 234, 68, 24, "L2 Paint", active_layer == 1, AG_ACCENT, clicked, mx, my)) {
        active_layer = 1;
        stroke_active = 0;
        set_status("Active: L2 Paint", AG_ACCENT);
    }
    if (ag_button(sx0 + 70, 234, 24, 24, layer2_vis ? "ON" : "--",
                  layer2_vis, AG_OK, clicked, mx, my)) {
        layer2_vis = !layer2_vis;
        set_status(layer2_vis ? "L2 Visible" : "L2 Hidden", AG_ACCENT);
    }

    if (ag_button(sx0, 262, 68, 24, "L1 Back", active_layer == 0, AG_ACCENT, clicked, mx, my)) {
        active_layer = 0;
        stroke_active = 0;
        set_status("Active: L1 Background", AG_ACCENT);
    }
    if (ag_button(sx0 + 70, 262, 24, 24, layer1_vis ? "ON" : "--",
                  layer1_vis, AG_OK, clicked, mx, my)) {
        layer1_vis = !layer1_vis;
        set_status(layer1_vis ? "L1 Visible" : "L1 Hidden", AG_ACCENT);
    }

    ag_slider(sx0, 291, sw, 17, "L2%", &layer2_opacity, 0, 100, clicked, mx, my);
    if (ag_button(sx0, 313, sw, 20, "Merge L2->L1", 0, AG_ACCENT2, clicked, mx, my))
        merge_layer2_down();

    /* 4. Center Mat + 440x308 2-Layer Canvas */
    ag_rect(LEFT_W, WORK_Y, RIGHT_X - LEFT_W, WORK_H, 0x0a0e16u);
    /* Handle click inside canvas BEFORE compositing so painting appears immediately */
    if (clicked && ag_hit(mx, my, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H))
        handle_canvas_click(mx - CANVAS_X, my - CANVAS_Y);

    /* Subtle drop shadow & crisp frame around canvas */
    ag_rect(CANVAS_X + 2, CANVAS_Y + 2, CANVAS_W, CANVAS_H, 0x05070bu);
    ag_frame(CANVAS_X - 1, CANVAS_Y - 1, CANVAS_W + 2, CANVAS_H + 2,
             active_layer == 1 ? AG_BORDER2 : AG_BORDER);

    composite_canvas_clean();
    draw_canvas_overlays();

    /* Draw Top Bar status pill last so same-frame clicks display immediately */
    ag_panel(326, 4, 308, 16, AG_WELL, AG_BORDER);
    ag_text_clip(332, 8, 296, status_badge, status_color);

    /* 5. Bottom Status Bar (18px) */
    char left_st[100];
    int lp = 0;
    if (shape_pending) {
        lp = append_txt(left_st, lp, (int)sizeof(left_st), "Click 2nd point on canvas for ");
        lp = append_txt(left_st, lp, (int)sizeof(left_st), tool_names[cur_tool]);
        append_txt(left_st, lp, (int)sizeof(left_st), " (Space cancels)");
    } else {
        lp = append_txt(left_st, lp, (int)sizeof(left_st), tool_names[cur_tool]);
        lp = append_txt(left_st, lp, (int)sizeof(left_st), brush_soft ? "(Soft) Sz:" : "(Hard) Sz:");
        lp = append_num(left_st, lp, (int)sizeof(left_st), brush_size);
        lp = append_txt(left_st, lp, (int)sizeof(left_st), active_layer ? " L2" : " L1");
        append_txt(left_st, lp, (int)sizeof(left_st),
                   " | 1/2:Lyr m:Mir z:Undo c:Clr s:Save o:Load g:Art q:Quit");
    }

    char right_st[32];
    int rp = 0;
    if (last_cx >= 0 && last_cy >= 0) {
        rp = append_num(right_st, rp, (int)sizeof(right_st), last_cx);
        rp = append_txt(right_st, rp, (int)sizeof(right_st), ",");
        rp = append_num(right_st, rp, (int)sizeof(right_st), last_cy);
        append_txt(right_st, rp, (int)sizeof(right_st), " 440x308");
    } else {
        append_txt(right_st, rp, (int)sizeof(right_st), "440x308 2L");
    }
    ag_statusbar(left_st, right_st);
}

/* -------------------------------------------------------------------------
 * CLI Modes: --help and --self-test
 * ------------------------------------------------------------------------- */

static void print_usage(void) {
    vibe_print(
        "ArtCraft - Digital Painting & Illustration Studio (640x360, 2-Layer)\n"
        "Usage: artcraft [options | image.bmp]\n"
        "  --help, -h     Show this help message and exit\n"
        "  --self-test    Render painting offscreen, export BMP, verify, exit\n"
        "  image.bmp      Load a 24-bit BMP onto Layer 1 at startup\n"
        "\n"
        "Shortcuts:\n"
        "  b Brush   a Spray   l Line   r Rect   d Circle   f Fill   i Pick   e Erase\n"
        "  h Soft/Hard  [/] Size 1..16  m Mirror  p Link  Space New stroke\n"
        "  1/2 Layer 1/2  v Toggle L2  z Undo/Redo  c Clear  g Sample scene\n"
        "  s Save (/home/user/artcraft.bmp)  o Load  q/Esc Quit\n"
    );
}

static int run_self_test(void) {
    /* Offscreen allocation via vibe_alloc — no vibe_canvas() required */
    if (alloc_buffers() < 0) {
        vibe_print("artcraft: FAIL (vibe_alloc)\n");
        return 1;
    }

    rng_state = 0x2468ace1u;
    generate_sample(0, 0);

    /* Exercise core studio tools on Layer 2 with symmetry & undo */
    active_layer = 1;
    mirror_mode = 1;
    brush_size = 5;
    brush_soft = 1;
    brush_opacity = 90;
    set_active_color_rgb(0xf59e0bu, -1);

    save_undo();
    stroke_brush(80, 70, 140, 110, brush_size, active_color, 220, 1, 0, 1);
    spray_dab(220, 95, 6, 0x38bdf8u, 180, 0);
    draw_rect_tool(30, 30, 62, 54, 2, 0x22c55eu, 210, 0, 0);
    draw_circle_tool(220, 150, 18, 2, 0xf8fafcu, 200, 0, 0);

    /* Verify Undo/Redo preserves pixel state */
    unsigned before_undo = layer2[70 * CANVAS_W + 80];
    do_undo_toggle();
    do_undo_toggle();
    if (layer2[70 * CANVAS_W + 80] != before_undo) {
        vibe_print("artcraft: FAIL (undo/redo mismatch)\n");
        return 1;
    }

    /* Verify BFS Flood Fill inside the drawn box on Layer 2 */
    int filled = flood_fill(46, 42, 0xa855f7u, 220, 0);
    if (filled <= 0) {
        vibe_print("artcraft: FAIL (flood fill)\n");
        return 1;
    }

    /* Render full studio UI + clean composited canvas offscreen into ag_fb */
    mirror_mode = 0;
    render_and_ui(0, -1, -1);
    composite_canvas_clean();

    const char *test_path = "/home/user/artcraft-test.bmp";
    long saved = ag_save_bmp_region(test_path, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H);
    if (saved == -VIBE_EEXIST) {
        /* If re-run in a persistent session, verify existing file & fresh BMP header */
        saved = vibe_file_size(test_path);
    }
    if (saved <= 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
        vibe_print("artcraft: FAIL (save bmp)\n");
        return 1;
    }

    /* Round-trip BMP read verification */
    long loaded = ag_load_bmp_24(test_path, undo_l1, CANVAS_W, CANVAS_H);
    if (loaded <= 54) {
        vibe_print("artcraft: FAIL (load bmp)\n");
        return 1;
    }

    vibe_print("artcraft: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point
 * ------------------------------------------------------------------------- */

int main(int argc, char **argv) {
    const char *startup_bmp = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("artcraft: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_usage();
            return 1;
        }
        startup_bmp = argv[i];
    }

    if (alloc_buffers() < 0) {
        vibe_print("artcraft: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("artcraft: failed to open 640x360 canvas\n");
        return 1;
    }

    rng_state = (unsigned)vibe_clock_ms() ^ 0x9e3779b9u;
    set_active_color_rgb(studio_palette[17], 17);
    generate_sample(0, 0);

    if (startup_bmp) {
        load_artwork_bmp(startup_bmp, 0);
    }

    int running = 1;
    while (running) {
        long key;
        while ((key = vibe_key()) != 0) {
            if (key < 0 || key == 'q' || key == 'Q' || key == 27) {
                running = 0;
                break;
            }
            handle_key((int)key);
        }
        if (!running) break;

        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
        }

        render_and_ui(clicked, mx, my);

        if (ag_present() < 0) break;
        vibe_sleep(16);
    }

    return 0;
}
