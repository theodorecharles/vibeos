#include "art_gfx.h"
#include "vibe_util.h"

/* VectorCraft - Native x86-64 Vector Graphics & Bezier Illustration Studio
 * for VibeOS. Freestanding C99, zero libc, 640x360 software studio UI with
 * 400x300 artboard, 64-shape vector scene graph, integer de Casteljau
 * quadratic Bezier subdivision, .vec scene I/O, and 24-bit BMP export. */

#define VC_MAX_SHAPES 64
#define VC_GRID_STEP  10

/* Studio screen layout (640 x 360) */
#define TOP_H     24
#define BOT_Y     342
#define LEFT_W    86
#define RIGHT_X   504
#define RIGHT_W   (AG_W - RIGHT_X)

/* 4:3 Artboard centered in the viewport (scales cleanly to 160x120 BMP) */
#define CANVAS_X  95
#define CANVAS_Y  33
#define CANVAS_W  400
#define CANVAS_H  300

#define LAYER_ROWS 5

typedef enum {
    SHAPE_RECT    = 0,
    SHAPE_ELLIPSE = 1,
    SHAPE_LINE    = 2,
    SHAPE_TRI     = 3,
    SHAPE_BEZIER  = 4
} ShapeType;

typedef enum {
    TOOL_SELECT  = 0,
    TOOL_RECT    = 1,
    TOOL_ELLIPSE = 2,
    TOOL_TRI     = 3,
    TOOL_LINE    = 4,
    TOOL_BEZIER  = 5
} ToolType;

typedef struct {
    int type;
    int x1, y1; /* Rect/Ellipse corner 1, Line/Tri/Bezier P0 */
    int x2, y2; /* Rect/Ellipse corner 2, Line P1, Tri P1, Bezier P2 (end) */
    int x3, y3; /* Tri P2, Bezier P1 (quadratic control point) */
    unsigned fill_color;
    unsigned stroke_color;
    int filled;
    int stroked;
    int stroke_w; /* 1..5 */
} VecShape;

typedef struct {
    VecShape shapes[VC_MAX_SHAPES];
    int count;
    unsigned bg_color;
} VecScene;

typedef struct {
    VecScene scene;
    int sel;           /* Selected shape index, or -1 */
    int active_handle; /* Armed control handle index (0..3), or -1 */
    int tool;          /* Active ToolType */
    int pend_n;        /* Pending click points for multi-point tools (0..2) */
    int pend_x[2];
    int pend_y[2];

    /* Active drawing style (synced with selection) */
    unsigned cur_fill;
    unsigned cur_stroke;
    int cur_filled;
    int cur_stroked;
    int cur_stroke_w;
    int color_target;  /* 0 = Fill, 1 = Stroke */

    int grid_on;       /* Grid & Snap-to-Grid toggle */
    int light_paper;   /* 0 = Dark Artboard, 1 = Light Artboard */
    int layer_scroll;  /* Top scroll offset in Layers list */
    int quick_offset;  /* Stagger counter for quick-added shapes */

    char status[96];
    char last_vec_path[96];
} AppState;

static AppState app;
static char vec_io_buf[16384];
static VecScene load_scratch;
static VecScene test_scene_a;
static VecScene test_scene_b;

static void vc_copy_shape(VecShape *dst, const VecShape *src) {
    vu_memcpy(dst, src, sizeof(VecShape));
}

static void vc_copy_scene(VecScene *dst, const VecScene *src) {
    vu_memcpy(dst, src, sizeof(VecScene));
}

/* Curated 16-color creative studio swatch palette */
static const unsigned vc_palette[16] = {
    0xffffffu, 0xe2e8f0u, 0x94a3b8u, 0x1e293bu,
    0x0b1325u, 0x38bdf8u, 0x0ea5e9u, 0x6366f1u,
    0xa855f7u, 0xf43f5eu, 0xef4444u, 0xf97316u,
    0xf59e0bu, 0xfde047u, 0x22c55eu, 0x14b8a6u
};

/* =========================================================================
 * String, formatting, and integer helpers (zero libc)
 * ========================================================================= */

static int vc_append_str(char *dst, int pos, int cap, const char *s) {
    if (!dst || !s || pos < 0 || cap <= 0) return pos;
    while (*s && pos < cap - 1) dst[pos++] = *s++;
    dst[pos] = 0;
    return pos;
}

static int vc_append_ch(char *dst, int pos, int cap, char c) {
    if (!dst || pos < 0 || pos >= cap - 1) return pos;
    dst[pos++] = c;
    dst[pos] = 0;
    return pos;
}

static int vc_append_int(char *dst, int pos, int cap, int v) {
    char tmp[24];
    ag_int_str(tmp, (long)v);
    return vc_append_str(dst, pos, cap, tmp);
}

static int vc_append_hex6(char *dst, int pos, int cap, unsigned rgb) {
    static const char hx[] = "0123456789abcdef";
    rgb &= 0xffffffu;
    for (int shift = 20; shift >= 0; shift -= 4) {
        pos = vc_append_ch(dst, pos, cap, hx[(rgb >> shift) & 0xfu]);
    }
    return pos;
}

static void vc_set_status(const char *msg) {
    ag_scpy(app.status, msg ? msg : "", (int)sizeof(app.status));
}

static void vc_set_status2(const char *a, const char *b) {
    int p = 0;
    p = vc_append_str(app.status, p, (int)sizeof(app.status), a);
    vc_append_str(app.status, p, (int)sizeof(app.status), b);
}

static const char *vc_shape_name(int type) {
    switch (type) {
    case SHAPE_RECT:    return "RECT";
    case SHAPE_ELLIPSE: return "ELLIPSE";
    case SHAPE_LINE:    return "LINE";
    case SHAPE_TRI:     return "TRI";
    case SHAPE_BEZIER:  return "BEZIER";
    default:            return "SHAPE";
    }
}

static const char *vc_shape_short(int type) {
    switch (type) {
    case SHAPE_RECT:    return "REC";
    case SHAPE_ELLIPSE: return "ELP";
    case SHAPE_LINE:    return "LIN";
    case SHAPE_TRI:     return "TRI";
    case SHAPE_BEZIER:  return "BEZ";
    default:            return "SHP";
    }
}

static const char *vc_tool_name(int tool) {
    switch (tool) {
    case TOOL_SELECT:  return "SELECT";
    case TOOL_RECT:    return "RECT";
    case TOOL_ELLIPSE: return "ELLIPSE";
    case TOOL_TRI:     return "TRIANGLE";
    case TOOL_LINE:    return "LINE";
    case TOOL_BEZIER:  return "BEZIER";
    default:           return "TOOL";
    }
}

static int vc_snap(int v) {
    if (!app.grid_on) return v;
    int half = VC_GRID_STEP / 2;
    if (v >= 0) return ((v + half) / VC_GRID_STEP) * VC_GRID_STEP;
    return -(((-v) + half) / VC_GRID_STEP) * VC_GRID_STEP;
}

