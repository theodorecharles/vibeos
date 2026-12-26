/* VibeMath — Interactive Mathematics Visualization Studio (640x360)
 *   Lab 1: 2x2 Linear Algebra Matrix Transformer (Grid, Basis i/j, Unit Circle, Area, Telemetry)
 *   Lab 2: 3D Chaos & Strange Attractors (Lorenz, Rossler, Aizawa fixed-point RK2, 1200-pt trail)
 *   Lab 3: 2D Wave Interference Tank (Dual & Triple coherent emitters, nodal lines, live heatmap)
 *
 * Native x86-64 ELF64 freestanding application for VibeOS.
 * Pure integer fixed-point math; zero host libc; uses art_gfx.h and vibe_util.h directly. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Studio Layout Geometry (640 x 360) --- */
#define VIEW_X 6
#define VIEW_Y 29
#define VIEW_W 432
#define VIEW_H 308

#define PANEL_X 444
#define PANEL_Y 28
#define PANEL_W 190
#define PANEL_H 310

/* Fixed-point scale Q12 (1.0 = 4096) */
#define FP_SHIFT 12
#define FP_ONE   4096

/* Lab 1: Linear Algebra */
#define LA_UNIT_PX     54
#define LA_MAT_MIN    -200
#define LA_MAT_MAX     200
#define LA_NUM_PRESETS 6

/* Lab 2: 3D Chaos Strange Attractors */
#define ATTR_POINTS 1200
#define ATTR_COUNT  3

/* Lab 3: 2D Wave Interference Tank (216x154 scaled 2x into 432x308) */
#define WAVE_W      216
#define WAVE_H      154
#define WAVE_PIX    (WAVE_W * WAVE_H)
#define SQRT_Q4_MAX 70000
#define WAVE_PALS   3

typedef struct {
    const char *label;
    int a, b, c, d;
} MatrixPreset;

typedef struct {
    short sin_lut[1024];
    unsigned short sqrt_q4[SQRT_Q4_MAX + 1];
    unsigned short att_lut[300];
    unsigned wave_pal_lut[WAVE_PALS][256];
    unsigned wave_buf[WAVE_PIX];
    int attr_x[ATTR_POINTS];
    int attr_y[ATTR_POINTS];
    int attr_z[ATTR_POINTS];
} MathMem;

static MathMem *mm = (MathMem *)0;

/* Active tab: 0 = Linear Algebra, 1 = 3D Chaos, 2 = Wave Tank */
static int cur_tab = 0;

/* Lab 1 state: 2x2 matrix entries in hundredths (-200..+200 => -2.00..+2.00) */
static int mat_a = 100, mat_b = 0, mat_c = 0, mat_d = 100;
static int tgt_a = 100, tgt_b = 0, tgt_c = 0, tgt_d = 100;
static int mat_anim = 0;
static int cur_mat_preset = 0;

static const MatrixPreset mat_presets[LA_NUM_PRESETS] = {
    { "IDENT",  100,    0,    0,  100 },
    { "ROT45",   71,  -71,   71,   71 },
    { "SHEAR",  100,  100,    0,  100 },
    { "REFL",    60,   80,   80,  -60 },
    { "SCALE",  160,    0,    0,   75 },
    { "SING",   120,   60,   80,   40 }
};

/* Lab 2 state: 3D Chaos Attractors */
static int attr_kind = 0;   /* 0=Lorenz, 1=Rossler, 2=Aizawa */
static int attr_head = 0;   /* Ring buffer index of newest point */
static int attr_yaw = 34;   /* 0..360 deg */
static int attr_pitch = 22; /* -85..+85 deg */
static int attr_speed = 4;  /* 1..10 */
static int attr_play = 1;
static int attr_spin = 1;
static int attr_yaw_sub = 0;
static vu_i64 attr_cur_x = 0, attr_cur_y = 0, attr_cur_z = 0;
static int attr_min_x = 0, attr_max_x = 0;
static int attr_min_y = 0, attr_max_y = 0;
static int attr_min_z = 0, attr_max_z = 0;

static const char *const attr_names[ATTR_COUNT] = {
    "LORENZ", "ROSSLER", "AIZAWA"
};

/* Lab 3 state: 2D Wave Interference Tank */
static int wave_sources = 2; /* 2 or 3 */
static int wave_s1x = 72,  wave_s1y = 77;
static int wave_s2x = 144, wave_s2y = 77;
static int wave_s3x = 108, wave_s3y = 34;
static int wave_len = 22;    /* wavelength in wave-grid px (10..60) */
static int wave_phase = 0;   /* Source 2 phase offset in deg (0..360) */
static int wave_speed = 5;   /* 1..10 */
static int wave_play = 1;
static int wave_nodal = 1;
static int wave_pal = 0;     /* 0=OCEAN, 1=THERMAL, 2=LASER */
static int wave_time = 0;    /* phase counter in 0..1023 */

static const char *const wave_pal_names[WAVE_PALS] = {
    "OCEAN", "THERMAL", "LASER"
};

/* Toast status message */
static char toast_msg[64];
static unsigned toast_until = 0;

/* --- Fixed-point & String Helpers --- */

static inline vu_i64 fp_shr12(vu_i64 v) {
    return v / 4096;
}

static inline vu_i64 fp_shr13(vu_i64 v) {
    return v / 8192;
}

static void str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_append(dst, cap, num);
}

static void fmt_fixed2(char *out, int cap, long val100, int show_plus) {
    out[0] = 0;
    long av = val100;
    if (av < 0) {
        str_append(out, cap, "-");
        av = -av;
    } else if (show_plus && av > 0) {
        str_append(out, cap, "+");
    }
    long whole = av / 100;
    long frac = av % 100;
    str_append_int(out, cap, whole);
    str_append(out, cap, ".");
    if (frac < 10) str_append(out, cap, "0");
    str_append_int(out, cap, frac);
}

static void fmt_q12_1d(char *out, int cap, int q12_val) {
    long val10 = ((long)q12_val * 10L) / FP_ONE;
    out[0] = 0;
    if (val10 < 0) {
        str_append(out, cap, "-");
        val10 = -val10;
    } else if (val10 > 0) {
        str_append(out, cap, "+");
    }
    str_append_int(out, cap, val10 / 10);
    str_append(out, cap, ".");
    str_append_int(out, cap, val10 % 10);
}

static void set_toast(const char *msg, unsigned duration_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    long now = vibe_clock_ms();
    toast_until = (now >= 0 ? (unsigned)now : 0u) + duration_ms;
}

/* --- High-Precision Integer Math LUTs --- */

static inline int vm_sin_idx(int idx) {
    return (int)mm->sin_lut[idx & 1023];
}

static inline int vm_cos_idx(int idx) {
    return (int)mm->sin_lut[(idx + 256) & 1023];
}

static int vm_sin_deg(int deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    int pos_q8 = (deg * 1024 * 256) / 360;
    int i0 = (pos_q8 >> 8) & 1023;
    int frac = pos_q8 & 255;
    int v0 = (int)mm->sin_lut[i0];
    int v1 = (int)mm->sin_lut[(i0 + 1) & 1023];
    return v0 + (((v1 - v0) * frac) >> 8);
}

static int vm_cos_deg(int deg) {
    return vm_sin_deg(deg + 90);
}

static unsigned blend_stops5(int t, unsigned c0, unsigned c1, unsigned c2,
                             unsigned c3, unsigned c4) {
    if (t <= 64)  return ag_blend(c0, c1, (t * 255) / 64);
    if (t <= 128) return ag_blend(c1, c2, ((t - 64) * 255) / 64);
    if (t <= 192) return ag_blend(c2, c3, ((t - 128) * 255) / 64);
    return ag_blend(c3, c4, ((t - 192) * 255) / 63);
}

static void init_math_luts(void) {
    /* 1. Exact 1024-entry Q12 sine table via 9th-order integer Taylor series on [0, pi/2] */
    short q[257];
    for (int i = 0; i <= 256; ++i) {
        vu_i64 t = ((vu_i64)i * 102944LL) / 256;
        vu_i64 t2 = (t * t) >> 16;
        vu_i64 t3 = (t2 * t) >> 16;
        vu_i64 t5 = (t3 * t2) >> 16;
        vu_i64 t7 = (t5 * t2) >> 16;
        vu_i64 t9 = (t7 * t2) >> 16;
        vu_i64 s = t - (t3 / 6) + (t5 / 120) - (t7 / 5040) + (t9 / 362880);
        int v = (int)((s + 8) >> 4);
        q[i] = (short)ag_clamp(v, 0, FP_ONE);
    }
    for (int i = 0; i < 1024; ++i) {
        if (i <= 256)      mm->sin_lut[i] = q[i];
        else if (i <= 512) mm->sin_lut[i] = q[512 - i];
        else if (i <= 768) mm->sin_lut[i] = (short)(-q[i - 512]);
        else               mm->sin_lut[i] = (short)(-q[1024 - i]);
    }

    /* 2. Exact monotonic Q4 sqrt LUT: sqrt_q4[d2] = floor(16 * sqrt(d2)) */
    unsigned r = 0;
    for (unsigned i = 0; i <= SQRT_Q4_MAX; ++i) {
        unsigned target = i << 8;
        while ((r + 1u) * (r + 1u) <= target) ++r;
        mm->sqrt_q4[i] = (unsigned short)r;
    }

    /* 3. Gentle radial attenuation LUT for wave emitters */
    for (int i = 0; i < 300; ++i) {
        mm->att_lut[i] = (unsigned short)((256 * 210) / (210 + i));
    }

    /* 4. Three 256-entry optical interference colormaps (0=trough, 128=node, 255=crest) */
    for (int i = 0; i < 256; ++i) {
        /* 0: OCEAN — deep navy -> cobalt -> dark slate -> cyan -> ice white */
        mm->wave_pal_lut[0][i] = blend_stops5(
            i,
            ag_rgb(10, 18, 58),
            ag_rgb(20, 68, 148),
            ag_rgb(10, 22, 36),
            ag_rgb(36, 196, 242),
            ag_rgb(236, 250, 255)
        );
        /* 1: THERMAL — deep indigo -> magenta -> obsidian -> amber -> gold white */
        mm->wave_pal_lut[1][i] = blend_stops5(
            i,
            ag_rgb(24, 12, 64),
            ag_rgb(122, 28, 138),
            ag_rgb(14, 14, 24),
            ag_rgb(246, 138, 30),
            ag_rgb(255, 248, 206)
        );
        /* 2: LASER — deep wine -> rose -> obsidian -> neon emerald -> mint white */
        mm->wave_pal_lut[2][i] = blend_stops5(
            i,
            ag_rgb(66, 12, 46),
            ag_rgb(156, 36, 92),
            ag_rgb(8, 13, 20),
            ag_rgb(28, 218, 152),
            ag_rgb(226, 255, 244)
        );
    }
}

/* --- Viewport-Clipped Graphics Primitives --- */

static inline void vp_px(int x, int y, unsigned rgb) {
    if (x >= VIEW_X && x < VIEW_X + VIEW_W && y >= VIEW_Y && y < VIEW_Y + VIEW_H) {
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
    }
}

