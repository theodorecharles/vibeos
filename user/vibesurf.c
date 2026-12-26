/* VibeSurf - Real-Time 3D Mathematical Surface Plotter Studio (640x360)
 * Painter-Sorted Elevation-Shaded Quads, Wireframe Mesh, Marching-Squares
 * Contour Slices, 4 Scientific Colormaps, Interactive Orbit, BMP & OBJ Export.
 * Native x86-64 ELF64 for VibeOS; freestanding C99, pure integer math, zero libc. */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * 1. Layout Geometry, Grid & Constants
 * ========================================================================= */

#define SIDEBAR_W 172
#define VP_X      177
#define VP_Y      29
#define VP_W      458
#define VP_H      308
#define VP_CX     (VP_W / 2)
#define VP_CY     (VP_H / 2)

#define GRID_N    24
#define GRID_V    (GRID_N + 1)
#define MAX_VERTS (GRID_V * GRID_V)
#define MAX_QUADS (GRID_N * GRID_N)

#define FP_SHIFT  10
#define FP_ONE    1024
#define CAM_DIST  4200
#define FOCAL_PX  392
#define Z_FLOOR   (-1080)

#define CONTOUR_LEVELS 11

/* Viewport palette accents */
#define VP_BG_TOP  0x070c16u
#define VP_BG_BOT  0x0e1729u
#define VP_GRID_FL 0x152036u
#define VP_BOX_BK  0x22324eu
#define VP_AXIS_X  0xf87171u
#define VP_AXIS_Y  0x4ade80u
#define VP_AXIS_Z  0x38bdf8u

enum {
    SURF_SINC = 0,
    SURF_SADDLE = 1,
    SURF_EGGCRATE = 2,
    SURF_GAUSSIAN = 3,
    SURF_MONKEY = 4,
    SURF_VORTEX = 5,
    SURF_COUNT = 6
};

enum {
    MODE_SHADED_GRID = 0,
    MODE_SOLID = 1,
    MODE_WIREFRAME = 2,
    MODE_CONTOUR = 3,
    MODE_COUNT = 4
};

enum {
    CMAP_VIRIDIS = 0,
    CMAP_PLASMA = 1,
    CMAP_OCEAN = 2,
    CMAP_THERMAL = 3,
    CMAP_COUNT = 4
};

typedef struct {
    int wx, wy, wz; /* World coords (FP_ONE = 1024) */
    int vx, vy, vz; /* View space coords (vx right, vy up, vz depth > 0) */
    int sx, sy;     /* Projected screen coords */
    int fx, fy;     /* Floor-plane projected coords for contour projection */
} SurfVert;

typedef struct {
    unsigned short gx;
    unsigned short gy;
    int depth;      /* Sum of 4 corner vz values for back-to-front painter sort */
} QuadItem;

/* =========================================================================
 * 2. Static State & Mesh Storage
 * ========================================================================= */

static SurfVert verts[MAX_VERTS];
static QuadItem quads[MAX_QUADS];

static int cur_surf = SURF_SINC;
static int cur_mode = MODE_SHADED_GRID;
static int cur_cmap = CMAP_VIRIDIS;

static int cam_yaw256 = 38 * 256;   /* 0..360 deg * 256 */
static int cam_pitch = 30;          /* -45..85 deg */
static int param_freq = 100;        /* 40..250 (100 = 1.00x) */
static int param_amp = 100;         /* 20..200 (100 = 1.00x) */
static int auto_orbit = 1;
static int anim_paused = 0;
static int anim_phase10 = 0;        /* rad1024 * 10, wraps seamlessly at 4*2*pi */

/* Per-frame telemetry */
static int stat_zmin = -1024;
static int stat_zmax = 1024;
static int stat_contours = 0;
static int stat_fps = 60;
static int fps_frames = 0;
static long fps_window_ms = 0;

static char toast_msg[64];
static unsigned toast_until = 0;

static const char *const surf_btn_names[SURF_COUNT] = {
    "1 SINC", "2 SADDLE", "3 EGGCRT", "4 GAUSS", "5 MONKEY", "6 VORTEX"
};

static const char *const surf_full_names[SURF_COUNT] = {
    "1. SINC RIPPLE",
    "2. HYPERBOLIC SADDLE",
    "3. EGGCRATE PEAKS",
    "4. GAUSSIAN BELL & WELLS",
    "5. MONKEY SADDLE",
    "6. SPIRAL VORTEX"
};

static const char *const surf_formulas[SURF_COUNT] = {
    "z = sin(kr)/kr + ripple(r,t)",
    "z = (x^2 - y^2) rot(t)",
    "z = sin(kx + t) * cos(ky)",
    "z = bell(r) - well1 - well2",
    "z = (x^3 - 3xy^2) rot(t)",
    "z = sin(kr - theta + t)"
};

static const char *const mode_names[MODE_COUNT] = {
    "SHAD+GRD", "SOLID", "WIREFRM", "CONTOUR"
};

static const char *const mode_full_names[MODE_COUNT] = {
    "SHADED+GRID", "SOLID CMAP", "WIREFRAME", "CONTOURS"
};

static const char *const cmap_names[CMAP_COUNT] = {
    "VIRIDIS", "PLASMA", "OCEAN", "THERMAL"
};

static const int surf_def_yaw[SURF_COUNT] = { 38, 32, 42, 35, 28, 45 };
static const int surf_def_pitch[SURF_COUNT] = { 30, 26, 32, 30, 28, 34 };

/* =========================================================================
 * 3. Pure Integer Fixed-Point Math Engine
 * ========================================================================= */

/* Exact quarter-wave sin(0..90 deg) * 4096 */
static const unsigned short sin_q4096[91] = {
       0,   71,  143,  214,  286,  357,  428,  499,  570,  641,
     711,  782,  852,  921,  991, 1060, 1129, 1198, 1266, 1334,
    1401, 1468, 1534, 1600, 1666, 1731, 1796, 1860, 1923, 1986,
    2048, 2110, 2171, 2231, 2290, 2349, 2408, 2465, 2522, 2578,
    2633, 2687, 2741, 2793, 2845, 2896, 2946, 2996, 3044, 3091,
    3138, 3183, 3228, 3271, 3314, 3355, 3396, 3435, 3474, 3511,
    3547, 3582, 3617, 3650, 3681, 3712, 3742, 3770, 3798, 3824,
    3849, 3873, 3896, 3917, 3937, 3956, 3974, 3991, 4006, 4021,
    4034, 4046, 4056, 4065, 4074, 4080, 4086, 4090, 4094, 4095,
    4096
};

/* Exact atan(k / 64) * 1024 for k = 0..64 */
static const unsigned short atan_q1024[65] = {
       0,   16,   32,   48,   64,   80,   96,  112,  127,  143,
     159,  174,  190,  205,  221,  236,  251,  266,  281,  296,
     310,  325,  339,  353,  367,  381,  395,  409,  422,  436,
     449,  462,  475,  487,  500,  512,  525,  537,  549,  560,
     572,  583,  595,  606,  617,  628,  638,  649,  659,  669,
     679,  689,  699,  708,  718,  727,  736,  745,  754,  763,
     771,  780,  788,  796,  804
};

/* Exact 2^(-k / 32) * 1024 for k = 0..32 */
static const unsigned short pow2_neg1024[33] = {
    1024, 1002,  981,  960,  939,  919,  899,  880,  861,  843,
     825,  807,  790,  773,  756,  740,  724,  709,  693,  679,
     664,  650,  636,  622,  609,  596,  583,  571,  558,  546,
     535,  523,  512
};

static int sin4096_deg256(int deg256) {
    int a = deg256 % (360 * 256);
    if (a < 0) a += 360 * 256;
    int neg = 0;
    if (a >= 180 * 256) {
        neg = 1;
        a -= 180 * 256;
    }
    if (a > 90 * 256) a = 180 * 256 - a;
    int deg = a >> 8;
    int frac = a & 255;
    int v;
    if (deg >= 90) {
        v = 4096;
    } else {
        int s0 = (int)sin_q4096[deg];
        int s1 = (int)sin_q4096[deg + 1];
        v = s0 + (((s1 - s0) * frac) >> 8);
    }
    return neg ? -v : v;
}

static inline int cos4096_deg256(int deg256) {
    return sin4096_deg256(deg256 + 90 * 256);
}

