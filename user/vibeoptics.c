/*
 * VibeOptics - Interactive 2D Geometric Ray Optics, Snell's Law Glass Prism
 * Dispersion, Curved Mirror/Lens & Laser Target Sandbox (640x360) for VibeOS.
 *
 * Pure integer Q16.16 fixed-point ray-segment & ray-circle tracer (up to 12
 * bounces/refractions per ray), freestanding x86-64 C99, zero libc.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Stage & Panel Layout (640x360) --- */
#define STAGE_X 6
#define STAGE_Y 28
#define STAGE_W 444
#define STAGE_H 310

#define PANEL_X 456
#define PANEL_Y 28
#define PANEL_W 178
#define PANEL_H 310

/* --- Fixed-Point Q16.16 Pure Integer Math --- */
typedef long long fp;

#define FP_SHIFT   16
#define FP_ONE     (1LL << FP_SHIFT)        /* 65536 */
#define FP_HALF    (1LL << (FP_SHIFT - 1))  /* 32768 */
#define FP_TMIN    (FP_ONE / 32)            /* 2048 (~0.031 px) */
#define FP_NUDGE   (FP_ONE / 8)             /* 8192 (0.125 px) */
#define FP_INF     (FP_ONE * 10000LL)

/* Special key codes from VibeOS kernel */
#define VKEY_UP    1005
#define VKEY_DOWN  1006
#define VKEY_LEFT  1007
#define VKEY_RIGHT 1008

/* --- Ray Tracer Limits --- */
#define MAX_ELEMS     24
#define MAX_BOUNCES   12
#define MAX_RAY_QUEUE 512
#define MAX_SEGMENTS  1536
#define MAX_NORMALS   128
#define NUM_WL        6
#define NUM_PRESETS   5

#define SEL_NONE    (-1)
#define SEL_EMITTER (-2)

/* --- Optical Element Types --- */
enum {
    ELEM_MIRROR = 0,
    ELEM_PRISM,
    ELEM_BLOCK,
    ELEM_LENS_CONVEX,
    ELEM_LENS_CONCAVE,
    ELEM_SPLITTER,
    ELEM_TARGET,
    ELEM_WALL
};

enum {
    PRESET_PRISM = 0,
    PRESET_LENS,
    PRESET_MAZE,
    PRESET_FIBER,
    PRESET_PUZZLE
};

enum {
    HIT_NONE = 0,
    HIT_MIRROR,
    HIT_GLASS,
    HIT_SPLITTER,
    HIT_TARGET,
    HIT_WALL
};

/* --- Data Structures --- */
typedef struct {
    int type;
    int x, y;       /* center in stage coordinates (0..STAGE_W, 0..STAGE_H) */
    int angle;      /* degrees 0..359 */
    int size;       /* half-length / circumradius / aperture half-height */
    int param;      /* curvature R for lenses, half-thickness for blocks */
    int ior_q16;    /* base refractive index (Q16) */
    int disp_q16;   /* dispersion step per wavelength band (Q16) */
    int hit_count;  /* target sensor hits in current frame */
    unsigned hit_col;
} OpticElem;

typedef struct {
    fp ox, oy;
    fp dx, dy;
    int wl;         /* -1 = white, 0..5 = R, O, Y, G, C, V */
    int depth;
    int intensity;  /* 0..255 */
} RayTask;

typedef struct {
    fp x0, y0;
    fp x1, y1;
    fp dx, dy;
    int wl;         /* -1 = white, 0..5 = spectral */
    int depth;
    int intensity;
    int src_fan;    /* 0..6 for parallel fan index */
} RaySegment;

typedef struct {
    int x, y;
    fp nx, ny;      /* unit normal Q16 */
    int is_tir;
} HitNormal;

typedef struct {
    fp t;
    fp hx, hy;
    fp nx, ny;      /* outward normal for glass; surface normal for mirrors */
    int elem_idx;
    int hit_kind;
} HitInfo;

/* --- High-Precision Q16 Trig Tables --- */

/* round(65536 * sin(deg * pi / 180)) for deg = 0..90 */
static const int g_sin_q16[91] = {
        0,  1144,  2287,  3430,  4572,  5712,  6850,  7987,  9121, 10252,
    11380, 12505, 13626, 14742, 15855, 16962, 18064, 19161, 20252, 21336,
    22415, 23486, 24550, 25607, 26656, 27697, 28729, 29753, 30767, 31772,
    32768, 33754, 34729, 35693, 36647, 37590, 38521, 39441, 40348, 41243,
    42126, 42995, 43852, 44695, 45525, 46341, 47143, 47930, 48703, 49461,
    50203, 50931, 51643, 52339, 53020, 53684, 54332, 54963, 55578, 56175,
    56756, 57319, 57865, 58393, 58903, 59396, 59870, 60326, 60764, 61183,
    61584, 61966, 62328, 62672, 62997, 63303, 63589, 63856, 64104, 64332,
    64540, 64729, 64898, 65048, 65177, 65287, 65376, 65446, 65496, 65526,
    65536
};

/* round(10 * atan(i / 128) * 180 / pi) in tenths of a degree, 0..450 */
static const unsigned short g_atan_deg10[129] = {
      0,   4,   9,  13,  18,  22,  27,  31,  36,  40,  45,  49,
     54,  58,  62,  67,  71,  76,  80,  84,  89,  93,  98, 102,
    106, 111, 115, 119, 123, 128, 132, 136, 140, 145, 149, 153,
    157, 161, 165, 169, 174, 178, 182, 186, 190, 194, 198, 202,
    206, 209, 213, 217, 221, 225, 229, 233, 236, 240, 244, 247,
    251, 255, 258, 262, 266, 269, 273, 276, 280, 283, 287, 290,
    294, 297, 300, 304, 307, 310, 314, 317, 320, 323, 326, 330,
    333, 336, 339, 342, 345, 348, 351, 354, 357, 360, 363, 366,
    369, 372, 374, 377, 380, 383, 386, 388, 391, 394, 396, 399,
    402, 404, 407, 409, 412, 414, 417, 419, 422, 424, 427, 429,
    432, 434, 436, 439, 441, 443, 445, 448, 450
};

/* 6-Wavelength Rainbow Chromatic Palette (Red -> Violet) */
static const unsigned g_wl_color[NUM_WL] = {
    0xff2a3au, /* 0: Red    650 nm */
    0xff8c1au, /* 1: Orange 600 nm */
    0xffe826u, /* 2: Yellow 575 nm */
    0x24ee5cu, /* 3: Green  530 nm */
    0x1cd8ffu, /* 4: Cyan   480 nm */
    0xa844ffu  /* 5: Violet 420 nm */
};

static const char *const g_preset_name[NUM_PRESETS] = {
    "Newton's Rainbow Prism",
    "Convex Lens Focus",
    "Mirror Periscope Maze",
    "TIR Optical Fiber",
    "Laser Target Puzzle"
};

static const char *const g_preset_short[NUM_PRESETS] = {
    "PRISM", "LENS", "MAZE", "FIBER", "PUZZLE"
};

/* --- Global Lab State --- */
static OpticElem  g_elems[MAX_ELEMS];
static int        g_elem_count = 0;

static RayTask    g_queue[MAX_RAY_QUEUE];
static RaySegment g_segs[MAX_SEGMENTS];
static int        g_seg_count = 0;

static HitNormal  g_normals[MAX_NORMALS];
static int        g_norm_count = 0;

static int g_preset       = PRESET_PRISM;
static int g_emit_x       = 36;
static int g_emit_y       = 174;
static int g_emit_ang     = -20;   /* degrees -180..180 */
static int g_fan_mode     = 0;     /* 0 = Single Beam, 1 = 7-Ray Parallel Fan */
static int g_show_normals = 0;     /* 0 = Off, 1 = Surface Normal Vectors */
static int g_sel          = SEL_NONE;

/* Live Physics Telemetry */
static int g_tir_count       = 0;
static int g_surface_hits    = 0;
static int g_targets_total   = 0;
static int g_targets_hit     = 0;
static int g_prev_target_mask = 0;
static int g_prism_has_disp  = 0;
static int g_prism_red_d10   = 0;
static int g_prism_vio_d10   = 0;
static int g_focus_valid     = 0;
static int g_focus_x         = 0;
static int g_focus_y         = 0;

/* Toast notification */
static char     g_toast[64];
static unsigned g_toast_until = 0u;
static int      g_audio_ok    = 1;

/* --- String Helpers --- */

static void str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char buf[24];
    ag_int_str(buf, v);
    str_append(dst, cap, buf);
}

static void set_toast(const char *msg, unsigned dur_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    long now = vibe_clock_ms();
    g_toast_until = (now >= 0) ? ((unsigned)now + dur_ms) : dur_ms;
}

/* --- Pure Integer Q16.16 Math Helpers --- */

static fp fp_abs(fp a) {
    return a < 0 ? -a : a;
}

static fp fp_from_int(int v) {
    return (fp)v * FP_ONE;
}

static int fp_to_int(fp v) {
    if (v >= 0) return (int)((v + FP_HALF) / FP_ONE);
    return -(int)(((-v) + FP_HALF) / FP_ONE);
}

static fp fp_mul(fp a, fp b) {
    int neg = 0;
    unsigned long long ua, ub;
    if (a < 0) { neg = !neg; ua = (unsigned long long)(-a); }
    else ua = (unsigned long long)a;
    if (b < 0) { neg = !neg; ub = (unsigned long long)(-b); }
    else ub = (unsigned long long)b;
    unsigned long long prod = (ua * ub + (1ULL << (FP_SHIFT - 1))) >> FP_SHIFT;
    return neg ? -(fp)prod : (fp)prod;
}

static fp fp_div(fp a, fp b) {
    if (b == 0) return (a >= 0) ? FP_INF : -FP_INF;
    int neg = 0;
    unsigned long long ua, ub;
    if (a < 0) { neg = !neg; ua = (unsigned long long)(-a); }
    else ua = (unsigned long long)a;
    if (b < 0) { neg = !neg; ub = (unsigned long long)(-b); }
    else ub = (unsigned long long)b;
    unsigned long long q;
    if (ua < (1ULL << 47)) {
        q = ((ua << FP_SHIFT) + (ub >> 1)) / ub;
    } else {
        q = (ua / ub) << FP_SHIFT;
    }
    return neg ? -(fp)q : (fp)q;
}