static inline void vp_px_a(int x, int y, unsigned rgb, int a) {
    if (x >= VIEW_X && x < VIEW_X + VIEW_W && y >= VIEW_Y && y < VIEW_Y + VIEW_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static int vp_outcode(vu_i64 x, vu_i64 y) {
    int code = 0;
    if (x < VIEW_X)                  code |= 1;
    else if (x > VIEW_X + VIEW_W - 1) code |= 2;
    if (y < VIEW_Y)                  code |= 4;
    else if (y > VIEW_Y + VIEW_H - 1) code |= 8;
    return code;
}

static int vp_clip_segment(int *px0, int *py0, int *px1, int *py1) {
    vu_i64 x0 = *px0, y0 = *py0, x1 = *px1, y1 = *py1;
    const vu_i64 xmin = VIEW_X;
    const vu_i64 ymin = VIEW_Y;
    const vu_i64 xmax = VIEW_X + VIEW_W - 1;
    const vu_i64 ymax = VIEW_Y + VIEW_H - 1;

    int c0 = vp_outcode(x0, y0);
    int c1 = vp_outcode(x1, y1);
    for (int iter = 0; iter < 12; ++iter) {
        if ((c0 | c1) == 0) {
            *px0 = (int)x0; *py0 = (int)y0;
            *px1 = (int)x1; *py1 = (int)y1;
            return 1;
        }
        if ((c0 & c1) != 0) return 0;

        int co = c0 ? c0 : c1;
        vu_i64 nx = x0, ny = y0;
        if (co & 8) {
            if (y1 == y0) return 0;
            nx = x0 + ((x1 - x0) * (ymax - y0)) / (y1 - y0);
            ny = ymax;
        } else if (co & 4) {
            if (y1 == y0) return 0;
            nx = x0 + ((x1 - x0) * (ymin - y0)) / (y1 - y0);
            ny = ymin;
        } else if (co & 2) {
            if (x1 == x0) return 0;
            ny = y0 + ((y1 - y0) * (xmax - x0)) / (x1 - x0);
            nx = xmax;
        } else if (co & 1) {
            if (x1 == x0) return 0;
            ny = y0 + ((y1 - y0) * (xmin - x0)) / (x1 - x0);
            nx = xmin;
        }

        if (co == c0) {
            x0 = nx; y0 = ny;
            c0 = vp_outcode(x0, y0);
        } else {
            x1 = nx; y1 = ny;
            c1 = vp_outcode(x1, y1);
        }
    }
    return 0;
}

static void vp_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    if (!vp_clip_segment(&x0, &y0, &x1, &y1)) return;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        ag_fb[y0 * AG_W + x0] = rgb & 0xffffffu;
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    if (a <= 0) return;
    if (a >= 255) { vp_line(x0, y0, x1, y1, rgb); return; }
    if (!vp_clip_segment(&x0, &y0, &x1, &y1)) return;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        unsigned *p = &ag_fb[y0 * AG_W + x0];
        *p = ag_blend(*p, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_line_dashed(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    if (!vp_clip_segment(&x0, &y0, &x1, &y1)) return;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int step = 0;
    for (;;) {
        if ((step & 7) < 4) {
            unsigned *p = &ag_fb[y0 * AG_W + x0];
            *p = ag_blend(*p, rgb, a);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        ++step;
    }
}

static void vp_fill_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { vp_px(cx, cy, rgb); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < VIEW_Y || y >= VIEW_Y + VIEW_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, VIEW_X);
        int x1 = ag_min(cx + dx, VIEW_X + VIEW_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) row[x] = rgb & 0xffffffu;
    }
}

static void vp_fill_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) { vp_px_a(cx, cy, rgb, a); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < VIEW_Y || y >= VIEW_Y + VIEW_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, VIEW_X);
        int x1 = ag_min(cx + dx, VIEW_X + VIEW_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
    }
}

static void vp_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) { vp_px_a(cx, cy, rgb, a); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        vp_px_a(cx + x, cy + y, rgb, a); vp_px_a(cx + y, cy + x, rgb, a);
        vp_px_a(cx - y, cy + x, rgb, a); vp_px_a(cx - x, cy + y, rgb, a);
        vp_px_a(cx - x, cy - y, rgb, a); vp_px_a(cx - y, cy - x, rgb, a);
        vp_px_a(cx + y, cy - x, rgb, a); vp_px_a(cx + x, cy - y, rgb, a);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void vp_thick_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    if (!vp_clip_segment(&x0, &y0, &x1, &y1)) return;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vp_px(x0, y0, rgb);
        vp_px(x0 + 1, y0, rgb);
        vp_px(x0, y0 + 1, rgb);
        vp_px(x0 - 1, y0, rgb);
        vp_px(x0, y0 - 1, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_tri_solid(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int ys = ag_max(y0, VIEW_Y);
    int ye = ag_min(y2, VIEW_Y + VIEW_H - 1);
    for (int y = ys; y <= ye; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = (int)(x0 + ((vu_i64)(x2 - x0) * (y - y0)) / total_h);
        int bx = second ? (int)(x1 + ((vu_i64)(x2 - x1) * (y - y1)) / seg_h)
                        : (int)(x0 + ((vu_i64)(x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, VIEW_X);
        int xb = ag_min(bx, VIEW_X + VIEW_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = xa; x <= xb; ++x) row[x] = rgb & 0xffffffu;
    }
}

/* Convex quad scanline fill with exact single-pass alpha blending (zero seam) */
static void vp_quad_a(const int qx[4], const int qy[4], unsigned rgb, int a) {
    if (a <= 0) return;
    int miny = qy[0], maxy = qy[0];
    for (int i = 1; i < 4; ++i) {
        if (qy[i] < miny) miny = qy[i];
        if (qy[i] > maxy) maxy = qy[i];
    }
    int ys = ag_max(miny, VIEW_Y);
    int ye = ag_min(maxy, VIEW_Y + VIEW_H - 1);
    for (int y = ys; y <= ye; ++y) {
        int hits = 0;
        int xmin = 0, xmax = 0;
        for (int e = 0; e < 4; ++e) {
            int n = (e + 1) & 3;
            int y0 = qy[e], y1 = qy[n];
            int x0 = qx[e], x1 = qx[n];
            if ((y0 <= y && y1 > y) || (y1 <= y && y0 > y)) {
                int ix = (int)(x0 + ((vu_i64)(x1 - x0) * (y - y0)) / (y1 - y0));
                if (!hits) { xmin = xmax = ix; hits = 1; }
                else {
                    if (ix < xmin) xmin = ix;
                    if (ix > xmax) xmax = ix;
                }
            }
        }
        if (!hits) continue;
        int xa = ag_max(xmin, VIEW_X);
        int xb = ag_min(xmax, VIEW_X + VIEW_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = xa; x <= xb; ++x) row[x] = ag_blend(row[x], rgb, a);
    }
}

static void vp_arrow(int ox, int oy, int tx, int ty, unsigned rgb) {
    int dx = tx - ox, dy = ty - oy;
    unsigned d2 = (unsigned)((vu_i64)dx * dx + (vu_i64)dy * dy);
    int len = (int)ag_isqrt(d2);
    if (len < 7) {
        vp_line(ox, oy, tx, ty, rgb);
        vp_fill_circle(tx, ty, 3, rgb);
        return;
    }
    int bx = (dx * 10) / len;
    int by = (dy * 10) / len;
    int px = (-dy * 5) / len;
    int py = (dx * 5) / len;
    vp_thick_line(ox, oy, tx - (bx / 2), ty - (by / 2), rgb);
    vp_tri_solid(tx, ty,
                 tx - bx + px, ty - by + py,
                 tx - bx - px, ty - by - py,
                 rgb);
    vp_fill_circle(tx, ty, 2, 0xffffffu);
}

/* --- Custom Studio Sliders --- */

static int vm_slider_f2(int x, int y, int w, int h, const char *label,
                        int *val, int vmin, int vmax, unsigned accent,
                        int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int span = ag_max(w - 4, 1);
        int rel = ag_clamp(mx - (x + 2), 0, span);
        int nv = vmin + (rel * (vmax - vmin)) / span;
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) { *val = nv; changed = 1; }
    }
    int v = ag_clamp(*val, vmin, vmax);
    int span = ag_max(w - 4, 1);
    int pos = (vmax > vmin) ? ((v - vmin) * span) / (vmax - vmin) : 0;
    int zero_pos = (vmin < 0 && vmax > 0) ? ((-vmin) * span) / (vmax - vmin) : 0;

    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    if (vmin < 0 && vmax > 0) {
        /* Bipolar fill from zero center tick to current position */
        int f0 = ag_min(zero_pos, pos);
        int f1 = ag_max(zero_pos, pos);
        if (f1 > f0) {
            ag_rect(x + 2 + f0, y + 2, f1 - f0, h - 4, ag_blend(AG_PANEL2, accent, 120));
        }
        ag_rect(x + 2 + zero_pos, y + 2, 1, h - 4, AG_BORDER2);
    } else if (pos > 0) {
        ag_rect(x + 2, y + 2, pos, h - 4, ag_blend(AG_PANEL2, accent, 125));
    }
    ag_rect(x + 2 + ag_clamp(pos - 1, 0, w - 6), y + 1, 3, h - 2, accent);

    int ty = y + (h - 7) / 2;
    if (label) ag_text(x + 5, ty, label, accent);
    char num[16];
    fmt_fixed2(num, (int)sizeof(num), v, 1);
    int nw = ag_slen(num) * 6;
    ag_text(x + w - nw - 4, ty, num, AG_TEXT);
    return changed;
}

static int vm_slider_int(int x, int y, int w, int h, const char *label,
                         int *val, int vmin, int vmax, unsigned accent,
                         const char *suffix, int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int span = ag_max(w - 4, 1);
        int rel = ag_clamp(mx - (x + 2), 0, span);
        int nv = vmin + (rel * (vmax - vmin)) / span;
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) { *val = nv; changed = 1; }
    }
    int v = ag_clamp(*val, vmin, vmax);
    int span = ag_max(w - 4, 1);
    int pos = (vmax > vmin) ? ((v - vmin) * span) / (vmax - vmin) : 0;

    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    if (pos > 0) ag_rect(x + 2, y + 2, pos, h - 4, ag_blend(AG_PANEL2, accent, 125));
    ag_rect(x + 2 + ag_clamp(pos - 1, 0, w - 6), y + 1, 3, h - 2, accent);

    int ty = y + (h - 7) / 2;
    if (label) ag_text_clip(x + 5, ty, w - 42, label, AG_TEXT);
    char num[20];
    num[0] = 0;
    str_append_int(num, (int)sizeof(num), v);
    if (suffix && suffix[0]) str_append(num, (int)sizeof(num), suffix);
    int nw = ag_slen(num) * 6;
    ag_text(x + w - nw - 4, ty, num, AG_TEXT);
    return changed;
}

/* =========================================================================
 * LAB 1: 2x2 LINEAR ALGEBRA STUDIO
 * ========================================================================= */

/* Exact determinant scaled by 10000 for entries in hundredths */
static long mat_det10k(int a, int b, int c, int d) {
    return (long)a * (long)d - (long)b * (long)c;
}

/* Determinant rounded to hundredths (-400..+400 => -4.00..+4.00) */
static long mat_det100(int a, int b, int c, int d) {
    long d10k = mat_det10k(a, b, c, d);
    return d10k >= 0 ? (d10k + 50) / 100 : (d10k - 50) / 100;
}

static long mat_trace100(int a, int d) {
    return (long)a + (long)d;
}