static inline int rad1024_to_deg256(int rad1024) {
    /* 1 rad = 180/pi deg -> 14.32394488 * 65536 = 938734 */
    return (int)(((long long)rad1024 * 938734LL) >> 16);
}

static inline int sin4096_rad(int rad1024) {
    return sin4096_deg256(rad1024_to_deg256(rad1024));
}

static inline int cos4096_rad(int rad1024) {
    return cos4096_deg256(rad1024_to_deg256(rad1024));
}

static unsigned long long isqrt64(unsigned long long n) {
    if (n == 0ULL) return 0ULL;
    unsigned long long res = 0ULL;
    unsigned long long bit = 1ULL << 62;
    while (bit > n) bit >>= 2;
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

static int atan_octant1024(int num, int den) {
    if (den <= 0) return 0;
    int u = (int)(((long long)num * 16384LL) / den);
    int idx = u >> 8;
    int frac = u & 255;
    if (idx >= 64) return (int)atan_q1024[64];
    int a0 = (int)atan_q1024[idx];
    int a1 = (int)atan_q1024[idx + 1];
    return a0 + (((a1 - a0) * frac) >> 8);
}

static int atan2_rad1024(int y, int x) {
    if (x == 0 && y == 0) return 0;
    int ax = ag_abs(x);
    int ay = ag_abs(y);
    int a;
    if (ay <= ax) {
        a = atan_octant1024(ay, ax);
    } else {
        a = 1608 - atan_octant1024(ax, ay);
    }
    if (x < 0) a = 3217 - a;
    if (y < 0) a = -a;
    return a;
}

/* Compute exp(-x / 1024) * 1024 for x >= 0 using base-2 reduction */
static int exp_neg1024(int x1024) {
    if (x1024 <= 0) return 1024;
    /* 1 / ln(2) * 2^20 = 1512775 */
    long long k = ((long long)x1024 * 1512775LL) >> 20;
    if (k >= 11LL * 1024LL) return 0;
    int ip = (int)(k >> 10);
    int fp = (int)(k & 1023);
    int idx = fp >> 5;
    int rem = fp & 31;
    int p0 = (int)pow2_neg1024[idx];
    int p1 = (int)pow2_neg1024[idx + 1];
    int v = p0 + (((p1 - p0) * rem) >> 5);
    return v >> ip;
}

/* =========================================================================
 * 4. String & Fixed-Point Formatting Helpers (Zero Libc)
 * ========================================================================= */

static void str_append(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 1) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len < cap - 1) {
        dst[len++] = src[i++];
    }
    dst[len] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_append(dst, cap, tmp);
}

/* Format fixed-point (FP_ONE=1024) as signed decimal with 2 digits, e.g. +1.05 */
static void fmt_fp2(char *out, int cap, int v1024) {
    if (cap < 8) return;
    int k = 0;
    int av = v1024;
    if (av < 0) {
        out[k++] = '-';
        av = -av;
    } else {
        out[k++] = '+';
    }
    int hundredths = (int)(((long long)av * 100LL + 512LL) >> 10);
    int whole = hundredths / 100;
    int frac = hundredths % 100;
    char wbuf[16];
    ag_int_str(wbuf, whole);
    for (int i = 0; wbuf[i] && k < cap - 4; ++i) out[k++] = wbuf[i];
    out[k++] = '.';
    out[k++] = (char)('0' + (frac / 10));
    out[k++] = (char)('0' + (frac % 10));
    out[k] = 0;
}

static void set_toast(const char *msg, unsigned dur_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    toast_until = (unsigned)now + dur_ms;
}

/* =========================================================================
 * 5. Four Authentic Scientific Colormaps (9-Stop Perceptual Palettes)
 * ========================================================================= */

static const unsigned cmap_stops[CMAP_COUNT][9] = {
    /* Viridis */
    {
        0x440154u, 0x482878u, 0x3e4989u, 0x31688eu, 0x26828eu,
        0x1f9e89u, 0x35b779u, 0x6ece58u, 0xfde725u
    },
    /* Plasma */
    {
        0x0d0887u, 0x46039fu, 0x7201a8u, 0x9c179eu, 0xbd3786u,
        0xd8576bu, 0xed7953u, 0xfb9f3au, 0xf0f921u
    },
    /* Ocean */
    {
        0x040b24u, 0x082052u, 0x0d3c80u, 0x145ea8u, 0x1c85c4u,
        0x29add4u, 0x4fd1dcu, 0x9beae8u, 0xe8fcffu
    },
    /* Thermal */
    {
        0x0b0418u, 0x380946u, 0x781152u, 0xb5213eu, 0xe0431du,
        0xf57611u, 0xfcaa1au, 0xfce05bu, 0xfffde0u
    }
};

static unsigned cmap_sample(int cmap_id, int t255) {
    int id = cmap_id;
    if (id < 0 || id >= CMAP_COUNT) id = 0;
    t255 = ag_clamp(t255, 0, 255);
    if (t255 == 255) return cmap_stops[id][8];
    int pos = (t255 * 2048) / 255;
    int seg = pos >> 8;
    int frac = pos & 255;
    if (seg >= 8) return cmap_stops[id][8];
    return ag_blend(cmap_stops[id][seg], cmap_stops[id][seg + 1], frac);
}

static unsigned shade_rgb(unsigned base, int lit256, int spec_add) {
    int r = ((((int)(base >> 16) & 255) * lit256) >> 8) + spec_add;
    int g = ((((int)(base >> 8) & 255) * lit256) >> 8) + spec_add;
    int b = ((((int)base & 255) * lit256) >> 8) + spec_add;
    return ag_rgb(r, g, b);
}

/* =========================================================================
 * 6. Six Classic Animated Mathematical Surfaces z = f(x, y, t)
 * ========================================================================= */

static int eval_surface_z(int surf, int u, int v, int phase, int freq, int amp) {
    int z = 0;

    switch (surf) {
    case SURF_SINC: {
        /* Animated Sinc Ripple: sin(kr)/(kr) + smooth traveling radial ripple */
        unsigned long long r2 = (unsigned long long)((long long)u * u + (long long)v * v);
        int r = (int)isqrt64(r2);
        int rs = (int)(((long long)r * 10LL * freq) / 100LL);
        int sinc_v = (rs < 16)
            ? 1024
            : (int)(((long long)sin4096_rad(rs) * 256LL) / rs);
        int re = (int)isqrt64((unsigned long long)((long long)rs * rs + 380LL * 380LL));
        int wave_v = (int)(((long long)cos4096_rad(re - phase) * 360LL) / (re + 1280));
        z = (sinc_v * 68 + wave_v * 58) / 100;
        break;
    }
    case SURF_SADDLE: {
        /* Hyperbolic Saddle (x^2 - y^2) with bounded smooth complex twist */
        int u2 = (int)(((long long)u * u) >> 10);
        int v2 = (int)(((long long)v * v) >> 10);
        int uv2 = (int)(((long long)u * v) >> 9);
        int a = phase >> 1;
        int ca = cos4096_rad(a);
        int sa = sin4096_rad(a);
        /* Gentle harmonic blend keeps square-corner height well-framed at all phases */
        int s = (int)(((long long)(u2 - v2) * (3200 + (ca >> 2)) +
                       (long long)uv2 * (sa >> 1)) >> 12);
        int k = 50 + (freq >> 1);
        z = (int)(((long long)s * k) / 100LL);
        break;
    }
    case SURF_EGGCRATE: {
        /* Eggcrate Peaks: sin(kx + t) * cos(ky - t/3) */
        int kx = (int)(((long long)u * 480LL * freq) / 10000LL);
        int ky = (int)(((long long)v * 480LL * freq) / 10000LL);
        int sx = sin4096_rad(kx + ((phase * 3) >> 2));
        int cy = cos4096_rad(ky - (phase >> 2));
        z = (int)(((long long)sx * cy) >> 14);
        break;
    }
    case SURF_GAUSSIAN: {
        /* Gaussian Bell at origin + Twin Orbiting Gaussian Wells */
        int sharp = (int)(((long long)freq * 1024LL) / 100LL);
        int r2 = (int)(((long long)u * u + (long long)v * v) >> 10);
        int g0_arg = (int)(((long long)r2 * 4000LL * sharp) >> 20);
        int bell = (exp_neg1024(g0_arg) * 1240) >> 10;

        int ang = phase >> 1;
        int cx = (cos4096_rad(ang) * 580) >> 12;
        int cy = (sin4096_rad(ang) * 580) >> 12;

        int dx1 = u - cx, dy1 = v - cy;
        int d1 = (int)(((long long)dx1 * dx1 + (long long)dy1 * dy1) >> 10);
        int w1_arg = (int)(((long long)d1 * 7600LL * sharp) >> 20);
        int w1 = (exp_neg1024(w1_arg) * 980) >> 10;

        int dx2 = u + cx, dy2 = v + cy;
        int d2 = (int)(((long long)dx2 * dx2 + (long long)dy2 * dy2) >> 10);
        int w2_arg = (int)(((long long)d2 * 7600LL * sharp) >> 20);
        int w2 = (exp_neg1024(w2_arg) * 980) >> 10;

        z = bell - w1 - w2;
        break;
    }
    case SURF_MONKEY: {
        /* Monkey Saddle: Re((x + iy)^3 * e^(i*t/2)) = x^3 - 3*x*y^2 */
        int u2 = (int)(((long long)u * u) >> 10);
        int v2 = (int)(((long long)v * v) >> 10);
        int re3 = (int)(((long long)u * (u2 - 3 * v2)) >> 10);
        int im3 = (int)(((long long)v * (3 * u2 - v2)) >> 10);
        int a = phase >> 1;
        int ca = cos4096_rad(a);
        int sa = sin4096_rad(a);
        int m = (int)(((long long)re3 * ca - (long long)im3 * sa) >> 12);
        int k = 20 + ((freq * 22) / 100);
        z = (int)(((long long)m * k) / 100LL);
        break;
    }
    case SURF_VORTEX:
    default: {
        /* Spiral Vortex: env(r) * sin(kr - theta + t) */
        unsigned long long r2 = (unsigned long long)((long long)u * u + (long long)v * v);
        int r = (int)isqrt64(r2);
        int theta = atan2_rad1024(v, u);
        int kr = (int)(((long long)r * 750LL * freq) / 10000LL);
        int sv = sin4096_rad(kr - theta + phase);
        int env = (r * 1024) / (r + 160);
        z = (int)(((long long)sv * env) >> 12);
        break;
    }
    }

    z = (int)(((long long)z * amp) / 100LL);
    return ag_clamp(z, -2200, 2200);
}