static unsigned long long isqrt64(unsigned long long n) {
    if (n == 0ULL) return 0ULL;
    unsigned long long bit = 1ULL << 62;
    while (bit > n) bit >>= 2;
    unsigned long long res = 0ULL;
    while (bit != 0ULL) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

static fp fp_sqrt(fp x) {
    if (x <= 0) return 0;
    unsigned long long ux = (unsigned long long)x;
    if (ux < (1ULL << 48)) {
        return (fp)isqrt64(ux << FP_SHIFT);
    }
    return (fp)(isqrt64(ux) << (FP_SHIFT / 2));
}

static int wrap_deg360(int deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    return deg;
}

static fp fp_sin_deg(int deg) {
    deg = wrap_deg360(deg);
    if (deg <= 90)  return (fp)g_sin_q16[deg];
    if (deg <= 180) return (fp)g_sin_q16[180 - deg];
    if (deg <= 270) return -(fp)g_sin_q16[deg - 180];
    return -(fp)g_sin_q16[360 - deg];
}

static fp fp_cos_deg(int deg) {
    return fp_sin_deg(deg + 90);
}

static void fp_vec_norm(fp *x, fp *y) {
    fp ax = fp_abs(*x);
    fp ay = fp_abs(*y);
    if (ax == 0 && ay == 0) {
        *x = FP_ONE;
        *y = 0;
        return;
    }
    /* Scale down if very large to avoid squaring overflow */
    fp sx = *x, sy = *y;
    while (fp_abs(sx) > FP_ONE * 16384LL || fp_abs(sy) > FP_ONE * 16384LL) {
        sx /= 2;
        sy /= 2;
    }
    unsigned long long sq = (unsigned long long)(sx * sx) +
                            (unsigned long long)(sy * sy);
    unsigned long long len = isqrt64(sq);
    if (len == 0ULL) {
        *x = FP_ONE;
        *y = 0;
        return;
    }
    *x = fp_div(sx, (fp)len);
    *y = fp_div(sy, (fp)len);
}

static fp fp_dot(fp ax, fp ay, fp bx, fp by) {
    return fp_mul(ax, bx) + fp_mul(ay, by);
}

/* Pure integer atan2 returning angle in tenths of a degree (-1800..+1800) */
static int fp_atan2_deg10(fp dy, fp dx) {
    if (dx == 0 && dy == 0) return 0;
    fp ax = fp_abs(dx);
    fp ay = fp_abs(dy);
    int oct_ang;
    if (ax >= ay) {
        unsigned long long idx = (ax > 0) ? ((unsigned long long)ay * 128ULL + (unsigned long long)(ax / 2)) / (unsigned long long)ax : 0ULL;
        if (idx > 128ULL) idx = 128ULL;
        oct_ang = (int)g_atan_deg10[idx];
    } else {
        unsigned long long idx = (ay > 0) ? ((unsigned long long)ax * 128ULL + (unsigned long long)(ay / 2)) / (unsigned long long)ay : 0ULL;
        if (idx > 128ULL) idx = 128ULL;
        oct_ang = 900 - (int)g_atan_deg10[idx];
    }
    int deg10;
    if (dx >= 0) {
        deg10 = (dy >= 0) ? oct_ang : -oct_ang;
    } else {
        deg10 = (dy >= 0) ? (1800 - oct_ang) : -(1800 - oct_ang);
    }
    return deg10;
}

/* --- Audio Chime Feedback (Target Sensor Hit) --- */

static void play_target_chime(int all_solved) {
    if (!g_audio_ok) return;
    long rc;
    if (all_solved) {
        rc = vibe_audio_synth(0u, 0u, 0u, 523u, 65u, 110u);
        if (rc == -VIBE_ENOSYS) { g_audio_ok = 0; return; }
        (void)vibe_audio_synth(1u, 0u, 0u, 659u, 68u, 160u);
        (void)vibe_audio_synth(2u, 0u, 0u, 784u, 70u, 220u);
        (void)vibe_audio_synth(3u, 0u, 0u, 1046u, 74u, 300u);
    } else {
        rc = vibe_audio_synth(0u, 0u, 0u, 659u, 62u, 110u);
        if (rc == -VIBE_ENOSYS) { g_audio_ok = 0; return; }
        (void)vibe_audio_synth(1u, 0u, 0u, 988u, 66u, 180u);
    }
}

/* --- Optical Geometry Builders --- */

static void prism_vertices(const OpticElem *e, fp vx[3], fp vy[3]) {
    fp cx = fp_from_int(e->x);
    fp cy = fp_from_int(e->y);
    fp r  = fp_from_int(e->size);
    /* Apex at angle - 90 deg so angle=0 points straight up */
    int a0 = wrap_deg360(e->angle - 90);
    int a1 = wrap_deg360(a0 + 120);
    int a2 = wrap_deg360(a0 + 240);
    vx[0] = cx + fp_mul(fp_cos_deg(a0), r);
    vy[0] = cy + fp_mul(fp_sin_deg(a0), r);
    vx[1] = cx + fp_mul(fp_cos_deg(a1), r);
    vy[1] = cy + fp_mul(fp_sin_deg(a1), r);
    vx[2] = cx + fp_mul(fp_cos_deg(a2), r);
    vy[2] = cy + fp_mul(fp_sin_deg(a2), r);
}

static void block_vertices(const OpticElem *e, fp vx[4], fp vy[4]) {
    fp cx = fp_from_int(e->x);
    fp cy = fp_from_int(e->y);
    fp hl = fp_from_int(e->size);
    fp ht = fp_from_int(e->param > 4 ? e->param : 16);
    fp ax = fp_cos_deg(e->angle);
    fp ay = fp_sin_deg(e->angle);
    fp px = -ay;
    fp py = ax;
    fp ux = fp_mul(ax, hl), uy = fp_mul(ay, hl);
    fp wx = fp_mul(px, ht), wy = fp_mul(py, ht);
    vx[0] = cx - ux - wx; vy[0] = cy - uy - wy;
    vx[1] = cx + ux - wx; vy[1] = cy + uy - wy;
    vx[2] = cx + ux + wx; vy[2] = cy + uy + wy;
    vx[3] = cx - ux + wx; vy[3] = cy - uy + wy;
}

/* Refractive index for a glass element at wavelength wl (-1 = yellow/green center) */
static fp elem_ior_for_wl(const OpticElem *e, int wl) {
    if (wl < 0 || wl >= NUM_WL || e->disp_q16 == 0) {
        return (fp)e->ior_q16;
    }
    /* Map wl=0..5 symmetrically around center: -5, -3, -1, +1, +3, +5 half-steps */
    int step2 = (wl * 2) - 5;
    return (fp)e->ior_q16 + ((fp)step2 * (fp)e->disp_q16) / 2LL;
}

/* --- Ray-Segment & Ray-Circle Intersectors --- */

static int intersect_segment(fp ox, fp oy, fp dx, fp dy,
                             fp ax, fp ay, fp bx, fp by,
                             fp *t_out) {
    fp sx = bx - ax;
    fp sy = by - ay;
    fp wx = ax - ox;
    fp wy = ay - oy;

    fp denom = fp_mul(dx, sy) - fp_mul(dy, sx);
    if (fp_abs(denom) < 4) return 0;

    fp num_t = fp_mul(wx, sy) - fp_mul(wy, sx);
    fp num_u = fp_mul(wx, dy) - fp_mul(wy, dx);

    if (denom > 0) {
        if (num_t <= 0 || num_u < 0 || num_u > denom) return 0;
    } else {
        if (num_t >= 0 || num_u > 0 || num_u < denom) return 0;
    }

    fp t = fp_div(num_t, denom);
    if (t <= FP_TMIN) return 0;
    *t_out = t;
    return 1;
}

/* Returns number of real roots (0 or 2), sorted t0 <= t1 */
static int intersect_circle_both(fp ox, fp oy, fp dx, fp dy,
                                 fp cx, fp cy, fp r,
                                 fp *t0_out, fp *t1_out) {
    fp lx = ox - cx;
    fp ly = oy - cy;
    fp b = fp_mul(lx, dx) + fp_mul(ly, dy);
    fp c = fp_mul(lx, lx) + fp_mul(ly, ly) - fp_mul(r, r);
    fp disc = fp_mul(b, b) - c;
    if (disc < 0) return 0;
    fp sq = fp_sqrt(disc);
    *t0_out = -b - sq;
    *t1_out = -b + sq;
    return 2;
}

static void test_polygon_edges(const OpticElem *e, int idx,
                               fp ox, fp oy, fp dx, fp dy,
                               const fp *vx, const fp *vy, int nverts,
                               HitInfo *best) {
    fp cx = fp_from_int(e->x);
    fp cy = fp_from_int(e->y);
    for (int i = 0; i < nverts; ++i) {
        int j = (i + 1) % nverts;
        fp t;
        if (!intersect_segment(ox, oy, dx, dy, vx[i], vy[i], vx[j], vy[j], &t))
            continue;
        if (t >= best->t) continue;

        fp ex = vx[j] - vx[i];
        fp ey = vy[j] - vy[i];
        fp nx = -ey;
        fp ny = ex;
        fp_vec_norm(&nx, &ny);

        /* Orient normal strictly OUTWARD from polygon centroid */
        fp mx = (vx[i] + vx[j]) / 2 - cx;
        fp my = (vy[i] + vy[j]) / 2 - cy;
        if (fp_dot(nx, ny, mx, my) < 0) {
            nx = -nx;
            ny = -ny;
        }

        best->t = t;
        best->hx = ox + fp_mul(dx, t);
        best->hy = oy + fp_mul(dy, t);
        best->nx = nx;
        best->ny = ny;
        best->elem_idx = idx;
        best->hit_kind = HIT_GLASS;
    }
}

static void test_lens_convex(const OpticElem *e, int idx,
                             fp ox, fp oy, fp dx, fp dy,
                             HitInfo *best) {
    fp cx = fp_from_int(e->x);
    fp cy = fp_from_int(e->y);
    fp h  = fp_from_int(e->size);
    fp r  = fp_from_int(e->param > e->size + 8 ? e->param : e->size * 2 + 12);
    fp edge_half = fp_from_int(2);

    fp d_chord = fp_sqrt(fp_mul(r, r) - fp_mul(h, h));
    fp shift = d_chord - edge_half;

    fp ax = fp_cos_deg(e->angle);
    fp ay = fp_sin_deg(e->angle);
    fp px = -ay;
    fp py = ax;

    /* 1. Left convex spherical surface: circle centered at C + shift * A */
    fp olx = cx + fp_mul(ax, shift);
    fp oly = cy + fp_mul(ay, shift);
    fp roots[2];
    if (intersect_circle_both(ox, oy, dx, dy, olx, oly, r, &roots[0], &roots[1])) {
        for (int k = 0; k < 2; ++k) {
            fp t = roots[k];
            if (t <= FP_TMIN || t >= best->t) continue;
            fp hx = ox + fp_mul(dx, t);
            fp hy = oy + fp_mul(dy, t);
            fp rel_u = fp_dot(hx - olx, hy - oly, ax, ay);
            if (rel_u <= -d_chord + 1024) {
                fp nx = hx - olx;
                fp ny = hy - oly;
                fp_vec_norm(&nx, &ny);
                best->t = t;
                best->hx = hx;
                best->hy = hy;
                best->nx = nx;
                best->ny = ny;
                best->elem_idx = idx;
                best->hit_kind = HIT_GLASS;
            }
        }
    }

    /* 2. Right convex spherical surface: circle centered at C - shift * A */
    fp orx = cx - fp_mul(ax, shift);
    fp ory = cy - fp_mul(ay, shift);
    if (intersect_circle_both(ox, oy, dx, dy, orx, ory, r, &roots[0], &roots[1])) {
        for (int k = 0; k < 2; ++k) {
            fp t = roots[k];
            if (t <= FP_TMIN || t >= best->t) continue;
            fp hx = ox + fp_mul(dx, t);
            fp hy = oy + fp_mul(dy, t);
            fp rel_u = fp_dot(hx - orx, hy - ory, ax, ay);
            if (rel_u >= d_chord - 1024) {
                fp nx = hx - orx;
                fp ny = hy - ory;
                fp_vec_norm(&nx, &ny);
                best->t = t;
                best->hx = hx;
                best->hy = hy;
                best->nx = nx;
                best->ny = ny;
                best->elem_idx = idx;
                best->hit_kind = HIT_GLASS;
            }
        }
    }

    /* 3. Top and bottom narrow rim segments */
    for (int s = -1; s <= 1; s += 2) {
        fp rx = cx + fp_mul(px, h * s);
        fp ry = cy + fp_mul(py, h * s);
        fp p0x = rx - fp_mul(ax, edge_half);
        fp p0y = ry - fp_mul(ay, edge_half);
        fp p1x = rx + fp_mul(ax, edge_half);
        fp p1y = ry + fp_mul(ay, edge_half);
        fp t;
        if (intersect_segment(ox, oy, dx, dy, p0x, p0y, p1x, p1y, &t) && t < best->t) {
            best->t = t;
            best->hx = ox + fp_mul(dx, t);
            best->hy = oy + fp_mul(dy, t);
            best->nx = px * s;
            best->ny = py * s;
            best->elem_idx = idx;
            best->hit_kind = HIT_GLASS;
        }
    }
}

static void test_lens_concave(const OpticElem *e, int idx,
                              fp ox, fp oy, fp dx, fp dy,
                              HitInfo *best) {
    fp cx = fp_from_int(e->x);
    fp cy = fp_from_int(e->y);
    fp h  = fp_from_int(e->size);
    fp r  = fp_from_int(e->param > e->size + 8 ? e->param : e->size * 2 + 12);
    fp t_center = fp_from_int(6);

    fp d_chord = fp_sqrt(fp_mul(r, r) - fp_mul(h, h));
    fp sag = r - d_chord;
    fp edge_half = t_center + sag;
    fp center_off = r + t_center;

    fp ax = fp_cos_deg(e->angle);
    fp ay = fp_sin_deg(e->angle);
    fp px = -ay;
    fp py = ax;

    /* 1. Left concave spherical surface: circle centered at C - (R + t_center)*A */
    fp olx = cx - fp_mul(ax, center_off);
    fp oly = cy - fp_mul(ay, center_off);
    fp roots[2];
    if (intersect_circle_both(ox, oy, dx, dy, olx, oly, r, &roots[0], &roots[1])) {
        for (int k = 0; k < 2; ++k) {
            fp t = roots[k];
            if (t <= FP_TMIN || t >= best->t) continue;
            fp hx = ox + fp_mul(dx, t);
            fp hy = oy + fp_mul(dy, t);
            fp rel_u = fp_dot(hx - olx, hy - oly, ax, ay);
            if (rel_u >= d_chord - 1024) {
                /* Outward normal points INTO AIR (toward O_left) */
                fp nx = olx - hx;
                fp ny = oly - hy;
                fp_vec_norm(&nx, &ny);
                best->t = t;
                best->hx = hx;
                best->hy = hy;
                best->nx = nx;
                best->ny = ny;
                best->elem_idx = idx;
                best->hit_kind = HIT_GLASS;
            }
        }
    }

    /* 2. Right concave spherical surface: circle centered at C + (R + t_center)*A */
    fp orx = cx + fp_mul(ax, center_off);
    fp ory = cy + fp_mul(ay, center_off);
    if (intersect_circle_both(ox, oy, dx, dy, orx, ory, r, &roots[0], &roots[1])) {
        for (int k = 0; k < 2; ++k) {
            fp t = roots[k];
            if (t <= FP_TMIN || t >= best->t) continue;
            fp hx = ox + fp_mul(dx, t);
            fp hy = oy + fp_mul(dy, t);
            fp rel_u = fp_dot(orx - hx, ory - hy, ax, ay);
            if (rel_u >= d_chord - 1024) {
                /* Outward normal points INTO AIR (toward O_right) */
                fp nx = orx - hx;
                fp ny = ory - hy;
                fp_vec_norm(&nx, &ny);
                best->t = t;
                best->hx = hx;
                best->hy = hy;
                best->nx = nx;
                best->ny = ny;
                best->elem_idx = idx;
                best->hit_kind = HIT_GLASS;
            }
        }
    }

    /* 3. Top and bottom flat rim segments */
    for (int s = -1; s <= 1; s += 2) {
        fp rx = cx + fp_mul(px, h * s);
        fp ry = cy + fp_mul(py, h * s);
        fp p0x = rx - fp_mul(ax, edge_half);
        fp p0y = ry - fp_mul(ay, edge_half);
        fp p1x = rx + fp_mul(ax, edge_half);
        fp p1y = ry + fp_mul(ay, edge_half);
        fp t;
        if (intersect_segment(ox, oy, dx, dy, p0x, p0y, p1x, p1y, &t) && t < best->t) {
            best->t = t;
            best->hx = ox + fp_mul(dx, t);
            best->hy = oy + fp_mul(dy, t);
            best->nx = px * s;
            best->ny = py * s;
            best->elem_idx = idx;
            best->hit_kind = HIT_GLASS;
        }
    }
}

static void find_nearest_hit(fp ox, fp oy, fp dx, fp dy, HitInfo *best) {
    best->t = FP_INF;
    best->hx = ox;
    best->hy = oy;
    best->nx = 0;
    best->ny = -FP_ONE;
    best->elem_idx = -1;
    best->hit_kind = HIT_NONE;

    for (int i = 0; i < g_elem_count; ++i) {
        const OpticElem *e = &g_elems[i];
        if (e->type == ELEM_MIRROR || e->type == ELEM_SPLITTER || e->type == ELEM_WALL) {
            fp cx = fp_from_int(e->x);
            fp cy = fp_from_int(e->y);
            fp hl = fp_from_int(e->size);
            fp tx = fp_cos_deg(e->angle);
            fp ty = fp_sin_deg(e->angle);
            fp ax = cx - fp_mul(tx, hl);
            fp ay = cy - fp_mul(ty, hl);
            fp bx = cx + fp_mul(tx, hl);
            fp by = cy + fp_mul(ty, hl);
            fp t;
            if (intersect_segment(ox, oy, dx, dy, ax, ay, bx, by, &t) && t < best->t) {
                fp nx = -ty;
                fp ny = tx;
                if (fp_dot(dx, dy, nx, ny) > 0) {
                    nx = -nx;
                    ny = -ny;
                }
                best->t = t;
                best->hx = ox + fp_mul(dx, t);
                best->hy = oy + fp_mul(dy, t);
                best->nx = nx;
                best->ny = ny;
                best->elem_idx = i;
                if (e->type == ELEM_MIRROR) best->hit_kind = HIT_MIRROR;
                else if (e->type == ELEM_SPLITTER) best->hit_kind = HIT_SPLITTER;
                else best->hit_kind = HIT_WALL;
            }
        } else if (e->type == ELEM_PRISM) {
            fp vx[3], vy[3];
            prism_vertices(e, vx, vy);
            test_polygon_edges(e, i, ox, oy, dx, dy, vx, vy, 3, best);
        } else if (e->type == ELEM_BLOCK) {
            fp vx[4], vy[4];
            block_vertices(e, vx, vy);
            test_polygon_edges(e, i, ox, oy, dx, dy, vx, vy, 4, best);
        } else if (e->type == ELEM_LENS_CONVEX) {
            test_lens_convex(e, i, ox, oy, dx, dy, best);
        } else if (e->type == ELEM_LENS_CONCAVE) {
            test_lens_concave(e, i, ox, oy, dx, dy, best);
        } else if (e->type == ELEM_TARGET) {
            fp cx = fp_from_int(e->x);
            fp cy = fp_from_int(e->y);
            fp r  = fp_from_int(e->size);
            fp t0, t1;
            if (intersect_circle_both(ox, oy, dx, dy, cx, cy, r, &t0, &t1)) {
                fp t = (t0 > FP_TMIN) ? t0 : ((t1 > FP_TMIN) ? t1 : FP_INF);
                if (t < best->t) {
                    fp hx = ox + fp_mul(dx, t);
                    fp hy = oy + fp_mul(dy, t);
                    fp nx = hx - cx;
                    fp ny = hy - cy;
                    fp_vec_norm(&nx, &ny);
                    best->t = t;
                    best->hx = hx;
                    best->hy = hy;
                    best->nx = nx;
                    best->ny = ny;
                    best->elem_idx = i;
                    best->hit_kind = HIT_TARGET;
                }
            }
        }
    }
}

/* Clip infinite escaping ray cleanly to stage boundary [0, STAGE_W] x [0, STAGE_H] */
static fp ray_stage_exit_t(fp ox, fp oy, fp dx, fp dy) {
    fp best = FP_ONE * 640LL;
    fp w = fp_from_int(STAGE_W);
    fp h = fp_from_int(STAGE_H);
    if (dx > 16) {
        fp t = fp_div(w - ox, dx);
        if (t > 0 && t < best) best = t;
    } else if (dx < -16) {
        fp t = fp_div(-ox, dx);
        if (t > 0 && t < best) best = t;
    }
    if (dy > 16) {
        fp t = fp_div(h - oy, dy);
        if (t > 0 && t < best) best = t;
    } else if (dy < -16) {
        fp t = fp_div(-oy, dy);
        if (t > 0 && t < best) best = t;
    }
    if (best < FP_ONE) best = FP_ONE;
    return best;
}

/* Push a queued ray task safely */
static void enqueue_ray(int *q_tail, fp ox, fp oy, fp dx, fp dy,
                        int wl, int depth, int intensity) {
    if (*q_tail >= MAX_RAY_QUEUE) return;
    if (depth > MAX_BOUNCES || intensity < 24) return;
    fp_vec_norm(&dx, &dy);
    RayTask *r = &g_queue[(*q_tail)++];
    r->ox = ox;
    r->oy = oy;
    r->dx = dx;
    r->dy = dy;
    r->wl = wl;
    r->depth = depth;
    r->intensity = intensity;
}

/* Exact Snell's Law Refraction + Total Internal Reflection for one wavelength */
static void trace_glass_interface(int *q_tail, const OpticElem *e,
                                  const HitInfo *hit,
                                  fp dx, fp dy, int wl,
                                  int depth, int intensity) {
    fp n_glass = elem_ior_for_wl(e, wl);
    fp cos_raw = fp_dot(dx, dy, hit->nx, hit->ny);

    fp nx, ny;
    fp cos_i;
    fp eta;
    if (cos_raw < 0) {
        /* Entering glass from air: n1 = 1.0, n2 = n_glass */
        nx = hit->nx;
        ny = hit->ny;
        cos_i = -cos_raw;
        eta = fp_div(FP_ONE, n_glass);
    } else {
        /* Exiting glass into air: n1 = n_glass, n2 = 1.0 */
        nx = -hit->nx;
        ny = -hit->ny;
        cos_i = cos_raw;
        eta = n_glass;
    }
    if (cos_i > FP_ONE) cos_i = FP_ONE;
    if (cos_i < 0) cos_i = 0;

    fp one_minus_c2 = FP_ONE - fp_mul(cos_i, cos_i);
    if (one_minus_c2 < 0) one_minus_c2 = 0;
    fp eta2 = fp_mul(eta, eta);
    fp sin2_t = fp_mul(eta2, one_minus_c2);
    fp k = FP_ONE - sin2_t;

    if (k < 0) {
        /* TOTAL INTERNAL REFLECTION: R = D + 2*cos_i*N */
        ++g_tir_count;
        fp rx = dx + fp_mul(2LL * cos_i, nx);
        fp ry = dy + fp_mul(2LL * cos_i, ny);
        fp nox = hit->hx + fp_mul(nx, FP_NUDGE);
        fp noy = hit->hy + fp_mul(ny, FP_NUDGE);
        if (g_norm_count < MAX_NORMALS && (wl <= 0 || wl == 3)) {
            HitNormal *hn = &g_normals[g_norm_count++];
            hn->x = fp_to_int(hit->hx);
            hn->y = fp_to_int(hit->hy);
            hn->nx = nx;
            hn->ny = ny;
            hn->is_tir = 1;
        }
        enqueue_ray(q_tail, nox, noy, rx, ry, wl, depth + 1, intensity);
    } else {
        /* SNELL'S LAW REFRACTION: T = eta*D + (eta*cos_i - cos_t)*N */
        fp cos_t = fp_sqrt(k);
        fp c = fp_mul(eta, cos_i) - cos_t;
        fp tx = fp_mul(eta, dx) + fp_mul(c, nx);
        fp ty = fp_mul(eta, dy) + fp_mul(c, ny);
        fp nox = hit->hx - fp_mul(nx, FP_NUDGE);
        fp noy = hit->hy - fp_mul(ny, FP_NUDGE);
        enqueue_ray(q_tail, nox, noy, tx, ty, wl, depth + 1, intensity);
    }
}

/* Run full 2D geometric optics ray trace and compute live telemetry */
static void trace_scene(int allow_audio) {
    g_seg_count = 0;
    g_norm_count = 0;
    g_tir_count = 0;
    g_surface_hits = 0;
    g_targets_total = 0;
    g_targets_hit = 0;
    g_prism_has_disp = 0;
    g_focus_valid = 0;

    for (int i = 0; i < g_elem_count; ++i) {
        g_elems[i].hit_count = 0;
        g_elems[i].hit_col = 0u;
        if (g_elems[i].type == ELEM_TARGET) ++g_targets_total;
    }

    int q_head = 0;
    int q_tail = 0;

    fp ex = fp_from_int(g_emit_x);
    fp ey = fp_from_int(g_emit_y);
    fp edx = fp_cos_deg(g_emit_ang);
    fp edy = fp_sin_deg(g_emit_ang);
    fp epx = -edy;
    fp epy = edx;

    int num_rays = g_fan_mode ? 7 : 1;
    int fan_spacing = 12; /* 7 rays span 72 px cleanly across lenses */

    for (int r = 0; r < num_rays; ++r) {
        int off = g_fan_mode ? ((r - 3) * fan_spacing) : 0;
        fp ox = ex + fp_mul(epx, fp_from_int(off)) + fp_mul(edx, fp_from_int(14));
        fp oy = ey + fp_mul(epy, fp_from_int(off)) + fp_mul(edy, fp_from_int(14));
        enqueue_ray(&q_tail, ox, oy, edx, edy, -1, 0, 255);
    }

    while (q_head < q_tail && g_seg_count < MAX_SEGMENTS) {
        RayTask cur = g_queue[q_head++];
        HitInfo hit;
        find_nearest_hit(cur.ox, cur.oy, cur.dx, cur.dy, &hit);

        fp end_x, end_y;
        if (hit.hit_kind == HIT_NONE) {
            fp t_exit = ray_stage_exit_t(cur.ox, cur.oy, cur.dx, cur.dy);
            end_x = cur.ox + fp_mul(cur.dx, t_exit);
            end_y = cur.oy + fp_mul(cur.dy, t_exit);
        } else {
            end_x = hit.hx;
            end_y = hit.hy;
        }

        RaySegment *seg = &g_segs[g_seg_count++];
        seg->x0 = cur.ox;
        seg->y0 = cur.oy;
        seg->x1 = end_x;
        seg->y1 = end_y;
        seg->dx = cur.dx;
        seg->dy = cur.dy;
        seg->wl = cur.wl;
        seg->depth = cur.depth;
        seg->intensity = cur.intensity;
        seg->src_fan = 0;

        if (hit.hit_kind == HIT_NONE) continue;

        ++g_surface_hits;
        OpticElem *e = &g_elems[hit.elem_idx];

        /* Record surface normal vector for visualization (avoid cluttering with all 6 rainbow copies) */
        if (g_norm_count < MAX_NORMALS && hit.hit_kind != HIT_TARGET &&
            hit.hit_kind != HIT_WALL && (cur.wl < 0 || cur.wl == 2)) {
            HitNormal *hn = &g_normals[g_norm_count++];
            hn->x = fp_to_int(hit.hx);
            hn->y = fp_to_int(hit.hy);
            hn->nx = hit.nx;
            hn->ny = hit.ny;
            hn->is_tir = 0;
        }

        if (hit.hit_kind == HIT_TARGET) {
            ++e->hit_count;
            e->hit_col = (cur.wl >= 0 && cur.wl < NUM_WL) ? g_wl_color[cur.wl] : 0x4ade80u;
            continue;
        }

        if (hit.hit_kind == HIT_WALL || cur.depth >= MAX_BOUNCES) {
            continue;
        }

        if (hit.hit_kind == HIT_MIRROR) {
            /* Exact vector reflection: R = D - 2*(D.N)*N */
            fp dn = fp_dot(cur.dx, cur.dy, hit.nx, hit.ny);
            fp rx = cur.dx - fp_mul(2LL * dn, hit.nx);
            fp ry = cur.dy - fp_mul(2LL * dn, hit.ny);
            fp nox = hit.hx + fp_mul(hit.nx, FP_NUDGE);
            fp noy = hit.hy + fp_mul(hit.ny, FP_NUDGE);
            enqueue_ray(&q_tail, nox, noy, rx, ry, cur.wl, cur.depth + 1, cur.intensity);
        } else if (hit.hit_kind == HIT_SPLITTER) {
            /* 50% Reflected + 50% Transmitted */
            int half_i = (cur.intensity * 72) / 100;
            if (half_i < 80 && cur.intensity >= 80) half_i = 80;

            fp dn = fp_dot(cur.dx, cur.dy, hit.nx, hit.ny);
            fp rx = cur.dx - fp_mul(2LL * dn, hit.nx);
            fp ry = cur.dy - fp_mul(2LL * dn, hit.ny);
            fp rox = hit.hx + fp_mul(hit.nx, FP_NUDGE);
            fp roy = hit.hy + fp_mul(hit.ny, FP_NUDGE);
            enqueue_ray(&q_tail, rox, roy, rx, ry, cur.wl, cur.depth + 1, half_i);

            fp tox = hit.hx - fp_mul(hit.nx, FP_NUDGE);
            fp toy = hit.hy - fp_mul(hit.ny, FP_NUDGE);
            enqueue_ray(&q_tail, tox, toy, cur.dx, cur.dy, cur.wl, cur.depth + 1, half_i);
        } else if (hit.hit_kind == HIT_GLASS) {
            if (cur.wl < 0 && e->disp_q16 > 0) {
                /* 6-Wavelength Rainbow Chromatic Dispersion! */
                int wl_int = (cur.intensity * 85) / 100;
                if (wl_int < 140) wl_int = 140;
                for (int w = 0; w < NUM_WL; ++w) {
                    trace_glass_interface(&q_tail, e, &hit, cur.dx, cur.dy,
                                          w, cur.depth, wl_int);
                }
            } else {
                trace_glass_interface(&q_tail, e, &hit, cur.dx, cur.dy,
                                      cur.wl, cur.depth, cur.intensity);
            }
        }
    }

    /* Count target hits & trigger emerald chime on newly illuminated sensor */
    int target_mask = 0;
    int t_bit = 0;
    for (int i = 0; i < g_elem_count; ++i) {
        if (g_elems[i].type == ELEM_TARGET) {
            if (g_elems[i].hit_count > 0) {
                ++g_targets_hit;
                if (t_bit < 30) target_mask |= (1 << t_bit);
            }
            ++t_bit;
        }
    }

    if (allow_audio && target_mask != g_prev_target_mask) {
        int newly_hit = target_mask & (~g_prev_target_mask);
        if (newly_hit != 0) {
            int solved = (g_targets_total > 0 && g_targets_hit == g_targets_total);
            play_target_chime(solved);
        }
    }
    g_prev_target_mask = target_mask;

    /* Measure live net chromatic angular dispersion (final exiting Red vs Violet rays) */
    int has_r = 0, has_v = 0;
    int r_depth = -1, v_depth = -1;
    int r_ang = 0, v_ang = 0;
    for (int i = 0; i < g_seg_count; ++i) {
        const RaySegment *s = &g_segs[i];
        if (s->depth >= 2 && s->wl == 0 && s->depth >= r_depth) {
            r_depth = s->depth;
            r_ang = fp_atan2_deg10(s->dy, s->dx);
            has_r = 1;
        } else if (s->depth >= 2 && s->wl == NUM_WL - 1 && s->depth >= v_depth) {
            v_depth = s->depth;
            v_ang = fp_atan2_deg10(s->dy, s->dx);
            has_v = 1;
        }
    }
    if (has_r && has_v && ag_abs(v_ang - r_ang) >= 15) {
        g_prism_has_disp = 1;
        g_prism_red_d10 = r_ang;
        g_prism_vio_d10 = v_ang;
    }

    /* Measure live Convex Lens focal convergence if a convex lens is present */
    for (int i = 0; i < g_elem_count; ++i) {
        if (g_elems[i].type != ELEM_LENS_CONVEX) continue;
        const OpticElem *le = &g_elems[i];
        fp lcx = fp_from_int(le->x);
        fp lcy = fp_from_int(le->y);
        fp ax = fp_cos_deg(le->angle);
        fp ay = fp_sin_deg(le->angle);
        fp px = -ay;
        fp py = ax;

        long long sum_fx = 0, sum_fy = 0;
        int f_cnt = 0;
        for (int s = 0; s < g_seg_count; ++s) {
            const RaySegment *rs = &g_segs[s];
            if (rs->depth != 2) continue;
            /* Check if ray exits along optical axis (+A) and converges toward axis */
            fp along = fp_dot(rs->dx, rs->dy, ax, ay);
            fp perp_d = fp_dot(rs->dx, rs->dy, px, py);
            fp perp_o = fp_dot(rs->x0 - lcx, rs->y0 - lcy, px, py);
            if (along < (FP_ONE / 2)) continue;
            if (fp_abs(perp_o) < fp_from_int(6) || fp_abs(perp_d) < 512) continue;
            /* Ray must move toward optical axis (perp_o and perp_d opposite signs) */
            if ((perp_o > 0 && perp_d >= 0) || (perp_o < 0 && perp_d <= 0)) continue;
            fp t_axis = fp_div(-perp_o, perp_d);
            if (t_axis > fp_from_int(20) && t_axis < fp_from_int(320)) {
                fp fx = rs->x0 + fp_mul(rs->dx, t_axis);
                fp fy = rs->y0 + fp_mul(rs->dy, t_axis);
                int ix = fp_to_int(fx);
                int iy = fp_to_int(fy);
                if (ix > 0 && ix < STAGE_W && iy > 0 && iy < STAGE_H) {
                    sum_fx += ix;
                    sum_fy += iy;
                    ++f_cnt;
                }
            }
        }
        if (f_cnt >= 2) {
            g_focus_valid = 1;
            g_focus_x = (int)(sum_fx / f_cnt);
            g_focus_y = (int)(sum_fy / f_cnt);
            break;
        }
    }
}

/* --- Element Helpers & 5 Interactive Presets --- */

static int add_elem(int type, int x, int y, int angle, int size,
                    int param, int ior_q16, int disp_q16) {
    if (g_elem_count >= MAX_ELEMS) return -1;
    OpticElem *e = &g_elems[g_elem_count];
    e->type = type;
    e->x = ag_clamp(x, 22, STAGE_W - 22);
    e->y = ag_clamp(y, 22, STAGE_H - 22);
    e->angle = wrap_deg360(angle);
    e->size = size;
    e->param = param;
    e->ior_q16 = ior_q16;
    e->disp_q16 = disp_q16;
    e->hit_count = 0;
    e->hit_col = 0u;
    return g_elem_count++;
}

static void load_preset(int idx) {
    if (idx < 0 || idx >= NUM_PRESETS) idx = PRESET_PRISM;
    g_preset = idx;
    g_elem_count = 0;
    g_sel = SEL_NONE;
    g_prev_target_mask = 0;

    if (idx == PRESET_PRISM) {
        /* 1: Newton's Rainbow Prism (6-wavelength spectral dispersion) */
        g_emit_x = 34;
        g_emit_y = 176;
        g_emit_ang = -20;
        g_fan_mode = 0;
        /* Equilateral flint glass prism: n_red=1.46 .. n_violet=1.71 */
        add_elem(ELEM_PRISM, 192, 134, 0, 62, 0, 103874, 3277);
    } else if (idx == PRESET_LENS) {
        /* 2: Convex Lens Focus (7-ray parallel fan -> glowing focal point) */
        g_emit_x = 30;
        g_emit_y = 155;
        g_emit_ang = 0;
        g_fan_mode = 1;
        /* Thick spherical biconvex crown glass lens: H=54, R=125, n=1.52 */
        add_elem(ELEM_LENS_CONVEX, 176, 155, 0, 54, 125, 99615, 0);
    } else if (idx == PRESET_MAZE) {
        /* 3: Mirror Periscope Maze (5 exact 45-deg bounces around baffles -> emerald target) */
        g_emit_x = 32;
        g_emit_y = 264;
        g_emit_ang = 0;
        g_fan_mode = 0;
        add_elem(ELEM_MIRROR, 126, 264, 135, 28, 0, FP_ONE, 0);
        add_elem(ELEM_MIRROR, 126, 58,  135, 28, 0, FP_ONE, 0);
        add_elem(ELEM_MIRROR, 274, 58,   45, 28, 0, FP_ONE, 0);
        add_elem(ELEM_MIRROR, 274, 248,  45, 28, 0, FP_ONE, 0);
        add_elem(ELEM_MIRROR, 392, 248, 135, 28, 0, FP_ONE, 0);
        add_elem(ELEM_WALL,   200, 162,  90, 76, 0, FP_ONE, 0);
        add_elem(ELEM_WALL,   334, 146,  90, 76, 0, FP_ONE, 0);
        add_elem(ELEM_TARGET, 392, 66,    0, 13, 0, FP_ONE, 0);
    } else if (idx == PRESET_FIBER) {
        /* 4: Total Internal Reflection Optical Fiber Waveguide (5x internal TIR -> target) */
        g_emit_x = 30;
        g_emit_y = 104;
        g_emit_ang = 46;
        g_fan_mode = 0;
        /* High-index glass core: length 292 (hl=146), thickness 30 (ht=15), n=1.60 +- disp */
        add_elem(ELEM_BLOCK,  224, 155, 0, 146, 15, 104858, 1048);
        add_elem(ELEM_TARGET, 412, 118, 0, 14, 0, FP_ONE, 0);
    } else {
        /* 5: Laser Target Puzzle (50/50 Beam Splitter + Mirrors + Baffle + 2 Targets) */
        g_emit_x = 30;
        g_emit_y = 155;
        g_emit_ang = 0;
        g_fan_mode = 0;
        add_elem(ELEM_SPLITTER, 148, 155, 135, 30, 0, FP_ONE, 0); /* 0: 50/50 split */
        add_elem(ELEM_MIRROR,   148, 56,  135, 28, 0, FP_ONE, 0); /* 1: top branch -> Target 1 */
        add_elem(ELEM_TARGET,   392, 56,    0, 13, 0, FP_ONE, 0); /* 2: Target 1 (lit!) */
        add_elem(ELEM_WALL,     318, 155,  90, 56, 0, FP_ONE, 0); /* 3: optical baffle */
        add_elem(ELEM_MIRROR,   244, 155,  57, 28, 0, FP_ONE, 0); /* 4: Rotate to 45 deg! */
        add_elem(ELEM_MIRROR,   244, 264,  45, 28, 0, FP_ONE, 0); /* 5: bottom bounce -> Target 2 */
        add_elem(ELEM_TARGET,   392, 264,   0, 13, 0, FP_ONE, 0); /* 6: Target 2 */
        g_sel = 4; /* Pre-select Mirror B so user can rotate it right into alignment! */
    }
}

/* --- Stage-Clipped Drawing Primitives --- */

static void stage_px(int sx, int sy, unsigned rgb) {
    if ((unsigned)sx < (unsigned)STAGE_W && (unsigned)sy < (unsigned)STAGE_H) {
        ag_fb[(STAGE_Y + sy) * AG_W + (STAGE_X + sx)] = rgb & 0xffffffu;
    }
}

static void stage_px_a(int sx, int sy, unsigned rgb, int a) {
    if ((unsigned)sx < (unsigned)STAGE_W && (unsigned)sy < (unsigned)STAGE_H) {
        unsigned *p = &ag_fb[(STAGE_Y + sy) * AG_W + (STAGE_X + sx)];
        *p = ag_blend(*p, rgb, a);
    }
}

static void stage_px_add(int sx, int sy, int r, int g, int b) {
    if ((unsigned)sx >= (unsigned)STAGE_W || (unsigned)sy >= (unsigned)STAGE_H)
        return;
    unsigned *p = &ag_fb[(STAGE_Y + sy) * AG_W + (STAGE_X + sx)];
    unsigned dst = *p;
    int dr = (int)((dst >> 16) & 255u) + r;
    int dg = (int)((dst >> 8)  & 255u) + g;
    int db = (int)(dst & 255u)         + b;
    if (dr > 255) dr = 255;
    if (dg > 255) dg = 255;
    if (db > 255) db = 255;
    *p = ((unsigned)dr << 16) | ((unsigned)dg << 8) | (unsigned)db;
}

static void stage_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        stage_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void stage_line_dashed(int x0, int y0, int x1, int y1, unsigned rgb, int dash) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int step = 0;
    for (;;) {
        if ((step / dash) % 2 == 0) stage_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        ++step;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void stage_fill_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) { stage_px_a(cx, cy, rgb, a); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)STAGE_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        for (int x = cx - dx; x <= cx + dx; ++x) {
            stage_px_a(x, y, rgb, a);
        }
    }
}