/* Exact eigenvalue discriminant (tr^2 - 4*det) scaled by 10000 */
static long mat_disc10k(int a, int b, int c, int d) {
    long diff = (long)a - (long)d;
    return diff * diff + 4L * (long)b * (long)c;
}

static int mat_rank(int a, int b, int c, int d) {
    if (mat_det10k(a, b, c, d) != 0) return 2;
    if (a == 0 && b == 0 && c == 0 && d == 0) return 0;
    return 1;
}

static void apply_matrix_preset(int idx, int instant) {
    if (idx < 0 || idx >= LA_NUM_PRESETS) idx = 0;
    cur_mat_preset = idx;
    tgt_a = mat_presets[idx].a;
    tgt_b = mat_presets[idx].b;
    tgt_c = mat_presets[idx].c;
    tgt_d = mat_presets[idx].d;
    if (instant) {
        mat_a = tgt_a; mat_b = tgt_b; mat_c = tgt_c; mat_d = tgt_d;
        mat_anim = 0;
    } else {
        mat_anim = 1;
    }
}

static int step_towards(int cur, int tgt) {
    int diff = tgt - cur;
    if (ag_abs(diff) <= 3) return tgt;
    int step = diff / 4;
    if (step == 0) step = diff > 0 ? 1 : -1;
    return cur + step;
}

static void step_matrix_anim(void) {
    if (!mat_anim) return;
    mat_a = step_towards(mat_a, tgt_a);
    mat_b = step_towards(mat_b, tgt_b);
    mat_c = step_towards(mat_c, tgt_c);
    mat_d = step_towards(mat_d, tgt_d);
    if (mat_a == tgt_a && mat_b == tgt_b && mat_c == tgt_c && mat_d == tgt_d) {
        mat_anim = 0;
    }
}

static inline void la_to_screen(int wx100, int wy100, int *sx, int *sy) {
    int cx = VIEW_X + VIEW_W / 2;
    int cy = VIEW_Y + VIEW_H / 2;
    *sx = cx + (int)(((vu_i64)wx100 * LA_UNIT_PX) / 100);
    *sy = cy - (int)(((vu_i64)wy100 * LA_UNIT_PX) / 100);
}

static inline void la_transform_unit(int gx, int gy, int *sx, int *sy) {
    /* gx, gy are integer grid coords; result in hundredths = a*gx + b*gy */
    int wx = mat_a * gx + mat_b * gy;
    int wy = mat_c * gx + mat_d * gy;
    la_to_screen(wx, wy, sx, sy);
}

static void render_lab1_viewport(void) {
    int cx = VIEW_X + VIEW_W / 2;
    int cy = VIEW_Y + VIEW_H / 2;

    /* Deep slate blueprint well */
    ag_rect(VIEW_X, VIEW_Y, VIEW_W, VIEW_H, 0x090d16u);

    /* 1. Untransformed reference Cartesian grid (subtle background) */
    for (int g = -5; g <= 5; ++g) {
        int gx = cx + g * LA_UNIT_PX;
        int gy = cy - g * LA_UNIT_PX;
        unsigned gc = (g == 0) ? 0x1e2b42u : 0x121928u;
        vp_line(gx, VIEW_Y, gx, VIEW_Y + VIEW_H - 1, gc);
        vp_line(VIEW_X, gy, VIEW_X + VIEW_W - 1, gy, gc);
    }
    /* Faint reference unit circle */
    vp_circle_a(cx, cy, LA_UNIT_PX, 0x2a3b58u, 110);

    /* 2. Warped Cartesian grid under matrix M */
    long d10k = mat_det10k(mat_a, mat_b, mat_c, mat_d);
    for (int k = -6; k <= 6; ++k) {
        int x0, y0, x1, y1;
        unsigned col = (k == 0) ? 0x3b76a8u : 0x1c4569u;
        int alpha = (k == 0) ? 210 : 155;

        /* Vertical family x = k, y in [-6..6] */
        la_transform_unit(k, -6, &x0, &y0);
        la_transform_unit(k,  6, &x1, &y1);
        vp_line_a(x0, y0, x1, y1, col, alpha);

        /* Horizontal family y = k, x in [-6..6] */
        la_transform_unit(-6, k, &x0, &y0);
        la_transform_unit( 6, k, &x1, &y1);
        vp_line_a(x0, y0, x1, y1, col, alpha);
    }

    /* Highlight collapsed 1D column-space span when matrix is singular */
    if (d10k == 0 && mat_rank(mat_a, mat_b, mat_c, mat_d) == 1) {
        int vx = mat_a, vy = mat_c;
        if (vx == 0 && vy == 0) { vx = mat_b; vy = mat_d; }
        int sx0, sy0, sx1, sy1;
        la_to_screen(-vx * 5, -vy * 5, &sx0, &sy0);
        la_to_screen( vx * 5,  vy * 5, &sx1, &sy1);
        vp_line_a(sx0, sy0, sx1, sy1, 0xf43f5eu, 175);
    }

    /* 3. Shaded unit square -> transformed parallelogram */
    int qx[4], qy[4];
    la_to_screen(0, 0, &qx[0], &qy[0]);
    la_to_screen(mat_a, mat_c, &qx[1], &qy[1]);
    la_to_screen(mat_a + mat_b, mat_c + mat_d, &qx[2], &qy[2]);
    la_to_screen(mat_b, mat_d, &qx[3], &qy[3]);

    unsigned fill_rgb = (d10k >= 0) ? 0x14b8a6u : 0xf43f5eu;
    unsigned edge_rgb = (d10k > 0) ? 0x2dd4bfu : (d10k < 0 ? 0xfb7185u : 0xef4444u);
    if (d10k != 0) {
        vp_quad_a(qx, qy, fill_rgb, 68);
    }
    for (int e = 0; e < 4; ++e) {
        int n = (e + 1) & 3;
        vp_line_a(qx[e], qy[e], qx[n], qy[n], edge_rgb, 200);
    }

    /* 4. Unit circle -> transformed ellipse (96 segments) */
    int prev_x = 0, prev_y = 0;
    const int segs = 96;
    for (int s = 0; s <= segs; ++s) {
        int ang = (s * 1024) / segs;
        int ux = vm_cos_idx(ang);
        int uy = vm_sin_idx(ang);
        int tx = (int)fp_shr12((vu_i64)mat_a * ux + (vu_i64)mat_b * uy);
        int ty = (int)fp_shr12((vu_i64)mat_c * ux + (vu_i64)mat_d * uy);
        int ex, ey;
        la_to_screen(tx, ty, &ex, &ey);
        if (s > 0) {
            vp_line_a(prev_x, prev_y - 1, ex, ey - 1, 0xa855f7u, 110);
            vp_line_a(prev_x, prev_y + 1, ex, ey + 1, 0xa855f7u, 110);
            vp_line(prev_x, prev_y, ex, ey, 0xe879f9u);
        }
        prev_x = ex;
        prev_y = ey;
    }

    /* 5. Basis vectors i (cyan) and j (amber) */
    int ix, iy, jx, jy;
    la_to_screen(mat_a, mat_c, &ix, &iy);
    la_to_screen(mat_b, mat_d, &jx, &jy);

    vp_arrow(cx, cy, ix, iy, AG_ACCENT);
    vp_arrow(cx, cy, jx, jy, AG_WARN);

    /* Basis vector tip labels */
    int lix = ag_clamp(ix + (ix >= cx ? 6 : -12), VIEW_X + 4, VIEW_X + VIEW_W - 12);
    int liy = ag_clamp(iy + (iy <= cy ? -11 : 5), VIEW_Y + 4, VIEW_Y + VIEW_H - 12);
    ag_text(lix + 1, liy + 1, "i", 0x05080eu);
    ag_text(lix, liy, "i", AG_ACCENT);

    int ljx = ag_clamp(jx + (jx >= cx ? 6 : -12), VIEW_X + 4, VIEW_X + VIEW_W - 12);
    int ljy = ag_clamp(jy + (jy <= cy ? -11 : 5), VIEW_Y + 4, VIEW_Y + VIEW_H - 12);
    ag_text(ljx + 1, ljy + 1, "j", 0x05080eu);
    ag_text(ljx, ljy, "j", AG_WARN);

    /* Origin marker */
    vp_fill_circle(cx, cy, 4, 0x090d16u);
    vp_fill_circle(cx, cy, 2, 0xffffffu);

    /* 6. Compact Matrix Formula HUD in top-left of viewport */
    int hx = VIEW_X + 8, hy = VIEW_Y + 7;
    ag_panel(hx, hy, 126, 36, 0x0e1422u, AG_BORDER);
    ag_text(hx + 5, hy + 14, "M=", AG_MUTED);
    /* Square brackets */
    ag_rect(hx + 20, hy + 5, 2, 26, AG_TEXT);
    ag_rect(hx + 20, hy + 5, 5, 1, AG_TEXT);
    ag_rect(hx + 20, hy + 30, 5, 1, AG_TEXT);
    ag_rect(hx + 118, hy + 5, 2, 26, AG_TEXT);
    ag_rect(hx + 115, hy + 5, 5, 1, AG_TEXT);
    ag_rect(hx + 115, hy + 30, 5, 1, AG_TEXT);

    char sa[12], sb[12], sc[12], sd[12];
    fmt_fixed2(sa, (int)sizeof(sa), mat_a, 1);
    fmt_fixed2(sb, (int)sizeof(sb), mat_b, 1);
    fmt_fixed2(sc, (int)sizeof(sc), mat_c, 1);
    fmt_fixed2(sd, (int)sizeof(sd), mat_d, 1);
    ag_text(hx + 27, hy + 8,  sa, AG_ACCENT);
    ag_text(hx + 74, hy + 8,  sb, AG_WARN);
    ag_text(hx + 27, hy + 21, sc, AG_ACCENT);
    ag_text(hx + 74, hy + 21, sd, AG_WARN);

    /* Legend pill in bottom-left */
    ag_rect_a(VIEW_X + 6, VIEW_Y + VIEW_H - 16, 196, 12, 0x0a0f1au, 195);
    ag_text(VIEW_X + 10, VIEW_Y + VIEW_H - 13, "i:CYAN  j:AMBER  CLICK:DRAG i/j", AG_MUTED);
}

static void handle_lab1_viewport_click(int mx, int my) {
    int cx = VIEW_X + VIEW_W / 2;
    int cy = VIEW_Y + VIEW_H / 2;
    int wx = ag_clamp(((mx - cx) * 100) / LA_UNIT_PX, LA_MAT_MIN, LA_MAT_MAX);
    int wy = ag_clamp(((cy - my) * 100) / LA_UNIT_PX, LA_MAT_MIN, LA_MAT_MAX);

    int ix, iy, jx, jy;
    la_to_screen(mat_a, mat_c, &ix, &iy);
    la_to_screen(mat_b, mat_d, &jx, &jy);
    long di = (long)(mx - ix) * (mx - ix) + (long)(my - iy) * (my - iy);
    long dj = (long)(mx - jx) * (mx - jx) + (long)(my - jy) * (my - jy);

    if (di <= dj) {
        mat_a = tgt_a = wx;
        mat_c = tgt_c = wy;
    } else {
        mat_b = tgt_b = wx;
        mat_d = tgt_d = wy;
    }
    mat_anim = 0;
    cur_mat_preset = -1;
}