/* =========================================================================
 * 7. Viewport-Clipped Rasterizers (Line, Triangle, Quad)
 * ========================================================================= */

static int clip_outcode(int x, int y) {
    int code = 0;
    if (x < VP_X) code |= 1;
    else if (x >= VP_X + VP_W) code |= 2;
    if (y < VP_Y) code |= 4;
    else if (y >= VP_Y + VP_H) code |= 8;
    return code;
}

static void vp_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    int xmin = VP_X, xmax = VP_X + VP_W - 1;
    int ymin = VP_Y, ymax = VP_Y + VP_H - 1;
    int c0 = clip_outcode(x0, y0);
    int c1 = clip_outcode(x1, y1);

    for (int iter = 0; iter < 8; ++iter) {
        if (!(c0 | c1)) break;
        if (c0 & c1) return;
        int cout = c0 ? c0 : c1;
        int x = 0, y = 0;
        if (cout & 8) {
            x = (y1 != y0) ? (x0 + (int)(((long long)(x1 - x0) * (ymax - y0)) / (y1 - y0))) : x0;
            y = ymax;
        } else if (cout & 4) {
            x = (y1 != y0) ? (x0 + (int)(((long long)(x1 - x0) * (ymin - y0)) / (y1 - y0))) : x0;
            y = ymin;
        } else if (cout & 2) {
            y = (x1 != x0) ? (y0 + (int)(((long long)(y1 - y0) * (xmax - x0)) / (x1 - x0))) : y0;
            x = xmax;
        } else {
            y = (x1 != x0) ? (y0 + (int)(((long long)(y1 - y0) * (xmin - x0)) / (x1 - x0))) : y0;
            x = xmin;
        }
        if (cout == c0) {
            x0 = x; y0 = y; c0 = clip_outcode(x0, y0);
        } else {
            x1 = x; y1 = y; c1 = clip_outcode(x1, y1);
        }
    }
    if (c0 | c1) return;

    rgb &= 0xffffffu;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        ag_fb[y0 * AG_W + x0] = rgb;
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_tri(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;

    int ystart = ag_max(y0, VP_Y);
    int yend = ag_min(y2, VP_Y + VP_H - 1);
    if (ystart > yend) return;

    int total_h = y2 - y0;
    int xmin = VP_X, xmax = VP_X + VP_W - 1;
    rgb &= 0xffffffu;

    for (int y = ystart; y <= yend; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + (int)(((long long)(x2 - x0) * (y - y0)) / total_h);
        int bx = second
            ? (x1 + (int)(((long long)(x2 - x1) * (y - y1)) / seg_h))
            : (x0 + (int)(((long long)(x1 - x0) * (y - y0)) / seg_h));
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, xmin);
        int xb = ag_min(bx, xmax);
        if (xa <= xb) {
            unsigned *row = ag_fb + y * AG_W;
            for (int x = xa; x <= xb; ++x) row[x] = rgb;
        }
    }
}

static inline void vp_quad(int x0, int y0, int x1, int y1,
                           int x2, int y2, int x3, int y3, unsigned rgb) {
    vp_tri(x0, y0, x1, y1, x2, y2, rgb);
    vp_tri(x0, y0, x2, y2, x3, y3, rgb);
}

/* =========================================================================
 * 8. 3D Projection, Mesh Evaluation, Painter Sort & Lighting
 * ========================================================================= */

static void project_point(int wx, int wy, int wz, int cy, int sy, int cp, int sp,
                          int *ovx, int *ovy, int *ovz, int *osx, int *osy) {
    int rx = (int)(((long long)wx * cy - (long long)wy * sy) >> 12);
    int ry = (int)(((long long)wx * sy + (long long)wy * cy) >> 12);
    int vx = rx;
    int vy = (int)(((long long)ry * sp + (long long)wz * cp) >> 12);
    int vz = CAM_DIST + (int)(((long long)ry * cp - (long long)wz * sp) >> 12);
    if (vz < 400) vz = 400;
    int sx = VP_X + VP_CX + (int)(((long long)vx * FOCAL_PX) / vz);
    int sy_p = VP_Y + VP_CY - (int)(((long long)vy * FOCAL_PX) / vz);
    if (ovx) *ovx = vx;
    if (ovy) *ovy = vy;
    if (ovz) *ovz = vz;
    if (osx) *osx = sx;
    if (osy) *osy = sy_p;
}

static void build_and_sort_surface(int surf, int phase, int freq, int amp) {
    int cy = cos4096_deg256(cam_yaw256);
    int sy = sin4096_deg256(cam_yaw256);
    int cp = cos4096_deg256(cam_pitch * 256);
    int sp = sin4096_deg256(cam_pitch * 256);

    int zmin = 32767;
    int zmax = -32768;

    for (int gy = 0; gy < GRID_V; ++gy) {
        int wy = ((gy - (GRID_N / 2)) * FP_ONE) / (GRID_N / 2);
        for (int gx = 0; gx < GRID_V; ++gx) {
            int wx = ((gx - (GRID_N / 2)) * FP_ONE) / (GRID_N / 2);
            int wz = eval_surface_z(surf, wx, wy, phase, freq, amp);
            if (wz < zmin) zmin = wz;
            if (wz > zmax) zmax = wz;

            SurfVert *v = &verts[gy * GRID_V + gx];
            v->wx = wx;
            v->wy = wy;
            v->wz = wz;
            project_point(wx, wy, wz, cy, sy, cp, sp,
                          &v->vx, &v->vy, &v->vz, &v->sx, &v->sy);
            project_point(wx, wy, Z_FLOOR, cy, sy, cp, sp,
                          (int *)0, (int *)0, (int *)0, &v->fx, &v->fy);
        }
    }

    stat_zmin = zmin;
    stat_zmax = zmax;

    /* Populate 576 quads with sum of corner depths */
    int qidx = 0;
    for (int gy = 0; gy < GRID_N; ++gy) {
        for (int gx = 0; gx < GRID_N; ++gx) {
            int i00 = gy * GRID_V + gx;
            int i10 = i00 + 1;
            int i11 = i00 + GRID_V + 1;
            int i01 = i00 + GRID_V;
            quads[qidx].gx = (unsigned short)gx;
            quads[qidx].gy = (unsigned short)gy;
            quads[qidx].depth = verts[i00].vz + verts[i10].vz +
                                verts[i11].vz + verts[i01].vz;
            ++qidx;
        }
    }

    /* Painter's algorithm: Shell sort descending by depth (farthest first) */
    static const int gaps[6] = { 239, 107, 47, 19, 7, 1 };
    for (int g = 0; g < 6; ++g) {
        int gap = gaps[g];
        for (int i = gap; i < MAX_QUADS; ++i) {
            QuadItem key = quads[i];
            int j = i;
            while (j >= gap && quads[j - gap].depth < key.depth) {
                quads[j] = quads[j - gap];
                j -= gap;
            }
            quads[j] = key;
        }
    }
}