static void stage_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { stage_px(cx, cy, rgb); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        stage_px(cx + x, cy + y, rgb); stage_px(cx + y, cy + x, rgb);
        stage_px(cx - y, cy + x, rgb); stage_px(cx - x, cy + y, rgb);
        stage_px(cx - x, cy - y, rgb); stage_px(cx - y, cy - x, rgb);
        stage_px(cx + y, cy - x, rgb); stage_px(cx + x, cy - y, rgb);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void stage_tri_a(int x0, int y0, int x1, int y1, int x2, int y2,
                        unsigned rgb, int alpha) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int ys = ag_max(y0, 0);
    int ye = ag_min(y2, STAGE_H - 1);
    for (int y = ys; y <= ye; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, 0);
        int xb = ag_min(bx, STAGE_W - 1);
        for (int x = xa; x <= xb; ++x) {
            stage_px_a(x, y, rgb, alpha);
        }
    }
}

/* Additive glowing laser beam with outer halo, mid bloom, and hot core */
static void stage_glow_ray(int x0, int y0, int x1, int y1,
                           unsigned rgb, int intensity) {
    int br = ((int)((rgb >> 16) & 255u) * intensity) >> 8;
    int bg = ((int)((rgb >> 8)  & 255u) * intensity) >> 8;
    int bb = ((int)(rgb & 255u)         * intensity) >> 8;

    /* Core is slightly white-hot for vivid laser appearance */
    int cr = ag_min(255, br + (intensity >> 3));
    int cg = ag_min(255, bg + (intensity >> 3));
    int cb = ag_min(255, bb + (intensity >> 3));

    int mr = (br * 92) >> 8;
    int mg = (bg * 92) >> 8;
    int mb = (bb * 92) >> 8;

    int hr = (br * 36) >> 8;
    int hg = (bg * 36) >> 8;
    int hb = (bb * 36) >> 8;

    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int steep = (-dy > dx);

    for (;;) {
        /* 5-pixel perpendicular glow profile */
        if (steep) {
            stage_px_add(x0 - 2, y0, hr, hg, hb);
            stage_px_add(x0 - 1, y0, mr, mg, mb);
            stage_px_add(x0,     y0, cr, cg, cb);
            stage_px_add(x0 + 1, y0, mr, mg, mb);
            stage_px_add(x0 + 2, y0, hr, hg, hb);
        } else {
            stage_px_add(x0, y0 - 2, hr, hg, hb);
            stage_px_add(x0, y0 - 1, mr, mg, mb);
            stage_px_add(x0, y0,     cr, cg, cb);
            stage_px_add(x0, y0 + 1, mr, mg, mb);
            stage_px_add(x0, y0 + 2, hr, hg, hb);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* --- Optical Element Rendering --- */

static void draw_lens_glass(const OpticElem *e, int outline_only) {
    fp cx = fp_from_int(e->x);
    fp cy = fp_from_int(e->y);
    int h_px = e->size;
    fp h  = fp_from_int(h_px);
    fp r  = fp_from_int(e->param > h_px + 8 ? e->param : h_px * 2 + 12);
    fp ax = fp_cos_deg(e->angle);
    fp ay = fp_sin_deg(e->angle);
    fp px = -ay;
    fp py = ax;

    fp d_chord = fp_sqrt(fp_mul(r, r) - fp_mul(h, h));
    int is_convex = (e->type == ELEM_LENS_CONVEX);
    fp edge_half = fp_from_int(2);
    fp t_center = fp_from_int(6);

    int prev_lx = 0, prev_ly = 0, prev_rx = 0, prev_ry = 0;
    int has_prev = 0;

    int step = outline_only ? 2 : 1;
    for (int v = -h_px; v <= h_px; v += step) {
        fp vf = fp_from_int(v);
        fp root = fp_sqrt(fp_mul(r, r) - fp_mul(vf, vf));
        fp u_half;
        if (is_convex) {
            u_half = (root - d_chord) + edge_half;
        } else {
            u_half = t_center + (r - root);
        }

        fp pvx = cx + fp_mul(px, vf);
        fp pvy = cy + fp_mul(py, vf);
        fp lxf = pvx - fp_mul(ax, u_half);
        fp lyf = pvy - fp_mul(ay, u_half);
        fp rxf = pvx + fp_mul(ax, u_half);
        fp ryf = pvy + fp_mul(ay, u_half);

        int lx = fp_to_int(lxf);
        int ly = fp_to_int(lyf);
        int rx = fp_to_int(rxf);
        int ry = fp_to_int(ryf);

        if (!outline_only) {
            /* Translucent crystal interior chord */
            int dx = ag_abs(rx - lx), sx = lx < rx ? 1 : -1;
            int dy = -ag_abs(ry - ly), sy = ly < ry ? 1 : -1;
            int err = dx + dy;
            int x = lx, y = ly;
            unsigned fill_col = is_convex ? 0x38bdf8u : 0x818cf8u;
            for (;;) {
                stage_px_a(x, y, fill_col, 42);
                if (x == rx && y == ry) break;
                int e2 = err << 1;
                if (e2 >= dy) { err += dy; x += sx; }
                if (e2 <= dx) { err += dx; y += sy; }
            }
        } else {
            unsigned rim = is_convex ? 0x7dd3fcu : 0xa5b4fcu;
            unsigned spec = 0xe0f2feu;
            if (has_prev) {
                stage_line(prev_lx, prev_ly, lx, ly, (v < 0) ? spec : rim);
                stage_line(prev_rx, prev_ry, rx, ry, rim);
            } else {
                stage_line(lx, ly, rx, ry, rim);
            }
            if (v + step > h_px) {
                stage_line(lx, ly, rx, ry, rim);
            }
            prev_lx = lx; prev_ly = ly;
            prev_rx = rx; prev_ry = ry;
            has_prev = 1;
        }
    }
}

static void render_stage_elements_bg(void) {
    /* Pass 1: Translucent glass fills rendered underneath laser beams */
    for (int i = 0; i < g_elem_count; ++i) {
        const OpticElem *e = &g_elems[i];
        if (e->type == ELEM_PRISM) {
            fp vx[3], vy[3];
            prism_vertices(e, vx, vy);
            stage_tri_a(fp_to_int(vx[0]), fp_to_int(vy[0]),
                        fp_to_int(vx[1]), fp_to_int(vy[1]),
                        fp_to_int(vx[2]), fp_to_int(vy[2]),
                        0x38bdf8u, 44);
        } else if (e->type == ELEM_BLOCK) {
            fp vx[4], vy[4];
            block_vertices(e, vx, vy);
            stage_tri_a(fp_to_int(vx[0]), fp_to_int(vy[0]),
                        fp_to_int(vx[1]), fp_to_int(vy[1]),
                        fp_to_int(vx[2]), fp_to_int(vy[2]),
                        0x22d3eeu, 36);
            stage_tri_a(fp_to_int(vx[0]), fp_to_int(vy[0]),
                        fp_to_int(vx[2]), fp_to_int(vy[2]),
                        fp_to_int(vx[3]), fp_to_int(vy[3]),
                        0x22d3eeu, 36);
        } else if (e->type == ELEM_LENS_CONVEX || e->type == ELEM_LENS_CONCAVE) {
            draw_lens_glass(e, 0);
        }
    }
}

static void render_stage_elements_fg(void) {
    /* Pass 2: Crisp optical outlines, mirrors, splitters, baffles, emerald targets */
    for (int i = 0; i < g_elem_count; ++i) {
        const OpticElem *e = &g_elems[i];
        int selected = (i == g_sel);

        if (e->type == ELEM_MIRROR) {
            fp cx = fp_from_int(e->x);
            fp cy = fp_from_int(e->y);
            fp hl = fp_from_int(e->size);
            fp tx = fp_cos_deg(e->angle);
            fp ty = fp_sin_deg(e->angle);
            fp nx = -ty;
            fp ny = tx;
            int x0 = fp_to_int(cx - fp_mul(tx, hl));
            int y0 = fp_to_int(cy - fp_mul(ty, hl));
            int x1 = fp_to_int(cx + fp_mul(tx, hl));
            int y1 = fp_to_int(cy + fp_mul(ty, hl));
            int bx = fp_to_int(nx * 2);
            int by = fp_to_int(ny * 2);
            /* Metallic mirror backing + gleaming silver-cyan reflective plate */
            stage_line(x0 + bx, y0 + by, x1 + bx, y1 + by, 0x334155u);
            stage_line(x0 - bx, y0 - by, x1 - bx, y1 - by, 0x38bdf8u);
            stage_line(x0, y0, x1, y1, 0xf0f9ffu);
            stage_fill_circle_a(x0, y0, 2, 0x94a3b8u, 255);
            stage_fill_circle_a(x1, y1, 2, 0x94a3b8u, 255);
        } else if (e->type == ELEM_SPLITTER) {
            fp cx = fp_from_int(e->x);
            fp cy = fp_from_int(e->y);
            fp hl = fp_from_int(e->size);
            fp tx = fp_cos_deg(e->angle);
            fp ty = fp_sin_deg(e->angle);
            fp nx = -ty;
            fp ny = tx;
            int x0 = fp_to_int(cx - fp_mul(tx, hl));
            int y0 = fp_to_int(cy - fp_mul(ty, hl));
            int x1 = fp_to_int(cx + fp_mul(tx, hl));
            int y1 = fp_to_int(cy + fp_mul(ty, hl));
            int bx = fp_to_int(nx * 2);
            int by = fp_to_int(ny * 2);
            stage_line(x0 + bx, y0 + by, x1 + bx, y1 + by, 0x115e59u);
            stage_line(x0 - bx, y0 - by, x1 - bx, y1 - by, 0x115e59u);
            stage_line_dashed(x0, y0, x1, y1, 0x5eead4u, 3);
            stage_fill_circle_a(x0, y0, 2, 0x2dd4bfu, 255);
            stage_fill_circle_a(x1, y1, 2, 0x2dd4bfu, 255);
        } else if (e->type == ELEM_WALL) {
            fp cx = fp_from_int(e->x);
            fp cy = fp_from_int(e->y);
            fp hl = fp_from_int(e->size);
            fp tx = fp_cos_deg(e->angle);
            fp ty = fp_sin_deg(e->angle);
            fp nx = -ty;
            fp ny = tx;
            int x0 = fp_to_int(cx - fp_mul(tx, hl));
            int y0 = fp_to_int(cy - fp_mul(ty, hl));
            int x1 = fp_to_int(cx + fp_mul(tx, hl));
            int y1 = fp_to_int(cy + fp_mul(ty, hl));
            for (int d = -2; d <= 2; ++d) {
                int ox = fp_to_int(nx * d);
                int oy = fp_to_int(ny * d);
                stage_line(x0 + ox, y0 + oy, x1 + ox, y1 + oy,
                           (d == 0) ? 0x1e293bu : 0x475569u);
            }
            stage_fill_circle_a(x0, y0, 2, 0x64748bu, 255);
            stage_fill_circle_a(x1, y1, 2, 0x64748bu, 255);
        } else if (e->type == ELEM_PRISM) {
            fp vx[3], vy[3];
            prism_vertices(e, vx, vy);
            int x0 = fp_to_int(vx[0]), y0 = fp_to_int(vy[0]);
            int x1 = fp_to_int(vx[1]), y1 = fp_to_int(vy[1]);
            int x2 = fp_to_int(vx[2]), y2 = fp_to_int(vy[2]);
            stage_line(x0, y0, x1, y1, 0x7dd3fcu);
            stage_line(x1, y1, x2, y2, 0x7dd3fcu);
            stage_line(x2, y2, x0, y0, 0xe0f2feu);
        } else if (e->type == ELEM_BLOCK) {
            fp vx[4], vy[4];
            block_vertices(e, vx, vy);
            for (int k = 0; k < 4; ++k) {
                int nk = (k + 1) & 3;
                unsigned col = (k == 0 || k == 2) ? 0x67e8f9u : 0x38bdf8u;
                stage_line(fp_to_int(vx[k]), fp_to_int(vy[k]),
                           fp_to_int(vx[nk]), fp_to_int(vy[nk]), col);
            }
        } else if (e->type == ELEM_LENS_CONVEX || e->type == ELEM_LENS_CONCAVE) {
            draw_lens_glass(e, 1);
        } else if (e->type == ELEM_TARGET) {
            int cx = e->x, cy = e->y, r = e->size;
            if (e->hit_count > 0) {
                /* Glowing Emerald Photodetector! */
                for (int gr = r + 9; gr > r; --gr) {
                    int a = (r + 10 - gr) * 14;
                    stage_fill_circle_a(cx, cy, gr, 0x22c55eu, a);
                }
                stage_fill_circle_a(cx, cy, r, 0x059669u, 220);
                stage_fill_circle_a(cx, cy, r - 4, 0x34d399u, 240);
                stage_fill_circle_a(cx, cy, 4, 0xecfdf5u, 255);
                stage_circle(cx, cy, r, 0x86efacu);
                stage_circle(cx, cy, r + 1, 0x22c55eu);
            } else {
                stage_fill_circle_a(cx, cy, r, 0x0f172au, 230);
                stage_circle(cx, cy, r, 0x64748bu);
                stage_circle(cx, cy, r - 4, 0x334155u);
                stage_line(cx - 5, cy, cx + 5, cy, 0x475569u);
                stage_line(cx, cy - 5, cx, cy + 5, 0x475569u);
            }
        }

        /* Crisp Selection Reticle */
        if (selected) {
            int r = (e->type == ELEM_BLOCK) ? 20 : ag_clamp(e->size / 2 + 10, 14, 28);
            int cx = e->x, cy = e->y;
            unsigned sc = 0xfacc15u;
            stage_line(cx - r, cy - r, cx - r + 6, cy - r, sc);
            stage_line(cx - r, cy - r, cx - r, cy - r + 6, sc);
            stage_line(cx + r, cy - r, cx + r - 6, cy - r, sc);
            stage_line(cx + r, cy - r, cx + r, cy - r + 6, sc);
            stage_line(cx - r, cy + r, cx - r + 6, cy + r, sc);
            stage_line(cx - r, cy + r, cx - r, cy + r - 6, sc);
            stage_line(cx + r, cy + r, cx + r - 6, cy + r, sc);
            stage_line(cx + r, cy + r, cx + r, cy + r - 6, sc);
            stage_fill_circle_a(cx, cy, 2, sc, 255);
        }
    }
}

static void render_laser_emitter(void) {
    fp cx = fp_from_int(g_emit_x);
    fp cy = fp_from_int(g_emit_y);
    fp dx = fp_cos_deg(g_emit_ang);
    fp dy = fp_sin_deg(g_emit_ang);
    fp px = -dy;
    fp py = dx;

    int hw = g_fan_mode ? 40 : 7;
    int back = 10, front = 13;

    /* Emitter housing body */
    for (int v = -hw; v <= hw; ++v) {
        fp vf = fp_from_int(v);
        int x0 = fp_to_int(cx - fp_mul(dx, fp_from_int(back)) + fp_mul(px, vf));
        int y0 = fp_to_int(cy - fp_mul(dy, fp_from_int(back)) + fp_mul(py, vf));
        int x1 = fp_to_int(cx + fp_mul(dx, fp_from_int(front)) + fp_mul(px, vf));
        int y1 = fp_to_int(cy + fp_mul(dy, fp_from_int(front)) + fp_mul(py, vf));
        unsigned col = (ag_abs(v) == hw) ? 0x64748bu :
                       ((ag_abs(v) < 3) ? 0x334155u : 0x1e293bu);
        stage_line(x0, y0, x1, y1, col);
    }

    /* Front aperture emitter ports */
    int num_ports = g_fan_mode ? 7 : 1;
    for (int i = 0; i < num_ports; ++i) {
        int off = g_fan_mode ? ((i - 3) * 12) : 0;
        int lx = fp_to_int(cx + fp_mul(dx, fp_from_int(front)) + fp_mul(px, fp_from_int(off)));
        int ly = fp_to_int(cy + fp_mul(dy, fp_from_int(front)) + fp_mul(py, fp_from_int(off)));
        stage_fill_circle_a(lx, ly, 2, 0x38bdf8u, 220);
        stage_px(lx, ly, 0xffffffu);
    }

    if (g_sel == SEL_EMITTER) {
        stage_circle(g_emit_x, g_emit_y, 16, 0xfacc15u);
    }
}

static void render_normals_overlay(void) {
    if (!g_show_normals) return;
    for (int i = 0; i < g_norm_count; ++i) {
        const HitNormal *hn = &g_normals[i];
        int lx = fp_to_int(hn->nx * 20LL);
        int ly = fp_to_int(hn->ny * 20LL);
        unsigned col = hn->is_tir ? 0xf97316u : 0xfacc15u;
        stage_line_dashed(hn->x - lx, hn->y - ly, hn->x + lx, hn->y + ly, col, 3);
        stage_fill_circle_a(hn->x, hn->y, 2, col, 255);
        /* Arrowhead on +N side */
        int tx = hn->x + lx;
        int ty = hn->y + ly;
        int ax = fp_to_int(hn->nx * 4LL);
        int ay = fp_to_int(hn->ny * 4LL);
        int px = fp_to_int(-hn->ny * 3LL);
        int py = fp_to_int(hn->nx * 3LL);
        stage_line(tx, ty, tx - ax + px, ty - ay + py, col);
        stage_line(tx, ty, tx - ax - px, ty - ay - py, col);
    }
}

static void render_optical_stage(void) {
    /* Darkroom optical breadboard bench */
    ag_rect(STAGE_X, STAGE_Y, STAGE_W, STAGE_H, 0x060a12u);
    for (int y = 22; y < STAGE_H; y += 22) {
        for (int x = 0; x < STAGE_W; ++x) {
            stage_px(x, y, 0x0d1524u);
        }
    }
    for (int x = 22; x < STAGE_W; x += 22) {
        for (int y = 0; y < STAGE_H; ++y) {
            stage_px(x, y, 0x0d1524u);
        }
    }
    for (int y = 22; y < STAGE_H; y += 22) {
        for (int x = 22; x < STAGE_W; x += 22) {
            stage_px(x, y, 0x1e2c46u);
        }
    }

    /* 1. Translucent glass bodies */
    render_stage_elements_bg();

    /* 2. Glowing additive laser & rainbow spectral beams */
    for (int i = 0; i < g_seg_count; ++i) {
        const RaySegment *s = &g_segs[i];
        unsigned col = (s->wl >= 0 && s->wl < NUM_WL) ? g_wl_color[s->wl] : 0xd8f3ffu;
        stage_glow_ray(fp_to_int(s->x0), fp_to_int(s->y0),
                       fp_to_int(s->x1), fp_to_int(s->y1),
                       col, s->intensity);
    }

    /* 3. Glowing focal point reticle when convex lens focuses parallel rays */
    if (g_focus_valid) {
        stage_fill_circle_a(g_focus_x, g_focus_y, 9, 0x38bdf8u, 70);
        stage_fill_circle_a(g_focus_x, g_focus_y, 4, 0xffffffu, 180);
        stage_circle(g_focus_x, g_focus_y, 11, 0x7dd3fcu);
        ag_text(STAGE_X + ag_clamp(g_focus_x - 3, 2, STAGE_W - 10),
                STAGE_Y + ag_clamp(g_focus_y - 21, 2, STAGE_H - 12),
                "F", 0x7dd3fcu);
    }

    /* 4. Crisp optical outlines, mirrors, targets */
    render_stage_elements_fg();

    /* 5. Laser diode emitter housing */
    render_laser_emitter();

    /* 6. Surface normal vector overlay (when 'n' active) */
    render_normals_overlay();

    /* 7. Subtle stage corner overlay tag */
    if (g_preset == PRESET_PUZZLE) {
        int solved = (g_targets_total > 0 && g_targets_hit == g_targets_total);
        const char *hint = solved ? "PUZZLE SOLVED! ALL SENSORS LIT"
                                  : "ROTATE SELECTED MIRROR [ / ] TO HIT BOTH SENSORS";
        ag_panel(STAGE_X + 6, STAGE_Y + 6, ag_slen(hint) * 6 + 10, 14,
                 0x0b1220u, solved ? AG_OK : AG_BORDER2);
        ag_text(STAGE_X + 11, STAGE_Y + 10, hint, solved ? 0x4ade80u : 0xfacc15u);
    }

    ag_frame(STAGE_X - 1, STAGE_Y - 1, STAGE_W + 2, STAGE_H + 2, AG_BORDER2);
}

/* --- BMP Export --- */

static long export_stage_bmp(const char *explicit_path, char *saved_out, int saved_cap) {
    if (explicit_path) {
        long rc = ag_save_bmp_region(explicit_path, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
        if (rc >= 0 && saved_out) ag_scpy(saved_out, explicit_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/vibeoptics.bmp";
    long rc = ag_save_bmp_region(base, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
    if (rc >= 0) {
        if (saved_out) ag_scpy(saved_out, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/vibeoptics-");
            str_append_int(alt, (int)sizeof(alt), n);
            str_append(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
            if (rc >= 0) {
                if (saved_out) ag_scpy(saved_out, alt, saved_cap);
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
    long rc = export_stage_bmp((const char *)0, saved, (int)sizeof(saved));
    char msg[64];
    msg[0] = 0;
    if (rc >= 0) {
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), saved);
        set_toast(msg, 3200u);
    } else {
        str_append(msg, (int)sizeof(msg), "BMP ERR (");
        str_append_int(msg, (int)sizeof(msg), rc);
        str_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, 3200u);
    }
}

/* --- Stage Click Picking & Element Manipulation --- */

static int pick_stage_element(int sx, int sy) {
    int best = SEL_NONE;
    int best_d2 = 999999;

    for (int i = 0; i < g_elem_count; ++i) {
        const OpticElem *e = &g_elems[i];
        int dx = sx - e->x;
        int dy = sy - e->y;
        int d2 = dx * dx + dy * dy;
        int rad = 22;
        if (e->type == ELEM_PRISM) rad = e->size - 8;
        else if (e->type == ELEM_BLOCK) {
            /* Distance to rotated rectangle */
            fp ax = fp_cos_deg(e->angle), ay = fp_sin_deg(e->angle);
            int u = ag_abs(fp_to_int(fp_mul(fp_from_int(dx), ax) + fp_mul(fp_from_int(dy), ay)));
            int v = ag_abs(fp_to_int(fp_mul(fp_from_int(dx), -ay) + fp_mul(fp_from_int(dy), ax)));
            if (u <= e->size + 6 && v <= e->param + 8) {
                int eff = u / 4 + v;
                if (eff * eff < best_d2) { best_d2 = eff * eff; best = i; }
            }
            continue;
        } else if (e->type == ELEM_LENS_CONVEX || e->type == ELEM_LENS_CONCAVE) {
            rad = ag_min(e->size, 36);
        } else if (e->type == ELEM_MIRROR || e->type == ELEM_SPLITTER || e->type == ELEM_WALL) {
            rad = ag_clamp(e->size, 18, 34);
        } else if (e->type == ELEM_TARGET) {
            rad = e->size + 8;
        }
        if (d2 <= rad * rad && d2 < best_d2) {
            best_d2 = d2;
            best = i;
        }
    }

    if (best != SEL_NONE) return best;

    int edx = sx - g_emit_x;
    int edy = sy - g_emit_y;
    if (edx * edx + edy * edy <= 20 * 20) return SEL_EMITTER;

    return SEL_NONE;
}

static void move_selected(int dx, int dy) {
    if (g_sel == SEL_NONE && g_elem_count > 0) {
        g_sel = 0;
    }
    if (g_sel == SEL_EMITTER) {
        g_emit_x = ag_clamp(g_emit_x + dx, 18, STAGE_W - 24);
        g_emit_y = ag_clamp(g_emit_y + dy, 20, STAGE_H - 20);
    } else if (g_sel >= 0 && g_sel < g_elem_count) {
        g_elems[g_sel].x = ag_clamp(g_elems[g_sel].x + dx, 20, STAGE_W - 20);
        g_elems[g_sel].y = ag_clamp(g_elems[g_sel].y + dy, 20, STAGE_H - 20);
    }
}

static void rotate_selected(int delta_deg) {
    if (g_sel == SEL_NONE && g_elem_count > 0) {
        g_sel = 0;
    }
    if (g_sel == SEL_EMITTER) {
        g_emit_ang = ag_clamp(g_emit_ang + delta_deg, -90, 90);
    } else if (g_sel >= 0 && g_sel < g_elem_count) {
        g_elems[g_sel].angle = wrap_deg360(g_elems[g_sel].angle + delta_deg);
    }
}

static void delete_selected(void) {
    if (g_sel < 0 || g_sel >= g_elem_count) return;
    for (int i = g_sel; i < g_elem_count - 1; ++i) {
        g_elems[i] = g_elems[i + 1];
    }
    --g_elem_count;
    if (g_elem_count == 0) g_sel = SEL_NONE;
    else if (g_sel >= g_elem_count) g_sel = g_elem_count - 1;
}

static const char *elem_type_name(int type) {
    switch (type) {
    case ELEM_MIRROR:       return "MIRROR";
    case ELEM_PRISM:        return "PRISM";
    case ELEM_BLOCK:        return "GLASS";
    case ELEM_LENS_CONVEX:  return "CONVEX";
    case ELEM_LENS_CONCAVE: return "CONCAVE";
    case ELEM_SPLITTER:     return "SPLIT";
    case ELEM_TARGET:       return "TARGET";
    default:                return "BAFFLE";
    }
}

/* --- Studio UI Chrome & Immediate-Mode Control Panel --- */

static int render_and_handle_ui(int clicked, int mx, int my, int allow_audio) {
    int need_retrace = 0;
    int do_export = 0;

    /* Handle clicks inside the optical stage */
    if (clicked && ag_hit(mx, my, STAGE_X, STAGE_Y, STAGE_W, STAGE_H)) {
        int sx = mx - STAGE_X;
        int sy = my - STAGE_Y;
        int hit_el = pick_stage_element(sx, sy);
        if (hit_el != SEL_NONE) {
            g_sel = hit_el;
        } else if (g_sel == SEL_EMITTER) {
            g_emit_x = ag_clamp(sx, 18, STAGE_W - 24);
            g_emit_y = ag_clamp(sy, 20, STAGE_H - 20);
            need_retrace = 1;
        } else if (g_sel >= 0 && g_sel < g_elem_count) {
            g_elems[g_sel].x = ag_clamp(sx, 20, STAGE_W - 20);
            g_elems[g_sel].y = ag_clamp(sy, 20, STAGE_H - 20);
            need_retrace = 1;
        }
    }

    ag_clear(AG_BG);

    /* Right Control Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 166 */

    /* Section 1: 5 Interactive Presets */
    ag_text(ix, 32, "PRESETS (1-5)", AG_MUTED);
    int pw = ag_slen(g_preset_short[g_preset]) * 6;
    ag_text(ix + iw - pw, 32, g_preset_short[g_preset], AG_ACCENT);

    if (ag_button(ix,       42, 53, 15, "1:PRSM", g_preset == PRESET_PRISM,  AG_ACCENT,  clicked, mx, my)) { load_preset(PRESET_PRISM);  need_retrace = 1; }
    if (ag_button(ix + 56,  42, 53, 15, "2:LENS", g_preset == PRESET_LENS,   AG_ACCENT,  clicked, mx, my)) { load_preset(PRESET_LENS);   need_retrace = 1; }
    if (ag_button(ix + 112, 42, 54, 15, "3:MAZE", g_preset == PRESET_MAZE,   AG_ACCENT,  clicked, mx, my)) { load_preset(PRESET_MAZE);   need_retrace = 1; }
    if (ag_button(ix,       60, 81, 15, "4:TIR FIBER", g_preset == PRESET_FIBER,  AG_ACCENT2, clicked, mx, my)) { load_preset(PRESET_FIBER);  need_retrace = 1; }
    if (ag_button(ix + 84,  60, 82, 15, "5:PUZZLE",    g_preset == PRESET_PUZZLE, AG_OK,      clicked, mx, my)) { load_preset(PRESET_PUZZLE); need_retrace = 1; }

    ag_rect(ix, 78, iw, 1, AG_BORDER);

    /* Section 2: Laser Emitter Aim, Beam Fan & Normal Vectors */
    ag_text(ix, 82, "LASER & VIEW", AG_MUTED);
    ag_text(ix + iw - 30, 82, g_fan_mode ? "7-FAN" : "1-RAY", AG_ACCENT);

    if (ag_slider(ix, 92, iw, 16, "EMIT", &g_emit_ang, -90, 90, clicked, mx, my)) {
        need_retrace = 1;
    }
    if (ag_button(ix, 111, 88, 15, g_fan_mode ? "7-RAY FAN (F)" : "1-BEAM (F)",
                  g_fan_mode, AG_ACCENT, clicked, mx, my)) {
        g_fan_mode = !g_fan_mode;
        need_retrace = 1;
    }
    if (ag_button(ix + 91, 111, 75, 15, "NORMALS (N)",
                  g_show_normals, AG_WARN, clicked, mx, my)) {
        g_show_normals = !g_show_normals;
    }

    ag_rect(ix, 129, iw, 1, AG_BORDER);

    /* Section 3: Selected Optical Element Controls */
    ag_text(ix, 133, "SELECTED", AG_MUTED);
    char sel_tag[20];
    sel_tag[0] = 0;
    if (g_sel == SEL_EMITTER) {
        ag_scpy(sel_tag, "EMITTER", (int)sizeof(sel_tag));
    } else if (g_sel >= 0 && g_sel < g_elem_count) {
        str_append(sel_tag, (int)sizeof(sel_tag), elem_type_name(g_elems[g_sel].type));
        str_append(sel_tag, (int)sizeof(sel_tag), " #");
        str_append_int(sel_tag, (int)sizeof(sel_tag), g_sel + 1);
    } else {
        ag_scpy(sel_tag, "NONE", (int)sizeof(sel_tag));
    }
    int stw = ag_slen(sel_tag) * 6;
    ag_text(ix + iw - stw, 133, sel_tag, (g_sel != SEL_NONE) ? 0xfacc15u : AG_MUTED);

    int ang_val = 0;
    if (g_sel >= 0 && g_sel < g_elem_count) ang_val = g_elems[g_sel].angle;
    else if (g_sel == SEL_EMITTER) ang_val = wrap_deg360(g_emit_ang);
    if (ag_slider(ix, 143, iw, 16, "ANGLE", &ang_val, 0, 359, clicked, mx, my)) {
        if (g_sel >= 0 && g_sel < g_elem_count) {
            g_elems[g_sel].angle = ang_val;
            need_retrace = 1;
        } else if (g_sel == SEL_EMITTER) {
            g_emit_ang = (ang_val > 180) ? (ang_val - 360) : ang_val;
            g_emit_ang = ag_clamp(g_emit_ang, -90, 90);
            need_retrace = 1;
        }
    }

    if (ag_button(ix,       162, 40, 15, "ROT-", 0, AG_ACCENT, clicked, mx, my)) { rotate_selected(-5); need_retrace = 1; }
    if (ag_button(ix + 43,  162, 40, 15, "ROT+", 0, AG_ACCENT, clicked, mx, my)) { rotate_selected(5);  need_retrace = 1; }
    if (ag_button(ix + 86,  162, 40, 15, "DEL",  0, AG_DANGER, clicked, mx, my)) { delete_selected();   need_retrace = 1; }
    if (ag_button(ix + 129, 162, 37, 15, "RST",  0, AG_WARN,   clicked, mx, my)) { load_preset(g_preset); need_retrace = 1; }

    ag_rect(ix, 180, iw, 1, AG_BORDER);

    /* Section 4: Add Optical Elements */
    ag_text(ix, 184, "ADD OPTICS", AG_MUTED);
    char cnt_tag[12];
    cnt_tag[0] = 0;
    str_append_int(cnt_tag, (int)sizeof(cnt_tag), g_elem_count);
    str_append(cnt_tag, (int)sizeof(cnt_tag), "/24");
    ag_text(ix + iw - ag_slen(cnt_tag) * 6, 184, cnt_tag, AG_MUTED);

    int spawn_x = 220 + ((g_elem_count * 17) % 80) - 40;
    int spawn_y = 155 + ((g_elem_count * 23) % 70) - 35;

    if (ag_button(ix,       194, 53, 15, "+MIRR", 0, AG_ACCENT,  clicked, mx, my)) {
        int id = add_elem(ELEM_MIRROR, spawn_x, spawn_y, 45, 32, 0, FP_ONE, 0);
        if (id >= 0) { g_sel = id; need_retrace = 1; }
    }
    if (ag_button(ix + 56,  194, 53, 15, "+PRSM", 0, AG_ACCENT2, clicked, mx, my)) {
        int id = add_elem(ELEM_PRISM, spawn_x, spawn_y, 0, 50, 0, 103874, 3277);
        if (id >= 0) { g_sel = id; need_retrace = 1; }
    }
    if (ag_button(ix + 112, 194, 54, 15, "+CVX",  0, AG_ACCENT,  clicked, mx, my)) {
        int id = add_elem(ELEM_LENS_CONVEX, spawn_x, spawn_y, 0, 50, 120, 99615, 0);
        if (id >= 0) { g_sel = id; need_retrace = 1; }
    }
    if (ag_button(ix,       212, 53, 15, "+CCV",  0, 0x818cf8u,  clicked, mx, my)) {
        int id = add_elem(ELEM_LENS_CONCAVE, spawn_x, spawn_y, 0, 48, 115, 99615, 0);
        if (id >= 0) { g_sel = id; need_retrace = 1; }
    }
    if (ag_button(ix + 56,  212, 53, 15, "+SPLT", 0, 0x2dd4bfu,  clicked, mx, my)) {
        int id = add_elem(ELEM_SPLITTER, spawn_x, spawn_y, 135, 30, 0, FP_ONE, 0);
        if (id >= 0) { g_sel = id; need_retrace = 1; }
    }
    if (ag_button(ix + 112, 212, 54, 15, "+TRGT", 0, AG_OK,      clicked, mx, my)) {
        int id = add_elem(ELEM_TARGET, spawn_x + 40, spawn_y, 0, 13, 0, FP_ONE, 0);
        if (id >= 0) { g_sel = id; need_retrace = 1; }
    }

    ag_rect(ix, 230, iw, 1, AG_BORDER);

    /* Retrace before drawing live telemetry & optical bench */
    if (need_retrace) {
        trace_scene(allow_audio);
    }

    /* Section 5: Real-Time Optical Telemetry Well */
    ag_panel(ix, 234, iw, 63, AG_WELL, AG_BORDER);
    char l1[36], l2[36], l3[36], l4[36];
    l1[0] = 0; l2[0] = 0; l3[0] = 0; l4[0] = 0;

    str_append(l1, (int)sizeof(l1), "SEGS:");
    str_append_int(l1, (int)sizeof(l1), g_seg_count);
    str_append(l1, (int)sizeof(l1), " HITS:");
    str_append_int(l1, (int)sizeof(l1), g_surface_hits);
    str_append(l1, (int)sizeof(l1), " TIR:");
    str_append_int(l1, (int)sizeof(l1), g_tir_count);
    ag_text_clip(ix + 5, 239, iw - 10, l1, AG_TEXT);

    unsigned l2_col = AG_ACCENT;
    if (g_targets_total > 0) {
        str_append(l2, (int)sizeof(l2), "SENSORS: ");
        str_append_int(l2, (int)sizeof(l2), g_targets_hit);
        str_append(l2, (int)sizeof(l2), "/");
        str_append_int(l2, (int)sizeof(l2), g_targets_total);
        if (g_targets_hit == g_targets_total) {
            str_append(l2, (int)sizeof(l2), " LOCKED!");
            l2_col = 0x4ade80u;
        }
    } else if (g_prism_has_disp) {
        int sep = ag_abs(g_prism_vio_d10 - g_prism_red_d10);
        str_append(l2, (int)sizeof(l2), "RAINBOW d=");
        str_append_int(l2, (int)sizeof(l2), sep / 10);
        str_append(l2, (int)sizeof(l2), ".");
        str_append_int(l2, (int)sizeof(l2), sep % 10);
        str_append(l2, (int)sizeof(l2), " deg");
        l2_col = 0xffe826u;
    } else if (g_focus_valid) {
        str_append(l2, (int)sizeof(l2), "FOCUS X:");
        str_append_int(l2, (int)sizeof(l2), g_focus_x);
        str_append(l2, (int)sizeof(l2), " Y:");
        str_append_int(l2, (int)sizeof(l2), g_focus_y);
        l2_col = 0x7dd3fcu;
    } else {
        str_append(l2, (int)sizeof(l2), "Q16 TRACER MAX:12");
    }
    ag_text_clip(ix + 5, 251, iw - 10, l2, l2_col);

    if (g_prism_has_disp) {
        str_append(l3, (int)sizeof(l3), "R:");
        str_append_int(l3, (int)sizeof(l3), g_prism_red_d10 / 10);
        str_append(l3, (int)sizeof(l3), "d  V:");
        str_append_int(l3, (int)sizeof(l3), g_prism_vio_d10 / 10);
        str_append(l3, (int)sizeof(l3), "d (6-WL)");
    } else if (g_tir_count > 0) {
        str_append(l3, (int)sizeof(l3), "TIR INTERNAL: ");
        str_append_int(l3, (int)sizeof(l3), g_tir_count);
        str_append(l3, (int)sizeof(l3), " (100%)");
    } else if (g_focus_valid) {
        str_append(l3, (int)sizeof(l3), "SPHERICAL REFRACT");
    } else {
        str_append(l3, (int)sizeof(l3), "EMIT ANG: ");
        str_append_int(l3, (int)sizeof(l3), g_emit_ang);
        str_append(l3, (int)sizeof(l3), " deg");
    }
    ag_text_clip(ix + 5, 263, iw - 10, l3, AG_MUTED);

    if (g_sel >= 0 && g_sel < g_elem_count) {
        str_append(l4, (int)sizeof(l4), "POS(");
        str_append_int(l4, (int)sizeof(l4), g_elems[g_sel].x);
        str_append(l4, (int)sizeof(l4), ",");
        str_append_int(l4, (int)sizeof(l4), g_elems[g_sel].y);
        str_append(l4, (int)sizeof(l4), ") A:");
        str_append_int(l4, (int)sizeof(l4), g_elems[g_sel].angle);
    } else if (g_sel == SEL_EMITTER) {
        str_append(l4, (int)sizeof(l4), "EMIT(");
        str_append_int(l4, (int)sizeof(l4), g_emit_x);
        str_append(l4, (int)sizeof(l4), ",");
        str_append_int(l4, (int)sizeof(l4), g_emit_y);
        str_append(l4, (int)sizeof(l4), ")");
    } else {
        ag_scpy(l4, "CLICK ELEMENT TO EDIT", (int)sizeof(l4));
    }
    ag_text_clip(ix + 5, 275, iw - 10, l4, AG_TEXT);
    ag_text_clip(ix + 5, 286, iw - 10, "WASD:MOV []:ROT TAB:NX", AG_MUTED);

    /* Export BMP Button */
    if (ag_button(ix, 301, iw, 17, "EXPORT BMP (S)", 0, AG_OK, clicked, mx, my)) {
        do_export = 1;
    }

    /* 6-Wavelength Chromatic Spectrum Legend */
    for (int w = 0; w < NUM_WL; ++w) {
        int swx = ix + w * 14;
        ag_rect(swx, 323, 12, 8, g_wl_color[w]);
        ag_frame(swx, 323, 12, 8, AG_BORDER);
    }
    ag_text(ix + 88, 324, "n 1.46-1.71", AG_MUTED);

    /* Render Optical Stage */
    render_optical_stage();

    if (do_export) {
        trigger_interactive_export();
    }

    /* Top Bar & Status Bar */
    long now_ms = vibe_clock_ms();
    int show_toast = (g_toast[0] != 0 && now_ms >= 0 && (unsigned)now_ms < g_toast_until);

    char pill[40];
    pill[0] = 0;
    if (show_toast) {
        ag_scpy(pill, g_toast, (int)sizeof(pill));
    } else {
        str_append(pill, (int)sizeof(pill), g_preset_short[g_preset]);
        str_append(pill, (int)sizeof(pill), g_fan_mode ? " 7-FAN" : " 1-RAY");
        if (g_targets_total > 0) {
            str_append(pill, (int)sizeof(pill), " ");
            str_append_int(pill, (int)sizeof(pill), g_targets_hit);
            str_append(pill, (int)sizeof(pill), "/");
            str_append_int(pill, (int)sizeof(pill), g_targets_total);
        }
    }
    ag_topbar("VIBEOPTICS", "2D Ray Optics & Prism Lab", pill);

    const char *left_stat = show_toast
        ? g_toast
        : "1-5:Preset Click/WASD:Move []:Rot F:Fan N:Norm S:BMP Q:Quit";
    ag_statusbar(left_stat, g_preset_name[g_preset]);

    return need_retrace;
}

/* --- Buffer Allocation, CLI Help & Automated Self-Test --- */

static int alloc_buffers(int open_canvas) {
    if (open_canvas) {
        return ag_init();
    }
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc((unsigned)(AG_W * AG_H) * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "VibeOptics - 2D Geometric Ray Optics, Prism Dispersion & Lens Sandbox (640x360)\n"
        "Usage: vibeoptics [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Verify exact 45-deg mirror reflection, 6-wavelength prism\n"
        "               chromatic dispersion (red != violet), lens focal convergence,\n"
        "               TIR waveguide bounces, export /home/user/vibeoptics-test.bmp,\n"
        "               and exit 0 on success\n"
        "\n"
        "Interactive Controls:\n"
        "  1-5          Switch Preset (Newton Prism, Convex Focus, Periscope Maze,\n"
        "               TIR Optical Fiber, Laser Target Puzzle)\n"
        "  Click stage  Select optical element (or move selected element to click)\n"
        "  WASD/Arrows  Move selected optical element\n"
        "  [ / ]        Rotate selected optical element (-3 / +3 deg)\n"
        "  - / =        Adjust laser emitter angle (-3 / +3 deg)\n"
        "  f            Toggle Single Beam vs 7-Ray Parallel Fan\n"
        "  n            Toggle Surface Normal Vector overlay\n"
        "  Tab          Cycle selected element\n"
        "  x / Bksp     Delete selected element\n"
        "  r            Reset active preset\n"
        "  s / Shift+S  Export 24-bit BMP (/home/user/vibeoptics.bmp)\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_buffers(0) < 0) {
        vibe_print("vibeoptics: FAIL alloc\n");
        return 1;
    }
    g_audio_ok = 0;

    /* 1. Verify Exact 45-deg Mirror Reflection Angle (both 45 deg and 135 deg) */
    g_elem_count = 0;
    g_emit_x = 40;
    g_emit_y = 160;
    g_emit_ang = 0;
    g_fan_mode = 0;
    g_show_normals = 0;
    add_elem(ELEM_MIRROR, 180, 160, 45, 36, 0, FP_ONE, 0);
    add_elem(ELEM_TARGET, 180, 260, 0, 12, 0, FP_ONE, 0);
    trace_scene(0);

    if (g_seg_count < 2 || g_targets_hit != 1) {
        vibe_print("vibeoptics: FAIL 45-deg mirror target\n");
        return 1;
    }
    {
        /* Reflected ray (segment 1, depth 1) must travel straight down (+90.0 deg) */
        const RaySegment *refl = &g_segs[1];
        int deg10 = fp_atan2_deg10(refl->dy, refl->dx);
        if (refl->depth != 1 || fp_abs(refl->dx) > 128 || refl->dy < FP_ONE - 128 ||
            ag_abs(deg10 - 900) > 2) {
            vibe_print("vibeoptics: FAIL 45-deg reflection angle\n");
            return 1;
        }
    }

    /* Also verify 135-deg mirror reflects +X straight UP (-90.0 deg) */
    g_elems[0].angle = 135;
    g_elems[1].y = 60;
    trace_scene(0);
    if (g_seg_count < 2 || g_targets_hit != 1) {
        vibe_print("vibeoptics: FAIL 135-deg mirror target\n");
        return 1;
    }
    {
        const RaySegment *refl = &g_segs[1];
        int deg10 = fp_atan2_deg10(refl->dy, refl->dx);
        if (ag_abs(deg10 + 900) > 2) {
            vibe_print("vibeoptics: FAIL 135-deg reflection angle\n");
            return 1;
        }
    }

    /* 2. Verify Newton's Prism 6-Wavelength Chromatic Dispersion (red != violet) */
    load_preset(PRESET_PRISM);
    trace_scene(0);

    int wl_seen[NUM_WL];
    int wl_ang[NUM_WL];
    for (int w = 0; w < NUM_WL; ++w) { wl_seen[w] = 0; wl_ang[w] = 0; }

    for (int i = 0; i < g_seg_count; ++i) {
        const RaySegment *s = &g_segs[i];
        if (s->depth >= 2 && s->wl >= 0 && s->wl < NUM_WL && !wl_seen[s->wl]) {
            wl_seen[s->wl] = 1;
            wl_ang[s->wl] = fp_atan2_deg10(s->dy, s->dx);
        }
    }
    for (int w = 0; w < NUM_WL; ++w) {
        if (!wl_seen[w]) {
            vibe_print("vibeoptics: FAIL prism missing wavelength\n");
            return 1;
        }
    }
    /* Strict monotonic rainbow spread Red < Orange < Yellow < Green < Cyan < Violet */
    for (int w = 0; w < NUM_WL - 1; ++w) {
        if (wl_ang[w] >= wl_ang[w + 1]) {
            vibe_print("vibeoptics: FAIL prism dispersion order\n");
            return 1;
        }
    }
    if (wl_ang[0] == wl_ang[NUM_WL - 1] || (wl_ang[NUM_WL - 1] - wl_ang[0]) < 150) {
        vibe_print("vibeoptics: FAIL prism red vs violet separation\n");
        return 1;
    }

    /* 3. Verify Convex Lens Focal Convergence (7-ray parallel fan) */
    load_preset(PRESET_LENS);
    trace_scene(0);

    int lens_cx = g_elems[0].x;
    int lens_cy = g_elems[0].y;
    int min_fx = 9999, max_fx = -9999;
    int conv_rays = 0;
    for (int i = 0; i < g_seg_count; ++i) {
        const RaySegment *s = &g_segs[i];
        if (s->depth != 2) continue;
        int y0_rel = fp_to_int(s->y0) - lens_cy;
        if (ag_abs(y0_rel) < 6) continue;
        /* Outer ray must converge toward axis y = lens_cy */
        if ((y0_rel > 0 && s->dy >= 0) || (y0_rel < 0 && s->dy <= 0)) {
            vibe_print("vibeoptics: FAIL convex lens divergence\n");
            return 1;
        }
        fp t_axis = fp_div(fp_from_int(lens_cy) - s->y0, s->dy);
        int fx = fp_to_int(s->x0 + fp_mul(s->dx, t_axis));
        if (fx < min_fx) min_fx = fx;
        if (fx > max_fx) max_fx = fx;
        ++conv_rays;
    }
    if (conv_rays < 6 || min_fx < lens_cx + 75 || max_fx > lens_cx + 165 ||
        (max_fx - min_fx) > 25 || !g_focus_valid) {
        vibe_print("vibeoptics: FAIL convex lens focal convergence\n");
        return 1;
    }

    /* 4. Verify Concave Lens Divergence */
    g_elem_count = 0;
    g_emit_x = 30;
    g_emit_y = 155;
    g_emit_ang = 0;
    g_fan_mode = 1;
    add_elem(ELEM_LENS_CONCAVE, 176, 155, 0, 50, 120, 99615, 0);
    trace_scene(0);
    int div_rays = 0;
    for (int i = 0; i < g_seg_count; ++i) {
        const RaySegment *s = &g_segs[i];
        if (s->depth != 2) continue;
        int y0_rel = fp_to_int(s->y0) - 155;
        if (ag_abs(y0_rel) < 6) continue;
        if ((y0_rel > 0 && s->dy > 512) || (y0_rel < 0 && s->dy < -512)) {
            ++div_rays;
        }
    }
    if (div_rays < 6) {
        vibe_print("vibeoptics: FAIL concave lens divergence\n");
        return 1;
    }

    /* 5. Verify Periscope Maze, TIR Fiber, and Beam Splitter Target Puzzle */
    load_preset(PRESET_MAZE);
    trace_scene(0);
    if (g_targets_hit != 1) {
        vibe_print("vibeoptics: FAIL periscope maze\n");
        return 1;
    }

    load_preset(PRESET_FIBER);
    trace_scene(0);
    if (g_tir_count < 4 || g_targets_hit != 1) {
        vibe_print("vibeoptics: FAIL TIR optical fiber\n");
        return 1;
    }

    load_preset(PRESET_PUZZLE);
    trace_scene(0);
    if (g_targets_total != 2 || g_targets_hit != 1) {
        vibe_print("vibeoptics: FAIL puzzle initial state\n");
        return 1;
    }
    g_elems[4].angle = 45;
    trace_scene(0);
    if (g_targets_hit != 2) {
        vibe_print("vibeoptics: FAIL puzzle solved state\n");
        return 1;
    }

    /* 6. Render iconic Newton's Rainbow Prism offscreen & export BMP */
    load_preset(PRESET_PRISM);
    g_show_normals = 0;
    trace_scene(0);
    render_and_handle_ui(0, 0, 0, 0);

    int bright_px = 0, dark_px = 0, colorful_px = 0;
    for (int y = 0; y < STAGE_H; y += 2) {
        for (int x = 0; x < STAGE_W; x += 2) {
            unsigned px = ag_getpx(STAGE_X + x, STAGE_Y + y);
            int r = (int)((px >> 16) & 255u);
            int g = (int)((px >> 8)  & 255u);
            int b = (int)(px & 255u);
            int lum = r + g + b;
            int sat = ag_max(r, ag_max(g, b)) - ag_min(r, ag_min(g, b));
            if (lum >= 260) ++bright_px;
            else if (lum <= 50) ++dark_px;
            if (sat >= 90) ++colorful_px;
        }
    }
    if (bright_px < 120 || dark_px < 2000 || colorful_px < 100) {
        vibe_print("vibeoptics: FAIL rendered contrast\n");
        return 1;
    }

    const char *out_path = "/home/user/vibeoptics-test.bmp";
    long rc = export_stage_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibeoptics: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibeoptics: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibeoptics: OK\n");
    return 0;
}

/* --- Main Interactive Event Loop --- */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibeoptics: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_buffers(1) < 0) {
        vibe_print("vibeoptics: unable to open 640x360 canvas\n");
        return 1;
    }

    load_preset(PRESET_PRISM);
    trace_scene(0);

    int running = 1;
    int dirty = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;
        int do_key_export = 0;
        int need_retrace = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k >= '1' && k <= '5') {
                load_preset((int)(k - '1'));
                need_retrace = 1;
                dirty = 1;
            } else if (k == 'f' || k == 'F') {
                g_fan_mode = !g_fan_mode;
                need_retrace = 1;
                dirty = 1;
            } else if (k == 'n' || k == 'N') {
                g_show_normals = !g_show_normals;
                dirty = 1;
            } else if (k == '[') {
                rotate_selected(-3);
                need_retrace = 1;
                dirty = 1;
            } else if (k == ']') {
                rotate_selected(3);
                need_retrace = 1;
                dirty = 1;
            } else if (k == '-' || k == '_') {
                g_emit_ang = ag_clamp(g_emit_ang - 3, -90, 90);
                need_retrace = 1;
                dirty = 1;
            } else if (k == '=' || k == '+') {
                g_emit_ang = ag_clamp(g_emit_ang + 3, -90, 90);
                need_retrace = 1;
                dirty = 1;
            } else if (k == 'w' || k == 'W' || k == VKEY_UP) {
                move_selected(0, -6);
                need_retrace = 1;
                dirty = 1;
            } else if (k == 'a' || k == 'A' || k == VKEY_LEFT) {
                move_selected(-6, 0);
                need_retrace = 1;
                dirty = 1;
            } else if (k == 'd' || k == 'D' || k == VKEY_RIGHT) {
                move_selected(6, 0);
                need_retrace = 1;
                dirty = 1;
            } else if (k == VKEY_DOWN) {
                move_selected(0, 6);
                need_retrace = 1;
                dirty = 1;
            } else if (k == 's') {
                if (g_sel != SEL_NONE) {
                    move_selected(0, 6);
                    need_retrace = 1;
                } else {
                    do_key_export = 1;
                }
                dirty = 1;
            } else if (k == 'S' || k == 19 || k == 'e' || k == 'E') {
                do_key_export = 1;
                dirty = 1;
            } else if (k == '\t') {
                if (g_sel == SEL_NONE) {
                    g_sel = (g_elem_count > 0) ? 0 : SEL_EMITTER;
                } else if (g_sel >= 0 && g_sel < g_elem_count - 1) {
                    ++g_sel;
                } else if (g_sel >= 0) {
                    g_sel = SEL_EMITTER;
                } else {
                    g_sel = SEL_NONE;
                }
                dirty = 1;
            } else if (k == 'x' || k == 'X' || k == 8 || k == 127) {
                delete_selected();
                need_retrace = 1;
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                load_preset(g_preset);
                need_retrace = 1;
                dirty = 1;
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

        /* Expire toast notification cleanly */
        long now = vibe_clock_ms();
        if (g_toast[0] != 0 && now >= 0 && (unsigned)now >= g_toast_until) {
            g_toast[0] = 0;
            dirty = 1;
        }

        if (need_retrace) {
            trace_scene(1);
        }

        if (dirty) {
            render_and_handle_ui(clicked, mx, my, 1);
            if (do_key_export) {
                trigger_interactive_export();
                render_and_handle_ui(0, 0, 0, 0);
            }
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(20u);
    }

    return 0;
}