static void draw_lab1_panel(int clicked, int mx, int my) {
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    /* Matrix entry sliders a, b, c, d (-2.00 .. +2.00) */
    if (vm_slider_f2(ix, 60, iw, 17, "a (i.x)", &mat_a, LA_MAT_MIN, LA_MAT_MAX,
                     AG_ACCENT, clicked, mx, my)) {
        tgt_a = mat_a; mat_anim = 0; cur_mat_preset = -1;
    }
    if (vm_slider_f2(ix, 80, iw, 17, "b (j.x)", &mat_b, LA_MAT_MIN, LA_MAT_MAX,
                     AG_WARN, clicked, mx, my)) {
        tgt_b = mat_b; mat_anim = 0; cur_mat_preset = -1;
    }
    if (vm_slider_f2(ix, 100, iw, 17, "c (i.y)", &mat_c, LA_MAT_MIN, LA_MAT_MAX,
                     AG_ACCENT, clicked, mx, my)) {
        tgt_c = mat_c; mat_anim = 0; cur_mat_preset = -1;
    }
    if (vm_slider_f2(ix, 120, iw, 17, "d (j.y)", &mat_d, LA_MAT_MIN, LA_MAT_MAX,
                     AG_WARN, clicked, mx, my)) {
        tgt_d = mat_d; mat_anim = 0; cur_mat_preset = -1;
    }

    /* 6 Preset buttons (2x3 grid) */
    ag_text(ix, 141, "MATRIX PRESETS", AG_MUTED);
    const int pw[3] = { 57, 58, 57 };
    const int px[3] = { ix, ix + 60, ix + 121 };
    for (int i = 0; i < LA_NUM_PRESETS; ++i) {
        int row = i / 3;
        int col = i % 3;
        unsigned pcol = (i == 5) ? AG_DANGER : AG_ACCENT;
        if (ag_button(px[col], 151 + row * 20, pw[col], 17,
                      mat_presets[i].label, cur_mat_preset == i, pcol,
                      clicked, mx, my)) {
            apply_matrix_preset(i, 0);
        }
    }

    /* Live Telemetry Card */
    int cy = 194;
    ag_panel(ix, cy, iw, 112, AG_WELL, AG_BORDER);
    ag_text(ix + 6, cy + 6, "LINEAR TELEMETRY", AG_ACCENT);
    ag_rect(ix + 5, cy + 16, iw - 10, 1, AG_BORDER);

    long d10k = mat_det10k(mat_a, mat_b, mat_c, mat_d);
    long d100 = mat_det100(mat_a, mat_b, mat_c, mat_d);
    long tr100 = mat_trace100(mat_a, mat_d);
    long disc = mat_disc10k(mat_a, mat_b, mat_c, mat_d);
    int rank = mat_rank(mat_a, mat_b, mat_c, mat_d);

    char buf[24];

    /* Determinant */
    ag_text(ix + 6, cy + 22, "DET(M)", AG_MUTED);
    fmt_fixed2(buf, (int)sizeof(buf), d100, 1);
    unsigned det_col = (d10k > 0) ? AG_OK : (d10k < 0 ? AG_WARN : AG_DANGER);
    ag_text(ix + iw - ag_slen(buf) * 6 - 6, cy + 22, buf, det_col);

    /* Trace */
    ag_text(ix + 6, cy + 36, "TRACE", AG_MUTED);
    fmt_fixed2(buf, (int)sizeof(buf), tr100, 1);
    ag_text(ix + iw - ag_slen(buf) * 6 - 6, cy + 36, buf, AG_TEXT);

    /* Invertibility */
    ag_text(ix + 6, cy + 50, "INVERSE", AG_MUTED);
    const char *inv_s = (d10k != 0) ? "INVERTIBLE" : "SINGULAR";
    ag_text(ix + iw - ag_slen(inv_s) * 6 - 6, cy + 50, inv_s,
            d10k != 0 ? AG_OK : AG_DANGER);

    /* Rank */
    ag_text(ix + 6, cy + 64, "RANK", AG_MUTED);
    const char *rk_s = (rank == 2) ? "2 (FULL)" : (rank == 1 ? "1 (LINE)" : "0 (ZERO)");
    ag_text(ix + iw - ag_slen(rk_s) * 6 - 6, cy + 64, rk_s,
            rank == 2 ? AG_TEXT : AG_WARN);

    /* Orientation */
    ag_text(ix + 6, cy + 78, "ORIENT", AG_MUTED);
    const char *ori_s = (d10k > 0) ? "PRESERVED" : (d10k < 0 ? "FLIPPED" : "COLLAPSED");
    ag_text(ix + iw - ag_slen(ori_s) * 6 - 6, cy + 78, ori_s, det_col);

    /* Eigenvalues */
    ag_text(ix + 6, cy + 92, "EIGEN", AG_MUTED);
    const char *eig_s = (disc > 0) ? "2 REAL" : (disc < 0 ? "COMPLEX" : "REPEATED");
    unsigned eig_c = (disc < 0) ? AG_ACCENT2 : AG_TEXT;
    ag_text(ix + iw - ag_slen(eig_s) * 6 - 6, cy + 92, eig_s, eig_c);
}

/* =========================================================================
 * LAB 2: 3D CHAOS & STRANGE ATTRACTORS (FIXED-POINT Q12 RK2)
 * ========================================================================= */

static void attractor_deriv(int kind, vu_i64 x, vu_i64 y, vu_i64 z,
                            vu_i64 *dx, vu_i64 *dy, vu_i64 *dz) {
    if (kind == 0) {
        /* Lorenz: sigma=10, rho=28, beta=8/3 */
        *dx = 10 * (y - x);
        *dy = fp_shr12(x * (28LL * FP_ONE - z)) - y;
        *dz = fp_shr12(x * y) - (8 * z) / 3;
    } else if (kind == 1) {
        /* Rossler: a=0.2 (819), b=0.2 (819), c=5.7 (23347) */
        *dx = -y - z;
        *dy = x + fp_shr12(819 * y);
        *dz = 819 + fp_shr12(z * (x - 23347));
    } else {
        /* Aizawa Spiral Torus: a=0.95, b=0.70, c=0.60, d=3.50, e=0.25, f=0.10 */
        vu_i64 x2 = fp_shr12(x * x);
        vu_i64 y2 = fp_shr12(y * y);
        vu_i64 z2 = fp_shr12(z * z);
        vu_i64 z3 = fp_shr12(z2 * z);
        vu_i64 x3 = fp_shr12(x2 * x);
        *dx = fp_shr12((z - 2867) * x) - fp_shr12(14336 * y);
        *dy = fp_shr12(14336 * x) + fp_shr12((z - 2867) * y);
        *dz = 2458 + fp_shr12(3891 * z) - (z3 / 3)
            - fp_shr12((x2 + y2) * (FP_ONE + fp_shr12(1024 * z)))
            + fp_shr12(410 * fp_shr12(z * x3));
    }
}

static void attractor_rk2_step(int kind, vu_i64 *x, vu_i64 *y, vu_i64 *z, vu_i64 dt) {
    vu_i64 dx1, dy1, dz1, dx2, dy2, dz2;
    attractor_deriv(kind, *x, *y, *z, &dx1, &dy1, &dz1);
    vu_i64 mx = *x + fp_shr13(dx1 * dt);
    vu_i64 my = *y + fp_shr13(dy1 * dt);
    vu_i64 mz = *z + fp_shr13(dz1 * dt);
    attractor_deriv(kind, mx, my, mz, &dx2, &dy2, &dz2);
    *x += fp_shr12(dx2 * dt);
    *y += fp_shr12(dy2 * dt);
    *z += fp_shr12(dz2 * dt);

    const vu_i64 lim = 256LL * FP_ONE;
    if (*x > lim) *x = lim; else if (*x < -lim) *x = -lim;
    if (*y > lim) *y = lim; else if (*y < -lim) *y = -lim;
    if (*z > lim) *z = lim; else if (*z < -lim) *z = -lim;
}

static vu_i64 attractor_dt(int kind) {
    if (kind == 0) return 28; /* ~0.00684 */
    if (kind == 1) return 80; /* ~0.01953 */
    return 48;                /* ~0.01172 */
}

static void recompute_attractor_bounds(void) {
    int mnx = mm->attr_x[0], mxx = mnx;
    int mny = mm->attr_y[0], mxy = mny;
    int mnz = mm->attr_z[0], mxz = mnz;
    for (int i = 1; i < ATTR_POINTS; ++i) {
        int x = mm->attr_x[i], y = mm->attr_y[i], z = mm->attr_z[i];
        if (x < mnx) mnx = x;
        if (x > mxx) mxx = x;
        if (y < mny) mny = y;
        if (y > mxy) mxy = y;
        if (z < mnz) mnz = z;
        if (z > mxz) mxz = z;
    }
    attr_min_x = mnx; attr_max_x = mxx;
    attr_min_y = mny; attr_max_y = mxy;
    attr_min_z = mnz; attr_max_z = mxz;
}

static void init_attractor(int kind) {
    if (kind < 0 || kind >= ATTR_COUNT) kind = 0;
    attr_kind = kind;
    vu_i64 dt = attractor_dt(kind);
    int warm = 400;

    if (kind == 0) {
        attr_cur_x = FP_ONE;
        attr_cur_y = FP_ONE;
        attr_cur_z = FP_ONE;
        warm = 400;
    } else if (kind == 1) {
        attr_cur_x = FP_ONE;
        attr_cur_y = 0;
        attr_cur_z = 0;
        warm = 600;
    } else {
        attr_cur_x = 410; /* 0.1 */
        attr_cur_y = 0;
        attr_cur_z = 0;
        warm = 400;
    }

    for (int w = 0; w < warm; ++w) {
        attractor_rk2_step(kind, &attr_cur_x, &attr_cur_y, &attr_cur_z, dt);
    }
    for (int i = 0; i < ATTR_POINTS; ++i) {
        attractor_rk2_step(kind, &attr_cur_x, &attr_cur_y, &attr_cur_z, dt);
        attractor_rk2_step(kind, &attr_cur_x, &attr_cur_y, &attr_cur_z, dt);
        mm->attr_x[i] = (int)attr_cur_x;
        mm->attr_y[i] = (int)attr_cur_y;
        mm->attr_z[i] = (int)attr_cur_z;
    }
    attr_head = ATTR_POINTS - 1;
    recompute_attractor_bounds();
}

static void advance_attractor(int new_points) {
    vu_i64 dt = attractor_dt(attr_kind);
    for (int s = 0; s < new_points; ++s) {
        attractor_rk2_step(attr_kind, &attr_cur_x, &attr_cur_y, &attr_cur_z, dt);
        attractor_rk2_step(attr_kind, &attr_cur_x, &attr_cur_y, &attr_cur_z, dt);
        attr_head = (attr_head + 1) % ATTR_POINTS;
        mm->attr_x[attr_head] = (int)attr_cur_x;
        mm->attr_y[attr_head] = (int)attr_cur_y;
        mm->attr_z[attr_head] = (int)attr_cur_z;
    }
    recompute_attractor_bounds();
}

typedef struct {
    int cy, sy;
    int cp, sp;
    int cx_off, cy_off, cz_off;
    vu_i64 cam_d;
    vu_i64 proj_scale;
} Proj3D;