/* Compute view-space Blinn-Phong lighting for a 3-point facet */
static void compute_facet_lighting(const SurfVert *a, const SurfVert *b, const SurfVert *c,
                                   int *out_lit256, int *out_spec) {
    int e1x = b->vx - a->vx, e1y = b->vy - a->vy, e1z = b->vz - a->vz;
    int e2x = c->vx - a->vx, e2y = c->vy - a->vy, e2z = c->vz - a->vz;

    long long nx = (long long)e1y * e2z - (long long)e1z * e2y;
    long long ny = (long long)e1z * e2x - (long long)e1x * e2z;
    long long nz = (long long)e1x * e2y - (long long)e1y * e2x;

    unsigned long long len2 = (unsigned long long)(nx * nx + ny * ny + nz * nz);
    int inx = 0, iny = 0, inz = -1024;
    if (len2 > 0ULL) {
        long long len = (long long)isqrt64(len2);
        if (len > 0) {
            inx = (int)((nx * 1024LL) / len);
            iny = (int)((ny * 1024LL) / len);
            inz = (int)((nz * 1024LL) / len);
        }
    }

    /* Flip normal if viewing underside of the surface */
    int backface = 0;
    if (inz > 0) {
        inx = -inx;
        iny = -iny;
        inz = -inz;
        backface = 1;
    }

    /* Key light from upper-left-front in view space (unit len ~1024) */
    int ndotl = (inx * (-442) + iny * 637 + inz * (-668)) >> 10;
    if (ndotl < 0) ndotl = 0;
    if (ndotl > 1024) ndotl = 1024;

    /* Half-vector H = normalize(L + (0, 0, -1)) = (-246, 355, -927) */
    int ndoth = (inx * (-246) + iny * 355 + inz * (-927)) >> 10;
    int spec = 0;
    if (ndoth > 0 && !backface) {
        if (ndoth > 1024) ndoth = 1024;
        int s2 = (ndoth * ndoth) >> 10;
        int s4 = (s2 * s2) >> 10;
        int s8 = (s4 * s4) >> 10;
        spec = s8 >> 4; /* 0..64 crisp highlight */
    }

    int lit = 112 + ((ndotl * 150) >> 10);
    if (backface) lit = (lit * 78) >> 7;
    *out_lit256 = lit;
    *out_spec = spec;
}

static void get_z_norm_bounds(int *out_lo, int *out_hi) {
    int lo = stat_zmin;
    int hi = stat_zmax;
    int span = hi - lo;
    if (span < 400) {
        int mid = (lo + hi) >> 1;
        lo = mid - 200;
        hi = mid + 200;
    }
    *out_lo = lo;
    *out_hi = hi;
}

static inline int z_to_t255(int z, int zlo, int zhi) {
    int span = zhi - zlo;
    if (span <= 0) return 128;
    int t = (int)(((long long)(z - zlo) * 255LL) / span);
    return ag_clamp(t, 0, 255);
}

/* =========================================================================
 * 9. Marching-Squares 3D Iso-Elevation Contour Extractor
 * ========================================================================= */

static int draw_quad_contours(const SurfVert *v0, const SurfVert *v1,
                              const SurfVert *v2, const SurfVert *v3,
                              int zlo, int zhi, int use_floor) {
    int z[4];
    int px[4], py[4];
    z[0] = v0->wz; z[1] = v1->wz; z[2] = v2->wz; z[3] = v3->wz;
    if (use_floor) {
        px[0] = v0->fx; py[0] = v0->fy;
        px[1] = v1->fx; py[1] = v1->fy;
        px[2] = v2->fx; py[2] = v2->fy;
        px[3] = v3->fx; py[3] = v3->fy;
    } else {
        px[0] = v0->sx; py[0] = v0->sy;
        px[1] = v1->sx; py[1] = v1->sy;
        px[2] = v2->sx; py[2] = v2->sy;
        px[3] = v3->sx; py[3] = v3->sy;
    }

    int qmin = ag_min(ag_min(z[0], z[1]), ag_min(z[2], z[3]));
    int qmax = ag_max(ag_max(z[0], z[1]), ag_max(z[2], z[3]));
    if (qmin == qmax) return 0;

    int drawn = 0;
    int span = zhi - zlo;

    for (int k = 1; k <= CONTOUR_LEVELS; ++k) {
        int lev = zlo + (int)(((long long)span * k) / (CONTOUR_LEVELS + 1));
        if (lev < qmin || lev > qmax) continue;

        int ex[4], ey[4];
        int mask = 0;

        for (int e = 0; e < 4; ++e) {
            int a = e;
            int b = (e + 1) & 3;
            int za = z[a], zb = z[b];
            if ((za < lev && zb >= lev) || (zb < lev && za >= lev)) {
                int dz = zb - za;
                int t = (dz != 0) ? (int)(((long long)(lev - za) * 1024LL) / dz) : 512;
                t = ag_clamp(t, 0, 1024);
                ex[e] = px[a] + (((px[b] - px[a]) * t) >> 10);
                ey[e] = py[a] + (((py[b] - py[a]) * t) >> 10);
                mask |= (1 << e);
            }
        }

        if (mask == 0) continue;

        int t255 = (k * 255) / (CONTOUR_LEVELS + 1);
        unsigned col = cmap_sample(cur_cmap, t255);
        if (use_floor) {
            col = ag_blend(VP_BG_BOT, col, 95);
        } else if ((k & 1) == 0) {
            col = ag_blend(col, 0xffffffu, 65); /* Brighter major topo contour */
        }

        /* Count crossed edges */
        int edges[4];
        int cnt = 0;
        for (int e = 0; e < 4; ++e) {
            if (mask & (1 << e)) edges[cnt++] = e;
        }

        if (cnt == 2) {
            vp_line(ex[edges[0]], ey[edges[0]], ex[edges[1]], ey[edges[1]], col);
            ++drawn;
        } else if (cnt == 4) {
            /* Marching squares saddle disambiguation via quad center elevation */
            int zc = (z[0] + z[1] + z[2] + z[3]) >> 2;
            int diag_a = ((z[0] >= lev) == (zc >= lev));
            if (diag_a) {
                vp_line(ex[0], ey[0], ex[3], ey[3], col);
                vp_line(ex[1], ey[1], ex[2], ey[2], col);
            } else {
                vp_line(ex[0], ey[0], ex[1], ey[1], col);
                vp_line(ex[2], ey[2], ex[3], ey[3], col);
            }
            drawn += 2;
        }
    }

    return drawn;
}

/* =========================================================================
 * 10. 3D Bounding Box, Floor Reference Grid & Surface Renderer
 * ========================================================================= */