static unsigned long long vc_isqrt64(unsigned long long n) {
    if (n <= 1ull) return n;
    unsigned long long x = n;
    unsigned long long y = (x + 1ull) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

/* =========================================================================
 * Quadratic Bezier de Casteljau Subdivision & Vector Geometry
 * ========================================================================= */

#define VC_BEZ_MAX_PTS 72

/* Recursive 24.8 fixed-point integer de Casteljau subdivision.
 * Splits curve at t = 0.5 until chord deviation <= 0.5 px or depth == 6. */
static void vc_bezier_subdiv(int x0, int y0, int x1, int y1, int x2, int y2,
                             int depth, int *px, int *py, int *count, int cap) {
    int mx = (x0 + x2) >> 1;
    int my = (y0 + y2) >> 1;
    int err = ag_abs(x1 - mx) + ag_abs(y1 - my);
    if (depth >= 6 || (depth >= 2 && err <= 128)) {
        if (*count < cap) {
            px[*count] = (x2 + 128) >> 8;
            py[*count] = (y2 + 128) >> 8;
            (*count)++;
        }
        return;
    }
    int x01  = (x0 + x1) >> 1;
    int y01  = (y0 + y1) >> 1;
    int x12  = (x1 + x2) >> 1;
    int y12  = (y1 + y2) >> 1;
    int x012 = (x01 + x12) >> 1;
    int y012 = (y01 + y12) >> 1;
    vc_bezier_subdiv(x0, y0, x01, y01, x012, y012, depth + 1, px, py, count, cap);
    vc_bezier_subdiv(x012, y012, x12, y12, x2, y2, depth + 1, px, py, count, cap);
}

static int vc_bezier_flatten(const VecShape *s, int *px, int *py, int cap) {
    if (!s || cap < 2) return 0;
    int n = 0;
    px[n] = s->x1;
    py[n] = s->y1;
    n++;
    vc_bezier_subdiv(s->x1 << 8, s->y1 << 8,
                     s->x3 << 8, s->y3 << 8,
                     s->x2 << 8, s->y2 << 8,
                     0, px, py, &n, cap);
    return n;
}

static long long vc_dist2_seg(int px, int py, int ax, int ay, int bx, int by) {
    long long vx = (long long)(bx - ax);
    long long vy = (long long)(by - ay);
    long long wx = (long long)(px - ax);
    long long wy = (long long)(py - ay);
    long long len2 = vx * vx + vy * vy;
    if (len2 == 0) return wx * wx + wy * wy;
    long long dot = wx * vx + wy * vy;
    if (dot <= 0) return wx * wx + wy * wy;
    if (dot >= len2) {
        long long dx = (long long)(px - bx);
        long long dy = (long long)(py - by);
        return dx * dx + dy * dy;
    }
    /* Perpendicular squared distance = (wx*vy - wy*vx)^2 / len2 */
    long long cross = wx * vy - wy * vx;
    return (cross * cross) / len2;
}

static long long vc_cross2(int ax, int ay, int bx, int by, int cx, int cy) {
    return (long long)(bx - ax) * (long long)(cy - ay) -
           (long long)(by - ay) * (long long)(cx - ax);
}

static int vc_point_in_tri(int px, int py,
                           int x0, int y0, int x1, int y1, int x2, int y2) {
    long long c0 = vc_cross2(x0, y0, x1, y1, px, py);
    long long c1 = vc_cross2(x1, y1, x2, y2, px, py);
    long long c2 = vc_cross2(x2, y2, x0, y0, px, py);
    int has_neg = (c0 < 0) || (c1 < 0) || (c2 < 0);
    int has_pos = (c0 > 0) || (c1 > 0) || (c2 > 0);
    return !(has_neg && has_pos);
}

static void vc_shape_bbox(const VecShape *s, int *x0, int *y0, int *x1, int *y1) {
    int bx0 = s->x1, bx1 = s->x1, by0 = s->y1, by1 = s->y1;
    if (s->x2 < bx0) bx0 = s->x2;
    if (s->x2 > bx1) bx1 = s->x2;
    if (s->y2 < by0) by0 = s->y2;
    if (s->y2 > by1) by1 = s->y2;
    if (s->type == SHAPE_TRI) {
        if (s->x3 < bx0) bx0 = s->x3;
        if (s->x3 > bx1) bx1 = s->x3;
        if (s->y3 < by0) by0 = s->y3;
        if (s->y3 > by1) by1 = s->y3;
    } else if (s->type == SHAPE_BEZIER) {
        int px[VC_BEZ_MAX_PTS], py[VC_BEZ_MAX_PTS];
        int n = vc_bezier_flatten(s, px, py, VC_BEZ_MAX_PTS);
        for (int i = 0; i < n; ++i) {
            if (px[i] < bx0) bx0 = px[i];
            if (px[i] > bx1) bx1 = px[i];
            if (py[i] < by0) by0 = py[i];
            if (py[i] > by1) by1 = py[i];
        }
    }
    *x0 = bx0; *y0 = by0; *x1 = bx1; *y1 = by1;
}

static int vc_shape_handle_count(const VecShape *s) {
    switch (s->type) {
    case SHAPE_RECT:
    case SHAPE_ELLIPSE: return 4;
    case SHAPE_LINE:    return 2;
    case SHAPE_TRI:
    case SHAPE_BEZIER:  return 3;
    default:            return 0;
    }
}

static void vc_shape_get_handle(const VecShape *s, int idx, int *hx, int *hy) {
    switch (s->type) {
    case SHAPE_RECT:
    case SHAPE_ELLIPSE: {
        int x0 = ag_min(s->x1, s->x2), x1 = ag_max(s->x1, s->x2);
        int y0 = ag_min(s->y1, s->y2), y1 = ag_max(s->y1, s->y2);
        if (idx == 0)      { *hx = x0; *hy = y0; }
        else if (idx == 1) { *hx = x1; *hy = y0; }
        else if (idx == 2) { *hx = x1; *hy = y1; }
        else               { *hx = x0; *hy = y1; }
        break;
    }
    case SHAPE_LINE:
        if (idx == 0) { *hx = s->x1; *hy = s->y1; }
        else          { *hx = s->x2; *hy = s->y2; }
        break;
    case SHAPE_TRI:
        if (idx == 0)      { *hx = s->x1; *hy = s->y1; }
        else if (idx == 1) { *hx = s->x2; *hy = s->y2; }
        else               { *hx = s->x3; *hy = s->y3; }
        break;
    case SHAPE_BEZIER:
        if (idx == 0)      { *hx = s->x1; *hy = s->y1; }
        else if (idx == 1) { *hx = s->x3; *hy = s->y3; } /* Control point P1 */
        else               { *hx = s->x2; *hy = s->y2; } /* End point P2 */
        break;
    default:
        *hx = 0; *hy = 0;
        break;
    }
}

static void vc_shape_set_handle(VecShape *s, int idx, int nx, int ny) {
    nx = ag_clamp(nx, -60, CANVAS_W + 60);
    ny = ag_clamp(ny, -60, CANVAS_H + 60);
    switch (s->type) {
    case SHAPE_RECT:
    case SHAPE_ELLIPSE: {
        int x0 = ag_min(s->x1, s->x2), x1 = ag_max(s->x1, s->x2);
        int y0 = ag_min(s->y1, s->y2), y1 = ag_max(s->y1, s->y2);
        if (idx == 0)      { x0 = nx; y0 = ny; }
        else if (idx == 1) { x1 = nx; y0 = ny; }
        else if (idx == 2) { x1 = nx; y1 = ny; }
        else               { x0 = nx; y1 = ny; }
        s->x1 = ag_min(x0, x1);
        s->y1 = ag_min(y0, y1);
        s->x2 = ag_max(x0, x1);
        s->y2 = ag_max(y0, y1);
        break;
    }
    case SHAPE_LINE:
        if (idx == 0) { s->x1 = nx; s->y1 = ny; }
        else          { s->x2 = nx; s->y2 = ny; }
        break;
    case SHAPE_TRI:
        if (idx == 0)      { s->x1 = nx; s->y1 = ny; }
        else if (idx == 1) { s->x2 = nx; s->y2 = ny; }
        else               { s->x3 = nx; s->y3 = ny; }
        break;
    case SHAPE_BEZIER:
        if (idx == 0)      { s->x1 = nx; s->y1 = ny; }
        else if (idx == 1) { s->x3 = nx; s->y3 = ny; }
        else               { s->x2 = nx; s->y2 = ny; }
        break;
    default:
        break;
    }
}

static void vc_shape_move(VecShape *s, int dx, int dy) {
    if (!s || (dx == 0 && dy == 0)) return;
    s->x1 += dx; s->y1 += dy;
    s->x2 += dx; s->y2 += dy;
    if (s->type == SHAPE_TRI || s->type == SHAPE_BEZIER) {
        s->x3 += dx; s->y3 += dy;
    }
}

static int vc_scale_coord(int v, int c, int num, int den) {
    int d = v - c;
    int nd = (d * num) / den;
    if (nd == d && d != 0) nd += (num > den) ? (d > 0 ? 1 : -1) : (d > 0 ? -1 : 1);
    return c + nd;
}

static void vc_shape_scale(VecShape *s, int grow) {
    if (!s) return;
    int x0, y0, x1, y1;
    vc_shape_bbox(s, &x0, &y0, &x1, &y1);
    int cx = (x0 + x1) / 2;
    int cy = (y0 + y1) / 2;
    int num = grow ? 11 : 9;
    int den = 10;
    s->x1 = ag_clamp(vc_scale_coord(s->x1, cx, num, den), -60, CANVAS_W + 60);
    s->y1 = ag_clamp(vc_scale_coord(s->y1, cy, num, den), -60, CANVAS_H + 60);
    s->x2 = ag_clamp(vc_scale_coord(s->x2, cx, num, den), -60, CANVAS_W + 60);
    s->y2 = ag_clamp(vc_scale_coord(s->y2, cy, num, den), -60, CANVAS_H + 60);
    if (s->type == SHAPE_TRI || s->type == SHAPE_BEZIER) {
        s->x3 = ag_clamp(vc_scale_coord(s->x3, cx, num, den), -60, CANVAS_W + 60);
        s->y3 = ag_clamp(vc_scale_coord(s->y3, cy, num, den), -60, CANVAS_H + 60);
    }
}

static int vc_shape_hit(const VecShape *s, int ax, int ay) {
    int tol = ag_max(5, s->stroke_w + 3);
    long long tol2 = (long long)tol * (long long)tol;
    switch (s->type) {
    case SHAPE_RECT: {
        int x0 = ag_min(s->x1, s->x2), x1 = ag_max(s->x1, s->x2);
        int y0 = ag_min(s->y1, s->y2), y1 = ag_max(s->y1, s->y2);
        if (ax < x0 - tol || ax > x1 + tol || ay < y0 - tol || ay > y1 + tol)
            return 0;
        if (s->filled) return 1;
        /* Stroked-only rectangle: hit near any of the 4 edges */
        if (ax > x0 + tol && ax < x1 - tol && ay > y0 + tol && ay < y1 - tol)
            return 0;
        return 1;
    }
    case SHAPE_ELLIPSE: {
        int x0 = ag_min(s->x1, s->x2), x1 = ag_max(s->x1, s->x2);
        int y0 = ag_min(s->y1, s->y2), y1 = ag_max(s->y1, s->y2);
        int cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
        int rx = ag_max((x1 - x0) / 2, 1);
        int ry = ag_max((y1 - y0) / 2, 1);
        long long dx = (long long)(ax - cx);
        long long dy = (long long)(ay - cy);
        long long orx = (long long)(rx + tol);
        long long ory = (long long)(ry + tol);
        if (dx * dx * ory * ory + dy * dy * orx * orx > orx * orx * ory * ory)
            return 0;
        if (s->filled) return 1;
        int irx = rx - tol, iry = ry - tol;
        if (irx > 0 && iry > 0) {
            long long lx = (long long)irx, ly = (long long)iry;
            if (dx * dx * ly * ly + dy * dy * lx * lx < lx * lx * ly * ly)
                return 0;
        }
        return 1;
    }
    case SHAPE_LINE:
        return vc_dist2_seg(ax, ay, s->x1, s->y1, s->x2, s->y2) <= tol2;
    case SHAPE_TRI:
        if (s->filled && vc_point_in_tri(ax, ay, s->x1, s->y1, s->x2, s->y2, s->x3, s->y3))
            return 1;
        if (vc_dist2_seg(ax, ay, s->x1, s->y1, s->x2, s->y2) <= tol2) return 1;
        if (vc_dist2_seg(ax, ay, s->x2, s->y2, s->x3, s->y3) <= tol2) return 1;
        if (vc_dist2_seg(ax, ay, s->x3, s->y3, s->x1, s->y1) <= tol2) return 1;
        return 0;
    case SHAPE_BEZIER: {
        int px[VC_BEZ_MAX_PTS], py[VC_BEZ_MAX_PTS];
        int n = vc_bezier_flatten(s, px, py, VC_BEZ_MAX_PTS);
        for (int i = 0; i + 1 < n; ++i) {
            if (vc_dist2_seg(ax, ay, px[i], py[i], px[i + 1], py[i + 1]) <= tol2)
                return 1;
        }
        if (s->filled) {
            for (int i = 1; i + 1 < n; ++i) {
                if (vc_point_in_tri(ax, ay, px[0], py[0], px[i], py[i], px[i + 1], py[i + 1]))
                    return 1;
            }
        }
        return 0;
    }
    default:
        return 0;
    }
}

/* =========================================================================
 * Clipped Artboard Rasterization Engine (100% Integer)
 * ========================================================================= */

static inline void vc_px(int sx, int sy, unsigned rgb) {
    if (sx >= CANVAS_X && sx < CANVAS_X + CANVAS_W &&
        sy >= CANVAS_Y && sy < CANVAS_Y + CANVAS_H) {
        ag_fb[sy * AG_W + sx] = rgb & 0xffffffu;
    }
}

static inline void vc_px_a(int sx, int sy, unsigned rgb, int a) {
    if (sx >= CANVAS_X && sx < CANVAS_X + CANVAS_W &&
        sy >= CANVAS_Y && sy < CANVAS_Y + CANVAS_H) {
        unsigned *p = &ag_fb[sy * AG_W + sx];
        *p = ag_blend(*p, rgb, a);
    }
}

static void vc_hline(int sx0, int sx1, int sy, unsigned rgb) {
    if (sy < CANVAS_Y || sy >= CANVAS_Y + CANVAS_H) return;
    if (sx0 > sx1) { int t = sx0; sx0 = sx1; sx1 = t; }
    if (sx0 < CANVAS_X) sx0 = CANVAS_X;
    if (sx1 >= CANVAS_X + CANVAS_W) sx1 = CANVAS_X + CANVAS_W - 1;
    if (sx0 > sx1) return;
    rgb &= 0xffffffu;
    unsigned *row = ag_fb + sy * AG_W;
    for (int x = sx0; x <= sx1; ++x) row[x] = rgb;
}

/* Crisp distinct brush stamps for stroke widths 1..5 */
static void vc_brush(int sx, int sy, int sw, unsigned rgb) {
    sw = ag_clamp(sw, 1, 5);
    if (sw == 1) {
        vc_px(sx, sy, rgb);
    } else if (sw == 2) {
        vc_hline(sx, sx + 1, sy, rgb);
        vc_hline(sx, sx + 1, sy + 1, rgb);
    } else if (sw == 3) {
        vc_hline(sx, sx, sy - 1, rgb);
        vc_hline(sx - 1, sx + 1, sy, rgb);
        vc_hline(sx, sx, sy + 1, rgb);
    } else if (sw == 4) {
        vc_hline(sx - 1, sx, sy - 2, rgb);
        vc_hline(sx - 2, sx + 1, sy - 1, rgb);
        vc_hline(sx - 2, sx + 1, sy, rgb);
        vc_hline(sx - 1, sx, sy + 1, rgb);
    } else {
        vc_hline(sx - 1, sx + 1, sy - 2, rgb);
        vc_hline(sx - 2, sx + 2, sy - 1, rgb);
        vc_hline(sx - 2, sx + 2, sy, rgb);
        vc_hline(sx - 2, sx + 2, sy + 1, rgb);
        vc_hline(sx - 1, sx + 1, sy + 2, rgb);
    }
}

static void vc_thick_line(int x0, int y0, int x1, int y1, int sw, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vc_brush(x0, y0, sw, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vc_dashed_line(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int step = 0;
    for (;;) {
        if ((step % 6) < 4) vc_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        ++step;
    }
}

static void vc_fill_rect(int x0, int y0, int x1, int y1, unsigned rgb) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    int sy0 = ag_max(y0, CANVAS_Y);
    int sy1 = ag_min(y1, CANVAS_Y + CANVAS_H - 1);
    for (int y = sy0; y <= sy1; ++y) vc_hline(x0, x1, y, rgb);
}

static void vc_stroke_rect(int x0, int y0, int x1, int y1, int sw, unsigned rgb) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    sw = ag_clamp(sw, 1, 5);
    int lo = (sw - 1) / 2;
    int hi = sw / 2;
    vc_fill_rect(x0 - lo, y0 - lo, x1 + hi, y0 + hi, rgb);
    vc_fill_rect(x0 - lo, y1 - lo, x1 + hi, y1 + hi, rgb);
    vc_fill_rect(x0 - lo, y0 - lo, x0 + hi, y1 + hi, rgb);
    vc_fill_rect(x1 - lo, y0 - lo, x1 + hi, y1 + hi, rgb);
}

static void vc_fill_ellipse(int cx, int cy, int rx, int ry, unsigned rgb) {
    if (rx <= 0 && ry <= 0) { vc_px(cx, cy, rgb); return; }
    if (rx <= 0) { vc_fill_rect(cx, cy - ry, cx, cy + ry, rgb); return; }
    if (ry <= 0) { vc_hline(cx - rx, cx + rx, cy, rgb); return; }
    unsigned long long rx2 = (unsigned long long)rx * (unsigned long long)rx;
    unsigned long long ry2 = (unsigned long long)ry * (unsigned long long)ry;
    for (int dy = -ry; dy <= ry; ++dy) {
        int y = cy + dy;
        if (y < CANVAS_Y || y >= CANVAS_Y + CANVAS_H) continue;
        unsigned long long rem = ry2 - (unsigned long long)(dy * dy);
        unsigned long long dx = vc_isqrt64((rx2 * rem) / ry2);
        vc_hline(cx - (int)dx, cx + (int)dx, y, rgb);
    }
}

static void vc_stroke_ellipse(int cx, int cy, int rx, int ry, int sw, unsigned rgb) {
    if (rx <= 0 && ry <= 0) { vc_brush(cx, cy, sw, rgb); return; }
    if (rx <= 0) { vc_thick_line(cx, cy - ry, cx, cy + ry, sw, rgb); return; }
    if (ry <= 0) { vc_thick_line(cx - rx, cy, cx + rx, cy, sw, rgb); return; }
    long long rx2 = (long long)rx * (long long)rx;
    long long ry2 = (long long)ry * (long long)ry;
    long long two_rx2 = 2 * rx2;
    long long two_ry2 = 2 * ry2;
    long long x = 0, y = ry;
    long long px = 0;
    long long py = two_rx2 * y;
    long long p = ry2 - rx2 * y + (rx2 / 4);
    while (px < py) {
        vc_brush(cx + (int)x, cy + (int)y, sw, rgb);
        vc_brush(cx - (int)x, cy + (int)y, sw, rgb);
        vc_brush(cx + (int)x, cy - (int)y, sw, rgb);
        vc_brush(cx - (int)x, cy - (int)y, sw, rgb);
        ++x;
        px += two_ry2;
        if (p < 0) {
            p += ry2 + px;
        } else {
            --y;
            py -= two_rx2;
            p += ry2 + px - py;
        }
    }
    p = (ry2 * (2 * x + 1) * (2 * x + 1)) / 4 + rx2 * (y - 1) * (y - 1) - rx2 * ry2;
    while (y >= 0) {
        vc_brush(cx + (int)x, cy + (int)y, sw, rgb);
        vc_brush(cx - (int)x, cy + (int)y, sw, rgb);
        vc_brush(cx + (int)x, cy - (int)y, sw, rgb);
        vc_brush(cx - (int)x, cy - (int)y, sw, rgb);
        --y;
        py -= two_rx2;
        if (p > 0) {
            p += rx2 - py;
        } else {
            ++x;
            px += two_ry2;
            p += rx2 - py + px;
        }
    }
}

static void vc_fill_tri(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int y_start = ag_max(y0, CANVAS_Y);
    int y_end   = ag_min(y2, CANVAS_Y + CANVAS_H - 1);
    for (int y = y_start; y <= y_end; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        vc_hline(ax, bx, y, rgb);
    }
}

static void vc_draw_shape(const VecShape *s) {
    int sw = ag_clamp(s->stroke_w, 1, 5);
    switch (s->type) {
    case SHAPE_RECT: {
        int sx0 = CANVAS_X + s->x1, sy0 = CANVAS_Y + s->y1;
        int sx1 = CANVAS_X + s->x2, sy1 = CANVAS_Y + s->y2;
        if (s->filled)  vc_fill_rect(sx0, sy0, sx1, sy1, s->fill_color);
        if (s->stroked) vc_stroke_rect(sx0, sy0, sx1, sy1, sw, s->stroke_color);
        break;
    }
    case SHAPE_ELLIPSE: {
        int x0 = ag_min(s->x1, s->x2), x1 = ag_max(s->x1, s->x2);
        int y0 = ag_min(s->y1, s->y2), y1 = ag_max(s->y1, s->y2);
        int cx = CANVAS_X + (x0 + x1) / 2;
        int cy = CANVAS_Y + (y0 + y1) / 2;
        int rx = (x1 - x0) / 2;
        int ry = (y1 - y0) / 2;
        if (s->filled)  vc_fill_ellipse(cx, cy, rx, ry, s->fill_color);
        if (s->stroked) vc_stroke_ellipse(cx, cy, rx, ry, sw, s->stroke_color);
        break;
    }
    case SHAPE_LINE: {
        int sx0 = CANVAS_X + s->x1, sy0 = CANVAS_Y + s->y1;
        int sx1 = CANVAS_X + s->x2, sy1 = CANVAS_Y + s->y2;
        if (s->stroked)     vc_thick_line(sx0, sy0, sx1, sy1, sw, s->stroke_color);
        else if (s->filled) vc_thick_line(sx0, sy0, sx1, sy1, sw, s->fill_color);
        break;
    }
    case SHAPE_TRI: {
        int sx0 = CANVAS_X + s->x1, sy0 = CANVAS_Y + s->y1;
        int sx1 = CANVAS_X + s->x2, sy1 = CANVAS_Y + s->y2;
        int sx2 = CANVAS_X + s->x3, sy2 = CANVAS_Y + s->y3;
        if (s->filled) vc_fill_tri(sx0, sy0, sx1, sy1, sx2, sy2, s->fill_color);
        if (s->stroked) {
            vc_thick_line(sx0, sy0, sx1, sy1, sw, s->stroke_color);
            vc_thick_line(sx1, sy1, sx2, sy2, sw, s->stroke_color);
            vc_thick_line(sx2, sy2, sx0, sy0, sw, s->stroke_color);
        }
        break;
    }
    case SHAPE_BEZIER: {
        int px[VC_BEZ_MAX_PTS], py[VC_BEZ_MAX_PTS];
        int n = vc_bezier_flatten(s, px, py, VC_BEZ_MAX_PTS);
        if (s->filled && n >= 3) {
            /* Every quadratic Bezier chord region is strictly convex,
             * so fan triangulation from P0 is exact without self-overlap. */
            int ox = CANVAS_X + px[0], oy = CANVAS_Y + py[0];
            for (int i = 1; i + 1 < n; ++i) {
                vc_fill_tri(ox, oy,
                            CANVAS_X + px[i], CANVAS_Y + py[i],
                            CANVAS_X + px[i + 1], CANVAS_Y + py[i + 1],
                            s->fill_color);
            }
        }
        if (s->stroked && n >= 2) {
            for (int i = 0; i + 1 < n; ++i) {
                vc_thick_line(CANVAS_X + px[i], CANVAS_Y + py[i],
                              CANVAS_X + px[i + 1], CANVAS_Y + py[i + 1],
                              sw, s->stroke_color);
            }
        }
        break;
    }
    default:
        break;
    }
}

static void vc_draw_grid(unsigned bg) {
    unsigned minor = ag_blend(bg, 0x7dd3fcu, 45);
    unsigned major = ag_blend(bg, 0x38bdf8u, 55);
    for (int gx = VC_GRID_STEP; gx < CANVAS_W; gx += VC_GRID_STEP) {
        if (gx % 50 == 0) {
            for (int y = 0; y < CANVAS_H; y += 2)
                vc_px(CANVAS_X + gx, CANVAS_Y + y, major);
        }
    }
    for (int gy = VC_GRID_STEP; gy < CANVAS_H; gy += VC_GRID_STEP) {
        if (gy % 50 == 0) {
            for (int x = 0; x < CANVAS_W; x += 2)
                vc_px(CANVAS_X + x, CANVAS_Y + gy, major);
        }
    }
    for (int gy = VC_GRID_STEP; gy < CANVAS_H; gy += VC_GRID_STEP) {
        for (int gx = VC_GRID_STEP; gx < CANVAS_W; gx += VC_GRID_STEP) {
            vc_px(CANVAS_X + gx, CANVAS_Y + gy, minor);
        }
    }
}

static void vc_draw_handle(int ax, int ay, int armed, int is_ctrl) {
    int sx = CANVAS_X + ax;
    int sy = CANVAS_Y + ay;
    int r = armed ? 4 : 3;
    unsigned fill = is_ctrl ? AG_WARN : 0xffffffu;
    unsigned bd   = armed ? AG_DANGER : (is_ctrl ? 0xffffffu : AG_ACCENT);
    if (armed) {
        vc_stroke_rect(sx - 5, sy - 5, sx + 5, sy + 5, 1, 0xfde047u);
    }
    vc_fill_rect(sx - r, sy - r, sx + r, sy + r, fill);
    vc_stroke_rect(sx - r, sy - r, sx + r, sy + r, 1, bd);
}

static void vc_draw_selection(const VecShape *s, int active_handle) {
    int x0, y0, x1, y1;
    vc_shape_bbox(s, &x0, &y0, &x1, &y1);
    int sx0 = CANVAS_X + x0 - 3, sy0 = CANVAS_Y + y0 - 3;
    int sx1 = CANVAS_X + x1 + 3, sy1 = CANVAS_Y + y1 + 3;
    vc_dashed_line(sx0, sy0, sx1, sy0, AG_ACCENT, 210);
    vc_dashed_line(sx1, sy0, sx1, sy1, AG_ACCENT, 210);
    vc_dashed_line(sx1, sy1, sx0, sy1, AG_ACCENT, 210);
    vc_dashed_line(sx0, sy1, sx0, sy0, AG_ACCENT, 210);

    if (s->type == SHAPE_BEZIER) {
        vc_dashed_line(CANVAS_X + s->x1, CANVAS_Y + s->y1,
                       CANVAS_X + s->x3, CANVAS_Y + s->y3, AG_WARN, 210);
        vc_dashed_line(CANVAS_X + s->x3, CANVAS_Y + s->y3,
                       CANVAS_X + s->x2, CANVAS_Y + s->y2, AG_WARN, 210);
    }

    int hc = vc_shape_handle_count(s);
    for (int i = 0; i < hc; ++i) {
        int hx, hy;
        vc_shape_get_handle(s, i, &hx, &hy);
        int is_ctrl = (s->type == SHAPE_BEZIER && i == 1);
        vc_draw_handle(hx, hy, i == active_handle, is_ctrl);
    }
}

static void vc_draw_pending(void) {
    if (app.pend_n <= 0) return;
    for (int i = 0; i < app.pend_n; ++i) {
        int is_ctrl = (app.tool == TOOL_BEZIER && i == 1);
        vc_draw_handle(app.pend_x[i], app.pend_y[i], 1, is_ctrl);
    }
    if (app.pend_n == 2) {
        vc_dashed_line(CANVAS_X + app.pend_x[0], CANVAS_Y + app.pend_y[0],
                       CANVAS_X + app.pend_x[1], CANVAS_Y + app.pend_y[1],
                       app.tool == TOOL_BEZIER ? AG_WARN : AG_ACCENT, 220);
    }
}

static void vc_render_artboard(const VecScene *sc, int show_grid, int show_overlays) {
    ag_rect(CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H, sc->bg_color);
    if (show_grid) vc_draw_grid(sc->bg_color);
    for (int i = 0; i < sc->count; ++i) {
        vc_draw_shape(&sc->shapes[i]);
    }
    if (show_overlays) {
        if (app.sel >= 0 && app.sel < sc->count) {
            vc_draw_selection(&sc->shapes[app.sel], app.active_handle);
        }
        vc_draw_pending();
    }
}

/* =========================================================================
 * Preloaded Starter Vector Emblem / Illustration
 * ========================================================================= */

static void vc_push(VecScene *sc, int type,
                    int x1, int y1, int x2, int y2, int x3, int y3,
                    unsigned fill, unsigned stroke,
                    int filled, int stroked, int sw) {
    if (sc->count >= VC_MAX_SHAPES) return;
    VecShape *s = &sc->shapes[sc->count++];
    s->type = type;
    s->x1 = x1; s->y1 = y1;
    s->x2 = x2; s->y2 = y2;
    s->x3 = x3; s->y3 = y3;
    s->fill_color = fill & 0xffffffu;
    s->stroke_color = stroke & 0xffffffu;
    s->filled = filled ? 1 : 0;
    s->stroked = stroked ? 1 : 0;
    s->stroke_w = ag_clamp(sw, 1, 5);
}

static void vc_load_starter(VecScene *sc) {
    sc->count = 0;
    sc->bg_color = 0x0b1020u;

    /* 0: Framed artboard emblem backdrop card */
    vc_push(sc, SHAPE_RECT,    24, 18, 376, 282, 0, 0, 0x131c33u, 0x38bdf8u, 1, 1, 2);
    /* 1: Outer orbital vector ring */
    vc_push(sc, SHAPE_ELLIPSE, 86, 36, 314, 264, 0, 0, 0x000000u, 0x38bdf8u, 0, 1, 2);
    /* 2: Inner radiant violet halo */
    vc_push(sc, SHAPE_ELLIPSE, 126, 56, 274, 204, 0, 0, 0x2a1d4eu, 0xa855f7u, 1, 1, 2);
    /* 3: Golden vector sun */
    vc_push(sc, SHAPE_ELLIPSE, 156, 76, 244, 164, 0, 0, 0xf59e0bu, 0xfde047u, 1, 1, 2);
    /* 4: Filled Bezier sun crown highlight */
    vc_push(sc, SHAPE_BEZIER,  172, 96, 228, 96, 200, 74, 0xfde047u, 0xffffffu, 1, 1, 1);
    /* 5: Left distant geometric peak */
    vc_push(sc, SHAPE_TRI,     46, 224, 134, 108, 216, 224, 0x0f4c5cu, 0x38bdf8u, 1, 1, 2);
    /* 6: Right distant geometric peak */
    vc_push(sc, SHAPE_TRI,     184, 224, 274, 118, 354, 224, 0x1e3a5fu, 0x6366f1u, 1, 1, 2);
    /* 7: Hero center mountain */
    vc_push(sc, SHAPE_TRI,     106, 230, 200, 88, 294, 230, 0x1e293bu, 0x38bdf8u, 1, 1, 3);
    /* 8: Ice snow cap */
    vc_push(sc, SHAPE_TRI,     171, 132, 200, 88, 229, 132, 0xe2e8f0u, 0xffffffu, 1, 1, 1);
    /* 9: Snow cap shadow facet */
    vc_push(sc, SHAPE_TRI,     200, 88, 229, 132, 206, 138, 0x94a3b8u, 0x94a3b8u, 1, 0, 1);
    /* 10: Mirror lake horizon band */
    vc_push(sc, SHAPE_RECT,    38, 224, 362, 270, 0, 0, 0x0b1325u, 0x0ea5e9u, 1, 1, 1);
    /* 11: Primary cyan Bezier wave crest */
    vc_push(sc, SHAPE_BEZIER,  44, 246, 250, 246, 146, 210, 0x000000u, 0x38bdf8u, 0, 1, 3);
    /* 12: Rose accent Bezier wave crest */
    vc_push(sc, SHAPE_BEZIER,  144, 252, 356, 248, 252, 214, 0x000000u, 0xf43f5eu, 0, 1, 3);
    /* 13: Emerald overhead comet Bezier arc */
    vc_push(sc, SHAPE_BEZIER,  52, 130, 348, 126, 200, 18, 0x000000u, 0x22c55eu, 0, 1, 2);
    /* 14: Left warm Bezier flourish */
    vc_push(sc, SHAPE_BEZIER,  54, 198, 148, 194, 96, 152, 0x000000u, 0xf59e0bu, 0, 1, 2);
    /* 15: Sun reflection line 1 */
    vc_push(sc, SHAPE_LINE,    136, 236, 264, 236, 0, 0, 0x000000u, 0xfde047u, 0, 1, 2);
    /* 16: Sun reflection line 2 */
    vc_push(sc, SHAPE_LINE,    166, 258, 234, 258, 0, 0, 0x000000u, 0xf59e0bu, 0, 1, 2);
    /* 17: Twinkling star dot */
    vc_push(sc, SHAPE_ELLIPSE, 308, 54, 320, 66, 0, 0, 0xffffffu, 0x38bdf8u, 1, 1, 1);
}

/* =========================================================================
 * Structured .vec File Serialization & Parsing + BMP Export
 * ========================================================================= */

static int vc_serialize_vec(const VecScene *sc, char *out, int cap) {
    int p = 0;
    p = vc_append_str(out, p, cap, "VEC 1\n");
    p = vc_append_str(out, p, cap, "CANVAS ");
    p = vc_append_int(out, p, cap, CANVAS_W);
    p = vc_append_ch(out, p, cap, ' ');
    p = vc_append_int(out, p, cap, CANVAS_H);
    p = vc_append_ch(out, p, cap, ' ');
    p = vc_append_hex6(out, p, cap, sc->bg_color);
    p = vc_append_ch(out, p, cap, '\n');

    for (int i = 0; i < sc->count; ++i) {
        const VecShape *s = &sc->shapes[i];
        p = vc_append_str(out, p, cap, vc_shape_name(s->type));
        p = vc_append_ch(out, p, cap, ' ');
        p = vc_append_int(out, p, cap, s->x1);
        p = vc_append_ch(out, p, cap, ' ');
        p = vc_append_int(out, p, cap, s->y1);
        p = vc_append_ch(out, p, cap, ' ');
        if (s->type == SHAPE_BEZIER) {
            /* Serialize Bezier in natural point order: P0 (x1,y1) P1_ctrl (x3,y3) P2 (x2,y2) */
            p = vc_append_int(out, p, cap, s->x3);
            p = vc_append_ch(out, p, cap, ' ');
            p = vc_append_int(out, p, cap, s->y3);
            p = vc_append_ch(out, p, cap, ' ');
            p = vc_append_int(out, p, cap, s->x2);
            p = vc_append_ch(out, p, cap, ' ');
            p = vc_append_int(out, p, cap, s->y2);
        } else if (s->type == SHAPE_TRI) {
            p = vc_append_int(out, p, cap, s->x2);
            p = vc_append_ch(out, p, cap, ' ');
            p = vc_append_int(out, p, cap, s->y2);
            p = vc_append_ch(out, p, cap, ' ');
            p = vc_append_int(out, p, cap, s->x3);
            p = vc_append_ch(out, p, cap, ' ');
            p = vc_append_int(out, p, cap, s->y3);
        } else {
            p = vc_append_int(out, p, cap, s->x2);
            p = vc_append_ch(out, p, cap, ' ');
            p = vc_append_int(out, p, cap, s->y2);
        }
        p = vc_append_ch(out, p, cap, ' ');
        p = vc_append_hex6(out, p, cap, s->fill_color);
        p = vc_append_ch(out, p, cap, ' ');
        p = vc_append_hex6(out, p, cap, s->stroke_color);
        p = vc_append_ch(out, p, cap, ' ');
        p = vc_append_int(out, p, cap, s->filled ? 1 : 0);
        p = vc_append_ch(out, p, cap, ' ');
        p = vc_append_int(out, p, cap, s->stroked ? 1 : 0);
        p = vc_append_ch(out, p, cap, ' ');
        p = vc_append_int(out, p, cap, ag_clamp(s->stroke_w, 1, 5));
        p = vc_append_ch(out, p, cap, '\n');
    }
    return p;
}

static const char *vc_skip_spaces(const char *p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

static int vc_tok_word(const char **pp, char *buf, int cap) {
    const char *p = vc_skip_spaces(*pp);
    int n = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        if (n < cap - 1) buf[n++] = *p;
        ++p;
    }
    buf[n] = 0;
    *pp = p;
    return n > 0;
}

static int vc_tok_int(const char **pp, int *out) {
    char tok[32];
    if (!vc_tok_word(pp, tok, (int)sizeof(tok))) return 0;
    vu_i64 v = 0;
    if (!vu_parse_i64(tok, &v)) return 0;
    *out = (int)v;
    return 1;
}

static int vc_tok_hex(const char **pp, unsigned *out) {
    char tok[32];
    if (!vc_tok_word(pp, tok, (int)sizeof(tok))) return 0;
    const char *s = tok;
    if (*s == '#') ++s;
    else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    if (!*s) return 0;
    unsigned val = 0;
    while (*s) {
        int d = -1;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = 10 + (*s - 'a');
        else if (*s >= 'A' && *s <= 'F') d = 10 + (*s - 'A');
        if (d < 0) return 0;
        val = (val << 4) | (unsigned)d;
        ++s;
    }
    *out = val & 0xffffffu;
    return 1;
}

static int vc_parse_vec(const char *text, VecScene *out) {
    if (!text || !out) return -1;
    out->count = 0;
    out->bg_color = 0x0b1020u;

    int saw_header = 0;
    const char *p = text;
    while (*p) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') ++p;
        if (!*p) break;

        /* Extract one line */
        const char *line = p;
        while (*p && *p != '\n') ++p;
        if (*p == '\n') ++p;

        if (*line == '#') continue;

        char cmd[24];
        const char *lp = line;
        if (!vc_tok_word(&lp, cmd, (int)sizeof(cmd))) continue;

        if (vu_stricmp(cmd, "VEC") == 0) {
            int ver = 0;
            if (!vc_tok_int(&lp, &ver) || ver != 1) return -2;
            saw_header = 1;
            continue;
        }
        if (vu_stricmp(cmd, "CANVAS") == 0) {
            int cw = 0, ch = 0;
            unsigned bg = 0x0b1020u;
            if (vc_tok_int(&lp, &cw) && vc_tok_int(&lp, &ch) && vc_tok_hex(&lp, &bg)) {
                out->bg_color = bg & 0xffffffu;
            }
            continue;
        }

        int type = -1;
        if (vu_stricmp(cmd, "RECT") == 0)         type = SHAPE_RECT;
        else if (vu_stricmp(cmd, "ELLIPSE") == 0) type = SHAPE_ELLIPSE;
        else if (vu_stricmp(cmd, "LINE") == 0)    type = SHAPE_LINE;
        else if (vu_stricmp(cmd, "TRI") == 0)     type = SHAPE_TRI;
        else if (vu_stricmp(cmd, "BEZIER") == 0)  type = SHAPE_BEZIER;
        else continue;

        if (out->count >= VC_MAX_SHAPES) continue;

        int x1 = 0, y1 = 0, x2 = 0, y2 = 0, x3 = 0, y3 = 0;
        unsigned fc = 0, sc = 0xffffffu;
        int filled = 0, stroked = 1, sw = 2;

        if (type == SHAPE_BEZIER) {
            if (!vc_tok_int(&lp, &x1) || !vc_tok_int(&lp, &y1) ||
                !vc_tok_int(&lp, &x3) || !vc_tok_int(&lp, &y3) ||
                !vc_tok_int(&lp, &x2) || !vc_tok_int(&lp, &y2))
                return -3;
        } else if (type == SHAPE_TRI) {
            if (!vc_tok_int(&lp, &x1) || !vc_tok_int(&lp, &y1) ||
                !vc_tok_int(&lp, &x2) || !vc_tok_int(&lp, &y2) ||
                !vc_tok_int(&lp, &x3) || !vc_tok_int(&lp, &y3))
                return -3;
        } else {
            if (!vc_tok_int(&lp, &x1) || !vc_tok_int(&lp, &y1) ||
                !vc_tok_int(&lp, &x2) || !vc_tok_int(&lp, &y2))
                return -3;
        }

        if (!vc_tok_hex(&lp, &fc) || !vc_tok_hex(&lp, &sc) ||
            !vc_tok_int(&lp, &filled) || !vc_tok_int(&lp, &stroked) ||
            !vc_tok_int(&lp, &sw))
            return -4;

        vc_push(out, type, x1, y1, x2, y2, x3, y3, fc, sc, filled, stroked, sw);
    }
    return saw_header ? 0 : -5;
}