static void project_3d(const Proj3D *p, int wx, int wy, int wz,
                       int *sx, int *sy, int *depth_out) {
    vu_i64 x = (vu_i64)wx - p->cx_off;
    vu_i64 y = (vu_i64)wy - p->cy_off;
    vu_i64 z = (vu_i64)wz - p->cz_off;

    /* Rotate around Z by yaw */
    vu_i64 x1 = fp_shr12(x * p->cy - y * p->sy);
    vu_i64 y1 = fp_shr12(x * p->sy + y * p->cy);
    vu_i64 z1 = z;

    /* Rotate around X by pitch */
    vu_i64 y2 = fp_shr12(y1 * p->cp - z1 * p->sp);
    vu_i64 z2 = fp_shr12(y1 * p->sp + z1 * p->cp);

    vu_i64 denom = p->cam_d + y2;
    vu_i64 min_d = p->cam_d / 3;
    if (denom < min_d) denom = min_d;

    int vcx = VIEW_X + VIEW_W / 2;
    int vcy = VIEW_Y + VIEW_H / 2 + 4;
    *sx = vcx + (int)((x1 * p->proj_scale) / denom);
    *sy = vcy - (int)((z2 * p->proj_scale) / denom);
    if (depth_out) *depth_out = (int)y2;
}

static void render_lab2_viewport(void) {
    /* Deep cosmic indigo-obsidian background with subtle vertical depth gradient */
    ag_grad_v(VIEW_X, VIEW_Y, VIEW_W, VIEW_H, 0x070a14u, 0x0d1222u);

    Proj3D p;
    p.cy = vm_cos_deg(attr_yaw);
    p.sy = vm_sin_deg(attr_yaw);
    p.cp = vm_cos_deg(attr_pitch);
    p.sp = vm_sin_deg(attr_pitch);

    int axis_len, depth_ref;
    if (attr_kind == 0) {
        p.cx_off = 0; p.cy_off = 0; p.cz_off = 25 * FP_ONE;
        p.cam_d = 110LL * FP_ONE;
        p.proj_scale = 520;
        axis_len = 22 * FP_ONE;
        depth_ref = 28 * FP_ONE;
    } else if (attr_kind == 1) {
        p.cx_off = 0; p.cy_off = -FP_ONE; p.cz_off = 7 * FP_ONE;
        p.cam_d = 62LL * FP_ONE;
        p.proj_scale = 520;
        axis_len = 11 * FP_ONE;
        depth_ref = 14 * FP_ONE;
    } else {
        p.cx_off = 0; p.cy_off = 0; p.cz_off = 2949; /* 0.72 */
        p.cam_d = 8LL * FP_ONE;
        p.proj_scale = 540;
        axis_len = (FP_ONE * 3) / 2;
        depth_ref = 2 * FP_ONE;
    }

    /* Subtle 3D floor grid plane at z = cz_off - axis_len */
    int z_floor = p.cz_off - axis_len;
    for (int g = -3; g <= 3; ++g) {
        int off = (g * axis_len) / 3;
        int sx0, sy0, sx1, sy1;
        project_3d(&p, p.cx_off + off, p.cy_off - axis_len, z_floor, &sx0, &sy0, (int *)0);
        project_3d(&p, p.cx_off + off, p.cy_off + axis_len, z_floor, &sx1, &sy1, (int *)0);
        vp_line_a(sx0, sy0, sx1, sy1, 0x263858u, g == 0 ? 95 : 55);

        project_3d(&p, p.cx_off - axis_len, p.cy_off + off, z_floor, &sx0, &sy0, (int *)0);
        project_3d(&p, p.cx_off + axis_len, p.cy_off + off, z_floor, &sx1, &sy1, (int *)0);
        vp_line_a(sx0, sy0, sx1, sy1, 0x263858u, g == 0 ? 95 : 55);
    }

    /* Subtle 3D XYZ triad through attractor center */
    int ox, oy, tx, ty;
    project_3d(&p, p.cx_off, p.cy_off, p.cz_off, &ox, &oy, (int *)0);
    project_3d(&p, p.cx_off + axis_len, p.cy_off, p.cz_off, &tx, &ty, (int *)0);
    vp_line_a(ox, oy, tx, ty, 0xef4444u, 75);
    project_3d(&p, p.cx_off, p.cy_off + axis_len, p.cz_off, &tx, &ty, (int *)0);
    vp_line_a(ox, oy, tx, ty, 0x22c55eu, 75);
    project_3d(&p, p.cx_off, p.cy_off, p.cz_off + axis_len, &tx, &ty, (int *)0);
    vp_line_a(ox, oy, tx, ty, 0x38bdf8u, 75);

    /* Render 1200 glowing rainbow trail points from oldest tail to blazing head */
    int prev_x = 0, prev_y = 0;
    int head_sx = ox, head_sy = oy;

    for (int age = 0; age < ATTR_POINTS; ++age) {
        int idx = (attr_head + 1 + age) % ATTR_POINTS;
        int sx, sy, depth;
        project_3d(&p, mm->attr_x[idx], mm->attr_y[idx], mm->attr_z[idx],
                   &sx, &sy, &depth);

        /* Rainbow hue sweeps from indigo/cyan -> emerald -> gold -> magenta */
        int hue = (225 + (age * 285) / ATTR_POINTS) % 360;
        /* Depth cue: closer (negative y2) is brighter, farther is deeper */
        int depth_boost = ag_clamp((-depth * 55) / ag_max(depth_ref, 1), -55, 55);
        int val = ag_clamp(95 + (age * 160) / ATTR_POINTS + depth_boost, 65, 255);
        int sat = (age > ATTR_POINTS - 100) ? ag_clamp(255 - (age - (ATTR_POINTS - 100)), 140, 255) : 235;
        unsigned col = ag_hsv(hue, sat, val);
        int alpha = ag_clamp(70 + (age * 185) / ATTR_POINTS, 70, 255);

        if (age > 0) {
            vp_line_a(prev_x, prev_y, sx, sy, col, alpha);
            /* Subtle bloom halo on newer brighter half of the trajectory */
            if (age > ATTR_POINTS / 2) {
                int halo_a = ((age - ATTR_POINTS / 2) * 85) / (ATTR_POINTS / 2);
                vp_px_a(sx + 1, sy, col, halo_a);
                vp_px_a(sx - 1, sy, col, halo_a);
                vp_px_a(sx, sy + 1, col, halo_a);
                vp_px_a(sx, sy - 1, col, halo_a);
            }
        }
        prev_x = sx;
        prev_y = sy;
        if (age == ATTR_POINTS - 1) {
            head_sx = sx;
            head_sy = sy;
        }
    }

    /* Blazing comet head orb */
    vp_fill_circle_a(head_sx, head_sy, 7, 0xf472b6u, 55);
    vp_fill_circle_a(head_sx, head_sy, 4, 0xfde047u, 145);
    vp_fill_circle(head_sx, head_sy, 2, 0xffffffu);

    /* Compact viewport overlay badge */
    ag_rect_a(VIEW_X + 7, VIEW_Y + 7, 174, 15, 0x0a0f1cu, 195);
    ag_frame(VIEW_X + 7, VIEW_Y + 7, 174, 15, AG_BORDER);
    char hdr[40];
    hdr[0] = 0;
    str_append(hdr, (int)sizeof(hdr), attr_names[attr_kind]);
    str_append(hdr, (int)sizeof(hdr), "  1200 PTS  RK2");
    ag_text(VIEW_X + 12, VIEW_Y + 11, hdr, AG_TEXT);

    ag_rect_a(VIEW_X + 6, VIEW_Y + VIEW_H - 16, 226, 12, 0x0a0f1au, 195);
    ag_text(VIEW_X + 10, VIEW_Y + VIEW_H - 13, "SPACE:PLAY/PAUSE  IJKL:ORBIT  P:NEXT", AG_MUTED);
}

static void draw_lab2_panel(int clicked, int mx, int my) {
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    /* Attractor selector buttons */
    const int bw[3] = { 57, 58, 57 };
    const int bx[3] = { ix, ix + 60, ix + 121 };
    for (int i = 0; i < ATTR_COUNT; ++i) {
        if (ag_button(bx[i], 60, bw[i], 18, attr_names[i],
                      attr_kind == i, AG_ACCENT2, clicked, mx, my)) {
            init_attractor(i);
        }
    }

    /* Play/Pause & Auto-Spin buttons */
    if (ag_button(ix, 82, 86, 18, attr_play ? "PAUSE" : "PLAY",
                  attr_play, attr_play ? AG_OK : AG_WARN, clicked, mx, my)) {
        attr_play = !attr_play;
    }
    if (ag_button(ix + 92, 82, 86, 18, attr_spin ? "SPIN:ON" : "SPIN:OFF",
                  attr_spin, AG_ACCENT, clicked, mx, my)) {
        attr_spin = !attr_spin;
    }

    /* Yaw, Pitch, Speed sliders */
    vm_slider_int(ix, 106, iw, 17, "YAW",   &attr_yaw,   0, 360, AG_ACCENT,  "d", clicked, mx, my);
    vm_slider_int(ix, 126, iw, 17, "PITCH", &attr_pitch, -85, 85, AG_ACCENT2, "d", clicked, mx, my);
    vm_slider_int(ix, 146, iw, 17, "SPEED", &attr_speed, 1, 10,  AG_OK,      "x", clicked, mx, my);

    /* Equations & Live State Telemetry Card */
    int cy = 170;
    ag_panel(ix, cy, iw, 136, AG_WELL, AG_BORDER);
    ag_text(ix + 6, cy + 6, "ODE SYSTEM (Q12 RK2)", AG_ACCENT2);
    ag_rect(ix + 5, cy + 16, iw - 10, 1, AG_BORDER);

    if (attr_kind == 0) {
        ag_text(ix + 6, cy + 21, "dx = 10 (y - x)", AG_TEXT);
        ag_text(ix + 6, cy + 32, "dy = x (28 - z) - y", AG_TEXT);
        ag_text(ix + 6, cy + 43, "dz = x*y - (8/3)z", AG_TEXT);
    } else if (attr_kind == 1) {
        ag_text(ix + 6, cy + 21, "dx = -y - z", AG_TEXT);
        ag_text(ix + 6, cy + 32, "dy = x + 0.2y", AG_TEXT);
        ag_text(ix + 6, cy + 43, "dz = 0.2 + z(x-5.7)", AG_TEXT);
    } else {
        ag_text(ix + 6, cy + 21, "dx = (z-0.7)x - 3.5y", AG_TEXT);
        ag_text(ix + 6, cy + 32, "dy = 3.5x + (z-0.7)y", AG_TEXT);
        ag_text(ix + 6, cy + 43, "dz = .6+.95z-z3/3-r2", AG_TEXT);
    }

    ag_rect(ix + 5, cy + 55, iw - 10, 1, AG_BORDER);

    char b[24];
    ag_text(ix + 6, cy + 61, "HEAD X", AG_MUTED);
    fmt_q12_1d(b, (int)sizeof(b), mm->attr_x[attr_head]);
    ag_text(ix + iw - ag_slen(b) * 6 - 6, cy + 61, b, AG_ACCENT);

    ag_text(ix + 6, cy + 75, "HEAD Y", AG_MUTED);
    fmt_q12_1d(b, (int)sizeof(b), mm->attr_y[attr_head]);
    ag_text(ix + iw - ag_slen(b) * 6 - 6, cy + 75, b, AG_WARN);

    ag_text(ix + 6, cy + 89, "HEAD Z", AG_MUTED);
    fmt_q12_1d(b, (int)sizeof(b), mm->attr_z[attr_head]);
    ag_text(ix + iw - ag_slen(b) * 6 - 6, cy + 89, b, AG_OK);

    ag_text(ix + 6, cy + 104, "X SPAN", AG_MUTED);
    fmt_q12_1d(b, (int)sizeof(b), attr_max_x - attr_min_x);
    ag_text(ix + iw - ag_slen(b) * 6 - 6, cy + 104, b, AG_TEXT);

    ag_text(ix + 6, cy + 118, "Z SPAN", AG_MUTED);
    fmt_q12_1d(b, (int)sizeof(b), attr_max_z - attr_min_z);
    ag_text(ix + iw - ag_slen(b) * 6 - 6, cy + 118, b, AG_TEXT);
}