static void draw_reference_cage(void) {
    int cy = cos4096_deg256(cam_yaw256);
    int sy = sin4096_deg256(cam_yaw256);
    int cp = cos4096_deg256(cam_pitch * 256);
    int sp = sin4096_deg256(cam_pitch * 256);

    /* Subtle 4x4 floor grid at Z_FLOOR */
    for (int i = -2; i <= 2; ++i) {
        int c = i * 512;
        int x0, y0, x1, y1;
        unsigned col = (i == -2 || i == 2) ? VP_BOX_BK : VP_GRID_FL;
        project_point(c, -FP_ONE, Z_FLOOR, cy, sy, cp, sp, 0, 0, 0, &x0, &y0);
        project_point(c,  FP_ONE, Z_FLOOR, cy, sy, cp, sp, 0, 0, 0, &x1, &y1);
        vp_line(x0, y0, x1, y1, col);

        project_point(-FP_ONE, c, Z_FLOOR, cy, sy, cp, sp, 0, 0, 0, &x0, &y0);
        project_point( FP_ONE, c, Z_FLOOR, cy, sy, cp, sp, 0, 0, 0, &x1, &y1);
        vp_line(x0, y0, x1, y1, col);
    }

    /* Project the 4 corners of floor & ceiling to find back-most corner */
    static const int cx_tbl[4] = { -FP_ONE,  FP_ONE,  FP_ONE, -FP_ONE };
    static const int cy_tbl[4] = { -FP_ONE, -FP_ONE,  FP_ONE,  FP_ONE };
    int bx[4], by[4], bz[4], tx[4], ty[4];
    int far_idx = 0;
    for (int i = 0; i < 4; ++i) {
        project_point(cx_tbl[i], cy_tbl[i], Z_FLOOR, cy, sy, cp, sp, 0, 0, &bz[i], &bx[i], &by[i]);
        project_point(cx_tbl[i], cy_tbl[i], FP_ONE,  cy, sy, cp, sp, 0, 0, 0,      &tx[i], &ty[i]);
        if (bz[i] > bz[far_idx]) far_idx = i;
    }

    /* Draw the 3 back-facing vertical posts and 2 rear top rails */
    int prev = (far_idx + 3) & 3;
    int next = (far_idx + 1) & 3;
    vp_line(bx[far_idx], by[far_idx], tx[far_idx], ty[far_idx], VP_BOX_BK);
    vp_line(bx[prev],    by[prev],    tx[prev],    ty[prev],    VP_BOX_BK);
    vp_line(bx[next],    by[next],    tx[next],    ty[next],    VP_BOX_BK);
    vp_line(tx[far_idx], ty[far_idx], tx[prev],    ty[prev],    VP_BOX_BK);
    vp_line(tx[far_idx], ty[far_idx], tx[next],    ty[next],    VP_BOX_BK);

    /* Subtle horizontal mid-plane tick on rear walls (z = 0) */
    int mx0, my0, mx1, my1, mx2, my2;
    project_point(cx_tbl[far_idx], cy_tbl[far_idx], 0, cy, sy, cp, sp, 0, 0, 0, &mx0, &my0);
    project_point(cx_tbl[prev],    cy_tbl[prev],    0, cy, sy, cp, sp, 0, 0, 0, &mx1, &my1);
    project_point(cx_tbl[next],    cy_tbl[next],    0, cy, sy, cp, sp, 0, 0, 0, &mx2, &my2);
    vp_line(mx0, my0, mx1, my1, VP_GRID_FL);
    vp_line(mx0, my0, mx2, my2, VP_GRID_FL);
}

static void render_3d_viewport(int draw_overlays) {
    /* Scientific night-sky backdrop */
    ag_grad_v(VP_X, VP_Y, VP_W, VP_H, VP_BG_TOP, VP_BG_BOT);

    /* Draw floor grid & rear 3D coordinate cage */
    draw_reference_cage();

    int zlo, zhi;
    get_z_norm_bounds(&zlo, &zhi);
    stat_contours = 0;

    /* In Contour mode, project faint 2D contour lines onto floor plane first */
    if (cur_mode == MODE_CONTOUR) {
        for (int q = 0; q < MAX_QUADS; ++q) {
            int gx = (int)quads[q].gx;
            int gy = (int)quads[q].gy;
            int i00 = gy * GRID_V + gx;
            const SurfVert *v00 = &verts[i00];
            const SurfVert *v10 = &verts[i00 + 1];
            const SurfVert *v11 = &verts[i00 + GRID_V + 1];
            const SurfVert *v01 = &verts[i00 + GRID_V];
            draw_quad_contours(v00, v10, v11, v01, zlo, zhi, 1);
        }
    }

    /* Render all 576 painter-sorted quads back-to-front */
    for (int q = 0; q < MAX_QUADS; ++q) {
        int gx = (int)quads[q].gx;
        int gy = (int)quads[q].gy;
        int i00 = gy * GRID_V + gx;
        const SurfVert *v00 = &verts[i00];
        const SurfVert *v10 = &verts[i00 + 1];
        const SurfVert *v11 = &verts[i00 + GRID_V + 1];
        const SurfVert *v01 = &verts[i00 + GRID_V];

        int z_avg = (v00->wz + v10->wz + v11->wz + v01->wz) >> 2;
        int t255 = z_to_t255(z_avg, zlo, zhi);
        unsigned base_rgb = cmap_sample(cur_cmap, t255);

        if (cur_mode == MODE_SHADED_GRID) {
            int lit, spec;
            compute_facet_lighting(v00, v10, v11, &lit, &spec);
            unsigned fill_rgb = shade_rgb(base_rgb, lit, spec);
            vp_quad(v00->sx, v00->sy, v10->sx, v10->sy,
                    v11->sx, v11->sy, v01->sx, v01->sy, fill_rgb);

            int luma = (((int)(fill_rgb >> 16) & 255) +
                        ((int)(fill_rgb >> 8) & 255) * 2 +
                        ((int)fill_rgb & 255)) >> 2;
            unsigned wire_rgb = (luma < 64)
                ? ag_blend(fill_rgb, 0x94a3b8u, 72)
                : ag_blend(fill_rgb, 0x060a12u, 108);
            vp_line(v00->sx, v00->sy, v10->sx, v10->sy, wire_rgb);
            vp_line(v10->sx, v10->sy, v11->sx, v11->sy, wire_rgb);
            vp_line(v11->sx, v11->sy, v01->sx, v01->sy, wire_rgb);
            vp_line(v01->sx, v01->sy, v00->sx, v00->sy, wire_rgb);

        } else if (cur_mode == MODE_SOLID) {
            /* Split quad into 2 independently shaded triangles for smooth relief */
            int lit1, spec1, lit2, spec2;
            int z1 = (v00->wz + v10->wz + v11->wz) / 3;
            int z2 = (v00->wz + v11->wz + v01->wz) / 3;
            unsigned c1 = cmap_sample(cur_cmap, z_to_t255(z1, zlo, zhi));
            unsigned c2 = cmap_sample(cur_cmap, z_to_t255(z2, zlo, zhi));
            compute_facet_lighting(v00, v10, v11, &lit1, &spec1);
            compute_facet_lighting(v00, v11, v01, &lit2, &spec2);
            vp_tri(v00->sx, v00->sy, v10->sx, v10->sy, v11->sx, v11->sy,
                   shade_rgb(c1, lit1, spec1));
            vp_tri(v00->sx, v00->sy, v11->sx, v11->sy, v01->sx, v01->sy,
                   shade_rgb(c2, lit2, spec2));

        } else if (cur_mode == MODE_WIREFRAME) {
            /* Hidden-line holographic dark body + vivid elevation wireframe */
            unsigned body = ag_blend(0x090f1cu, base_rgb, 26);
            vp_quad(v00->sx, v00->sy, v10->sx, v10->sy,
                    v11->sx, v11->sy, v01->sx, v01->sy, body);
            unsigned edge = ag_blend(base_rgb, 0xffffffu, 32);
            vp_line(v00->sx, v00->sy, v10->sx, v10->sy, edge);
            vp_line(v10->sx, v10->sy, v11->sx, v11->sy, edge);
            vp_line(v11->sx, v11->sy, v01->sx, v01->sy, edge);
            vp_line(v01->sx, v01->sy, v00->sx, v00->sy, edge);

        } else {
            /* MODE_CONTOUR: muted occluded surface body + crisp 3D marching-squares contours */
            int lit, spec;
            compute_facet_lighting(v00, v10, v11, &lit, &spec);
            unsigned lit_base = shade_rgb(base_rgb, lit, 0);
            unsigned body = ag_blend(0x0b1220u, lit_base, 86);
            vp_quad(v00->sx, v00->sy, v10->sx, v10->sy,
                    v11->sx, v11->sy, v01->sx, v01->sy, body);
            stat_contours += draw_quad_contours(v00, v10, v11, v01, zlo, zhi, 0);
        }
    }

    if (!draw_overlays) return;

    /* Top-left viewport HUD: active surface title & math equation */
    ag_rect_a(VP_X + 6, VP_Y + 6, 198, 28, AG_WELL, 195);
    ag_frame(VP_X + 6, VP_Y + 6, 198, 28, AG_BORDER);
    ag_text_clip(VP_X + 11, VP_Y + 10, 188, surf_full_names[cur_surf], AG_ACCENT);
    ag_text_clip(VP_X + 11, VP_Y + 21, 188, surf_formulas[cur_surf], AG_TEXT);

    /* Right-side scientific vertical colorbar legend */
    int cb_x = VP_X + VP_W - 18;
    int cb_y = VP_Y + 46;
    int cb_w = 10;
    int cb_h = 160;
    ag_panel(cb_x - 36, cb_y - 14, cb_w + 40, cb_h + 28, 0x0b101au, AG_BORDER);
    ag_text(cb_x - 32, cb_y - 10, cmap_names[cur_cmap], AG_MUTED);
    for (int j = 0; j < cb_h; ++j) {
        int t = 255 - (j * 255) / (cb_h - 1);
        ag_rect(cb_x, cb_y + j, cb_w, 1, cmap_sample(cur_cmap, t));
    }
    ag_frame(cb_x - 1, cb_y - 1, cb_w + 2, cb_h + 2, AG_BORDER2);

    char zbuf_hi[16], zbuf_mid[16], zbuf_lo[16];
    fmt_fp2(zbuf_hi, (int)sizeof(zbuf_hi), zhi);
    fmt_fp2(zbuf_mid, (int)sizeof(zbuf_mid), (zlo + zhi) >> 1);
    fmt_fp2(zbuf_lo, (int)sizeof(zbuf_lo), zlo);
    ag_text_clip(cb_x - 34, cb_y, 33, zbuf_hi, AG_TEXT);
    ag_text_clip(cb_x - 34, cb_y + (cb_h / 2) - 3, 33, zbuf_mid, AG_MUTED);
    ag_text_clip(cb_x - 34, cb_y + cb_h - 7, 33, zbuf_lo, AG_TEXT);

    /* Bottom-left mini 3D orientation axis triad */
    int gx = VP_X + 30;
    int gy = VP_Y + VP_H - 28;
    int cy = cos4096_deg256(cam_yaw256);
    int sy = sin4096_deg256(cam_yaw256);
    int cp = cos4096_deg256(cam_pitch * 256);
    int sp = sin4096_deg256(cam_pitch * 256);
    static const int ax_v[3][3] = { { 20, 0, 0 }, { 0, 20, 0 }, { 0, 0, 20 } };
    static const unsigned ax_c[3] = { VP_AXIS_X, VP_AXIS_Y, VP_AXIS_Z };
    static const char ax_ch[3] = { 'X', 'Y', 'Z' };
    ag_fill_circle(gx, gy, 2, AG_TEXT);
    for (int a = 0; a < 3; ++a) {
        int rx = (ax_v[a][0] * cy - ax_v[a][1] * sy) >> 12;
        int ry = (ax_v[a][0] * sy + ax_v[a][1] * cy) >> 12;
        int vx = rx;
        int vy = (ry * sp + ax_v[a][2] * cp) >> 12;
        vp_line(gx, gy, gx + vx, gy - vy, ax_c[a]);
        ag_char(gx + vx + (vx >= 0 ? 2 : -6), gy - vy - 3, ax_ch[a], ax_c[a], 1);
    }

    /* Bottom-right mesh spec pill */
    char spec_str[40];
    spec_str[0] = 0;
    str_append(spec_str, (int)sizeof(spec_str), "24x24 | ");
    str_append(spec_str, (int)sizeof(spec_str), mode_full_names[cur_mode]);
    if (cur_mode == MODE_CONTOUR) {
        str_append(spec_str, (int)sizeof(spec_str), " (");
        str_append_int(spec_str, (int)sizeof(spec_str), stat_contours);
        str_append(spec_str, (int)sizeof(spec_str), ")");
    }
    int sw = ag_slen(spec_str) * 6;
    ag_rect_a(VP_X + VP_W - sw - 12, VP_Y + VP_H - 18, sw + 8, 13, AG_WELL, 195);
    ag_text(VP_X + VP_W - sw - 8, VP_Y + VP_H - 15, spec_str, AG_MUTED);
}