static void vc_make_path(char *out, int cap, const char *base, int idx, const char *ext) {
    int p = 0;
    p = vc_append_str(out, p, cap, base);
    if (idx > 1) {
        p = vc_append_ch(out, p, cap, '-');
        p = vc_append_int(out, p, cap, idx);
    }
    vc_append_str(out, p, cap, ext);
}

/* VibeFS vibe_save_file only creates new files (-VIBE_EEXIST if present).
 * Try exact path first, then auto-suffix -2..-99 if it already exists. */
static long vc_save_vec_file(const VecScene *sc, const char *base, const char *ext,
                             char *saved_path, int path_cap) {
    int len = vc_serialize_vec(sc, vec_io_buf, (int)sizeof(vec_io_buf));
    if (len <= 0) return -VIBE_EINVAL;
    for (int idx = 1; idx <= 99; ++idx) {
        vc_make_path(saved_path, path_cap, base, idx, ext);
        long rc = vibe_save_file(saved_path, vec_io_buf, (unsigned)len);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long vc_load_vec_file(const char *path, VecScene *dst) {
    long n = vibe_read_file(path, vec_io_buf, (unsigned)(sizeof(vec_io_buf) - 1u));
    if (n < 0) return n;
    vec_io_buf[n] = 0;
    int prc = vc_parse_vec(vec_io_buf, dst);
    return prc == 0 ? n : -VIBE_EINVAL;
}

static long vc_export_bmp_file(const VecScene *sc, const char *base, const char *ext,
                               char *saved_path, int path_cap) {
    /* Render clean artboard (no grid, no selection handles) for raster export */
    vc_render_artboard(sc, 0, 0);
    for (int idx = 1; idx <= 99; ++idx) {
        vc_make_path(saved_path, path_cap, base, idx, ext);
        long rc = ag_save_bmp_region(saved_path, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* =========================================================================
 * Scene Editing & Selection Actions
 * ========================================================================= */

static void vc_ensure_layer_visible(void) {
    if (app.sel < 0 || app.scene.count <= LAYER_ROWS) {
        app.layer_scroll = 0;
        return;
    }
    int rev_idx = (app.scene.count - 1) - app.sel;
    if (rev_idx < app.layer_scroll) app.layer_scroll = rev_idx;
    if (rev_idx >= app.layer_scroll + LAYER_ROWS)
        app.layer_scroll = rev_idx - LAYER_ROWS + 1;
    int max_scroll = app.scene.count - LAYER_ROWS;
    app.layer_scroll = ag_clamp(app.layer_scroll, 0, max_scroll);
}

static void vc_select_shape(int idx) {
    if (idx < 0 || idx >= app.scene.count) {
        app.sel = -1;
        app.active_handle = -1;
        return;
    }
    app.sel = idx;
    app.active_handle = -1;
    const VecShape *s = &app.scene.shapes[idx];
    app.cur_fill = s->fill_color;
    app.cur_stroke = s->stroke_color;
    app.cur_filled = s->filled;
    app.cur_stroked = s->stroked;
    app.cur_stroke_w = s->stroke_w;
    if (!s->filled && s->stroked) app.color_target = 1;
    else if (s->filled && !s->stroked) app.color_target = 0;
    vc_ensure_layer_visible();
}

static void vc_set_tool(int t) {
    app.tool = t;
    app.pend_n = 0;
    if (t != TOOL_SELECT) app.active_handle = -1;
    switch (t) {
    case TOOL_SELECT:  vc_set_status("Select: click shape/handle, click canvas or HJKL/WASD to move"); break;
    case TOOL_RECT:    vc_set_status("Rect: click 2 corners on canvas (or Enter for quick rect)"); break;
    case TOOL_ELLIPSE: vc_set_status("Ellipse: click 2 corners on canvas (or Enter for quick circle)"); break;
    case TOOL_TRI:     vc_set_status("Triangle: click 3 vertices (or Enter for quick triangle)"); break;
    case TOOL_LINE:    vc_set_status("Line: click 2 endpoints on canvas (or Enter for quick line)"); break;
    case TOOL_BEZIER:  vc_set_status("Bezier: click Start, Control, End (or Enter for quick curve)"); break;
    default: break;
    }
}

static void vc_add_quick_shape(int tool) {
    if (app.scene.count >= VC_MAX_SHAPES) {
        vc_set_status("Scene full (max 64 shapes)");
        return;
    }
    int off = (app.quick_offset++ % 7 - 3) * 14;
    int cx = vc_snap(CANVAS_W / 2 + off);
    int cy = vc_snap(CANVAS_H / 2 + off / 2);
    int idx = app.scene.count;

    if (tool == TOOL_RECT) {
        vc_push(&app.scene, SHAPE_RECT, cx - 36, cy - 24, cx + 36, cy + 24, 0, 0,
                app.cur_fill, app.cur_stroke, app.cur_filled, app.cur_stroked, app.cur_stroke_w);
    } else if (tool == TOOL_ELLIPSE) {
        vc_push(&app.scene, SHAPE_ELLIPSE, cx - 32, cy - 32, cx + 32, cy + 32, 0, 0,
                app.cur_fill, app.cur_stroke, app.cur_filled, app.cur_stroked, app.cur_stroke_w);
    } else if (tool == TOOL_TRI) {
        /* Equilateral triangle using ag_cos256 / ag_sin256 */
        int r = 38;
        int x0 = cx + (r * ag_cos256(270)) / 256;
        int y0 = cy + (r * ag_sin256(270)) / 256;
        int x1 = cx + (r * ag_cos256(30))  / 256;
        int y1 = cy + (r * ag_sin256(30))  / 256;
        int x2 = cx + (r * ag_cos256(150)) / 256;
        int y2 = cy + (r * ag_sin256(150)) / 256;
        vc_push(&app.scene, SHAPE_TRI, x0, y0, x1, y1, x2, y2,
                app.cur_fill, app.cur_stroke, app.cur_filled, app.cur_stroked, app.cur_stroke_w);
    } else if (tool == TOOL_LINE) {
        vc_push(&app.scene, SHAPE_LINE, cx - 44, cy + 16, cx + 44, cy - 16, 0, 0,
                app.cur_fill, app.cur_stroke, 0, 1, app.cur_stroke_w);
    } else if (tool == TOOL_BEZIER) {
        vc_push(&app.scene, SHAPE_BEZIER, cx - 50, cy + 16, cx + 50, cy + 16, cx, cy - 42,
                app.cur_fill, app.cur_stroke, 0, 1, app.cur_stroke_w);
    } else {
        return;
    }
    vc_select_shape(idx);
    vc_set_status2("Added ", vc_shape_name(app.scene.shapes[idx].type));
}

static void vc_toggle_fill(void) {
    app.cur_filled = !app.cur_filled;
    if (app.sel >= 0 && app.sel < app.scene.count) {
        app.scene.shapes[app.sel].filled = app.cur_filled;
    }
    vc_set_status(app.cur_filled ? "Fill: ON" : "Fill: OFF");
}

static void vc_toggle_stroke(void) {
    app.cur_stroked = !app.cur_stroked;
    if (app.sel >= 0 && app.sel < app.scene.count) {
        app.scene.shapes[app.sel].stroked = app.cur_stroked;
    }
    vc_set_status(app.cur_stroked ? "Stroke: ON" : "Stroke: OFF");
}

static void vc_set_stroke_w(int w) {
    w = ag_clamp(w, 1, 5);
    app.cur_stroke_w = w;
    if (app.sel >= 0 && app.sel < app.scene.count) {
        app.scene.shapes[app.sel].stroke_w = w;
    }
    int p = vc_append_str(app.status, 0, (int)sizeof(app.status), "Stroke width: ");
    vc_append_int(app.status, p, (int)sizeof(app.status), w);
}

static void vc_apply_swatch(unsigned rgb) {
    if (app.color_target == 0) {
        app.cur_fill = rgb;
        if (app.sel >= 0 && app.sel < app.scene.count) {
            app.scene.shapes[app.sel].fill_color = rgb;
            if (app.scene.shapes[app.sel].type != SHAPE_LINE &&
                app.scene.shapes[app.sel].type != SHAPE_BEZIER) {
                app.scene.shapes[app.sel].filled = 1;
                app.cur_filled = 1;
            }
        }
        vc_set_status("Updated Fill color");
    } else {
        app.cur_stroke = rgb;
        if (app.sel >= 0 && app.sel < app.scene.count) {
            app.scene.shapes[app.sel].stroke_color = rgb;
            app.scene.shapes[app.sel].stroked = 1;
            app.cur_stroked = 1;
        }
        vc_set_status("Updated Stroke color");
    }
}

static void vc_raise_z(void) {
    if (app.sel < 0 || app.sel >= app.scene.count - 1) {
        vc_set_status("Already at top layer");
        return;
    }
    VecShape tmp;
    vc_copy_shape(&tmp, &app.scene.shapes[app.sel]);
    vc_copy_shape(&app.scene.shapes[app.sel], &app.scene.shapes[app.sel + 1]);
    vc_copy_shape(&app.scene.shapes[app.sel + 1], &tmp);
    app.sel++;
    vc_ensure_layer_visible();
    vc_set_status("Raised Z-order");
}

static void vc_lower_z(void) {
    if (app.sel <= 0 || app.sel >= app.scene.count) {
        vc_set_status("Already at bottom layer");
        return;
    }
    VecShape tmp;
    vc_copy_shape(&tmp, &app.scene.shapes[app.sel]);
    vc_copy_shape(&app.scene.shapes[app.sel], &app.scene.shapes[app.sel - 1]);
    vc_copy_shape(&app.scene.shapes[app.sel - 1], &tmp);
    app.sel--;
    vc_ensure_layer_visible();
    vc_set_status("Lowered Z-order");
}

static void vc_duplicate_selected(void) {
    if (app.sel < 0 || app.sel >= app.scene.count) {
        vc_set_status("No shape selected to duplicate");
        return;
    }
    if (app.scene.count >= VC_MAX_SHAPES) {
        vc_set_status("Scene full (max 64 shapes)");
        return;
    }
    int ins = app.sel + 1;
    for (int i = app.scene.count; i > ins; --i) {
        vc_copy_shape(&app.scene.shapes[i], &app.scene.shapes[i - 1]);
    }
    app.scene.count++;
    vc_copy_shape(&app.scene.shapes[ins], &app.scene.shapes[app.sel]);
    int delta = app.grid_on ? VC_GRID_STEP : 12;
    vc_shape_move(&app.scene.shapes[ins], delta, delta);
    vc_select_shape(ins);
    vc_set_status("Duplicated shape");
}

static void vc_delete_selected(void) {
    if (app.sel < 0 || app.sel >= app.scene.count) {
        vc_set_status("No shape selected to delete");
        return;
    }
    for (int i = app.sel; i + 1 < app.scene.count; ++i) {
        vc_copy_shape(&app.scene.shapes[i], &app.scene.shapes[i + 1]);
    }
    app.scene.count--;
    app.active_handle = -1;
    if (app.scene.count == 0) {
        app.sel = -1;
    } else {
        if (app.sel >= app.scene.count) app.sel = app.scene.count - 1;
        vc_select_shape(app.sel);
    }
    vc_set_status("Deleted shape");
}

static void vc_toggle_grid(void) {
    app.grid_on = !app.grid_on;
    vc_set_status(app.grid_on ? "Grid & Snap-to-Grid: ON (10px)" : "Grid & Snap-to-Grid: OFF");
}

static void vc_toggle_paper(void) {
    app.light_paper = !app.light_paper;
    app.scene.bg_color = app.light_paper ? 0xf1f5f9u : 0x0b1020u;
    vc_set_status(app.light_paper ? "Artboard: Light paper" : "Artboard: Dark studio");
}

static void vc_action_save(void) {
    char path[96];
    long rc = vc_save_vec_file(&app.scene, "/home/user/drawing", ".vec",
                               path, (int)sizeof(path));
    if (rc >= 0) {
        ag_scpy(app.last_vec_path, path, (int)sizeof(app.last_vec_path));
        vc_set_status2("Saved ", path);
    } else {
        vc_set_status("Save failed (check /home/user space)");
    }
}

static void vc_action_load(void) {
    long rc = vc_load_vec_file(app.last_vec_path, &load_scratch);
    if (rc < 0 && !ag_streq(app.last_vec_path, "/home/user/drawing.vec")) {
        rc = vc_load_vec_file("/home/user/drawing.vec", &load_scratch);
        if (rc >= 0) ag_scpy(app.last_vec_path, "/home/user/drawing.vec",
                             (int)sizeof(app.last_vec_path));
    }
    if (rc >= 0) {
        vc_copy_scene(&app.scene, &load_scratch);
        app.light_paper = ((app.scene.bg_color & 0xffu) > 0x80u);
        app.pend_n = 0;
        vc_select_shape(app.scene.count > 0 ? app.scene.count - 1 : -1);
        vc_set_status2("Loaded ", app.last_vec_path);
    } else {
        vc_set_status2("Load failed: ", app.last_vec_path);
    }
}

static void vc_action_export_bmp(void) {
    char path[96];
    long rc = vc_export_bmp_file(&app.scene, "/home/user/vectorcraft", ".bmp",
                                 path, (int)sizeof(path));
    if (rc >= 0) {
        vc_set_status2("Exported ", path);
    } else {
        vc_set_status("BMP export failed");
    }
}

static void vc_nudge(int dx, int dy) {
    if (app.sel < 0 || app.sel >= app.scene.count) return;
    VecShape *s = &app.scene.shapes[app.sel];
    if (app.active_handle >= 0 && app.active_handle < vc_shape_handle_count(s)) {
        int hx, hy;
        vc_shape_get_handle(s, app.active_handle, &hx, &hy);
        vc_shape_set_handle(s, app.active_handle, hx + dx, hy + dy);
        vc_set_status("Moved control handle");
    } else {
        vc_shape_move(s, dx, dy);
        vc_set_status("Moved shape");
    }
}

/* =========================================================================
 * Canvas Click & Keyboard Handling
 * ========================================================================= */

static void vc_handle_canvas_click(int mx, int my) {
    int raw_ax = mx - CANVAS_X;
    int raw_ay = my - CANVAS_Y;
    int ax = vc_snap(raw_ax);
    int ay = vc_snap(raw_ay);

    if (app.tool == TOOL_SELECT) {
        /* 1. Check control handles of currently selected shape first */
        if (app.sel >= 0 && app.sel < app.scene.count) {
            VecShape *s = &app.scene.shapes[app.sel];
            int hc = vc_shape_handle_count(s);
            for (int i = 0; i < hc; ++i) {
                int hx, hy;
                vc_shape_get_handle(s, i, &hx, &hy);
                if (ag_abs(raw_ax - hx) <= 6 && ag_abs(raw_ay - hy) <= 6) {
                    app.active_handle = (app.active_handle == i) ? -1 : i;
                    vc_set_status(app.active_handle >= 0
                                  ? "Handle armed: click canvas or HJKL/WASD to position"
                                  : "Handle released");
                    return;
                }
            }
            /* 2. If a handle is already armed, move it to the clicked location */
            if (app.active_handle >= 0 && app.active_handle < hc) {
                vc_shape_set_handle(s, app.active_handle, ax, ay);
                vc_set_status("Updated control handle");
                return;
            }
        }

        /* 3. Hit-test shapes top-to-bottom (Z-order) */
        int hit = -1;
        for (int i = app.scene.count - 1; i >= 0; --i) {
            if (vc_shape_hit(&app.scene.shapes[i], raw_ax, raw_ay)) {
                hit = i;
                break;
            }
        }
        if (hit >= 0) {
            if (hit != app.sel) {
                vc_select_shape(hit);
                vc_set_status2("Selected ", vc_shape_name(app.scene.shapes[hit].type));
            } else {
                /* Clicking an already selected shape keeps it selected & disarms handle */
                app.active_handle = -1;
                vc_set_status("Selected: click empty canvas or HJKL/WASD to move");
            }
            return;
        }

        /* 4. Clicked empty canvas with a shape selected -> move shape center there */
        if (app.sel >= 0 && app.sel < app.scene.count) {
            VecShape *s = &app.scene.shapes[app.sel];
            int x0, y0, x1, y1;
            vc_shape_bbox(s, &x0, &y0, &x1, &y1);
            int cx = (x0 + x1) / 2;
            int cy = (y0 + y1) / 2;
            vc_shape_move(s, ax - cx, ay - cy);
            vc_set_status("Moved shape to cursor");
        }
        return;
    }

    /* Multi-point shape creation tools */
    if (app.scene.count >= VC_MAX_SHAPES) {
        app.pend_n = 0;
        vc_set_status("Scene full (max 64 shapes)");
        return;
    }

    if (app.tool == TOOL_RECT || app.tool == TOOL_ELLIPSE || app.tool == TOOL_LINE) {
        if (app.pend_n == 0) {
            app.pend_x[0] = ax;
            app.pend_y[0] = ay;
            app.pend_n = 1;
            vc_set_status(app.tool == TOOL_LINE
                          ? "Line: click end point"
                          : "Click opposite corner (same spot = default size)");
        } else {
            int x0 = app.pend_x[0], y0 = app.pend_y[0];
            int x1 = ax, y1 = ay;
            app.pend_n = 0;
            if (ag_abs(x1 - x0) <= 4 && ag_abs(y1 - y0) <= 4) {
                if (app.tool == TOOL_LINE) { x0 -= 35; x1 += 35; }
                else { x0 -= 30; y0 -= 24; x1 += 30; y1 += 24; }
            }
            int idx = app.scene.count;
            if (app.tool == TOOL_RECT) {
                vc_push(&app.scene, SHAPE_RECT, ag_min(x0, x1), ag_min(y0, y1),
                        ag_max(x0, x1), ag_max(y0, y1), 0, 0,
                        app.cur_fill, app.cur_stroke, app.cur_filled, app.cur_stroked,
                        app.cur_stroke_w);
            } else if (app.tool == TOOL_ELLIPSE) {
                vc_push(&app.scene, SHAPE_ELLIPSE, ag_min(x0, x1), ag_min(y0, y1),
                        ag_max(x0, x1), ag_max(y0, y1), 0, 0,
                        app.cur_fill, app.cur_stroke, app.cur_filled, app.cur_stroked,
                        app.cur_stroke_w);
            } else {
                vc_push(&app.scene, SHAPE_LINE, x0, y0, x1, y1, 0, 0,
                        app.cur_fill, app.cur_stroke, 0, 1, app.cur_stroke_w);
            }
            vc_select_shape(idx);
            vc_set_status2("Created ", vc_shape_name(app.scene.shapes[idx].type));
        }
        return;
    }

    if (app.tool == TOOL_TRI || app.tool == TOOL_BEZIER) {
        if (app.pend_n < 2) {
            app.pend_x[app.pend_n] = ax;
            app.pend_y[app.pend_n] = ay;
            app.pend_n++;
            if (app.pend_n == 1) {
                vc_set_status(app.tool == TOOL_BEZIER
                              ? "Bezier: click control point P1"
                              : "Triangle: click 2nd vertex");
            } else {
                vc_set_status(app.tool == TOOL_BEZIER
                              ? "Bezier: click end point P2"
                              : "Triangle: click 3rd vertex");
            }
        } else {
            int idx = app.scene.count;
            if (app.tool == TOOL_TRI) {
                vc_push(&app.scene, SHAPE_TRI,
                        app.pend_x[0], app.pend_y[0],
                        app.pend_x[1], app.pend_y[1],
                        ax, ay,
                        app.cur_fill, app.cur_stroke,
                        app.cur_filled, app.cur_stroked, app.cur_stroke_w);
            } else {
                vc_push(&app.scene, SHAPE_BEZIER,
                        app.pend_x[0], app.pend_y[0],
                        ax, ay,
                        app.pend_x[1], app.pend_y[1],
                        app.cur_fill, app.cur_stroke,
                        0, 1, app.cur_stroke_w);
            }
            app.pend_n = 0;
            vc_select_shape(idx);
            vc_set_status2("Created ", vc_shape_name(app.scene.shapes[idx].type));
        }
    }
}

/* Returns 1 to quit, 0 to continue */
static int vc_handle_key(int k) {
    if (k == 'q' || k == 'Q' || k == 27) return 1;

    int step = app.grid_on ? VC_GRID_STEP : 4;
    switch (k) {
    /* Tools 1..6 */
    case '1': vc_set_tool(TOOL_SELECT); break;
    case '2': vc_set_tool(TOOL_RECT); break;
    case '3': vc_set_tool(TOOL_ELLIPSE); break;
    case '4': vc_set_tool(TOOL_TRI); break;
    case '5': vc_set_tool(TOOL_LINE); break;
    case '6': vc_set_tool(TOOL_BEZIER); break;

    /* Move selected shape / armed handle (HJKL + WASD) */
    case 'h': case 'H': case 'a': case 'A': vc_nudge(-step, 0); break;
    case 'l': case 'L': case 'D':           vc_nudge(step, 0); break;
    case 'k': case 'K': case 'w': case 'W': vc_nudge(0, -step); break;
    case 'j': case 'J': case 'S':           vc_nudge(0, step); break;

    /* Scene operations */
    case '[': vc_lower_z(); break;
    case ']': vc_raise_z(); break;
    case 'd': vc_duplicate_selected(); break;
    case 'x': case 'X': case '\b': vc_delete_selected(); break;
    case 'g': case 'G': vc_toggle_grid(); break;

    /* Fill, Stroke, Width, Color Target */
    case 'f': case 'F': vc_toggle_fill(); break;
    case 't': case 'T': vc_toggle_stroke(); break;
    case 'c': case 'C':
        app.color_target = !app.color_target;
        vc_set_status(app.color_target ? "Palette target: Stroke" : "Palette target: Fill");
        break;
    case '-': case '_': vc_set_stroke_w(app.cur_stroke_w - 1); break;
    case '=': case '+': vc_set_stroke_w(app.cur_stroke_w + 1); break;

    /* Cycle selection / handles */
    case '\t':
        if (app.scene.count > 0) {
            int nxt = (app.sel + 1) % app.scene.count;
            vc_select_shape(nxt);
            vc_set_status2("Selected ", vc_shape_name(app.scene.shapes[nxt].type));
        }
        break;
    case 'p': case 'P':
        if (app.sel >= 0 && app.sel < app.scene.count) {
            int hc = vc_shape_handle_count(&app.scene.shapes[app.sel]);
            app.active_handle = (app.active_handle + 1 >= hc) ? -1 : app.active_handle + 1;
            vc_set_status(app.active_handle >= 0
                          ? "Armed control handle (HJKL/WASD or click)"
                          : "Move whole shape mode");
        }
        break;
    case 'b': case 'B': vc_toggle_paper(); break;
    case '\n':
        if (app.tool != TOOL_SELECT) vc_add_quick_shape(app.tool);
        break;

    /* File I/O */
    case 's': vc_action_save(); break;
    case 'o': case 'O': vc_action_load(); break;
    case 'e': case 'E': vc_action_export_bmp(); break;
    default: break;
    }
    return 0;
}

/* =========================================================================
 * Studio UI Layout & Immediate-Mode Widgets
 * ========================================================================= */

static int vc_render_studio(int clicked, int mx, int my) {
    int changed = 0;

    ag_clear(AG_BG);

    /* Top bar */
    char badge[32];
    int bp = 0;
    bp = vc_append_int(badge, bp, (int)sizeof(badge), app.scene.count);
    bp = vc_append_str(badge, bp, (int)sizeof(badge), "/64 ");
    bp = vc_append_str(badge, bp, (int)sizeof(badge), app.grid_on ? "SNAP:ON" : "SNAP:OFF");
    ag_topbar("VECTORCRAFT", "Vector & Bezier Studio", badge);

    /* Center pasteboard mat & artboard rulers */
    ag_rect(LEFT_W, TOP_H, RIGHT_X - LEFT_W, BOT_Y - TOP_H, AG_WELL);
    for (int rx = 0; rx <= CANVAS_W; rx += 50) {
        ag_rect(CANVAS_X + rx, CANVAS_Y - 5, 1, 4, AG_BORDER2);
    }
    for (int ry = 0; ry <= CANVAS_H; ry += 50) {
        ag_rect(CANVAS_X - 5, CANVAS_Y + ry, 4, 1, AG_BORDER2);
    }
    ag_frame(CANVAS_X - 1, CANVAS_Y - 1, CANVAS_W + 2, CANVAS_H + 2, AG_BORDER2);

    /* Render artboard vector scene + grid + selection overlays */
    vc_render_artboard(&app.scene, app.grid_on, 1);

    if (clicked && ag_hit(mx, my, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H)) {
        vc_handle_canvas_click(mx, my);
        changed = 1;
    }

    /* ================= LEFT TOOL DOCK (x = 0..85) ================= */
    ag_panel(0, TOP_H, LEFT_W, BOT_Y - TOP_H, AG_PANEL, AG_BORDER);
    ag_text(6, 28, "TOOLS", AG_MUTED);

    static const char *tool_labels[6] = {
        "1 Select", "2 Rect", "3 Circle", "4 Tri", "5 Line", "6 Bezier"
    };
    for (int t = 0; t < 6; ++t) {
        if (ag_button(4, 38 + t * 21, 78, 19, tool_labels[t],
                      app.tool == t, AG_ACCENT, clicked, mx, my)) {
            vc_set_tool(t);
            changed = 1;
        }
    }

    ag_rect(4, 166, 78, 1, AG_BORDER);
    ag_text(6, 170, "EDIT", AG_MUTED);

    if (ag_button(4, 180, 78, 18, app.grid_on ? "Grid:ON" : "Grid:OFF",
                  app.grid_on, AG_OK, clicked, mx, my)) {
        vc_toggle_grid();
        changed = 1;
    }
    if (ag_button(4, 201, 38, 18, "Z- [", 0, AG_ACCENT, clicked, mx, my)) {
        vc_lower_z();
        changed = 1;
    }
    if (ag_button(44, 201, 38, 18, "Z+ ]", 0, AG_ACCENT, clicked, mx, my)) {
        vc_raise_z();
        changed = 1;
    }
    if (ag_button(4, 222, 38, 18, "Dup", 0, AG_ACCENT2, clicked, mx, my)) {
        vc_duplicate_selected();
        changed = 1;
    }
    if (ag_button(44, 222, 38, 18, "Del", 0, AG_DANGER, clicked, mx, my)) {
        vc_delete_selected();
        changed = 1;
    }
    if (ag_button(4, 243, 38, 18, "Demo", 0, AG_WARN, clicked, mx, my)) {
        vc_load_starter(&app.scene);
        app.light_paper = 0;
        app.pend_n = 0;
        vc_select_shape(13);
        vc_set_status("Loaded starter VectorCraft emblem");
        changed = 1;
    }
    if (ag_button(44, 243, 38, 18, "Clr", 0, AG_DANGER, clicked, mx, my)) {
        app.scene.count = 0;
        app.sel = -1;
        app.active_handle = -1;
        app.pend_n = 0;
        vc_set_status("Cleared artboard");
        changed = 1;
    }

    ag_rect(4, 265, 78, 1, AG_BORDER);
    ag_text(6, 269, "FILE", AG_MUTED);

    if (ag_button(4, 279, 78, 18, "Save .vec", 0, AG_OK, clicked, mx, my)) {
        vc_action_save();
        changed = 1;
    }
    if (ag_button(4, 300, 78, 18, "Load .vec", 0, AG_ACCENT, clicked, mx, my)) {
        vc_action_load();
        changed = 1;
    }
    if (ag_button(4, 321, 78, 18, "ExportBMP", 0, AG_ACCENT2, clicked, mx, my)) {
        vc_action_export_bmp();
        changed = 1;
    }

    /* ================= RIGHT INSPECTOR (x = 504..639) ================= */
    ag_panel(RIGHT_X, TOP_H, RIGHT_W, BOT_Y - TOP_H, AG_PANEL, AG_BORDER);
    int ix = RIGHT_X + 5;
    int iw = RIGHT_W - 10;

    ag_text(ix, 28, "INSPECTOR", AG_MUTED);

    /* Fill & Stroke toggles */
    if (ag_button(ix, 38, 61, 18, app.cur_filled ? "Fill:ON" : "Fill:OFF",
                  app.cur_filled, AG_OK, clicked, mx, my)) {
        vc_toggle_fill();
        changed = 1;
    }
    if (ag_button(ix + 65, 38, 61, 18, app.cur_stroked ? "Strk:ON" : "Strk:OFF",
                  app.cur_stroked, AG_OK, clicked, mx, my)) {
        vc_toggle_stroke();
        changed = 1;
    }

    /* Color Target selector with live color chips */
    if (ag_button(ix, 59, 61, 17, "  Fill", app.color_target == 0,
                  AG_ACCENT, clicked, mx, my)) {
        app.color_target = 0;
        vc_set_status("Palette target: Fill color");
        changed = 1;
    }
    ag_rect(ix + 4, 63, 9, 9, app.cur_fill);
    ag_frame(ix + 4, 63, 9, 9, 0xffffffu);

    if (ag_button(ix + 65, 59, 61, 17, "  Strk", app.color_target == 1,
                  AG_ACCENT, clicked, mx, my)) {
        app.color_target = 1;
        vc_set_status("Palette target: Stroke color");
        changed = 1;
    }
    ag_rect(ix + 69, 63, 9, 9, app.cur_stroke);
    ag_frame(ix + 69, 63, 9, 9, 0xffffffu);

    /* 16-Color Swatch Grid (8 x 2) */
    ag_text(ix, 80, app.color_target == 0 ? "PALETTE (FILL)" : "PALETTE (STRK)", AG_MUTED);
    unsigned active_col = app.color_target == 0 ? app.cur_fill : app.cur_stroke;
    for (int i = 0; i < 16; ++i) {
        int col = i & 7;
        int row = i >> 3;
        int sx = ix + col * 16;
        int sy = 90 + row * 16;
        if (ag_swatch(sx, sy, 14, vc_palette[i], vc_palette[i] == active_col,
                      clicked, mx, my)) {
            vc_apply_swatch(vc_palette[i]);
            changed = 1;
        }
    }

    /* Stroke Width 1..5 */
    ag_text(ix, 124, "STROKE WIDTH", AG_MUTED);
    for (int w = 1; w <= 5; ++w) {
        char lbl[2];
        lbl[0] = (char)('0' + w);
        lbl[1] = 0;
        if (ag_button(ix + (w - 1) * 25, 134, 23, 17, lbl,
                      app.cur_stroke_w == w, AG_ACCENT, clicked, mx, my)) {
            vc_set_stroke_w(w);
            changed = 1;
        }
    }

    ag_rect(ix, 155, iw, 1, AG_BORDER);

    /* Selected Shape Details & Control Handle Selector */
    if (app.sel >= 0 && app.sel < app.scene.count) {
        const VecShape *s = &app.scene.shapes[app.sel];
        char info[32];
        int p = 0;
        p = vc_append_ch(info, p, (int)sizeof(info), '#');
        p = vc_append_int(info, p, (int)sizeof(info), app.sel + 1);
        p = vc_append_ch(info, p, (int)sizeof(info), ' ');
        vc_append_str(info, p, (int)sizeof(info), vc_shape_name(s->type));
        ag_text(ix, 159, info, AG_TEXT);

        int bx0, by0, bx1, by1;
        vc_shape_bbox(s, &bx0, &by0, &bx1, &by1);
        char dim[32];
        p = 0;
        p = vc_append_int(dim, p, (int)sizeof(dim), bx0);
        p = vc_append_ch(dim, p, (int)sizeof(dim), ',');
        p = vc_append_int(dim, p, (int)sizeof(dim), by0);
        p = vc_append_ch(dim, p, (int)sizeof(dim), ' ');
        p = vc_append_int(dim, p, (int)sizeof(dim), bx1 - bx0);
        p = vc_append_ch(dim, p, (int)sizeof(dim), 'x');
        vc_append_int(dim, p, (int)sizeof(dim), by1 - by0);
        ag_text_clip(ix, 169, iw, dim, AG_MUTED);

        /* Handle buttons: All + per-handle chips */
        int hc = vc_shape_handle_count(s);
        int bw = (hc == 4) ? 24 : ((hc == 3) ? 30 : 40);
        if (ag_button(ix, 180, bw, 16, "All", app.active_handle < 0,
                      AG_ACCENT, clicked, mx, my)) {
            app.active_handle = -1;
            vc_set_status("Move whole shape mode");
            changed = 1;
        }
        for (int h = 0; h < hc; ++h) {
            const char *hl = "P0";
            if (s->type == SHAPE_BEZIER) {
                hl = (h == 0) ? "P0" : ((h == 1) ? "CP" : "P2");
            } else if (s->type == SHAPE_RECT || s->type == SHAPE_ELLIPSE) {
                hl = (h == 0) ? "NW" : ((h == 1) ? "NE" : ((h == 2) ? "SE" : "SW"));
            } else {
                hl = (h == 0) ? "P0" : ((h == 1) ? "P1" : "P2");
            }
            if (ag_button(ix + (h + 1) * (bw + 1), 180, bw, 16, hl,
                          app.active_handle == h, AG_WARN, clicked, mx, my)) {
                app.active_handle = h;
                vc_set_status("Handle armed: click canvas or HJKL/WASD");
                changed = 1;
            }
        }
    } else {
        ag_text(ix, 159, "NO SELECTION", AG_MUTED);
        ag_text(ix, 169, "Click shape/layer", AG_MUTED);
        ag_panel(ix, 180, iw, 16, AG_WELL, AG_BORDER);
    }

    /* Scale -/+ and Canvas Paper Dark/Light toggle */
    if (ag_button(ix, 199, 40, 17, "Sz -", 0, AG_ACCENT, clicked, mx, my)) {
        if (app.sel >= 0 && app.sel < app.scene.count) {
            vc_shape_scale(&app.scene.shapes[app.sel], 0);
            vc_set_status("Scaled shape down");
            changed = 1;
        }
    }
    if (ag_button(ix + 42, 199, 40, 17, "Sz +", 0, AG_ACCENT, clicked, mx, my)) {
        if (app.sel >= 0 && app.sel < app.scene.count) {
            vc_shape_scale(&app.scene.shapes[app.sel], 1);
            vc_set_status("Scaled shape up");
            changed = 1;
        }
    }
    if (ag_button(ix + 84, 199, 42, 17, app.light_paper ? "BG:Lt" : "BG:Dk",
                  app.light_paper, AG_WARN, clicked, mx, my)) {
        vc_toggle_paper();
        changed = 1;
    }

    ag_rect(ix, 220, iw, 1, AG_BORDER);

    /* Scrollable Layers Panel (topmost Z-order first) */
    ag_text(ix, 226, "LAYERS", AG_MUTED);
    int max_scroll = ag_max(0, app.scene.count - LAYER_ROWS);
    app.layer_scroll = ag_clamp(app.layer_scroll, 0, max_scroll);

    if (ag_button(ix + 82, 223, 20, 13, "^", 0, AG_ACCENT, clicked, mx, my)) {
        if (app.layer_scroll > 0) { app.layer_scroll--; changed = 1; }
    }
    if (ag_button(ix + 104, 223, 22, 13, "v", 0, AG_ACCENT, clicked, mx, my)) {
        if (app.layer_scroll < max_scroll) { app.layer_scroll++; changed = 1; }
    }

    for (int row = 0; row < LAYER_ROWS; ++row) {
        int ry = 239 + row * 20;
        int rev_idx = app.layer_scroll + row;
        int sidx = (app.scene.count - 1) - rev_idx;
        if (sidx < 0 || sidx >= app.scene.count) {
            ag_panel(ix, ry, iw, 18, AG_WELL, AG_BORDER);
            continue;
        }
        const VecShape *s = &app.scene.shapes[sidx];
        int is_sel = (sidx == app.sel);
        unsigned bg = is_sel ? ag_blend(AG_PANEL2, AG_ACCENT, 80) : AG_WELL;
        unsigned bd = is_sel ? AG_ACCENT : AG_BORDER;
        ag_panel(ix, ry, iw, 18, bg, bd);

        /* Color chip (fill if filled, else stroke) */
        unsigned chip = s->filled ? s->fill_color : s->stroke_color;
        ag_rect(ix + 4, ry + 4, 10, 10, chip);
        ag_frame(ix + 4, ry + 4, 10, 10, s->stroked ? s->stroke_color : AG_BORDER2);

        char row_txt[28];
        int rp = 0;
        rp = vc_append_ch(row_txt, rp, (int)sizeof(row_txt), '#');
        rp = vc_append_int(row_txt, rp, (int)sizeof(row_txt), sidx + 1);
        rp = vc_append_ch(row_txt, rp, (int)sizeof(row_txt), ' ');
        rp = vc_append_str(row_txt, rp, (int)sizeof(row_txt), vc_shape_short(s->type));
        rp = vc_append_str(row_txt, rp, (int)sizeof(row_txt), s->filled ? " F" : " -");
        vc_append_str(row_txt, rp, (int)sizeof(row_txt), s->stroked ? "S" : "-");
        ag_text_clip(ix + 18, ry + 6, iw - 22, row_txt, is_sel ? 0xffffffu : AG_TEXT);

        if (clicked && ag_hit(mx, my, ix, ry, iw, 18)) {
            vc_select_shape(sidx);
            vc_set_status2("Selected layer ", vc_shape_name(s->type));
            changed = 1;
        }
    }

    /* Bottom Status Bar */
    char right_stat[40];
    int sp = 0;
    sp = vc_append_str(right_stat, sp, (int)sizeof(right_stat), vc_tool_name(app.tool));
    if (app.sel >= 0 && app.sel < app.scene.count) {
        sp = vc_append_str(right_stat, sp, (int)sizeof(right_stat), " #");
        sp = vc_append_int(right_stat, sp, (int)sizeof(right_stat), app.sel + 1);
    }
    ag_statusbar(app.status, right_stat);

    return changed;
}

/* =========================================================================
 * CLI Modes: --help & --self-test
 * ========================================================================= */

static void vc_print_help(void) {
    vibe_print("VectorCraft - VibeOS Vector Graphics & Bezier Illustration Studio\n");
    vibe_print("Usage:\n");
    vibe_print("  vectorcraft              Launch interactive 640x360 studio\n");
    vibe_print("  vectorcraft <file.vec>   Open a .vec scene in the studio\n");
    vibe_print("  vectorcraft --self-test  Verify .vec round-trip and BMP export\n");
    vibe_print("  vectorcraft --help       Show this help message\n");
    vibe_print("Keys:\n");
    vibe_print("  1-6: Select/Rect/Ellipse/Tri/Line/Bezier  Enter: Quick-add\n");
    vibe_print("  HJKL/WASD: Move shape or handle  p: Cycle handle  Tab: Next\n");
    vibe_print("  f: Fill  t: Stroke  c: Fill/Stroke color  -/+: Stroke width\n");
    vibe_print("  [/]: Z-Order  d: Duplicate  x: Delete  g: Grid/Snap  b: Paper\n");
    vibe_print("  s: Save .vec  o: Load .vec  e: Export BMP  q/Esc: Quit\n");
}

static int vc_run_self_test(void) {
    /* Allocate framebuffer & I/O scratch directly (headless-safe) */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vectorcraft: FAIL alloc framebuffer\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("vectorcraft: FAIL alloc io scratch\n");
            return 1;
        }
    }

    /* 1. Build starter illustration & verify all 5 shape types present */
    vc_load_starter(&test_scene_a);
    if (test_scene_a.count < 5) {
        vibe_print("vectorcraft: FAIL starter scene empty\n");
        return 1;
    }
    unsigned type_mask = 0;
    for (int i = 0; i < test_scene_a.count; ++i) {
        type_mask |= (1u << test_scene_a.shapes[i].type);
    }
    if ((type_mask & 0x1fu) != 0x1fu) {
        vibe_print("vectorcraft: FAIL missing shape types in starter\n");
        return 1;
    }

    /* 2. Serialize starter scene to /home/user/vector-test.vec */
    char vec_path[96];
    long wrc = vc_save_vec_file(&test_scene_a, "/home/user/vector-test", ".vec",
                                vec_path, (int)sizeof(vec_path));
    if (wrc <= 0) {
        vibe_print("vectorcraft: FAIL save vector-test.vec\n");
        return 1;
    }

    /* 3. Read back & parse into test_scene_b, verifying exact round-trip */
    long rrc = vc_load_vec_file(vec_path, &test_scene_b);
    if (rrc <= 0) {
        vibe_print("vectorcraft: FAIL parse vector-test.vec\n");
        return 1;
    }
    if (test_scene_b.count != test_scene_a.count ||
        test_scene_b.bg_color != test_scene_a.bg_color) {
        vibe_print("vectorcraft: FAIL shape count mismatch\n");
        return 1;
    }
    for (int i = 0; i < test_scene_a.count; ++i) {
        const VecShape *a = &test_scene_a.shapes[i];
        const VecShape *b = &test_scene_b.shapes[i];
        if (a->type != b->type || a->x1 != b->x1 || a->y1 != b->y1 ||
            a->x2 != b->x2 || a->y2 != b->y2 || a->x3 != b->x3 || a->y3 != b->y3 ||
            a->fill_color != b->fill_color || a->stroke_color != b->stroke_color ||
            a->filled != b->filled || a->stroked != b->stroked ||
            a->stroke_w != b->stroke_w) {
            vibe_print("vectorcraft: FAIL shape field mismatch\n");
            return 1;
        }
    }

    /* 4. Render parsed scene and export /home/user/vector-test.bmp */
    ag_clear(AG_BG);
    char bmp_path[96];
    long brc = vc_export_bmp_file(&test_scene_b, "/home/user/vector-test", ".bmp",
                                  bmp_path, (int)sizeof(bmp_path));
    if (brc < 54) {
        vibe_print("vectorcraft: FAIL export vector-test.bmp\n");
        return 1;
    }

    /* Verify non-blank rasterized pixels inside the artboard */
    int non_bg = 0;
    for (int y = CANVAS_Y; y < CANVAS_Y + CANVAS_H; y += 2) {
        for (int x = CANVAS_X; x < CANVAS_X + CANVAS_W; x += 2) {
            if (ag_fb[y * AG_W + x] != test_scene_b.bg_color) non_bg++;
        }
    }
    if (non_bg < 500) {
        vibe_print("vectorcraft: FAIL blank rasterization\n");
        return 1;
    }

    /* Verify saved BMP header readback */
    unsigned char hdr[54];
    long hrc = vibe_pread_file(bmp_path, hdr, 54u, 0u);
    if (hrc < 54 || hdr[0] != 'B' || hdr[1] != 'M' ||
        ag_rd16(hdr + 28) != 24u || ag_rd32(hdr + 18) == 0u || ag_rd32(hdr + 22) == 0u) {
        vibe_print("vectorcraft: FAIL invalid BMP header\n");
        return 1;
    }

    vibe_print("vectorcraft: OK\n");
    return 0;
}

/* =========================================================================
 * Main Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    const char *open_path = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vc_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vc_run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vectorcraft: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            vc_print_help();
            return 1;
        }
        open_path = argv[i];
    }

    /* Initialize application state */
    vu_memset(&app, 0, sizeof(app));
    app.sel = -1;
    app.active_handle = -1;
    app.tool = TOOL_SELECT;
    app.cur_fill = 0x38bdf8u;
    app.cur_stroke = 0xffffffu;
    app.cur_filled = 1;
    app.cur_stroked = 1;
    app.cur_stroke_w = 2;
    app.color_target = 0;
    app.grid_on = 0;
    app.light_paper = 0;
    ag_scpy(app.last_vec_path, "/home/user/drawing.vec", (int)sizeof(app.last_vec_path));

    vc_load_starter(&app.scene);
    vc_select_shape(13); /* Highlight overhead Bezier arc so handles show immediately */
    vc_set_status("HJKL/WASD:Move f:Fill t:Strk [/]:Z d:Dup x:Del g:Grid s:Save o:Load e:BMP");

    if (open_path) {
        if (vc_load_vec_file(open_path, &load_scratch) >= 0) {
            vc_copy_scene(&app.scene, &load_scratch);
            app.light_paper = ((app.scene.bg_color & 0xffu) > 0x80u);
            ag_scpy(app.last_vec_path, open_path, (int)sizeof(app.last_vec_path));
            vc_select_shape(app.scene.count > 0 ? app.scene.count - 1 : -1);
            vc_set_status2("Opened ", open_path);
        } else {
            vc_set_status2("Could not open ", open_path);
        }
    }

    if (ag_init() < 0) {
        vibe_print("vectorcraft: canvas unavailable\n");
        return 1;
    }

    int dirty = 1;
    for (;;) {
        if (dirty) {
            vc_render_studio(0, 0, 0);
            if (ag_present() < 0) return 0;
            dirty = 0;
        }

        /* Drain pending keyboard input */
        for (;;) {
            long k = vibe_key();
            if (k < 0) return 0;
            if (k == 0) break;
            if (vc_handle_key((int)k)) return 0;
            dirty = 1;
        }

        /* Drain pending mouse clicks */
        for (;;) {
            long c = vibe_click();
            if (c < 0) return 0;
            if (c == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            if (vc_render_studio(1, mx, my)) dirty = 1;
            else dirty = 1;
        }

        if (!dirty) vibe_sleep(16);
    }
}