/* =========================================================================
 * LAB 3: 2D WAVE INTERFERENCE TANK
 * ========================================================================= */

static void render_wave_field(void) {
    /* inv_lambda_q16 converts Q4 distance (16*r) to phase index (0..1023 = 2*pi):
     * (d_q4 * 64) / wavelength == ((d_q4 * inv_lambda_q16) >> 16) */
    unsigned long inv_lam = (64ul * 65536ul) / (unsigned long)ag_max(wave_len, 4);
    int ph2 = (wave_phase * 1024) / 360;
    int wt = wave_time & 1023;
    int tri = (wave_sources >= 3);
    const unsigned *pal = mm->wave_pal_lut[wave_pal];
    const short *sin_t = mm->sin_lut;
    const unsigned short *sq_t = mm->sqrt_q4;
    const unsigned short *att_t = mm->att_lut;
    int nodal_on = wave_nodal;

    /* Normalization shift: 2 sources max ~8192, 3 sources max ~12288 */
    int amp_scale = tri ? 92 : 128; /* maps sum_s in [-max..+max] to [-127..+127] */
    int nodal_thresh = tri ? 1200 : 900;

    unsigned *out = mm->wave_buf;
    for (int y = 0; y < WAVE_H; ++y) {
        int dy1 = y - wave_s1y;
        int dy2 = y - wave_s2y;
        int dy3 = y - wave_s3y;
        int dy1_2 = dy1 * dy1;
        int dy2_2 = dy2 * dy2;
        int dy3_2 = dy3 * dy3;

        for (int x = 0; x < WAVE_W; ++x) {
            int dx1 = x - wave_s1x;
            int d1_q4 = (int)sq_t[dx1 * dx1 + dy1_2];
            int r1 = d1_q4 >> 4;
            int a1 = (int)att_t[r1 < 299 ? r1 : 299];
            int ang1 = (int)(((unsigned long)d1_q4 * inv_lam) >> 16) - wt;

            int dx2 = x - wave_s2x;
            int d2_q4 = (int)sq_t[dx2 * dx2 + dy2_2];
            int r2 = d2_q4 >> 4;
            int a2 = (int)att_t[r2 < 299 ? r2 : 299];
            int ang2 = (int)(((unsigned long)d2_q4 * inv_lam) >> 16) - wt + ph2;

            int ss = (sin_t[ang1 & 1023] * a1 + sin_t[ang2 & 1023] * a2) >> 8;
            int sc = (sin_t[(ang1 + 256) & 1023] * a1 + sin_t[(ang2 + 256) & 1023] * a2) >> 8;

            if (tri) {
                int dx3 = x - wave_s3x;
                int d3_q4 = (int)sq_t[dx3 * dx3 + dy3_2];
                int r3 = d3_q4 >> 4;
                int a3 = (int)att_t[r3 < 299 ? r3 : 299];
                int ang3 = (int)(((unsigned long)d3_q4 * inv_lam) >> 16) - wt;
                ss += (sin_t[ang3 & 1023] * a3) >> 8;
                sc += (sin_t[(ang3 + 256) & 1023] * a3) >> 8;
            }

            /* Map instantaneous wave displacement to 0..255 */
            int idx = 128 + ((ss * amp_scale) >> 13);
            if (idx < 0) idx = 0;
            else if (idx > 255) idx = 255;
            unsigned rgb = pal[idx];

            /* Time-averaged envelope reveals exact stationary destructive nodal lines */
            if (nodal_on) {
                int s1 = ss >> 4;
                int c1 = sc >> 4;
                int env = s1 * s1 + c1 * c1;
                if (env < nodal_thresh) {
                    /* Darken destructive nodal bands & add faint crisp nodal core */
                    int k = (env * 255) / nodal_thresh;
                    unsigned node_col = (env < nodal_thresh / 10) ? 0x1e293bu : 0x050810u;
                    rgb = ag_blend(node_col, rgb, k);
                }
            }

            *out++ = rgb;
        }
    }

    /* Fast 2x2 upscale blit from 216x154 wave_buf into 432x308 viewport */
    for (int y = 0; y < WAVE_H; ++y) {
        const unsigned *src = mm->wave_buf + y * WAVE_W;
        unsigned *dst0 = ag_fb + (VIEW_Y + y * 2) * AG_W + VIEW_X;
        unsigned *dst1 = dst0 + AG_W;
        for (int x = 0; x < WAVE_W; ++x) {
            unsigned px = src[x];
            int dx = x * 2;
            dst0[dx] = px; dst0[dx + 1] = px;
            dst1[dx] = px; dst1[dx + 1] = px;
        }
    }
}

static void draw_emitter_marker(int wx, int wy, unsigned rgb, const char *tag, int selected) {
    int sx = VIEW_X + wx * 2;
    int sy = VIEW_Y + wy * 2;
    vp_circle_a(sx, sy, selected ? 11 : 8, rgb, 155);
    if (selected) vp_circle_a(sx, sy, 14, 0xffffffu, 90);
    vp_fill_circle(sx, sy, 5, 0x090d16u);
    vp_fill_circle(sx, sy, 3, rgb);
    vp_px(sx, sy, 0xffffffu);

    int tx = ag_clamp(sx + 8, VIEW_X + 4, VIEW_X + VIEW_W - 18);
    int ty = ag_clamp(sy - 11, VIEW_Y + 4, VIEW_Y + VIEW_H - 12);
    ag_text(tx + 1, ty + 1, tag, 0x04070du);
    ag_text(tx, ty, tag, rgb);
}

static void render_lab3_viewport(void) {
    render_wave_field();

    /* Subtle dashed baseline between S1 and S2 */
    int s1x = VIEW_X + wave_s1x * 2, s1y = VIEW_Y + wave_s1y * 2;
    int s2x = VIEW_X + wave_s2x * 2, s2y = VIEW_Y + wave_s2y * 2;
    vp_line_dashed(s1x, s1y, s2x, s2y, 0xffffffu, 95);

    /* Crisp vector emitter markers */
    draw_emitter_marker(wave_s1x, wave_s1y, AG_ACCENT, "S1", 0);
    draw_emitter_marker(wave_s2x, wave_s2y, AG_WARN,   "S2", 1);
    if (wave_sources >= 3) {
        draw_emitter_marker(wave_s3x, wave_s3y, AG_ACCENT2, "S3", 0);
    }

    /* Compact color legend strip in bottom-right of viewport */
    int lx = VIEW_X + VIEW_W - 146;
    int ly = VIEW_Y + VIEW_H - 22;
    ag_rect_a(lx - 4, ly - 3, 144, 19, 0x090d16u, 200);
    ag_frame(lx - 4, ly - 3, 144, 19, AG_BORDER);
    for (int i = 0; i < 64; ++i) {
        ag_rect(lx + i * 2, ly, 2, 5, mm->wave_pal_lut[wave_pal][i * 4]);
    }
    ag_text(lx,      ly + 7, "TROUGH", AG_MUTED);
    ag_text(lx + 52, ly + 7, "NODE",   AG_MUTED);
    ag_text(lx + 98, ly + 7, "CREST",  AG_TEXT);

    /* Bottom-left hint */
    ag_rect_a(VIEW_X + 6, VIEW_Y + VIEW_H - 16, 200, 12, 0x090d16u, 200);
    ag_text(VIEW_X + 10, VIEW_Y + VIEW_H - 13, "CLICK TANK TO MOVE SOURCE 2 (S2)", AG_WARN);
}

static void handle_lab3_viewport_click(int mx, int my) {
    int wx = ag_clamp((mx - VIEW_X) / 2, 6, WAVE_W - 7);
    int wy = ag_clamp((my - VIEW_Y) / 2, 6, WAVE_H - 7);
    wave_s2x = wx;
    wave_s2y = wy;
}