/* =========================================================================
 * 11. BMP & Wavefront OBJ Export (/home/user/vibesurf.bmp & surface.obj)
 * ========================================================================= */

static long export_viewport_bmp(const char *path) {
    int phase = anim_phase10 / 10;
    build_and_sort_surface(cur_surf, phase, param_freq, param_amp);
    render_3d_viewport(1);
    return ag_save_bmp_region(path, VP_X, VP_Y, VP_W, VP_H);
}

static void trigger_bmp_export(void) {
    char path[64];
    ag_scpy(path, "/home/user/vibesurf.bmp", (int)sizeof(path));
    long rc = export_viewport_bmp(path);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            path[0] = 0;
            str_append(path, (int)sizeof(path), "/home/user/vibesurf-");
            str_append_int(path, (int)sizeof(path), n);
            str_append(path, (int)sizeof(path), ".bmp");
            rc = export_viewport_bmp(path);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    if (rc >= 54) {
        char msg[64];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), path);
        set_toast(msg, 2800u);
    } else {
        set_toast("BMP EXPORT FAILED", 2400u);
    }
}

/* Append helpers into ag_io_scratch for bounded Wavefront OBJ export */
static unsigned obj_append_str(unsigned char *buf, unsigned pos, unsigned cap, const char *s) {
    while (*s && pos < cap) buf[pos++] = (unsigned char)*s++;
    return pos;
}

static unsigned obj_append_int(unsigned char *buf, unsigned pos, unsigned cap, int v) {
    char tmp[24];
    ag_int_str(tmp, v);
    return obj_append_str(buf, pos, cap, tmp);
}

static unsigned obj_append_fp3(unsigned char *buf, unsigned pos, unsigned cap, int v1024) {
    int av = v1024;
    if (av < 0) {
        if (pos < cap) buf[pos++] = '-';
        av = -av;
    }
    int thousandths = (int)(((long long)av * 1000LL + 512LL) >> 10);
    int whole = thousandths / 1000;
    int frac = thousandths % 1000;
    pos = obj_append_int(buf, pos, cap, whole);
    if (pos < cap) buf[pos++] = '.';
    if (pos < cap) buf[pos++] = (unsigned char)('0' + (frac / 100));
    if (pos < cap) buf[pos++] = (unsigned char)('0' + ((frac / 10) % 10));
    if (pos < cap) buf[pos++] = (unsigned char)('0' + (frac % 10));
    return pos;
}

/* Build valid Wavefront OBJ into ag_io_scratch; returns total bytes or 0 on overflow */
static unsigned build_wavefront_obj(void) {
    if (!ag_io_scratch) return 0u;
    unsigned char *buf = ag_io_scratch;
    unsigned cap = 65536u;
    unsigned pos = 0u;

    pos = obj_append_str(buf, pos, cap, "# VibeSurf 3D Mathematical Surface Mesh\n# Surface: ");
    pos = obj_append_str(buf, pos, cap, surf_full_names[cur_surf]);
    pos = obj_append_str(buf, pos, cap, "\n# Grid: 24x24 (625 vertices, 576 quads)\no vibesurf\n");

    for (int i = 0; i < MAX_VERTS; ++i) {
        pos = obj_append_str(buf, pos, cap, "v ");
        pos = obj_append_fp3(buf, pos, cap, verts[i].wx);
        if (pos < cap) buf[pos++] = ' ';
        pos = obj_append_fp3(buf, pos, cap, verts[i].wy);
        if (pos < cap) buf[pos++] = ' ';
        pos = obj_append_fp3(buf, pos, cap, verts[i].wz);
        if (pos < cap) buf[pos++] = '\n';
        if (pos >= cap) return 0u;
    }

    for (int gy = 0; gy < GRID_N; ++gy) {
        for (int gx = 0; gx < GRID_N; ++gx) {
            int i00 = gy * GRID_V + gx + 1;
            int i10 = i00 + 1;
            int i11 = i00 + GRID_V + 1;
            int i01 = i00 + GRID_V;
            pos = obj_append_str(buf, pos, cap, "f ");
            pos = obj_append_int(buf, pos, cap, i00);
            if (pos < cap) buf[pos++] = ' ';
            pos = obj_append_int(buf, pos, cap, i10);
            if (pos < cap) buf[pos++] = ' ';
            pos = obj_append_int(buf, pos, cap, i11);
            if (pos < cap) buf[pos++] = ' ';
            pos = obj_append_int(buf, pos, cap, i01);
            if (pos < cap) buf[pos++] = '\n';
            if (pos >= cap) return 0u;
        }
    }

    return pos;
}