static void draw_lab3_panel(int clicked, int mx, int my) {
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    /* 2-Source vs 3-Source mode buttons */
    if (ag_button(ix, 60, 86, 18, "2-SOURCE", wave_sources == 2, AG_ACCENT,
                  clicked, mx, my)) {
        wave_sources = 2;
    }
    if (ag_button(ix + 92, 60, 86, 18, "3-SOURCE", wave_sources == 3, AG_ACCENT2,
                  clicked, mx, my)) {
        wave_sources = 3;
    }

    /* Play/Pause & Nodal Lines highlight */
    if (ag_button(ix, 82, 86, 18, wave_play ? "PAUSE" : "PLAY",
                  wave_play, wave_play ? AG_OK : AG_WARN, clicked, mx, my)) {
        wave_play = !wave_play;
    }
    if (ag_button(ix + 92, 82, 86, 18, wave_nodal ? "NODAL:ON" : "NODAL:OFF",
                  wave_nodal, AG_ACCENT, clicked, mx, my)) {
        wave_nodal = !wave_nodal;
    }

    /* Wavelength, Phase, Speed sliders */
    vm_slider_int(ix, 106, iw, 17, "WAVELEN", &wave_len,   10, 60,  AG_ACCENT,  "p", clicked, mx, my);
    vm_slider_int(ix, 126, iw, 17, "PHASE",   &wave_phase, 0,  360, AG_WARN,    "d", clicked, mx, my);
    vm_slider_int(ix, 146, iw, 17, "SPEED",   &wave_speed, 1,  10,  AG_OK,      "x", clicked, mx, my);

    /* Palette selector */
    ag_text(ix, 168, "HEATMAP PALETTE", AG_MUTED);
    const int pw[3] = { 57, 58, 57 };
    const int px[3] = { ix, ix + 60, ix + 121 };
    const unsigned pc[3] = { AG_ACCENT, AG_WARN, AG_OK };
    for (int i = 0; i < WAVE_PALS; ++i) {
        if (ag_button(px[i], 178, pw[i], 17, wave_pal_names[i],
                      wave_pal == i, pc[i], clicked, mx, my)) {
            wave_pal = i;
        }
    }

    /* Interference Telemetry Card */
    int cy = 200;
    ag_panel(ix, cy, iw, 106, AG_WELL, AG_BORDER);
    ag_text(ix + 6, cy + 6, "INTERFERENCE LAB", AG_ACCENT);
    ag_rect(ix + 5, cy + 16, iw - 10, 1, AG_BORDER);

    int dx = wave_s2x - wave_s1x;
    int dy = wave_s2y - wave_s1y;
    int dist_q4 = (int)mm->sqrt_q4[ag_min(dx * dx + dy * dy, SQRT_Q4_MAX)];
    int dist_px = (dist_q4 + 8) >> 4;
    long ratio100 = ((long)dist_q4 * 100L) / ((long)ag_max(wave_len, 1) * 16L);
    int fringes = (int)((2L * (long)dist_q4) / ((long)ag_max(wave_len, 1) * 16L));

    char buf[28];

    ag_text(ix + 6, cy + 22, "S1 POS", AG_MUTED);
    buf[0] = 0;
    str_append(buf, (int)sizeof(buf), "(");
    str_append_int(buf, (int)sizeof(buf), wave_s1x);
    str_append(buf, (int)sizeof(buf), ",");
    str_append_int(buf, (int)sizeof(buf), wave_s1y);
    str_append(buf, (int)sizeof(buf), ")");
    ag_text(ix + iw - ag_slen(buf) * 6 - 6, cy + 22, buf, AG_ACCENT);

    ag_text(ix + 6, cy + 36, "S2 POS", AG_MUTED);
    buf[0] = 0;
    str_append(buf, (int)sizeof(buf), "(");
    str_append_int(buf, (int)sizeof(buf), wave_s2x);
    str_append(buf, (int)sizeof(buf), ",");
    str_append_int(buf, (int)sizeof(buf), wave_s2y);
    str_append(buf, (int)sizeof(buf), ")");
    ag_text(ix + iw - ag_slen(buf) * 6 - 6, cy + 36, buf, AG_WARN);

    ag_text(ix + 6, cy + 50, "SEP d", AG_MUTED);
    buf[0] = 0;
    str_append_int(buf, (int)sizeof(buf), dist_px);
    str_append(buf, (int)sizeof(buf), " px");
    ag_text(ix + iw - ag_slen(buf) * 6 - 6, cy + 50, buf, AG_TEXT);

    ag_text(ix + 6, cy + 64, "d / LAM", AG_MUTED);
    fmt_fixed2(buf, (int)sizeof(buf), ratio100, 0);
    str_append(buf, (int)sizeof(buf), " L");
    ag_text(ix + iw - ag_slen(buf) * 6 - 6, cy + 64, buf, AG_OK);

    ag_text(ix + 6, cy + 78, "NODAL#", AG_MUTED);
    buf[0] = 0;
    str_append_int(buf, (int)sizeof(buf), fringes);
    str_append(buf, (int)sizeof(buf), " LINES");
    ag_text(ix + iw - ag_slen(buf) * 6 - 6, cy + 78, buf, AG_TEXT);

    ag_text(ix + 6, cy + 92, "EMITTERS", AG_MUTED);
    const char *em_s = (wave_sources == 3) ? "3 COHERENT" : "2 COHERENT";
    ag_text(ix + iw - ag_slen(em_s) * 6 - 6, cy + 92, em_s,
            wave_sources == 3 ? AG_ACCENT2 : AG_ACCENT);
}

/* =========================================================================
 * BMP EXPORT & MASTER UI FRAME
 * ========================================================================= */

static void render_active_viewport(void) {
    if (cur_tab == 0) render_lab1_viewport();
    else if (cur_tab == 1) render_lab2_viewport();
    else render_lab3_viewport();
}