static void trigger_obj_export(void) {
    int phase = anim_phase10 / 10;
    build_and_sort_surface(cur_surf, phase, param_freq, param_amp);
    unsigned bytes = build_wavefront_obj();
    if (bytes == 0u) {
        set_toast("OBJ BUILD FAILED", 2400u);
        return;
    }

    char path[64];
    ag_scpy(path, "/home/user/surface.obj", (int)sizeof(path));
    long rc = vibe_save_file(path, ag_io_scratch, bytes);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            path[0] = 0;
            str_append(path, (int)sizeof(path), "/home/user/surface-");
            str_append_int(path, (int)sizeof(path), n);
            str_append(path, (int)sizeof(path), ".obj");
            rc = vibe_save_file(path, ag_io_scratch, bytes);
            if (rc != -VIBE_EEXIST) break;
        }
    }

    if (rc >= (long)bytes) {
        char msg[64];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), path);
        set_toast(msg, 2800u);
    } else {
        set_toast("OBJ EXPORT FAILED", 2400u);
    }
}

/* =========================================================================
 * 12. Studio Chrome & Interactive Controls (640x360)
 * ========================================================================= */

static void reset_view_for_surface(int surf) {
    cam_yaw256 = surf_def_yaw[surf] * 256;
    cam_pitch = surf_def_pitch[surf];
    param_freq = 100;
    param_amp = 100;
}

static void select_surface(int surf) {
    cur_surf = surf % SURF_COUNT;
    reset_view_for_surface(cur_surf);
}

static void render_studio_frame(int clicked, int mx, int my,
                                int *out_bmp_req, int *out_obj_req) {
    int want_bmp = 0;
    int want_obj = 0;

    ag_clear(AG_BG);

    /* Left Sidebar Panel (172px wide) */
    ag_panel(0, 24, SIDEBAR_W, AG_H - 24 - 18, AG_PANEL, AG_BORDER);
    int sx = 6;
    int sw = 160;

    /* 1. Mathematical Surface Selector (1-6) */
    ag_text(sx, 28, "SURFACE (1-6)", AG_MUTED);
    for (int i = 0; i < SURF_COUNT; ++i) {
        int bx = sx + (i & 1) * 82;
        int by = 37 + (i >> 1) * 17;
        if (ag_button(bx, by, 78, 15, surf_btn_names[i],
                      cur_surf == i, AG_ACCENT, clicked, mx, my)) {
            select_surface(i);
        }
    }
    ag_rect(sx, 89, sw, 1, AG_BORDER);

    /* 2. Render Mode Selector */
    ag_text(sx, 92, "RENDER MODE (M)", AG_MUTED);
    for (int i = 0; i < MODE_COUNT; ++i) {
        int bx = sx + (i & 1) * 82;
        int by = 101 + (i >> 1) * 17;
        unsigned acc = (i == MODE_CONTOUR) ? AG_ACCENT2 : AG_ACCENT;
        if (ag_button(bx, by, 78, 15, mode_names[i],
                      cur_mode == i, acc, clicked, mx, my)) {
            cur_mode = i;
        }
    }
    ag_rect(sx, 136, sw, 1, AG_BORDER);

    /* 3. Scientific Colormap Switcher + Live Gradient Strip */
    ag_text(sx, 139, "COLORMAP (C)", AG_MUTED);
    for (int i = 0; i < sw; ++i) {
        int t = (i * 255) / (sw - 1);
        ag_rect(sx + i, 148, 1, 6, cmap_sample(cur_cmap, t));
    }
    ag_frame(sx, 148, sw, 6, AG_BORDER2);
    for (int i = 0; i < CMAP_COUNT; ++i) {
        int bx = sx + (i & 1) * 82;
        int by = 156 + (i >> 1) * 16;
        if (ag_button(bx, by, 78, 14, cmap_names[i],
                      cur_cmap == i, AG_WARN, clicked, mx, my)) {
            cur_cmap = i;
        }
    }
    ag_rect(sx, 189, sw, 1, AG_BORDER);

    /* 4. Camera & Wave Parameter Sliders */
    ag_text(sx, 192, "ORBIT & PARAMETERS", AG_MUTED);
    int yaw_deg = (cam_yaw256 >> 8) % 360;
    if (yaw_deg < 0) yaw_deg += 360;
    if (ag_slider(sx, 202, sw, 16, "YAW", &yaw_deg, 0, 360, clicked, mx, my)) {
        auto_orbit = 0;
        cam_yaw256 = yaw_deg * 256;
    }
    if (ag_slider(sx, 221, sw, 16, "PITCH", &cam_pitch, -45, 85, clicked, mx, my)) {
        auto_orbit = 0;
    }
    ag_slider(sx, 240, sw, 16, "FREQ", &param_freq, 40, 250, clicked, mx, my);
    ag_slider(sx, 259, sw, 16, "AMP", &param_amp, 20, 200, clicked, mx, my);
    ag_rect(sx, 278, sw, 1, AG_BORDER);

    /* 5. Auto-Orbit, Wave Pause & Reset Row */
    if (ag_button(sx, 282, 64, 17, auto_orbit ? "ORBIT:ON" : "ORBIT:OF",
                  auto_orbit, AG_OK, clicked, mx, my)) {
        auto_orbit = !auto_orbit;
    }
    if (ag_button(sx + 67, 282, 48, 17, anim_paused ? "PAUSED" : "WAVE",
                  !anim_paused, AG_ACCENT, clicked, mx, my)) {
        anim_paused = !anim_paused;
    }
    if (ag_button(sx + 118, 282, 42, 17, "RESET", 0, AG_WARN, clicked, mx, my)) {
        reset_view_for_surface(cur_surf);
    }
    ag_rect(sx, 302, sw, 1, AG_BORDER);

    /* 6. Export BMP & Wavefront OBJ */
    ag_text(sx, 305, "EXPORT (/home/user)", AG_MUTED);
    if (ag_button(sx, 315, 78, 20, "BMP (S)", 0, AG_OK, clicked, mx, my)) {
        want_bmp = 1;
    }
    if (ag_button(sx + 82, 315, 78, 20, "OBJ (E)", 0, AG_ACCENT2, clicked, mx, my)) {
        want_obj = 1;
    }

    /* Interactive viewport click smoothly orbits camera toward click offset */
    if (clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
        int rx = mx - (VP_X + VP_CX);
        int ry = my - (VP_Y + VP_CY);
        auto_orbit = 0;
        cam_yaw256 = (cam_yaw256 + (rx * 256) / 12) % (360 * 256);
        if (cam_yaw256 < 0) cam_yaw256 += 360 * 256;
        cam_pitch = ag_clamp(cam_pitch - ry / 12, -45, 85);
    }

    /* Evaluate, Painter-Sort & Rasterize 3D Viewport */
    ag_frame(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2, AG_BORDER2);
    int phase = anim_phase10 / 10;
    build_and_sort_surface(cur_surf, phase, param_freq, param_amp);
    render_3d_viewport(1);

    /* Top Bar with Live FPS / Toast */
    long now_ms = vibe_clock_ms();
    int show_toast = (toast_msg[0] != 0 && now_ms >= 0 &&
                      (int)((unsigned)now_ms - toast_until) < 0);
    char top_badge[64];
    if (show_toast) {
        ag_scpy(top_badge, toast_msg, (int)sizeof(top_badge));
    } else {
        top_badge[0] = 0;
        str_append_int(top_badge, (int)sizeof(top_badge), stat_fps);
        str_append(top_badge, (int)sizeof(top_badge), " FPS | 576 QUADS | ");
        str_append(top_badge, (int)sizeof(top_badge), cmap_names[cur_cmap]);
    }
    ag_topbar("VIBESURF", "3D Surface Plotter Studio", top_badge);

    /* Bottom Status Bar */
    yaw_deg = (cam_yaw256 >> 8) % 360;
    if (yaw_deg < 0) yaw_deg += 360;
    char rstat[32];
    rstat[0] = 0;
    str_append(rstat, (int)sizeof(rstat), "Y");
    str_append_int(rstat, (int)sizeof(rstat), yaw_deg);
    str_append(rstat, (int)sizeof(rstat), " P");
    str_append_int(rstat, (int)sizeof(rstat), cam_pitch);
    str_append(rstat, (int)sizeof(rstat), " F");
    str_append_int(rstat, (int)sizeof(rstat), param_freq);
    str_append(rstat, (int)sizeof(rstat), " A");
    str_append_int(rstat, (int)sizeof(rstat), param_amp);

    const char *lstat = show_toast
        ? toast_msg
        : "1-6:Surf M:Mode C:Cmap Space:Orbit P:Wave S:BMP E:OBJ Q/Esc:Quit";
    ag_statusbar(lstat, rstat);

    if (out_bmp_req) *out_bmp_req = want_bmp;
    if (out_obj_req) *out_obj_req = want_obj;
}

/* =========================================================================
 * 13. Initialization, CLI (--help, --self-test) & Main Loop
 * ========================================================================= */

static int alloc_buffers(int open_canvas) {
    if (open_canvas) {
        return ag_init();
    }
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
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
        "VibeSurf - Real-Time 3D Mathematical Surface Plotter Studio (640x360)\n"
        "Usage: vibesurf [--help | --self-test]\n"
        "  --help       Print this usage guide\n"
        "  --self-test  Evaluate all 6 surfaces, verify painter sort & modes,\n"
        "               save /home/user/vibesurf-test.bmp, and exit 0\n"
        "\n"
        "Interactive Controls:\n"
        "  1-6          Switch Surface (Sinc, Saddle, Eggcrate, Gaussian, Monkey, Vortex)\n"
        "  m            Cycle Render Mode (Shaded+Grid, Solid Colormap, Wireframe, Contours)\n"
        "  c            Cycle Scientific Colormap (Viridis, Plasma, Ocean, Thermal)\n"
        "  Space        Toggle Auto-Orbit\n"
        "  p            Pause / Resume surface wave animation\n"
        "  w/a/x/d      Manual Pitch / Yaw orbit (also i/j/k/l or click viewport)\n"
        "  [ / ]        Decrease / Increase Frequency\n"
        "  - / =        Decrease / Increase Amplitude\n"
        "  s            Export 24-bit BMP to /home/user/vibesurf.bmp\n"
        "  e            Export Wavefront OBJ mesh to /home/user/surface.obj\n"
        "  r            Reset camera & wave parameters\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_buffers(0) < 0) {
        vibe_print("vibesurf: FAIL alloc\n");
        return 1;
    }

    /* 1. Evaluate all 6 mathematical surfaces and verify elevation spread,
     *    painter back-to-front depth sort ordering, and all 4 render modes */
    anim_phase10 = 13200;
    for (int s = 0; s < SURF_COUNT; ++s) {
        select_surface(s);
        cur_cmap = s % CMAP_COUNT;
        cur_mode = s % MODE_COUNT;

        int phase = anim_phase10 / 10;
        build_and_sort_surface(cur_surf, phase, param_freq, param_amp);

        /* Verify meaningful non-flat elevation range */
        if ((stat_zmax - stat_zmin) < 400) {
            vibe_print("vibesurf: FAIL surface range\n");
            return 1;
        }

        /* Verify painter sort strictly non-increasing depth */
        for (int q = 1; q < MAX_QUADS; ++q) {
            if (quads[q].depth > quads[q - 1].depth) {
                vibe_print("vibesurf: FAIL painter sort\n");
                return 1;
            }
        }

        render_3d_viewport(1);
    }

    /* 2. Explicitly verify Marching-Squares Contour mode generates contours */
    select_surface(SURF_SINC);
    cur_mode = MODE_CONTOUR;
    cur_cmap = CMAP_PLASMA;
    build_and_sort_surface(cur_surf, 0, 100, 100);
    render_3d_viewport(1);
    if (stat_contours < 40) {
        vibe_print("vibesurf: FAIL contour extraction\n");
        return 1;
    }

    /* 3. Verify Wavefront OBJ mesh serializer produces valid bounded output */
    unsigned obj_bytes = build_wavefront_obj();
    if (obj_bytes < 10000u || obj_bytes >= 65536u ||
        ag_io_scratch[0] != '#' || ag_io_scratch[2] != 'V') {
        vibe_print("vibesurf: FAIL obj builder\n");
        return 1;
    }

    /* 4. Render Sinc Ripple showcase in Shaded+Grid Viridis and save BMP */
    select_surface(SURF_SINC);
    cur_mode = MODE_SHADED_GRID;
    cur_cmap = CMAP_VIRIDIS;
    anim_phase10 = 0;
    render_studio_frame(0, 0, 0, (int *)0, (int *)0);

    const char *out_path = "/home/user/vibesurf-test.bmp";
    long rc = ag_save_bmp_region(out_path, VP_X, VP_Y, VP_W, VP_H);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibesurf: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibesurf: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibesurf: OK\n");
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
        vibe_print("vibesurf: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_buffers(1) < 0) {
        vibe_print("vibesurf: unable to open 640x360 canvas\n");
        return 1;
    }

    select_surface(SURF_SINC);
    cur_mode = MODE_SHADED_GRID;
    cur_cmap = CMAP_VIRIDIS;

    long last_ms = vibe_clock_ms();
    if (last_ms < 0) last_ms = 0;
    fps_window_ms = last_ms;
    fps_frames = 0;

    int running = 1;
    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;
        int want_bmp = 0;
        int want_obj = 0;

        /* Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k >= '1' && k <= '6') {
                select_surface((int)(k - '1'));
            } else if (k == 'm' || k == 'M') {
                cur_mode = (cur_mode + 1) % MODE_COUNT;
            } else if (k == 'c' || k == 'C') {
                cur_cmap = (cur_cmap + 1) % CMAP_COUNT;
            } else if (k == ' ') {
                auto_orbit = !auto_orbit;
            } else if (k == 'p' || k == 'P') {
                anim_paused = !anim_paused;
            } else if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
                auto_orbit = 0;
                cam_yaw256 = (cam_yaw256 - 10 * 256) % (360 * 256);
                if (cam_yaw256 < 0) cam_yaw256 += 360 * 256;
            } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                auto_orbit = 0;
                cam_yaw256 = (cam_yaw256 + 10 * 256) % (360 * 256);
            } else if (k == 'w' || k == 'W' || k == 'i' || k == 'I') {
                auto_orbit = 0;
                cam_pitch = ag_clamp(cam_pitch + 6, -45, 85);
            } else if (k == 'x' || k == 'X' || k == 'k' || k == 'K') {
                auto_orbit = 0;
                cam_pitch = ag_clamp(cam_pitch - 6, -45, 85);
            } else if (k == '[') {
                param_freq = ag_clamp(param_freq - 10, 40, 250);
            } else if (k == ']') {
                param_freq = ag_clamp(param_freq + 10, 40, 250);
            } else if (k == '-' || k == '_') {
                param_amp = ag_clamp(param_amp - 10, 20, 200);
            } else if (k == '=' || k == '+') {
                param_amp = ag_clamp(param_amp + 10, 20, 200);
            } else if (k == 'r' || k == 'R') {
                reset_view_for_surface(cur_surf);
            } else if (k == 's' || k == 'S') {
                want_bmp = 1;
            } else if (k == 'e' || k == 'E') {
                want_obj = 1;
            }
        }
        if (!running) break;

        /* Poll mouse click */
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            mx = (int)rx;
            my = (int)ry;
            clicked = 1;
        }

        /* Advance real-time clock, animation phase & auto-orbit */
        long now = vibe_clock_ms();
        if (now < 0) now = last_ms + 20;
        int dt = (int)(now - last_ms);
        last_ms = now;
        if (dt < 1 || dt > 120) dt = 20;

        if (!anim_paused) {
            anim_phase10 = (anim_phase10 + dt * 22) % (6434 * 4 * 10);
        }
        if (auto_orbit) {
            cam_yaw256 = (cam_yaw256 + dt * 5) % (360 * 256);
        }

        ++fps_frames;
        long elapsed = now - fps_window_ms;
        if (elapsed >= 500) {
            stat_fps = ag_clamp((int)(((long long)fps_frames * 1000LL) / elapsed), 1, 999);
            fps_frames = 0;
            fps_window_ms = now;
        }

        int ui_bmp = 0, ui_obj = 0;
        render_studio_frame(clicked, mx, my, &ui_bmp, &ui_obj);
        if (want_bmp || ui_bmp) {
            trigger_bmp_export();
            render_studio_frame(0, 0, 0, (int *)0, (int *)0);
        }
        if (want_obj || ui_obj) {
            trigger_obj_export();
            render_studio_frame(0, 0, 0, (int *)0, (int *)0);
        }

        if (ag_present() < 0) break;
        vibe_sleep(16u);
    }

    return 0;
}