static long export_viewport_bmp(const char *fixed_path, char *saved_path, int saved_cap) {
    render_active_viewport();
    if (fixed_path) {
        long rc = ag_save_bmp_region(fixed_path, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
        if (saved_path) ag_scpy(saved_path, fixed_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/vibemath.bmp";
    long rc = ag_save_bmp_region(base, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/vibemath-");
            str_append_int(alt, (int)sizeof(alt), n);
            str_append(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, VIEW_X, VIEW_Y, VIEW_W, VIEW_H);
            if (rc >= 0) {
                if (saved_path) ag_scpy(saved_path, alt, saved_cap);
                return rc;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void trigger_interactive_export(void) {
    char saved[48];
    saved[0] = 0;
    long rc = export_viewport_bmp((const char *)0, saved, (int)sizeof(saved));
    if (rc >= 54) {
        char msg[64];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "SAVED ");
        const char *name = saved;
        for (int i = 0; saved[i]; ++i) {
            if (saved[i] == '/') name = saved + i + 1;
        }
        str_append(msg, (int)sizeof(msg), name);
        set_toast(msg, 2800u);
    } else {
        set_toast("BMP EXPORT FAILED", 2800u);
    }
}

static void reset_current_lab(void) {
    if (cur_tab == 0) {
        apply_matrix_preset(0, 1);
    } else if (cur_tab == 1) {
        attr_yaw = 34;
        attr_pitch = 22;
        attr_speed = 4;
        attr_play = 1;
        attr_spin = 1;
        init_attractor(attr_kind);
    } else {
        wave_sources = 2;
        wave_s1x = 72;  wave_s1y = 77;
        wave_s2x = 144; wave_s2y = 77;
        wave_s3x = 108; wave_s3y = 34;
        wave_len = 22;
        wave_phase = 0;
        wave_speed = 5;
        wave_play = 1;
        wave_nodal = 1;
        wave_pal = 0;
        wave_time = 0;
    }
}

static int draw_control_panel_pass(int clicked, int mx, int my, int *do_export_out) {
    /* Right studio control panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);

    /* 3 Lab Tabs at top of control panel */
    int ix = PANEL_X + 6;
    const int tw[3] = { 57, 58, 57 };
    const int tx[3] = { ix, ix + 60, ix + 121 };
    const char *tlabels[3] = { "1:LIN", "2:CHAOS", "3:WAVE" };
    const unsigned tcols[3] = { AG_ACCENT, AG_ACCENT2, AG_OK };
    int tab_clicked = 0;
    for (int t = 0; t < 3; ++t) {
        if (ag_button(tx[t], 33, tw[t], 20, tlabels[t],
                      cur_tab == t, tcols[t], clicked, mx, my)) {
            cur_tab = t;
            tab_clicked = 1;
        }
    }
    ag_rect(ix, 56, PANEL_W - 12, 1, AG_BORDER);

    int sub_click = clicked && !tab_clicked;

    /* Active lab controls */
    if (cur_tab == 0)      draw_lab1_panel(sub_click, mx, my);
    else if (cur_tab == 1) draw_lab2_panel(sub_click, mx, my);
    else                   draw_lab3_panel(sub_click, mx, my);

    /* Bottom action buttons (Export BMP & Reset) */
    if (ag_button(ix, 312, 104, 20, "SAVE BMP (S)", 0, AG_OK, sub_click, mx, my)) {
        if (do_export_out) *do_export_out = 1;
    }
    if (ag_button(ix + 110, 312, 68, 20, "RESET", 0, AG_WARN, sub_click, mx, my)) {
        reset_current_lab();
    }
    return clicked && ag_hit(mx, my, PANEL_X, PANEL_Y, PANEL_W, PANEL_H);
}

static void render_and_handle_ui(int clicked, int mx, int my) {
    /* Handle viewport click before drawing so viewport reflects new state immediately */
    if (clicked && ag_hit(mx, my, VIEW_X, VIEW_Y, VIEW_W, VIEW_H)) {
        if (cur_tab == 0) {
            handle_lab1_viewport_click(mx, my);
        } else if (cur_tab == 1) {
            /* Gentle camera nudge toward click offset from viewport center */
            int dx = mx - (VIEW_X + VIEW_W / 2);
            int dy = my - (VIEW_Y + VIEW_H / 2);
            attr_yaw = (attr_yaw + dx / 6 + 360) % 360;
            attr_pitch = ag_clamp(attr_pitch - dy / 6, -85, 85);
        } else {
            handle_lab3_viewport_click(mx, my);
        }
    }

    ag_clear(AG_BG);

    /* Process panel clicks; if a panel control was clicked, re-render panel once
     * with fresh post-click states so tabs, toggles, presets & telemetry never lag */
    int do_export = 0;
    if (draw_control_panel_pass(clicked, mx, my, &do_export)) {
        draw_control_panel_pass(0, 0, 0, (int *)0);
    }

    /* Viewport frame & content */
    ag_frame(VIEW_X - 1, VIEW_Y - 1, VIEW_W + 2, VIEW_H + 2, AG_BORDER2);
    if (do_export) {
        trigger_interactive_export();
    } else {
        render_active_viewport();
    }

    /* Top bar with dynamic subtitle and live badge/toast */
    long now_ms = vibe_clock_ms();
    int show_toast = (toast_msg[0] != 0 && now_ms >= 0 &&
                      (int)((unsigned)now_ms - toast_until) < 0);

    const char *sub = (cur_tab == 0) ? "2x2 Linear Algebra" :
                      (cur_tab == 1) ? "3D Chaos Attractors" :
                                       "2D Wave Interference";

    char badge[32];
    badge[0] = 0;
    if (show_toast) {
        ag_scpy(badge, toast_msg, (int)sizeof(badge));
    } else if (cur_tab == 0) {
        str_append(badge, (int)sizeof(badge), "DET ");
        char nb[12];
        fmt_fixed2(nb, (int)sizeof(nb), mat_det100(mat_a, mat_b, mat_c, mat_d), 1);
        str_append(badge, (int)sizeof(badge), nb);
    } else if (cur_tab == 1) {
        str_append(badge, (int)sizeof(badge), attr_names[attr_kind]);
        str_append(badge, (int)sizeof(badge), attr_play ? " RUN" : " PAUSE");
    } else {
        str_append_int(badge, (int)sizeof(badge), wave_sources);
        str_append(badge, (int)sizeof(badge), "-SRC L=");
        str_append_int(badge, (int)sizeof(badge), wave_len);
    }
    ag_topbar("VIBEMATH", sub, badge);

    /* Bottom status bar */
    const char *left_stat;
    if (show_toast) {
        left_stat = toast_msg;
    } else if (cur_tab == 0) {
        left_stat = "1-3:Labs P:Preset Click:Drag i/j S:BMP R:Reset Q/Esc:Quit";
    } else if (cur_tab == 1) {
        left_stat = "1-3:Labs Space:Play P:Attractor O:Spin IJKL:Orbit S:BMP Q:Quit";
    } else {
        left_stat = "1-3:Labs Click:Move S2 Space:Play M:2/3-Src N:Nodal P:Pal S:BMP";
    }

    char right_stat[28];
    right_stat[0] = 0;
    if (cur_tab == 0) {
        str_append(right_stat, (int)sizeof(right_stat),
                   mat_det10k(mat_a, mat_b, mat_c, mat_d) != 0 ? "INVERTIBLE" : "SINGULAR");
    } else if (cur_tab == 1) {
        str_append(right_stat, (int)sizeof(right_stat), "Y:");
        str_append_int(right_stat, (int)sizeof(right_stat), attr_yaw);
        str_append(right_stat, (int)sizeof(right_stat), " P:");
        str_append_int(right_stat, (int)sizeof(right_stat), attr_pitch);
    } else {
        str_append(right_stat, (int)sizeof(right_stat), wave_pal_names[wave_pal]);
        str_append(right_stat, (int)sizeof(right_stat), " PH:");
        str_append_int(right_stat, (int)sizeof(right_stat), wave_phase);
    }
    ag_statusbar(left_stat, right_stat);
}

/* =========================================================================
 * ALLOCATION, CLI HELP, SELF-TEST & MAIN LOOP
 * ========================================================================= */

static int alloc_math_buffers(int open_canvas) {
    if (!mm) {
        mm = (MathMem *)vibe_alloc((unsigned)sizeof(MathMem));
        if (!mm) return -VIBE_ENOMEM;
    }
    if (open_canvas) {
        int rc = ag_init();
        if (rc < 0) return rc;
    } else {
        if (!ag_fb) {
            ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
            if (!ag_fb) return -VIBE_ENOMEM;
        }
        if (!ag_io_scratch) {
            ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
            if (!ag_io_scratch) return -VIBE_ENOMEM;
        }
    }
    init_math_luts();
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "VibeMath - Interactive Mathematics Visualization Studio (640x360)\n"
        "Usage: vibemath [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Verify det(a,b,c,d) & Lorenz attractor bounds, render\n"
        "               /home/user/vibemath-test.bmp, and exit 0 on success\n"
        "\n"
        "Interactive Labs & Controls:\n"
        "  1 / 2 / 3    Switch Lab: 1=Linear Algebra, 2=3D Chaos, 3=Wave Tank\n"
        "  Lab 1        Sliders a,b,c,d (-2..+2), Presets (p), Click to drag i/j\n"
        "  Lab 2        Lorenz/Rossler/Aizawa (p), Space=Play/Pause, o=Spin, i/j/k/l\n"
        "  Lab 3        Click tank to move S2, m=2/3-Source, n=Nodal, p=Palette\n"
        "  s / r        Export BMP (/home/user/vibemath.bmp) / Reset active lab\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int verify_viewport_nonblank(void) {
    int bright = 0, dark = 0;
    for (int y = 0; y < VIEW_H; ++y) {
        for (int x = 0; x < VIEW_W; ++x) {
            unsigned px = ag_getpx(VIEW_X + x, VIEW_Y + y);
            int lum = (int)((px >> 16) & 255u) + (int)((px >> 8) & 255u) + (int)(px & 255u);
            if (lum >= 240) ++bright;
            if (lum <= 90) ++dark;
        }
    }
    return bright >= 300 && dark >= 2000;
}

static int run_self_test(void) {
    if (alloc_math_buffers(0) < 0) {
        vibe_print("vibemath: FAIL alloc\n");
        return 1;
    }

    /* 1. Verify det(a, b, c, d), trace, rank, and eigenvalue discriminant */
    if (mat_det10k(100, 0, 0, 100) != 10000 || mat_trace100(100, 100) != 200 ||
        mat_rank(100, 0, 0, 100) != 2) {
        vibe_print("vibemath: FAIL identity det\n");
        return 1;
    }
    if (mat_det10k(100, 100, 0, 100) != 10000) {
        vibe_print("vibemath: FAIL shear det\n");
        return 1;
    }
    if (mat_det10k(60, 80, 80, -60) != -10000 || mat_trace100(60, -60) != 0) {
        vibe_print("vibemath: FAIL reflect det\n");
        return 1;
    }
    if (mat_det10k(120, 60, 80, 40) != 0 || mat_rank(120, 60, 80, 40) != 1) {
        vibe_print("vibemath: FAIL singular det\n");
        return 1;
    }
    if (mat_det10k(71, -71, 71, 71) != 10082 || mat_disc10k(71, -71, 71, 71) >= 0) {
        vibe_print("vibemath: FAIL rot45 det/eigen\n");
        return 1;
    }
    if (mat_det10k(150, -50, 40, 120) != 20000 || mat_det100(150, -50, 40, 120) != 200) {
        vibe_print("vibemath: FAIL general det\n");
        return 1;
    }

    /* 2. Verify Rossler and Aizawa attractors remain bounded & non-degenerate */
    init_attractor(1); /* Rossler */
    if ((attr_max_x - attr_min_x) < 6 * FP_ONE ||
        (attr_max_z - attr_min_z) < 4 * FP_ONE ||
        ag_abs(attr_max_x) > 35 * FP_ONE || ag_abs(attr_max_z) > 45 * FP_ONE) {
        vibe_print("vibemath: FAIL rossler bounds\n");
        return 1;
    }
    init_attractor(2); /* Aizawa */
    if ((attr_max_x - attr_min_x) < FP_ONE ||
        (attr_max_z - attr_min_z) < FP_ONE ||
        ag_abs(attr_max_x) > 6 * FP_ONE || ag_abs(attr_max_z) > 6 * FP_ONE) {
        vibe_print("vibemath: FAIL aizawa bounds\n");
        return 1;
    }

    /* 3. Verify Lorenz butterfly non-degenerate trajectory bounds (1200 RK2 points) */
    init_attractor(0); /* Lorenz */
    if ((attr_max_x - attr_min_x) < 16 * FP_ONE ||
        (attr_max_y - attr_min_y) < 20 * FP_ONE ||
        (attr_max_z - attr_min_z) < 16 * FP_ONE ||
        attr_min_x < -40 * FP_ONE || attr_max_x > 40 * FP_ONE ||
        attr_min_y < -45 * FP_ONE || attr_max_y > 45 * FP_ONE ||
        attr_min_z < -5 * FP_ONE  || attr_max_z > 65 * FP_ONE) {
        vibe_print("vibemath: FAIL lorenz bounds\n");
        return 1;
    }

    /* 4. Render all 3 labs offscreen and verify real visual output contrast */
    cur_tab = 0;
    apply_matrix_preset(2, 1); /* Shear */
    render_and_handle_ui(0, 0, 0);
    if (!verify_viewport_nonblank()) {
        vibe_print("vibemath: FAIL lab1 render\n");
        return 1;
    }

    cur_tab = 2;
    wave_sources = 3;
    render_and_handle_ui(0, 0, 0);
    if (!verify_viewport_nonblank()) {
        vibe_print("vibemath: FAIL lab3 render\n");
        return 1;
    }

    cur_tab = 1;
    render_and_handle_ui(0, 0, 0);
    if (!verify_viewport_nonblank()) {
        vibe_print("vibemath: FAIL lab2 render\n");
        return 1;
    }

    /* 5. Export test BMP to /home/user/vibemath-test.bmp (idempotent if already present) */
    const char *out_path = "/home/user/vibemath-test.bmp";
    long rc = export_viewport_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibemath: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibemath: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibemath: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibemath: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_math_buffers(1) < 0) {
        vibe_print("vibemath: unable to open 640x360 canvas\n");
        return 1;
    }

    /* Initialize default states for all 3 labs */
    apply_matrix_preset(0, 1);
    init_attractor(0);

    int running = 1;
    int dirty = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;

        /* Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k == '1') { cur_tab = 0; dirty = 1; }
            else if (k == '2') { cur_tab = 1; dirty = 1; }
            else if (k == '3') { cur_tab = 2; dirty = 1; }
            else if (k == 's' || k == 'S') {
                trigger_interactive_export();
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                reset_current_lab();
                dirty = 1;
            } else if (cur_tab == 0) {
                if (k == 'p' || k == 'P') {
                    int next = (cur_mat_preset < 0) ? 0 : (cur_mat_preset + 1) % LA_NUM_PRESETS;
                    apply_matrix_preset(next, 0);
                    dirty = 1;
                }
            } else if (cur_tab == 1) {
                if (k == ' ') { attr_play = !attr_play; dirty = 1; }
                else if (k == 'p' || k == 'P') {
                    init_attractor((attr_kind + 1) % ATTR_COUNT);
                    dirty = 1;
                } else if (k == 'o' || k == 'O') {
                    attr_spin = !attr_spin;
                    dirty = 1;
                } else if (k == 'j' || k == 'J') {
                    attr_yaw = (attr_yaw + 350) % 360;
                    dirty = 1;
                } else if (k == 'l' || k == 'L') {
                    attr_yaw = (attr_yaw + 10) % 360;
                    dirty = 1;
                } else if (k == 'i' || k == 'I') {
                    attr_pitch = ag_clamp(attr_pitch + 8, -85, 85);
                    dirty = 1;
                } else if (k == 'k' || k == 'K') {
                    attr_pitch = ag_clamp(attr_pitch - 8, -85, 85);
                    dirty = 1;
                } else if (k == '-') {
                    attr_speed = ag_clamp(attr_speed - 1, 1, 10);
                    dirty = 1;
                } else if (k == '=' || k == '+') {
                    attr_speed = ag_clamp(attr_speed + 1, 1, 10);
                    dirty = 1;
                }
            } else if (cur_tab == 2) {
                if (k == ' ') { wave_play = !wave_play; dirty = 1; }
                else if (k == 'm' || k == 'M') {
                    wave_sources = (wave_sources == 2) ? 3 : 2;
                    dirty = 1;
                } else if (k == 'n' || k == 'N') {
                    wave_nodal = !wave_nodal;
                    dirty = 1;
                } else if (k == 'p' || k == 'P') {
                    wave_pal = (wave_pal + 1) % WAVE_PALS;
                    dirty = 1;
                } else if (k == '[') {
                    wave_len = ag_clamp(wave_len - 2, 10, 60);
                    dirty = 1;
                } else if (k == ']') {
                    wave_len = ag_clamp(wave_len + 2, 10, 60);
                    dirty = 1;
                } else if (k == '-') {
                    wave_phase = (wave_phase + 345) % 360;
                    dirty = 1;
                } else if (k == '=' || k == '+') {
                    wave_phase = (wave_phase + 15) % 360;
                    dirty = 1;
                } else if (k == 'i' || k == 'I') {
                    wave_s2y = ag_clamp(wave_s2y - 4, 6, WAVE_H - 7);
                    dirty = 1;
                } else if (k == 'k' || k == 'K') {
                    wave_s2y = ag_clamp(wave_s2y + 4, 6, WAVE_H - 7);
                    dirty = 1;
                } else if (k == 'j' || k == 'J') {
                    wave_s2x = ag_clamp(wave_s2x - 4, 6, WAVE_W - 7);
                    dirty = 1;
                } else if (k == 'l' || k == 'L') {
                    wave_s2x = ag_clamp(wave_s2x + 4, 6, WAVE_W - 7);
                    dirty = 1;
                }
            }
        }
        if (!running) break;

        /* Poll mouse click */
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long x = vibe_mouse_x();
            long y = vibe_mouse_y();
            if (x < 0 || y < 0) break;
            mx = (int)x;
            my = (int)y;
            clicked = 1;
            dirty = 1;
        }

        /* Advance live simulations */
        int animating = 0;
        if (cur_tab == 0 && mat_anim) {
            step_matrix_anim();
            animating = 1;
            dirty = 1;
        } else if (cur_tab == 1 && attr_play) {
            advance_attractor(ag_max(attr_speed, 1));
            if (attr_spin) {
                attr_yaw_sub += attr_speed * 2 + 2;
                while (attr_yaw_sub >= 6) {
                    attr_yaw = (attr_yaw + 1) % 360;
                    attr_yaw_sub -= 6;
                }
            }
            animating = 1;
            dirty = 1;
        } else if (cur_tab == 2 && wave_play) {
            wave_time = (wave_time + wave_speed * 7 + 8) & 1023;
            animating = 1;
            dirty = 1;
        }

        /* Expire toast cleanly */
        if (toast_msg[0] != 0) {
            long now = vibe_clock_ms();
            if (now >= 0 && (int)((unsigned)now - toast_until) >= 0) {
                toast_msg[0] = 0;
                dirty = 1;
            }
        }

        if (dirty) {
            render_and_handle_ui(clicked, mx, my);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(animating ? 16u : 25u);
    }

    return 0;
}
