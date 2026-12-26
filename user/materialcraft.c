/* MaterialCraft — Real-Time Physically-Based Shader & Material Ball Studio
 * Native x86-64 ELF64 graphical application for VibeOS (640x360).
 *
 * 100% freestanding C99, pure integer fixed-point math (Q10), zero libc:
 *  - Linear-space Cook-Torrance GGX microfacet PBR shading + Schlick Fresnel
 *    + Smith visibility + roughness-filtered procedural studio HDRI reflections
 *    + Narkowicz ACES filmic tone mapping + gamma LUT.
 *  - Switchable 3D preview geometries: Sphere, Beveled Cylinder, Rounded Cube.
 *  - Studio cyclorama floor with contact AO + dynamic directional cast shadow.
 *  - 4 analytic procedural micro-bump maps: Checker (weave), Brushed,
 *    Hammered (Voronoi cellular), Dimpled (hexagonal concave bowls).
 *  - 6 instant presets, interactive viewport key-light aiming, Auto-Orbit,
 *    .MAT preset export and 24-bit shaded render .BMP export.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* ============================================================================
 * Layout Constants (640x360 ArtCraft Studio Grid)
 * ============================================================================ */

#define VP_FRAME_X  6
#define VP_FRAME_Y  28
#define VP_FRAME_W  364
#define VP_FRAME_H  274

/* Exact 4:3 (360x270) maps cleanly to 160x120 in ag_save_bmp_region */
#define VP_X        8
#define VP_Y        30
#define VP_W        360
#define VP_H        270

#define TB_X        6
#define TB_Y        306
#define TB_W        364
#define TB_H        30

#define INSP_X      376
#define INSP_Y      28
#define INSP_W      258
#define INSP_H      308

/* ============================================================================
 * Fixed-Point Q10 Math (1024 = 1.0)
 * ============================================================================ */

#define FP          1024
#define FP_SHIFT    10
#define FLOOR_Y     (-1024)

/* Camera: mild studio tripod elevation looking slightly down toward origin */
#define CAM_X       0
#define CAM_Y       440
#define CAM_Z       3300
#define CAM_FOCAL   292

/* Normalized camera basis for CAM=(0,440,3300) -> TARGET=(0,-110,0) */
#define CAM_FWD_Y   (-168)
#define CAM_FWD_Z   (-1010)
#define CAM_UP_Y    1010
#define CAM_UP_Z    (-168)

/* Rounded Cube Y-rotation (34 degrees), half-extent 830 resting on FLOOR_Y */
#define CUBE_COS    849
#define CUBE_SIN    573
#define CUBE_CY     (-194)
#define CYL_CY      (-104)

typedef struct {
    int x;
    int y;
    int z;
} Vec3;

enum {
    SHAPE_SPHERE = 0,
    SHAPE_CYLINDER = 1,
    SHAPE_CUBE = 2,
    SHAPE_COUNT = 3
};

enum {
    BUMP_CHECKER = 0,
    BUMP_BRUSHED = 1,
    BUMP_HAMMERED = 2,
    BUMP_DIMPLED = 3,
    BUMP_COUNT = 4
};

enum {
    ENV_STUDIO = 0,
    ENV_SUNSET = 1,
    ENV_CYBER = 2,
    ENV_COUNT = 3
};

typedef struct {
    const char *name;
    int hue;
    int sat;
    int val;
    int metallic;
    int roughness;
    int bump_type;
    int bump_depth;
    int rim_light;
} MaterialPreset;

static const MaterialPreset mc_presets[6] = {
    { "Brushed Gold",    42, 80, 94,  96, 26, BUMP_BRUSHED,  54, 44 },
    { "Mirror Chrome",  212,  8, 96, 100,  6, BUMP_BRUSHED,   0, 58 },
    { "Matte Clay",      18, 64, 72,   0, 86, BUMP_HAMMERED, 54, 24 },
    { "Emerald Glass",  154, 92, 50,   8,  7, BUMP_DIMPLED,  16, 92 },
    { "Carbon Fiber",   215, 16, 24,  44, 28, BUMP_CHECKER,  82, 54 },
    { "Anodized Cobalt",220, 86, 82,  88, 32, BUMP_BRUSHED,  30, 64 }
};

static const char *const mc_shape_names[SHAPE_COUNT] = {
    "Sphere", "Cylinder", "RndCube"
};

static const char *const mc_shape_ids[SHAPE_COUNT] = {
    "sphere", "cylinder", "rounded_cube"
};

static const char *const mc_bump_names[BUMP_COUNT] = {
    "Checker", "Brushed", "Hammered", "Dimpled"
};

static const char *const mc_bump_ids[BUMP_COUNT] = {
    "checker", "brushed", "hammered", "dimpled"
};

static const char *const mc_env_names[ENV_COUNT] = {
    "Studio", "Sunset", "Cyber"
};

static const char *const mc_env_ids[ENV_COUNT] = {
    "studio", "sunset", "cyber"
};

/* Quarter-wave sine LUT (0..90 deg) in Q10 (0..1024) */
static const unsigned short mc_sin_q10[91] = {
       0,   18,   36,   54,   71,   89,  107,  125,  143,  160,
     178,  195,  213,  230,  248,  265,  282,  299,  316,  333,
     350,  367,  384,  400,  416,  433,  449,  465,  481,  496,
     512,  527,  543,  558,  573,  587,  602,  616,  630,  644,
     658,  672,  685,  698,  711,  724,  737,  749,  761,  773,
     784,  796,  807,  818,  828,  839,  849,  859,  868,  878,
     887,  896,  904,  912,  920,  928,  935,  943,  949,  956,
     962,  968,  974,  979,  984,  989,  994,  998, 1002, 1005,
    1008, 1011, 1014, 1016, 1018, 1020, 1022, 1023, 1023, 1024,
    1024
};

/* Gamma / linear conversion LUTs built once at startup using integer math */
static unsigned short mc_lin_lut[256];     /* sRGB 0..255 -> linear Q10 0..1024 */
static unsigned char  mc_srgb_lut[1025];   /* linear Q10 0..1024 -> sRGB 0..255 */

/* Application state */
typedef struct {
    int preset;         /* 0..5 or -1 for Custom */
    int shape;          /* 0..2 */
    int env;            /* 0..2 */
    int hue;            /* 0..359 */
    int sat;            /* 0..100 */
    int val;            /* 0..100 */
    int metallic;       /* 0..100 */
    int roughness;      /* 5..100 */
    int bump_type;      /* 0..3 */
    int bump_depth;     /* 0..100 */
    int rim_light;      /* 0..100 */
    int light_az;       /* degrees -180..180 */
    int light_el;       /* degrees -20..85 */
    int light_az_mdeg;  /* millidegrees for smooth orbit */
    int orbit;          /* 0 or 1 */
    char status[96];
} StudioState;

/* Frame-invariant precomputed shader parameters */
typedef struct {
    int alb_r, alb_g, alb_b;       /* linear Q10 albedo */
    int f0_r, f0_g, f0_b;          /* linear Q10 base reflectance */
    int met;                       /* Q10 0..1024 */
    int one_minus_met;             /* Q10 0..1024 */
    int rough;                     /* Q10 51..1024 */
    int alpha;                     /* Q10 12..1024 */
    long a2;                       /* Q20 alpha^2 */
    int k_geom;                    /* Q10 Smith k */
    int rim_w;                     /* Q10 0..1024 */
    int bump_type;
    int bump_strength;             /* scaled perturbation gain */
    int env;
    int shape;
    Vec3 light_dir;                /* normalized key light vector */
    Vec3 shadow_dir;               /* normalized shadow ray direction */
    Vec3 fill_dir;                 /* normalized studio fill light */
    Vec3 cube_cam_loc;             /* camera in rounded-cube local space */
    int env_sky_r, env_sky_g, env_sky_b;
    int env_hor_r, env_hor_g, env_hor_b;
    int env_gnd_r, env_gnd_g, env_gnd_b;
} RenderCtx;

static StudioState mc_st;

/* ============================================================================
 * Fast Integer Math Helpers
 * ============================================================================ */

static inline unsigned mc_isqrt(unsigned n) {
    if (n <= 1u) return n;
    unsigned shift = (31u - (unsigned)__builtin_clz(n)) >> 1;
    unsigned x = 1u << (shift + 1u);
    unsigned y = (x + n / x) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

static inline unsigned long mc_isqrt64(unsigned long n) {
    if (n <= 1ul) return n;
    unsigned shift = (63u - (unsigned)__builtin_clzl(n)) >> 1;
    unsigned long x = 1ul << (shift + 1u);
    unsigned long y = (x + n / x) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

static inline int mc_sin(int deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    if (deg <= 90) return (int)mc_sin_q10[deg];
    if (deg <= 180) return (int)mc_sin_q10[180 - deg];
    if (deg <= 270) return -(int)mc_sin_q10[deg - 180];
    return -(int)mc_sin_q10[360 - deg];
}

static inline int mc_cos(int deg) {
    return mc_sin(deg + 90);
}

/* Fast integer sine wave with period 1024 -> [-1024..+1024] */
static inline int mc_sin_q(int phase) {
    int p = phase & 1023;
    int deg = (p * 360) >> 10;
    return mc_sin(deg);
}

static inline int mc_cos_q(int phase) {
    return mc_sin_q(phase + 256);
}

/* Continuous 8-octant integer atan2 returning [0..1023] for full 360 deg */
static inline int mc_atan2_q10(int y, int x) {
    if (x == 0 && y == 0) return 0;
    int ax = ag_abs(x);
    int ay = ag_abs(y);
    int mn = ax < ay ? ax : ay;
    int mx = ax > ay ? ax : ay;
    int r = (mn << 10) / mx;
    int oct = (128 * r + (((45 * r) >> 10) * (1024 - r))) >> 10;
    int a = (ax >= ay) ? oct : (256 - oct);
    if (x < 0) a = 512 - a;
    if (y < 0) a = (1024 - a) & 1023;
    return a;
}

static inline int mc_dot(Vec3 a, Vec3 b) {
    return (int)(((long)a.x * (long)b.x + (long)a.y * (long)b.y +
                  (long)a.z * (long)b.z) >> FP_SHIFT);
}

static inline Vec3 mc_cross(Vec3 a, Vec3 b) {
    Vec3 r;
    r.x = (int)(((long)a.y * (long)b.z - (long)a.z * (long)b.y) >> FP_SHIFT);
    r.y = (int)(((long)a.z * (long)b.x - (long)a.x * (long)b.z) >> FP_SHIFT);
    r.z = (int)(((long)a.x * (long)b.y - (long)a.y * (long)b.x) >> FP_SHIFT);
    return r;
}

static inline Vec3 mc_norm(Vec3 v) {
    unsigned long n2 = (unsigned long)((long)v.x * (long)v.x +
                                       (long)v.y * (long)v.y +
                                       (long)v.z * (long)v.z);
    if (n2 == 0ul) {
        Vec3 z = { 0, 0, FP };
        return z;
    }
    unsigned long len = (n2 <= 0xfffffffful)
                        ? (unsigned long)mc_isqrt((unsigned)n2)
                        : mc_isqrt64(n2);
    if (len == 0ul) len = 1ul;
    Vec3 r;
    r.x = (int)(((long)v.x << FP_SHIFT) / (long)len);
    r.y = (int)(((long)v.y << FP_SHIFT) / (long)len);
    r.z = (int)(((long)v.z << FP_SHIFT) / (long)len);
    return r;
}

static inline int mc_lerp(int a, int b, int t_q10) {
    return a + (int)(((long)(b - a) * (long)t_q10) >> FP_SHIFT);
}

/* Smoothstep in Q10: maps x in [edge0..edge1] smoothly to [0..1024] */
static inline int mc_smoothstep(int edge0, int edge1, int x) {
    if (x <= edge0) return 0;
    if (x >= edge1 || edge1 <= edge0) return FP;
    int t = ((x - edge0) << FP_SHIFT) / (edge1 - edge0);
    int t2 = (t * t) >> FP_SHIFT;
    return (t2 * (3 * FP - 2 * t)) >> FP_SHIFT;
}

/* Build linear <-> sRGB gamma LUTs using pure integer repeated square roots:
 *   x^(1/2.2) ~= x^(29/64) = x^(1/4 + 1/8 + 1/16 + 1/64)  (<0.3% error)
 *   x^2.2     ~= x^(35/16) = x^2 * x^(1/8 + 1/16)         (<0.4% error) */
static void mc_init_luts(void) {
    for (int i = 0; i < 256; ++i) {
        /* x in Q16: 0..65536 */
        unsigned x16 = ((unsigned)i * 65536u + 127u) / 255u;
        unsigned s2  = mc_isqrt(x16 << 16);        /* x^(1/2) in Q16 */
        unsigned s4  = mc_isqrt(s2 << 16);         /* x^(1/4) in Q16 */
        unsigned s8  = mc_isqrt(s4 << 16);         /* x^(1/8) in Q16 */
        unsigned s16 = mc_isqrt(s8 << 16);         /* x^(1/16) in Q16 */
        unsigned long x2 = ((unsigned long)x16 * (unsigned long)x16) >> 16;
        unsigned long x3_16 = ((unsigned long)s8 * (unsigned long)s16) >> 16;
        unsigned long lin16 = (x2 * x3_16) >> 16;
        unsigned lin10 = (unsigned)((lin16 * 1024ul + 32768ul) >> 16);
        if (lin10 > 1024u) lin10 = 1024u;
        mc_lin_lut[i] = (unsigned short)lin10;
    }
    mc_lin_lut[0] = 0;
    mc_lin_lut[255] = 1024;

    for (int i = 0; i <= 1024; ++i) {
        unsigned x16 = (unsigned)i << 6;           /* Q10 -> Q16 */
        unsigned s2  = mc_isqrt(x16 << 16);        /* x^(1/2) */
        unsigned s4  = mc_isqrt(s2 << 16);         /* x^(1/4) */
        unsigned s8  = mc_isqrt(s4 << 16);         /* x^(1/8) */
        unsigned s16 = mc_isqrt(s8 << 16);         /* x^(1/16) */
        unsigned s32 = mc_isqrt(s16 << 16);        /* x^(1/32) */
        unsigned s64 = mc_isqrt(s32 << 16);        /* x^(1/64) */
        unsigned long p = ((unsigned long)s4 * (unsigned long)s8) >> 16;
        p = (p * (unsigned long)s16) >> 16;
        p = (p * (unsigned long)s64) >> 16;
        unsigned v8 = (unsigned)((p * 255ul + 32768ul) >> 16);
        if (v8 > 255u) v8 = 255u;
        mc_srgb_lut[i] = (unsigned char)v8;
    }
    mc_srgb_lut[0] = 0;
    mc_srgb_lut[1024] = 255;
}

/* Exact Narkowicz ACES Filmic tone mapping in pure 64-bit integer math */
static inline unsigned char mc_tonemap_srgb(int lin_q10) {
    if (lin_q10 <= 0) return 0;
    long x = (long)lin_q10;
    if (x > 16384L) x = 16384L;
    long num = x * (251L * x + 3072L);
    long den = x * (243L * x + 60416L) + 14680064L;
    int mapped = (int)((num << 10) / den);
    mapped = ag_clamp(mapped, 0, 1024);
    return mc_srgb_lut[mapped];
}

/* ============================================================================
 * Procedural Micro-Bump Normal Perturbation (4 Analytic Patterns)
 * ============================================================================ */

static inline unsigned mc_hash2(int x, int y) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

/* Returns analytic surface height gradient (gu, gv) roughly in [-512..+512].
 * Input u, v are in Q10 units (0..1023 = one nominal wrap). */
static void mc_bump_grad(int pattern, int u, int v, int *out_gu, int *out_gv) {
    if (pattern == BUMP_CHECKER) {
        /* Woven carbon-fiber / beveled micro-checker twill */
        int su = u * 18;
        int sv = v * 18;
        int iu = su >> 10;
        int iv = sv >> 10;
        int fu = su & 1023;
        int fv = sv & 1023;
        int parity = (iu ^ iv) & 1;

        int gu = 0, gv = 0;
        /* Crisp 45-degree chamfered tile border */
        int bevel = 190;
        int sign = parity ? 1 : -1;
        if (fu < bevel) gu += sign * 420;
        else if (fu > 1023 - bevel) gu -= sign * 420;
        if (fv < bevel) gv += sign * 420;
        else if (fv > 1023 - bevel) gv -= sign * 420;

        /* Directional micro-weave fiber ridges inside each tile */
        if (parity == 0) {
            gu += (mc_cos_q(fu * 3) * 320) >> 10;
            gv += (mc_cos_q(fv) * 110) >> 10;
        } else {
            gv += (mc_cos_q(fv * 3) * 320) >> 10;
            gu += (mc_cos_q(fu) * 110) >> 10;
        }
        *out_gu = ag_clamp(gu, -512, 512);
        *out_gv = ag_clamp(gv, -512, 512);
        return;
    }

    if (pattern == BUMP_BRUSHED) {
        /* Seamless 360-deg lathe-turned anisotropic fine brushed metal:
         * pure V-indexed micro-grooves + periodic U modulation (ZERO seam!). */
        int sv1 = (v * 42) >> 10;
        int fv1 = (v * 42) & 1023;
        int sv2 = (v * 113) >> 10;
        int fv2 = (v * 113) & 1023;

        int h0 = (int)(mc_hash2(17, sv1) & 1023u) - 512;
        int h1 = (int)(mc_hash2(17, sv1 + 1) & 1023u) - 512;
        int g0 = (int)(mc_hash2(73, sv2) & 1023u) - 512;
        int g1 = (int)(mc_hash2(73, sv2 + 1) & 1023u) - 512;

        /* Smoothstep derivative along V creates fine anisotropic lathe bands */
        int dw1 = (fv1 * (1024 - fv1)) >> 10;
        int dw2 = (fv2 * (1024 - fv2)) >> 10;
        int gv = (((h1 - h0) * dw1) >> 7) + (((g1 - g0) * dw2) >> 7);
        /* Periodic U modulation keeps streaks subtle and 100% seamless */
        int u_mod = 768 + (mc_sin_q(u * 2 + (sv1 * 53)) >> 2);
        gv = (gv * u_mod) >> 10;
        gv += (mc_cos_q(v * 76) * 210) >> 10;
        int gu = (mc_cos_q(u * 3 + (v * 17)) * 42) >> 10;

        *out_gu = ag_clamp(gu, -512, 512);
        *out_gv = ag_clamp(gv, -512, 512);
        return;
    }

    if (pattern == BUMP_HAMMERED) {
        /* Hand-forged metal Voronoi cellular dimple facets (3x3 cell search) */
        int su = u * 12;
        int sv = v * 12;
        int gx = su >> 10;
        int gy = sv >> 10;
        int fx = su & 1023;
        int fy = sv & 1023;

        int best_d2 = 0x7fffffff;
        int best_dx = 0, best_dy = 0;
        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                int cx_cell = gx + dx;
                int cy_cell = gy + dy;
                unsigned h = mc_hash2(cx_cell & 15, cy_cell & 15);
                int jx = 180 + (int)(h & 511u) + ((int)((h >> 9) & 127u));
                int jy = 180 + (int)((h >> 16) & 511u) + ((int)((h >> 25) & 127u));
                int px = (dx << 10) + jx - fx;
                int py = (dy << 10) + jy - fy;
                int d2 = (px * px + py * py) >> 6;
                if (d2 < best_d2) {
                    best_d2 = d2;
                    best_dx = -px; /* point - cell_center */
                    best_dy = -py;
                }
            }
        }
        /* Analytic gradient of concave hammered bowl */
        *out_gu = ag_clamp((best_dx * 5) >> 2, -512, 512);
        *out_gv = ag_clamp((best_dy * 5) >> 2, -512, 512);
        return;
    }

    /* BUMP_DIMPLED: Staggered hexagonal precision circular dimple grid */
    int su = u * 16;
    int sv = v * 14;
    int gy = sv >> 10;
    if (gy & 1) su += 512;
    int fu = (su & 1023) - 512;
    int fv = (sv & 1023) - 512;
    int r2 = fu * fu + fv * fv;
    /* Dimple radius = 385 (r2_max = 148225) */
    if (r2 < 148225) {
        *out_gu = ag_clamp((fu * 14) >> 3, -512, 512);
        *out_gv = ag_clamp((fv * 14) >> 3, -512, 512);
    } else {
        *out_gu = 0;
        *out_gv = 0;
    }
}

/* ============================================================================
 * Procedural Studio Environment HDRI Dome (3 Selectable Environments)
 * ============================================================================ */

static void mc_sample_env(const RenderCtx *ctx, Vec3 r,
                          int *out_r, int *out_g, int *out_b) {
    int ry = ag_clamp(r.y, -FP, FP);
    int rough = ctx->rough;

    /* Base smooth vertical studio sky -> horizon -> floor gradient */
    int er, eg, eb;
    if (ry >= 0) {
        /* Horizon to zenith */
        int t = mc_smoothstep(0, 760, ry);
        er = mc_lerp(ctx->env_hor_r, ctx->env_sky_r, t);
        eg = mc_lerp(ctx->env_hor_g, ctx->env_sky_g, t);
        eb = mc_lerp(ctx->env_hor_b, ctx->env_sky_b, t);
    } else {
        /* Horizon down to dark studio floor */
        int t = mc_smoothstep(0, 560, -ry);
        er = mc_lerp(ctx->env_hor_r, ctx->env_gnd_r, t);
        eg = mc_lerp(ctx->env_hor_g, ctx->env_gnd_g, t);
        eb = mc_lerp(ctx->env_hor_b, ctx->env_gnd_b, t);
    }

    /* Luminous horizon studio strip (blurs gracefully with roughness) */
    int hor_half = 85 + ((rough * 260) >> 10);
    int abs_y = ag_abs(ry);
    if (abs_y < hor_half) {
        int ht = FP - ((abs_y << FP_SHIFT) / hor_half);
        int h2 = (ht * ht) >> FP_SHIFT;
        int hgain = (h2 * (FP - ((rough * 620) >> 10))) >> FP_SHIFT;
        if (ctx->env == ENV_STUDIO) {
            er += (hgain * 540) >> 10;
            eg += (hgain * 610) >> 10;
            eb += (hgain * 740) >> 10;
        } else if (ctx->env == ENV_SUNSET) {
            er += (hgain * 1250) >> 10;
            eg += (hgain * 640) >> 10;
            eb += (hgain * 240) >> 10;
        } else {
            er += (hgain * 180) >> 10;
            eg += (hgain * 920) >> 10;
            eb += (hgain * 1180) >> 10;
        }
    }

    /* Overhead rectangular Studio Softbox Panels (create authentic curved
     * specular studio reflections on Chrome, Gold, Glass & Cobalt!) */
    int blur_edge = 70 + ((rough * 380) >> 10);
    int sharp_gain = FP - ((rough * 680) >> 10);
    if (sharp_gain < 140) sharp_gain = 140;

    if (ry > 120) {
        /* Softbox 1: Main overhead-left studio light bank */
        int bx1 = mc_smoothstep(-760 - blur_edge, -760 + blur_edge, r.x) *
                  (FP - mc_smoothstep(180 - blur_edge, 180 + blur_edge, r.x)) >> 10;
        int by1 = mc_smoothstep(340 - blur_edge, 340 + blur_edge, ry) *
                  (FP - mc_smoothstep(860 - blur_edge, 860 + blur_edge, ry)) >> 10;
        int sb1 = (((bx1 * by1) >> 10) * sharp_gain) >> 10;

        /* Softbox 2: Rim-right vertical studio strip light */
        int bx2 = mc_smoothstep(420 - blur_edge, 420 + blur_edge, r.x) *
                  (FP - mc_smoothstep(880 - blur_edge, 880 + blur_edge, r.x)) >> 10;
        int by2 = mc_smoothstep(180 - blur_edge, 180 + blur_edge, ry) *
                  (FP - mc_smoothstep(740 - blur_edge, 740 + blur_edge, ry)) >> 10;
        int sb2 = (((bx2 * by2) >> 10) * sharp_gain) >> 10;

        if (ctx->env == ENV_STUDIO) {
            er += (sb1 * 1850 + sb2 * 980) >> 10;
            eg += (sb1 * 1900 + sb2 * 1120) >> 10;
            eb += (sb1 * 2020 + sb2 * 1380) >> 10;
        } else if (ctx->env == ENV_SUNSET) {
            er += (sb1 * 2200 + sb2 * 900) >> 10;
            eg += (sb1 * 1550 + sb2 * 640) >> 10;
            eb += (sb1 * 920  + sb2 * 1050) >> 10;
        } else {
            er += (sb1 * 480  + sb2 * 1920) >> 10;
            eg += (sb1 * 1880 + sb2 * 380) >> 10;
            eb += (sb1 * 2250 + sb2 * 1760) >> 10;
        }
    }

    /* Reflection of interactive key light lamp in environment dome */
    int rdl = mc_dot(r, ctx->light_dir);
    int lamp_lo = 940 - ((rough * 340) >> 10);
    if (rdl > lamp_lo) {
        int lt = mc_smoothstep(lamp_lo, 1022, rdl);
        int lg = (((lt * lt) >> 10) * sharp_gain) >> 10;
        er += (lg * 1600) >> 10;
        eg += (lg * 1520) >> 10;
        eb += (lg * 1380) >> 10;
    }

    /* Subtle glossy studio floor grid reflection (only visible on mirror-smooth
     * surfaces like Mirror Chrome & Emerald Glass; blurs out cleanly on satin!) */
    if (ry < -140 && rough < 220) {
        int fx = (r.x << 9) / (-ry);
        int fz = (r.z << 9) / (-ry);
        int gx = ag_abs(fx) & 255;
        int gz = ag_abs(fz) & 255;
        int on_line = (gx < 18 || gx > 238 || gz < 18 || gz > 238);
        int mirror_w = 220 - rough;
        int dist_fade = mc_smoothstep(-140, -680, ry);
        int line_gain = (((mirror_w * mirror_w) >> 8) * dist_fade) >> 10;
        if (on_line) {
            er += (line_gain * 5) >> 3;
            eg += (line_gain * 6) >> 3;
            eb += (line_gain * 8) >> 3;
        }
    }

    *out_r = er;
    *out_g = eg;
    *out_b = eb;
}

/* ============================================================================
 * 3D Geometries & Exact SDF / Analytic Intersections
 * ============================================================================ */

static inline int mc_sdf_cylinder(Vec3 p) {
    int py = p.y - CYL_CY;
    unsigned r2 = (unsigned)((long)p.x * (long)p.x + (long)p.z * (long)p.z);
    int rh = (int)mc_isqrt(r2);
    int dx = rh - 740;
    int dy = ag_abs(py) - 816;
    int ox = dx > 0 ? dx : 0;
    int oy = dy > 0 ? dy : 0;
    int out_d = (int)mc_isqrt((unsigned)(ox * ox + oy * oy));
    int in_d = ag_min(ag_max(dx, dy), 0);
    return out_d + in_d - 104;
}

static inline Vec3 mc_world_to_cube(Vec3 p) {
    int py = p.y - CUBE_CY;
    Vec3 r;
    r.x = (p.x * CUBE_COS + p.z * CUBE_SIN) >> FP_SHIFT;
    r.y = py;
    r.z = (-p.x * CUBE_SIN + p.z * CUBE_COS) >> FP_SHIFT;
    return r;
}

static inline Vec3 mc_dir_world_to_cube(Vec3 d) {
    Vec3 r;
    r.x = (d.x * CUBE_COS + d.z * CUBE_SIN) >> FP_SHIFT;
    r.y = d.y;
    r.z = (-d.x * CUBE_SIN + d.z * CUBE_COS) >> FP_SHIFT;
    return r;
}

static inline Vec3 mc_dir_cube_to_world(Vec3 d) {
    Vec3 r;
    r.x = (d.x * CUBE_COS - d.z * CUBE_SIN) >> FP_SHIFT;
    r.y = d.y;
    r.z = (d.x * CUBE_SIN + d.z * CUBE_COS) >> FP_SHIFT;
    return r;
}

static inline int mc_sdf_cube_local(Vec3 p) {
    int qx = ag_abs(p.x) - 650;
    int qy = ag_abs(p.y) - 650;
    int qz = ag_abs(p.z) - 650;
    int ox = qx > 0 ? qx : 0;
    int oy = qy > 0 ? qy : 0;
    int oz = qz > 0 ? qz : 0;
    int out_d = (int)mc_isqrt((unsigned)(ox * ox + oy * oy + oz * oz));
    int in_d = ag_min(ag_max(qx, ag_max(qy, qz)), 0);
    return out_d + in_d - 180;
}

static inline int mc_shape_sdf_world(int shape, Vec3 p) {
    if (shape == SHAPE_SPHERE) {
        unsigned long r2 = (unsigned long)((long)p.x * (long)p.x +
                                           (long)p.y * (long)p.y +
                                           (long)p.z * (long)p.z);
        int r = (r2 <= 0xfffffffful) ? (int)mc_isqrt((unsigned)r2)
                                     : (int)mc_isqrt64(r2);
        return r - FP;
    }
    if (shape == SHAPE_CYLINDER) {
        return mc_sdf_cylinder(p);
    }
    return mc_sdf_cube_local(mc_world_to_cube(p));
}

/* Ray-sphere bounding test around (0, cy, 0) with radius rad */
static inline int mc_bound_sphere(Vec3 o, Vec3 d, int cy, int rad,
                                  int *t_enter, int *t_exit) {
    Vec3 oc = { o.x, o.y - cy, o.z };
    long b = ((long)oc.x * (long)d.x + (long)oc.y * (long)d.y +
              (long)oc.z * (long)d.z) >> FP_SHIFT;
    long c = (((long)oc.x * (long)oc.x + (long)oc.y * (long)oc.y +
               (long)oc.z * (long)oc.z) - (long)rad * (long)rad) >> FP_SHIFT;
    long disc = ((b * b) >> FP_SHIFT) - c;
    if (disc < 0L) return 0;
    long sq = (long)mc_isqrt64((unsigned long)(disc << FP_SHIFT));
    int t0 = (int)(-b - sq);
    int t1 = (int)(-b + sq);
    if (t1 <= 0) return 0;
    if (t0 < 0) t0 = 0;
    *t_enter = t0;
    *t_exit = t1;
    return 1;
}

typedef struct {
    Vec3 pos;
    Vec3 norm;
    Vec3 tang;
    Vec3 bitang;
    int u;
    int v;
    int bump_fade; /* Q10 fade near UV singularities */
} HitInfo;

static int mc_trace_object(const RenderCtx *ctx, Vec3 cam, Vec3 dir, HitInfo *hit) {
    if (ctx->shape == SHAPE_SPHERE) {
        int t0, t1;
        if (!mc_bound_sphere(cam, dir, 0, FP, &t0, &t1)) return 0;
        Vec3 p;
        p.x = cam.x + ((t0 * dir.x) >> FP_SHIFT);
        p.y = cam.y + ((t0 * dir.y) >> FP_SHIFT);
        p.z = cam.z + ((t0 * dir.z) >> FP_SHIFT);
        Vec3 n = mc_norm(p);

        unsigned h2 = (unsigned)((long)p.x * (long)p.x + (long)p.z * (long)p.z);
        int horiz = (int)mc_isqrt(h2);
        /* Place atan2 wrap seam at back (-Z) so front silhouette is 100% seamless */
        int u = mc_atan2_q10(-p.x, -p.z);
        int lat = (mc_atan2_q10(p.y, horiz) + 256) & 1023;
        int v = lat << 1;

        Vec3 t;
        if (horiz > 12) {
            t.x = (p.z << FP_SHIFT) / horiz;
            t.y = 0;
            t.z = (-p.x << FP_SHIFT) / horiz;
        } else {
            t.x = FP; t.y = 0; t.z = 0;
        }
        Vec3 b = mc_cross(n, t);

        hit->pos = p;
        hit->norm = n;
        hit->tang = t;
        hit->bitang = b;
        hit->u = u;
        hit->v = v;
        if (ctx->bump_type == BUMP_BRUSHED) {
            hit->bump_fade = FP;
        } else {
            /* Gentle polar fade to avoid pinching right at top pole cap */
            int ay = ag_abs(n.y);
            hit->bump_fade = (ay > 940) ? ag_clamp((1024 - ay) * 12, 0, FP) : FP;
        }
        return 1;
    }

    if (ctx->shape == SHAPE_CYLINDER) {
        int t0, t1;
        if (!mc_bound_sphere(cam, dir, CYL_CY, 1300, &t0, &t1)) return 0;
        int t = t0;
        Vec3 p = { 0, 0, 0 };
        int found = 0;
        for (int step = 0; step < 28; ++step) {
            p.x = cam.x + ((t * dir.x) >> FP_SHIFT);
            p.y = cam.y + ((t * dir.y) >> FP_SHIFT);
            p.z = cam.z + ((t * dir.z) >> FP_SHIFT);
            int d = mc_sdf_cylinder(p);
            if (d <= 2) { found = 1; break; }
            t += d;
            if (t > t1) break;
        }
        if (!found) return 0;

        /* Exact analytic normal for beveled cylinder */
        int py = p.y - CYL_CY;
        int rh = (int)mc_isqrt((unsigned)((long)p.x * (long)p.x +
                                          (long)p.z * (long)p.z));
        int dx = rh - 740;
        int dy = ag_abs(py) - 816;
        int rx = rh > 6 ? ((p.x << FP_SHIFT) / rh) : FP;
        int rz = rh > 6 ? ((p.z << FP_SHIFT) / rh) : 0;
        int sy = py >= 0 ? FP : -FP;

        Vec3 n;
        if (dx > 0 || dy > 0) {
            int ox = dx > 0 ? dx : 0;
            int oy = dy > 0 ? dy : 0;
            n.x = (ox * rx) >> FP_SHIFT;
            n.y = (oy * sy) >> FP_SHIFT;
            n.z = (ox * rz) >> FP_SHIFT;
            n = mc_norm(n);
        } else if (dx > dy) {
            n.x = rx; n.y = 0; n.z = rz;
        } else {
            n.x = 0; n.y = sy; n.z = 0;
        }

        Vec3 tang;
        int u, v;
        if (ag_abs(n.y) < 760) {
            u = mc_atan2_q10(-p.x, -p.z);
            v = ((py + 920) * 555) >> FP_SHIFT;
            tang.x = rz; tang.y = 0; tang.z = -rx;
        } else if (ctx->bump_type == BUMP_BRUSHED) {
            /* Concentric lathe-turned circular brushing on top cap */
            u = mc_atan2_q10(-p.x, -p.z);
            v = rh;
            tang.x = rz; tang.y = 0; tang.z = -rx;
        } else {
            u = (p.x + 1024) >> 1;
            v = (p.z + 1024) >> 1;
            tang.x = FP; tang.y = 0; tang.z = 0;
        }
        /* Gram-Schmidt orthonormalize T against N across beveled rims */
        int ndt = mc_dot(n, tang);
        tang.x -= (ndt * n.x) >> FP_SHIFT;
        tang.y -= (ndt * n.y) >> FP_SHIFT;
        tang.z -= (ndt * n.z) >> FP_SHIFT;
        tang = mc_norm(tang);
        Vec3 bitang = mc_cross(n, tang);

        hit->pos = p;
        hit->norm = n;
        hit->tang = tang;
        hit->bitang = bitang;
        hit->u = u;
        hit->v = v;
        hit->bump_fade = FP;
        return 1;
    }

    /* SHAPE_CUBE: Rounded Cube resting flat on floor, rotated 34 deg on Y */
    int t0, t1;
    if (!mc_bound_sphere(cam, dir, CUBE_CY, 1480, &t0, &t1)) return 0;

    Vec3 o_loc = ctx->cube_cam_loc;
    Vec3 d_loc = mc_dir_world_to_cube(dir);
    int t = t0;
    Vec3 pl = { 0, 0, 0 };
    int found = 0;
    for (int step = 0; step < 28; ++step) {
        pl.x = o_loc.x + ((t * d_loc.x) >> FP_SHIFT);
        pl.y = o_loc.y + ((t * d_loc.y) >> FP_SHIFT);
        pl.z = o_loc.z + ((t * d_loc.z) >> FP_SHIFT);
        int d = mc_sdf_cube_local(pl);
        if (d <= 2) { found = 1; break; }
        t += d;
        if (t > t1) break;
    }
    if (!found) return 0;

    /* Exact analytic local normal for rounded box */
    int qx = ag_abs(pl.x) - 650;
    int qy = ag_abs(pl.y) - 650;
    int qz = ag_abs(pl.z) - 650;
    int ox = qx > 0 ? qx : 0;
    int oy = qy > 0 ? qy : 0;
    int oz = qz > 0 ? qz : 0;

    Vec3 nl;
    if (ox > 0 || oy > 0 || oz > 0) {
        nl.x = pl.x >= 0 ? ox : -ox;
        nl.y = pl.y >= 0 ? oy : -oy;
        nl.z = pl.z >= 0 ? oz : -oz;
        nl = mc_norm(nl);
    } else if (qx >= qy && qx >= qz) {
        nl.x = pl.x >= 0 ? FP : -FP; nl.y = 0; nl.z = 0;
    } else if (qy >= qz) {
        nl.x = 0; nl.y = pl.y >= 0 ? FP : -FP; nl.z = 0;
    } else {
        nl.x = 0; nl.y = 0; nl.z = pl.z >= 0 ? FP : -FP;
    }

    /* Triplanar face UV + local tangent */
    int ax = ag_abs(nl.x), ay = ag_abs(nl.y), az = ag_abs(nl.z);
    int u, v;
    Vec3 tl;
    if (ay >= ax && ay >= az) {
        u = (pl.x + 1024) >> 1;
        v = (pl.z + 1024) >> 1;
        tl.x = FP; tl.y = 0; tl.z = 0;
    } else if (ax >= az) {
        u = (pl.z + 1024) >> 1;
        v = (pl.y + 1024) >> 1;
        tl.x = 0; tl.y = 0; tl.z = FP;
    } else {
        u = (pl.x + 1024) >> 1;
        v = (pl.y + 1024) >> 1;
        tl.x = FP; tl.y = 0; tl.z = 0;
    }

    Vec3 n = mc_dir_cube_to_world(nl);
    Vec3 tang = mc_dir_cube_to_world(tl);
    int ndt = mc_dot(n, tang);
    tang.x -= (ndt * n.x) >> FP_SHIFT;
    tang.y -= (ndt * n.y) >> FP_SHIFT;
    tang.z -= (ndt * n.z) >> FP_SHIFT;
    tang = mc_norm(tang);
    Vec3 bitang = mc_cross(n, tang);

    Vec3 pw;
    pw.x = cam.x + ((t * dir.x) >> FP_SHIFT);
    pw.y = cam.y + ((t * dir.y) >> FP_SHIFT);
    pw.z = cam.z + ((t * dir.z) >> FP_SHIFT);

    hit->pos = pw;
    hit->norm = n;
    hit->tang = tang;
    hit->bitang = bitang;
    hit->u = u;
    hit->v = v;
    hit->bump_fade = FP;
    return 1;
}

/* ============================================================================
 * Linear Cook-Torrance GGX PBR Shading + Studio Floor & Backdrop
 * ============================================================================ */

static unsigned mc_shade_surface(const RenderCtx *ctx, const HitInfo *hit, Vec3 view) {
    Vec3 n = hit->norm;

    /* Apply procedural micro-bump normal perturbation */
    if (ctx->bump_strength > 0 && hit->bump_fade > 0) {
        int gu = 0, gv = 0;
        mc_bump_grad(ctx->bump_type, hit->u, hit->v, &gu, &gv);
        int gain = (ctx->bump_strength * hit->bump_fade) >> FP_SHIFT;
        int du = (gu * gain) >> 10;
        int dv = (gv * gain) >> 10;
        n.x -= (du * hit->tang.x + dv * hit->bitang.x) >> FP_SHIFT;
        n.y -= (du * hit->tang.y + dv * hit->bitang.y) >> FP_SHIFT;
        n.z -= (du * hit->tang.z + dv * hit->bitang.z) >> FP_SHIFT;
        n = mc_norm(n);
    }

    int ndv = mc_dot(n, view);
    if (ndv < 16) ndv = 16;

    int out_r = 0, out_g = 0, out_b = 0;

    /* 1. Direct Key Light: Cook-Torrance GGX Specular + Lambertian Diffuse */
    int ndl = mc_dot(n, ctx->light_dir);
    if (ndl > 0) {
        Vec3 h;
        h.x = ctx->light_dir.x + view.x;
        h.y = ctx->light_dir.y + view.y;
        h.z = ctx->light_dir.z + view.z;
        h = mc_norm(h);

        int ndh = mc_dot(n, h);
        if (ndh < 0) ndh = 0;
        int vdh = mc_dot(view, h);
        if (vdh < 0) vdh = 0;

        /* GGX / Trowbridge-Reitz Normal Distribution Function */
        long ndh2 = (long)ndh * (long)ndh;
        long term = (1048576L - ndh2) + ((ndh2 * ctx->a2) >> 20);
        long denom = term * term;
        long d_val = denom > 0L ? ((ctx->a2 << 28) / denom) : 12288L;
        if (d_val > 12288L) d_val = 12288L;

        /* Smith-Schlick Geometry Visibility Term */
        int gv = ((ndv * (FP - ctx->k_geom)) >> FP_SHIFT) + ctx->k_geom;
        int gl = ((ndl * (FP - ctx->k_geom)) >> FP_SHIFT) + ctx->k_geom;
        long vis = 268435456L / ((long)gv * (long)gl + 1L);

        long spec_l = (((d_val * vis) >> FP_SHIFT) * (long)ndl) >> FP_SHIFT;
        if (spec_l > 8192L) spec_l = 8192L;
        int spec_s = (int)spec_l;

        /* Exact Schlick Fresnel F(V, H) */
        int om = FP - vdh;
        int om2 = (om * om) >> FP_SHIFT;
        int om5 = (((om2 * om2) >> FP_SHIFT) * om) >> FP_SHIFT;
        int fr = ctx->f0_r + (((FP - ctx->f0_r) * om5) >> FP_SHIFT);
        int fg = ctx->f0_g + (((FP - ctx->f0_g) * om5) >> FP_SHIFT);
        int fb = ctx->f0_b + (((FP - ctx->f0_b) * om5) >> FP_SHIFT);

        /* Energy-conserving diffuse factor kD = (1 - F) * (1 - metallic) */
        int f_avg = (fr + fg + fb) / 3;
        int kd = ((FP - f_avg) * ctx->one_minus_met) >> FP_SHIFT;
        /* Lambert / pi (~326/1024) */
        int diff_s = (((ndl * kd) >> FP_SHIFT) * 326) >> FP_SHIFT;

        /* Studio key light radiance (warm-neutral ~2.6x HDR) */
        int kr = 2680, kg = 2580, kb = 2440;
        if (ctx->env == ENV_SUNSET) {
            kr = 2960; kg = 2320; kb = 1780;
        } else if (ctx->env == ENV_CYBER) {
            kr = 2200; kg = 2640; kb = 2980;
        }

        int dr = (diff_s * ctx->alb_r) >> FP_SHIFT;
        int dg = (diff_s * ctx->alb_g) >> FP_SHIFT;
        int db = (diff_s * ctx->alb_b) >> FP_SHIFT;

        int sr = (spec_s * fr) >> FP_SHIFT;
        int sg = (spec_s * fg) >> FP_SHIFT;
        int sb = (spec_s * fb) >> FP_SHIFT;

        out_r += ((dr + sr) * kr) >> FP_SHIFT;
        out_g += ((dg + sg) * kg) >> FP_SHIFT;
        out_b += ((db + sb) * kb) >> FP_SHIFT;
    }

    /* 2. Soft Cool Studio Fill Light (sculpts shadow side relief) */
    int ndf = mc_dot(n, ctx->fill_dir);
    if (ndf > 0) {
        int df = (((ndf * ctx->one_minus_met) >> FP_SHIFT) * 210) >> FP_SHIFT;
        out_r += ((df * ctx->alb_r) >> FP_SHIFT) * 540 >> FP_SHIFT;
        out_g += ((df * ctx->alb_g) >> FP_SHIFT) * 640 >> FP_SHIFT;
        out_b += ((df * ctx->alb_b) >> FP_SHIFT) * 820 >> FP_SHIFT;
    }

    /* 3. Image-Based Lighting: Specular Environment Reflection + Hemisphere Ambient */
    int two_ndv = ndv << 1;
    Vec3 refl;
    refl.x = ((two_ndv * n.x) >> FP_SHIFT) - view.x;
    refl.y = ((two_ndv * n.y) >> FP_SHIFT) - view.y;
    refl.z = ((two_ndv * n.z) >> FP_SHIFT) - view.z;

    int er, eg, eb;
    mc_sample_env(ctx, refl, &er, &eg, &eb);

    /* Lagarde roughness-attenuated Fresnel for IBL */
    int omv = FP - ndv;
    int omv2 = (omv * omv) >> FP_SHIFT;
    int omv5 = (((omv2 * omv2) >> FP_SHIFT) * omv) >> FP_SHIFT;
    int inv_r = FP - ctx->rough;
    int mfr = inv_r > ctx->f0_r ? inv_r : ctx->f0_r;
    int mfg = inv_r > ctx->f0_g ? inv_r : ctx->f0_g;
    int mfb = inv_r > ctx->f0_b ? inv_r : ctx->f0_b;
    int fer = ctx->f0_r + (((mfr - ctx->f0_r) * omv5) >> FP_SHIFT);
    int feg = ctx->f0_g + (((mfg - ctx->f0_g) * omv5) >> FP_SHIFT);
    int feb = ctx->f0_b + (((mfb - ctx->f0_b) * omv5) >> FP_SHIFT);

    int env_atten = FP - (ctx->rough >> 2);
    out_r += (((er * fer) >> FP_SHIFT) * env_atten) >> FP_SHIFT;
    out_g += (((eg * feg) >> FP_SHIFT) * env_atten) >> FP_SHIFT;
    out_b += (((eb * feb) >> FP_SHIFT) * env_atten) >> FP_SHIFT;

    /* Diffuse Hemisphere Ambient IBL */
    int fe_avg = (fer + feg + feb) / 3;
    int kd_env = ((FP - fe_avg) * ctx->one_minus_met) >> FP_SHIFT;
    int sky_t = (n.y + FP) >> 1;
    int amb_r = mc_lerp(ctx->env_gnd_r, ctx->env_sky_r, sky_t);
    int amb_g = mc_lerp(ctx->env_gnd_g, ctx->env_sky_g, sky_t);
    int amb_b = mc_lerp(ctx->env_gnd_b, ctx->env_sky_b, sky_t);
    out_r += (((ctx->alb_r * amb_r) >> FP_SHIFT) * kd_env) >> FP_SHIFT;
    out_g += (((ctx->alb_g * amb_g) >> FP_SHIFT) * kd_env) >> FP_SHIFT;
    out_b += (((ctx->alb_b * amb_b) >> FP_SHIFT) * kd_env) >> FP_SHIFT;

    /* 4. Interactive Studio Rim Light (Fresnel edge backlight) */
    if (ctx->rim_w > 0) {
        int edge3 = (omv2 * omv) >> FP_SHIFT;
        int back = ag_clamp(560 + (n.y >> 1) - (ndl >> 2), 260, FP);
        int rim_s = ((((edge3 * back) >> FP_SHIFT) * ctx->rim_w) >> FP_SHIFT);
        rim_s = (rim_s * 1480) >> FP_SHIFT;

        /* Blend cool studio rim with material tint (jewel glow on glossy dielectrics) */
        int tint = (ctx->met > 400) ? 580 : ((ctx->rough < 260) ? 540 : 220);
        int rr = mc_lerp(860, ctx->alb_r + 180, tint);
        int rg = mc_lerp(960, ctx->alb_g + 180, tint);
        int rb = mc_lerp(1140, ctx->alb_b + 180, tint);

        out_r += (rim_s * rr) >> FP_SHIFT;
        out_g += (rim_s * rg) >> FP_SHIFT;
        out_b += (rim_s * rb) >> FP_SHIFT;
    }

    /* 5. Filmic ACES Tone Map + Linear->sRGB LUT */
    unsigned r8 = mc_tonemap_srgb(out_r);
    unsigned g8 = mc_tonemap_srgb(out_g);
    unsigned b8 = mc_tonemap_srgb(out_b);
    return (r8 << 16) | (g8 << 8) | b8;
}

/* Studio infinity cyclorama backdrop + floor plane with contact AO & cast shadow */
static unsigned mc_shade_studio_bg(const RenderCtx *ctx, Vec3 cam, Vec3 dir,
                                   int px, int py) {
    /* Smooth cyclorama studio wall gradient + subtle key-light backdrop glow */
    int vt = (py << FP_SHIFT) / VP_H;
    int bg_r, bg_g, bg_b;
    if (ctx->env == ENV_STUDIO) {
        bg_r = mc_lerp(36, 16, vt);
        bg_g = mc_lerp(46, 22, vt);
        bg_b = mc_lerp(66, 36, vt);
    } else if (ctx->env == ENV_SUNSET) {
        bg_r = mc_lerp(56, 24, vt);
        bg_g = mc_lerp(36, 18, vt);
        bg_b = mc_lerp(44, 28, vt);
    } else {
        bg_r = mc_lerp(20, 12, vt);
        bg_g = mc_lerp(30, 16, vt);
        bg_b = mc_lerp(58, 36, vt);
    }

    /* Subtle studio cyclorama spotlight following key light horizontally */
    int sp_cx = VP_W / 2 + ((ctx->light_dir.x * 75) >> FP_SHIFT);
    int sp_cy = VP_H / 2 - 22 - ((ctx->light_dir.y * 35) >> FP_SHIFT);
    int sdx = px - sp_cx;
    int sdy = py - sp_cy;
    int sd2 = (sdx * sdx + sdy * sdy) >> 6;
    if (sd2 < 520) {
        int glow = ((520 - sd2) * (520 - sd2)) / 2704; /* 0..100 */
        if (ctx->env == ENV_SUNSET) {
            bg_r += (glow * 42) / 100;
            bg_g += (glow * 24) / 100;
            bg_b += (glow * 14) / 100;
        } else if (ctx->env == ENV_CYBER) {
            bg_r += (glow * 14) / 100;
            bg_g += (glow * 34) / 100;
            bg_b += (glow * 46) / 100;
        } else {
            bg_r += (glow * 24) / 100;
            bg_g += (glow * 30) / 100;
            bg_b += (glow * 40) / 100;
        }
    }

    /* Floor plane intersection at y = FLOOR_Y (-1024) */
    if (dir.y < -12) {
        int t_floor = ((FLOOR_Y - cam.y) << FP_SHIFT) / dir.y;
        if (t_floor > 0 && t_floor < 14000) {
            int fx = cam.x + ((t_floor * dir.x) >> FP_SHIFT);
            int fz = cam.z + ((t_floor * dir.z) >> FP_SHIFT);
            unsigned r2 = (unsigned)((long)fx * (long)fx + (long)fz * (long)fz);
            int dist = (int)mc_isqrt(r2);

            if (dist < 6200) {
                /* Studio cyclorama sweep floor color */
                int fl_r, fl_g, fl_b;
                if (ctx->env == ENV_STUDIO) {
                    fl_r = 62; fl_g = 74; fl_b = 96;
                } else if (ctx->env == ENV_SUNSET) {
                    fl_r = 72; fl_g = 56; fl_b = 58;
                } else {
                    fl_r = 36; fl_g = 52; fl_b = 84;
                }

                /* Subtle perspective studio measurement grid on floor */
                int gx = ag_abs(fx) & 511;
                int gz = ag_abs(fz) & 511;
                if (gx < 14 || gx > 498 || gz < 14 || gz > 498) {
                    fl_r += 9; fl_g += 11; fl_b += 15;
                }

                /* Studio overhead pool light on floor */
                int pool = ag_clamp(FP - (dist >> 3), 420, FP);
                fl_r = (fl_r * pool) >> FP_SHIFT;
                fl_g = (fl_g * pool) >> FP_SHIFT;
                fl_b = (fl_b * pool) >> FP_SHIFT;

                /* Contact ambient occlusion shadow right beneath the object */
                int ao = FP;
                int base_r = (ctx->shape == SHAPE_CUBE) ? 1180 : 1140;
                if (dist < base_r) {
                    int t_ao = (dist << FP_SHIFT) / base_r;
                    int t2 = (t_ao * t_ao) >> FP_SHIFT;
                    ao = 110 + (((FP - 110) * t2) >> FP_SHIFT);
                }

                /* Dynamic soft directional cast shadow from Key Light */
                int sh = FP;
                Vec3 sl = ctx->shadow_dir;
                int obj_cy = (ctx->shape == SHAPE_CYLINDER) ? CYL_CY :
                             ((ctx->shape == SHAPE_CUBE) ? CUBE_CY : 0);
                int proj = -(((fx * sl.x + (FLOOR_Y - obj_cy) * sl.y +
                               fz * sl.z)) >> FP_SHIFT);
                if (proj > 0 && proj < 5600) {
                    Vec3 cp;
                    cp.x = fx + ((proj * sl.x) >> FP_SHIFT);
                    cp.y = FLOOR_Y + ((proj * sl.y) >> FP_SHIFT);
                    cp.z = fz + ((proj * sl.z) >> FP_SHIFT);
                    int d_sh = mc_shape_sdf_world(ctx->shape, cp);
                    int pen = 260 + (proj >> 3);
                    if (d_sh < pen) {
                        sh = ag_clamp(((d_sh + pen) << FP_SHIFT) / (pen << 1),
                                      145, FP);
                    }
                }

                int shad = (ao * sh) >> FP_SHIFT;
                fl_r = (fl_r * shad) >> FP_SHIFT;
                fl_g = (fl_g * shad) >> FP_SHIFT;
                fl_b = (fl_b * shad) >> FP_SHIFT;

                /* Smooth studio infinity cove blend into backdrop */
                int fog = mc_smoothstep(1700, 6000, dist);
                bg_r = mc_lerp(fl_r, bg_r, fog);
                bg_g = mc_lerp(fl_g, bg_g, fog);
                bg_b = mc_lerp(fl_b, bg_b, fog);
            }
        }
    }

    return ag_rgb(bg_r, bg_g, bg_b);
}

/* Prepare frame-level PBR parameters and environment palette */
static void mc_prepare_ctx(const StudioState *st, RenderCtx *ctx) {
    unsigned alb = ag_hsv(st->hue, (st->sat * 255) / 100, (st->val * 255) / 100);
    int r8 = (int)((alb >> 16) & 255u);
    int g8 = (int)((alb >> 8) & 255u);
    int b8 = (int)(alb & 255u);

    ctx->alb_r = (int)mc_lin_lut[r8];
    ctx->alb_g = (int)mc_lin_lut[g8];
    ctx->alb_b = (int)mc_lin_lut[b8];

    ctx->met = (st->metallic * FP) / 100;
    ctx->one_minus_met = FP - ctx->met;

    ctx->f0_r = 41 + (((ctx->alb_r - 41) * ctx->met) >> FP_SHIFT);
    ctx->f0_g = 41 + (((ctx->alb_g - 41) * ctx->met) >> FP_SHIFT);
    ctx->f0_b = 41 + (((ctx->alb_b - 41) * ctx->met) >> FP_SHIFT);

    ctx->rough = ag_clamp((st->roughness * FP) / 100, 51, FP);
    ctx->alpha = ag_max((ctx->rough * ctx->rough) >> FP_SHIFT, 12);
    ctx->a2 = (long)ctx->alpha * (long)ctx->alpha;
    ctx->k_geom = ((ctx->rough + FP) * (ctx->rough + FP)) >> 13;

    ctx->rim_w = (st->rim_light * FP) / 100;
    ctx->bump_type = st->bump_type;
    ctx->bump_strength = (st->bump_depth * 22) / 10; /* 0..220 */
    ctx->env = st->env;
    ctx->shape = st->shape;

    /* Key light direction from azimuth & elevation */
    int cos_el = mc_cos(st->light_el);
    int sin_el = mc_sin(st->light_el);
    int sin_az = mc_sin(st->light_az);
    int cos_az = mc_cos(st->light_az);

    Vec3 ldir;
    ldir.x = (sin_az * cos_el) >> FP_SHIFT;
    ldir.y = sin_el;
    ldir.z = (cos_az * cos_el) >> FP_SHIFT;
    ctx->light_dir = mc_norm(ldir);

    /* Shadow direction ensures graceful studio cast shadow even at low key elevation */
    Vec3 sdir = ctx->light_dir;
    if (sdir.y < 240) sdir.y = 240;
    ctx->shadow_dir = mc_norm(sdir);

    /* Secondary studio fill light opposite key light */
    Vec3 fdir;
    fdir.x = -(ctx->light_dir.x >> 1) + 220;
    fdir.y = 420;
    fdir.z = 680;
    ctx->fill_dir = mc_norm(fdir);

    Vec3 cam = { CAM_X, CAM_Y, CAM_Z };
    ctx->cube_cam_loc = mc_world_to_cube(cam);

    /* Environment linear sky/horizon/floor colors */
    if (st->env == ENV_STUDIO) {
        ctx->env_sky_r = 210; ctx->env_sky_g = 265; ctx->env_sky_b = 385;
        ctx->env_hor_r = 410; ctx->env_hor_g = 460; ctx->env_hor_b = 540;
        ctx->env_gnd_r = 46;  ctx->env_gnd_g = 56;  ctx->env_gnd_b = 78;
    } else if (st->env == ENV_SUNSET) {
        ctx->env_sky_r = 160; ctx->env_sky_g = 120; ctx->env_sky_b = 290;
        ctx->env_hor_r = 760; ctx->env_hor_g = 380; ctx->env_hor_b = 185;
        ctx->env_gnd_r = 68;  ctx->env_gnd_g = 48;  ctx->env_gnd_b = 54;
    } else {
        ctx->env_sky_r = 72;  ctx->env_sky_g = 110; ctx->env_sky_b = 270;
        ctx->env_hor_r = 150; ctx->env_hor_g = 470; ctx->env_hor_b = 620;
        ctx->env_gnd_r = 34;  ctx->env_gnd_g = 40;  ctx->env_gnd_b = 82;
    }
}

static inline unsigned mc_trace_pixel(const RenderCtx *ctx, Vec3 cam,
                                      int sx2, int sy2, int px, int py, int *did_hit) {
    /* sx2, sy2 are half-pixel doubled screen coords (2 * sx, 2 * sy) */
    Vec3 r_raw;
    r_raw.x = sx2 << 2; /* (sx2/2 * 1024) >> 7 */
    r_raw.y = (sy2 * CAM_UP_Y + (CAM_FOCAL * 2) * CAM_FWD_Y) >> 8;
    r_raw.z = (sy2 * CAM_UP_Z + (CAM_FOCAL * 2) * CAM_FWD_Z) >> 8;
    Vec3 dir = mc_norm(r_raw);

    HitInfo hit;
    if (mc_trace_object(ctx, cam, dir, &hit)) {
        Vec3 view = { -dir.x, -dir.y, -dir.z };
        if (did_hit) *did_hit = 1;
        return mc_shade_surface(ctx, &hit, view);
    }
    if (did_hit) *did_hit = 0;
    return mc_shade_studio_bg(ctx, cam, dir, px, py);
}

/* Render clean 360x270 studio PBR viewport (no HUD overlays) with adaptive
 * 2x2 subpixel silhouette edge anti-aliasing (<1% extra rays!). */
static void mc_render_viewport(const StudioState *st) {
    RenderCtx ctx;
    mc_prepare_ctx(st, &ctx);

    Vec3 cam = { CAM_X, CAM_Y, CAM_Z };
    int half_w = VP_W / 2;
    int half_h = VP_H / 2;
    unsigned char prev_hit[VP_W];
    unsigned char cur_hit[VP_W];

    for (int x = 0; x < VP_W; ++x) prev_hit[x] = 0;

    for (int py = 0; py < VP_H; ++py) {
        int sy = half_h - py;
        int ry_base = (sy * CAM_UP_Y + CAM_FOCAL * CAM_FWD_Y) >> 7;
        int rz_base = (sy * CAM_UP_Z + CAM_FOCAL * CAM_FWD_Z) >> 7;
        unsigned *dst_row = ag_fb + (VP_Y + py) * AG_W + VP_X;

        for (int px = 0; px < VP_W; ++px) {
            int sx = px - half_w;
            Vec3 r_raw;
            r_raw.x = sx << 3;
            r_raw.y = ry_base;
            r_raw.z = rz_base;
            Vec3 dir = mc_norm(r_raw);

            HitInfo hit;
            if (mc_trace_object(&ctx, cam, dir, &hit)) {
                Vec3 view = { -dir.x, -dir.y, -dir.z };
                dst_row[px] = mc_shade_surface(&ctx, &hit, view);
                cur_hit[px] = 1;
            } else {
                dst_row[px] = mc_shade_studio_bg(&ctx, cam, dir, px, py);
                cur_hit[px] = 0;
            }
        }

        /* Adaptive 2x2 supersampling ONLY on silhouette transition pixels */
        if (py > 0) {
            for (int px = 1; px < VP_W - 1; ++px) {
                unsigned char h = cur_hit[px];
                if (h != cur_hit[px - 1] || h != cur_hit[px + 1] || h != prev_hit[px]) {
                    int sx2 = (px - half_w) * 2;
                    int sy2 = (half_h - py) * 2;
                    unsigned c0 = mc_trace_pixel(&ctx, cam, sx2 - 1, sy2 - 1, px, py, (int *)0);
                    unsigned c1 = mc_trace_pixel(&ctx, cam, sx2 + 1, sy2 - 1, px, py, (int *)0);
                    unsigned c2 = mc_trace_pixel(&ctx, cam, sx2 - 1, sy2 + 1, px, py, (int *)0);
                    unsigned c3 = mc_trace_pixel(&ctx, cam, sx2 + 1, sy2 + 1, px, py, (int *)0);
                    unsigned rr = (((c0 >> 16) & 255u) + ((c1 >> 16) & 255u) +
                                   ((c2 >> 16) & 255u) + ((c3 >> 16) & 255u) + 2u) >> 2;
                    unsigned gg = (((c0 >> 8) & 255u) + ((c1 >> 8) & 255u) +
                                   ((c2 >> 8) & 255u) + ((c3 >> 8) & 255u) + 2u) >> 2;
                    unsigned bb = ((c0 & 255u) + (c1 & 255u) +
                                   (c2 & 255u) + (c3 & 255u) + 2u) >> 2;
                    dst_row[px] = (rr << 16) | (gg << 8) | bb;
                }
            }
        }
        for (int x = 0; x < VP_W; ++x) prev_hit[x] = cur_hit[x];
    }
}

/* ============================================================================
 * File Exports (.MAT Material Preset & 24-bit .BMP Render)
 * ============================================================================ */

static int mc_buf_str(char *buf, int pos, int cap, const char *s) {
    while (s && *s && pos < cap - 1) buf[pos++] = *s++;
    buf[pos] = 0;
    return pos;
}

static int mc_buf_int(char *buf, int pos, int cap, int v) {
    char tmp[24];
    ag_int_str(tmp, (long)v);
    return mc_buf_str(buf, pos, cap, tmp);
}

static void mc_rgb_hex(unsigned rgb, char out[8]) {
    static const char hex[] = "0123456789abcdef";
    out[0] = '#';
    out[1] = hex[(rgb >> 20) & 15u];
    out[2] = hex[(rgb >> 16) & 15u];
    out[3] = hex[(rgb >> 12) & 15u];
    out[4] = hex[(rgb >> 8) & 15u];
    out[5] = hex[(rgb >> 4) & 15u];
    out[6] = hex[rgb & 15u];
    out[7] = 0;
}

static long mc_save_mat_path(const StudioState *st, const char *path) {
    char buf[768];
    int p = 0;
    int cap = (int)sizeof(buf);
    unsigned rgb = ag_hsv(st->hue, (st->sat * 255) / 100, (st->val * 255) / 100);
    char hex_s[8];
    mc_rgb_hex(rgb, hex_s);

    const char *pname = (st->preset >= 0 && st->preset < 6)
                        ? mc_presets[st->preset].name : "Custom";

    p = mc_buf_str(buf, p, cap, "# MaterialCraft PBR Material Preset\n");
    p = mc_buf_str(buf, p, cap, "name=");         p = mc_buf_str(buf, p, cap, pname); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "shape=");        p = mc_buf_str(buf, p, cap, mc_shape_ids[st->shape]); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "env=");          p = mc_buf_str(buf, p, cap, mc_env_ids[st->env]); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "hue=");          p = mc_buf_int(buf, p, cap, st->hue); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "sat=");          p = mc_buf_int(buf, p, cap, st->sat); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "val=");          p = mc_buf_int(buf, p, cap, st->val); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "albedo_rgb=");   p = mc_buf_str(buf, p, cap, hex_s); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "metallic=");     p = mc_buf_int(buf, p, cap, st->metallic); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "roughness=");    p = mc_buf_int(buf, p, cap, st->roughness); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "bump_pattern="); p = mc_buf_str(buf, p, cap, mc_bump_ids[st->bump_type]); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "bump_depth=");   p = mc_buf_int(buf, p, cap, st->bump_depth); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "rim_light=");    p = mc_buf_int(buf, p, cap, st->rim_light); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "light_az=");     p = mc_buf_int(buf, p, cap, st->light_az); p = mc_buf_str(buf, p, cap, "\n");
    p = mc_buf_str(buf, p, cap, "light_el=");     p = mc_buf_int(buf, p, cap, st->light_el); p = mc_buf_str(buf, p, cap, "\n");

    return vibe_save_file(path, buf, (unsigned)p);
}

static void mc_set_status(StudioState *st, const char *prefix, const char *detail) {
    int p = 0;
    p = mc_buf_str(st->status, p, (int)sizeof(st->status), prefix);
    if (detail) p = mc_buf_str(st->status, p, (int)sizeof(st->status), detail);
}

/* Interactive save: tries primary path first, falls back to numbered suffix if EEXIST */
static void mc_export_mat_interactive(StudioState *st) {
    const char *primary = "/home/user/material.mat";
    long rc = mc_save_mat_path(st, primary);
    if (rc > 0) {
        mc_set_status(st, "Saved ", primary);
        return;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[64];
            int p = 0;
            p = mc_buf_str(alt, p, (int)sizeof(alt), "/home/user/material-");
            p = mc_buf_int(alt, p, (int)sizeof(alt), n);
            p = mc_buf_str(alt, p, (int)sizeof(alt), ".mat");
            rc = mc_save_mat_path(st, alt);
            if (rc > 0) {
                mc_set_status(st, "Saved ", alt);
                return;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    mc_set_status(st, "Save .MAT failed (VibeFS /home/user)", (const char *)0);
}

static void mc_export_bmp_interactive(StudioState *st) {
    const char *primary = "/home/user/materialcraft.bmp";
    long rc = ag_save_bmp_region(primary, VP_X, VP_Y, VP_W, VP_H);
    if (rc > 0) {
        mc_set_status(st, "Exported ", primary);
        return;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[64];
            int p = 0;
            p = mc_buf_str(alt, p, (int)sizeof(alt), "/home/user/materialcraft-");
            p = mc_buf_int(alt, p, (int)sizeof(alt), n);
            p = mc_buf_str(alt, p, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, VP_X, VP_Y, VP_W, VP_H);
            if (rc > 0) {
                mc_set_status(st, "Exported ", alt);
                return;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    mc_set_status(st, "Export BMP failed (VibeFS /home/user)", (const char *)0);
}

/* ============================================================================
 * Presets & State Helpers
 * ============================================================================ */

static void mc_apply_preset(StudioState *st, int idx) {
    if (idx < 0 || idx >= 6) return;
    const MaterialPreset *p = &mc_presets[idx];
    st->preset     = idx;
    st->hue        = p->hue;
    st->sat        = p->sat;
    st->val        = p->val;
    st->metallic   = p->metallic;
    st->roughness  = p->roughness;
    st->bump_type  = p->bump_type;
    st->bump_depth = p->bump_depth;
    st->rim_light  = p->rim_light;
    mc_set_status(st, "Preset: ", p->name);
}

static void mc_init_state(StudioState *st) {
    vu_memset(st, 0, sizeof(*st));
    st->shape = SHAPE_SPHERE;
    st->env = ENV_STUDIO;
    st->light_az = -38;
    st->light_el = 40;
    st->light_az_mdeg = st->light_az * 1000;
    st->orbit = 0;
    mc_apply_preset(st, 0); /* Brushed Gold */
    mc_set_status(st, "Click viewport: aim light | Space: orbit | S: BMP | M: .MAT", (const char *)0);
}

/* ============================================================================
 * Studio UI Rendering & Interactive Controls
 * ============================================================================ */

static int mc_color_slider(int x, int y, int w, int h, const char *label,
                           int *val, int vmin, int vmax, int mode,
                           int cur_hue, int cur_sat, unsigned accent,
                           int clicked, int mx, int my) {
    /* Dedicated 26px numeric readout box on right so thumb never overlaps digits */
    int num_box_w = 26;
    int track_w = ag_max(w - num_box_w - 4, 16);
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int rel = ag_clamp(mx - (x + 2), 0, track_w);
        int nv = vmin + (rel * (vmax - vmin)) / track_w;
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) { *val = nv; changed = 1; }
    }
    int v = ag_clamp(*val, vmin, vmax);
    int pct = (vmax > vmin) ? ((v - vmin) * track_w) / (vmax - vmin) : 0;

    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);

    if (mode == 1) {
        /* Rainbow Hue track */
        for (int i = 0; i < track_w; ++i) {
            unsigned c = ag_hsv((i * 360) / track_w, 220, 175);
            ag_rect(x + 2 + i, y + 2, 1, h - 4, ag_blend(AG_WELL, c, 155));
        }
    } else if (mode == 2) {
        /* Saturation gradient track */
        unsigned c0 = ag_hsv(cur_hue, 0, 145);
        unsigned c1 = ag_hsv(cur_hue, 255, 195);
        ag_grad_h(x + 2, y + 2, track_w, h - 4,
                  ag_blend(AG_WELL, c0, 140), ag_blend(AG_WELL, c1, 165));
    } else if (mode == 3) {
        /* Value brightness track */
        unsigned c1 = ag_hsv(cur_hue, (cur_sat * 255) / 100, 225);
        ag_grad_h(x + 2, y + 2, track_w, h - 4, AG_WELL, ag_blend(AG_WELL, c1, 185));
    } else {
        /* Standard PBR filled accent slider */
        if (pct > 0) {
            ag_rect(x + 2, y + 2, pct, h - 4, ag_blend(AG_PANEL2, accent, 145));
        }
    }

    /* Crisp thumb indicator inside track area */
    int tx = x + 2 + ag_clamp(pct - 1, 0, ag_max(track_w - 3, 0));
    ag_rect(tx, y + 1, 3, h - 2, mode ? 0xffffffu : accent);

    /* Right numeric readout box separated by 1px divider */
    int nx = x + 2 + track_w;
    ag_rect(nx, y + 1, 1, h - 2, AG_BORDER);
    ag_rect(nx + 1, y + 1, num_box_w + 1, h - 2, 0x0d121cu);

    /* Readable shadow-backed label & right-aligned value */
    int ty = y + (h - 7) / 2;
    if (label) {
        ag_text_clip(x + 6, ty + 1, track_w - 6, label, 0x090c12u);
        ag_text_clip(x + 5, ty, track_w - 6, label, AG_TEXT);
    }
    char num[16];
    ag_int_str(num, (long)v);
    int nw = ag_slen(num) * 6;
    ag_text(x + w - nw - 4, ty, num, AG_TEXT);
    return changed;
}

/* Draw subtle viewport HUD overlay (drawn AFTER any clean BMP export!) */
static void mc_draw_viewport_overlay(const StudioState *st) {
    /* Viewport outer studio bezel */
    ag_frame(VP_FRAME_X, VP_FRAME_Y, VP_FRAME_W, VP_FRAME_H, AG_BORDER2);
    ag_frame(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2, AG_WELL);

    /* Interactive Key Light reticle gizmo */
    int cos_el = mc_cos(st->light_el);
    int lx = (mc_sin(st->light_az) * cos_el) >> FP_SHIFT;
    int ly = mc_sin(st->light_el);
    int lz = (mc_cos(st->light_az) * cos_el) >> FP_SHIFT;

    int gx = VP_X + VP_W / 2 + ((lx * 145) >> FP_SHIFT);
    int gy = VP_Y + VP_H / 2 - ((ly * 108) >> FP_SHIFT);
    gx = ag_clamp(gx, VP_X + 12, VP_X + VP_W - 13);
    gy = ag_clamp(gy, VP_Y + 12, VP_Y + VP_H - 13);

    unsigned ring_c = (lz >= 0) ? 0xfbbf24u : 0x64748bu;
    unsigned core_c = (lz >= 0) ? 0xfef08au : 0x94a3b8u;
    ag_circle(gx, gy, 6, ring_c);
    ag_px_a(gx - 9, gy, ring_c, 160); ag_px_a(gx - 8, gy, ring_c, 180);
    ag_px_a(gx + 8, gy, ring_c, 180); ag_px_a(gx + 9, gy, ring_c, 160);
    ag_px_a(gx, gy - 9, ring_c, 160); ag_px_a(gx, gy - 8, ring_c, 180);
    ag_px_a(gx, gy + 8, ring_c, 180); ag_px_a(gx, gy + 9, ring_c, 160);
    ag_fill_circle(gx, gy, 2, core_c);

    /* Top-left compact viewport material tag */
    const char *pname = (st->preset >= 0 && st->preset < 6)
                        ? mc_presets[st->preset].name : "Custom";
    char tag[48];
    int p = 0;
    p = mc_buf_str(tag, p, (int)sizeof(tag), mc_shape_names[st->shape]);
    p = mc_buf_str(tag, p, (int)sizeof(tag), " | ");
    p = mc_buf_str(tag, p, (int)sizeof(tag), pname);
    int tw = ag_slen(tag) * 6 + 10;
    ag_rect_a(VP_X + 6, VP_Y + 6, tw, 15, 0x090d16u, 175);
    ag_frame(VP_X + 6, VP_Y + 6, tw, 15, AG_BORDER);
    ag_text(VP_X + 11, VP_Y + 10, tag, AG_TEXT);

    /* Top-right Orbit indicator badge when active */
    if (st->orbit) {
        ag_rect_a(VP_X + VP_W - 60, VP_Y + 6, 54, 15, 0x0c2438u, 200);
        ag_frame(VP_X + VP_W - 60, VP_Y + 6, 54, 15, AG_ACCENT);
        ag_text(VP_X + VP_W - 54, VP_Y + 10, "ORBIT *", AG_ACCENT);
    }

    /* Bottom-left light vector angle hint */
    char ltxt[32];
    p = 0;
    p = mc_buf_str(ltxt, p, (int)sizeof(ltxt), "KEY ");
    p = mc_buf_int(ltxt, p, (int)sizeof(ltxt), st->light_az);
    p = mc_buf_str(ltxt, p, (int)sizeof(ltxt), ",");
    p = mc_buf_int(ltxt, p, (int)sizeof(ltxt), st->light_el);
    int lw = ag_slen(ltxt) * 6 + 8;
    ag_rect_a(VP_X + 6, VP_Y + VP_H - 19, lw, 13, 0x090d16u, 160);
    ag_text(VP_X + 10, VP_Y + VP_H - 16, ltxt, AG_MUTED);
}

/* Draw studio UI chrome & handle clicks.
 * Returns bitmask: bit 0 = viewport needs re-render, bit 1 = export BMP, bit 2 = export MAT. */
static int mc_draw_ui(StudioState *st, int clicked, int mx, int my) {
    int flags = 0;

    /* Background margins around panels (without clobbering viewport pixels!) */
    ag_rect(0, 24, AG_W, 4, AG_BG);
    ag_rect(0, 28, VP_FRAME_X, 314, AG_BG);
    ag_rect(VP_FRAME_X + VP_FRAME_W, 28, INSP_X - (VP_FRAME_X + VP_FRAME_W), 314, AG_BG);
    ag_rect(INSP_X + INSP_W, 28, AG_W - (INSP_X + INSP_W), 314, AG_BG);
    ag_rect(VP_FRAME_X, VP_FRAME_Y + VP_FRAME_H, VP_FRAME_W, TB_Y - (VP_FRAME_Y + VP_FRAME_H), AG_BG);
    ag_rect(0, TB_Y + TB_H, AG_W, (AG_H - 18) - (TB_Y + TB_H), AG_BG);

    /* Top bar */
    const char *badge = st->orbit ? "ORBIT ON" :
                        ((st->preset >= 0 && st->preset < 6) ? mc_presets[st->preset].name : "CUSTOM");
    ag_topbar("MATERIALCRAFT", "PBR Shader Studio", badge);

    /* ---- Left Bottom Viewport Toolbar (y = 306..336) ---- */
    ag_panel(TB_X, TB_Y, TB_W, TB_H, AG_PANEL, AG_BORDER);
    int bx = TB_X + 4;
    int by = TB_Y + 4;
    int bh = 22;

    if (ag_button(bx, by, 52, bh, "Sphere", st->shape == SHAPE_SPHERE, AG_ACCENT, clicked, mx, my)) {
        st->shape = SHAPE_SPHERE;
        mc_set_status(st, "Geometry: Material Sphere", (const char *)0);
        flags |= 1;
    }
    bx += 54;
    if (ag_button(bx, by, 62, bh, "Cylinder", st->shape == SHAPE_CYLINDER, AG_ACCENT, clicked, mx, my)) {
        st->shape = SHAPE_CYLINDER;
        mc_set_status(st, "Geometry: Beveled Cylinder", (const char *)0);
        flags |= 1;
    }
    bx += 64;
    if (ag_button(bx, by, 58, bh, "RndCube", st->shape == SHAPE_CUBE, AG_ACCENT, clicked, mx, my)) {
        st->shape = SHAPE_CUBE;
        mc_set_status(st, "Geometry: Rounded Cube", (const char *)0);
        flags |= 1;
    }
    bx += 60;
    if (ag_button(bx, by, 54, bh, st->orbit ? "Stop" : "Orbit", st->orbit, AG_WARN, clicked, mx, my)) {
        st->orbit ^= 1;
        st->light_az_mdeg = st->light_az * 1000;
        mc_set_status(st, st->orbit ? "Key Light Auto-Orbit: ON" : "Key Light Auto-Orbit: OFF", (const char *)0);
        flags |= 1;
    }
    bx += 56;
    if (ag_button(bx, by, 60, bh, "BMP [S]", 0, AG_OK, clicked, mx, my)) {
        flags |= 2;
    }
    bx += 62;
    if (ag_button(bx, by, 60, bh, "MAT [M]", 0, AG_ACCENT2, clicked, mx, my)) {
        flags |= 4;
    }

    /* ---- Right Material Inspector Panel (x=376..634, y=28..336) ---- */
    ag_panel(INSP_X, INSP_Y, INSP_W, INSP_H, AG_PANEL, AG_BORDER);
    int ix = INSP_X + 6;
    int iw = INSP_W - 12; /* 246 px */

    /* Section 1: 6 Material Presets */
    ag_text(ix, INSP_Y + 6, "MATERIAL PRESETS", AG_MUTED);
    ag_text(ix + iw - 30, INSP_Y + 6, "[1-6]", AG_ACCENT);

    static const unsigned preset_accents[6] = {
        0xf59e0bu, 0x94a3b8u, 0xd97757u, 0x10b981u, 0x64748bu, 0x3b82f6u
    };
    int pw = (iw - 4) / 2; /* 121 px */
    for (int i = 0; i < 6; ++i) {
        int col = i & 1;
        int row = i >> 1;
        int px = ix + col * (pw + 4);
        int py = INSP_Y + 16 + row * 20;
        if (ag_button(px, py, pw, 17, mc_presets[i].name,
                      st->preset == i, preset_accents[i], clicked, mx, my)) {
            mc_apply_preset(st, i);
            flags |= 1;
        }
    }

    /* Divider */
    ag_rect(ix, INSP_Y + 78, iw, 1, AG_BORDER);

    /* Section 2: Albedo HSV */
    unsigned alb_rgb = ag_hsv(st->hue, (st->sat * 255) / 100, (st->val * 255) / 100);
    char hex_s[8];
    mc_rgb_hex(alb_rgb, hex_s);

    ag_text(ix, INSP_Y + 83, "ALBEDO HSV", AG_MUTED);
    ag_rect(ix + iw - 84, INSP_Y + 82, 34, 9, alb_rgb);
    ag_frame(ix + iw - 84, INSP_Y + 82, 34, 9, AG_BORDER2);
    ag_text(ix + iw - 44, INSP_Y + 83, hex_s, AG_TEXT);

    if (mc_color_slider(ix, INSP_Y + 94, iw, 16, "Hue", &st->hue, 0, 359,
                        1, st->hue, st->sat, AG_ACCENT, clicked, mx, my)) {
        st->preset = -1;
        flags |= 1;
    }
    if (mc_color_slider(ix, INSP_Y + 113, iw, 16, "Sat", &st->sat, 0, 100,
                        2, st->hue, st->sat, AG_ACCENT, clicked, mx, my)) {
        st->preset = -1;
        flags |= 1;
    }
    if (mc_color_slider(ix, INSP_Y + 132, iw, 16, "Val", &st->val, 0, 100,
                        3, st->hue, st->sat, AG_ACCENT, clicked, mx, my)) {
        st->preset = -1;
        flags |= 1;
    }

    /* Divider */
    ag_rect(ix, INSP_Y + 152, iw, 1, AG_BORDER);

    /* Section 3: PBR Surface Parameters */
    ag_text(ix, INSP_Y + 157, "PBR SHADER", AG_MUTED);
    const char *mcls = (st->metallic >= 70) ? "METAL" :
                       ((st->metallic >= 25) ? "SEMI" : "DIEL");
    unsigned mcol = (st->metallic >= 70) ? AG_WARN :
                    ((st->metallic >= 25) ? AG_ACCENT2 : AG_ACCENT);
    ag_text(ix + iw - ag_slen(mcls) * 6, INSP_Y + 157, mcls, mcol);

    if (mc_color_slider(ix, INSP_Y + 168, iw, 16, "Metallic", &st->metallic, 0, 100,
                        0, 0, 0, AG_WARN, clicked, mx, my)) {
        st->preset = -1;
        flags |= 1;
    }
    if (mc_color_slider(ix, INSP_Y + 187, iw, 16, "Roughness", &st->roughness, 5, 100,
                        0, 0, 0, AG_ACCENT, clicked, mx, my)) {
        st->preset = -1;
        flags |= 1;
    }
    if (mc_color_slider(ix, INSP_Y + 206, iw, 16, "Bump Depth", &st->bump_depth, 0, 100,
                        0, 0, 0, AG_ACCENT2, clicked, mx, my)) {
        st->preset = -1;
        flags |= 1;
    }
    if (mc_color_slider(ix, INSP_Y + 225, iw, 16, "Rim Light", &st->rim_light, 0, 100,
                        0, 0, 0, AG_OK, clicked, mx, my)) {
        st->preset = -1;
        flags |= 1;
    }

    /* Divider */
    ag_rect(ix, INSP_Y + 245, iw, 1, AG_BORDER);

    /* Section 4: Micro-Bump Pattern Selector */
    ag_text(ix, INSP_Y + 250, "BUMP MAP [B]", AG_MUTED);
    int bw = 59; /* 4 * 59 + 3 * 3 = 245 px */
    for (int i = 0; i < BUMP_COUNT; ++i) {
        int px = ix + i * (bw + 3);
        if (ag_button(px, INSP_Y + 261, bw, 18, mc_bump_names[i],
                      st->bump_type == i, AG_ACCENT2, clicked, mx, my)) {
            st->bump_type = i;
            if (st->bump_depth == 0) st->bump_depth = 35;
            st->preset = -1;
            mc_set_status(st, "Bump Map: ", mc_bump_names[i]);
            flags |= 1;
        }
    }

    /* Section 5: Studio Environment Dome Selector */
    int ew = 80; /* 3 * 80 + 2 * 3 = 246 px */
    for (int i = 0; i < ENV_COUNT; ++i) {
        int px = ix + i * (ew + 3);
        if (ag_button(px, INSP_Y + 284, ew, 18, mc_env_names[i],
                      st->env == i, AG_ACCENT, clicked, mx, my)) {
            st->env = i;
            mc_set_status(st, "Environment: ", mc_env_names[i]);
            flags |= 1;
        }
    }

    /* Bottom Status Bar */
    char rstat[32];
    int rp = 0;
    rp = mc_buf_str(rstat, rp, (int)sizeof(rstat), "M:");
    rp = mc_buf_int(rstat, rp, (int)sizeof(rstat), st->metallic);
    rp = mc_buf_str(rstat, rp, (int)sizeof(rstat), " R:");
    rp = mc_buf_int(rstat, rp, (int)sizeof(rstat), st->roughness);
    rp = mc_buf_str(rstat, rp, (int)sizeof(rstat), " [Q:Exit]");
    ag_statusbar(st->status, rstat);

    return flags;
}

/* ============================================================================
 * CLI Modes (--help & --self-test) and Interactive Main Loop
 * ============================================================================ */

static void mc_print_help(void) {
    vibe_print(
        "MaterialCraft - Real-Time PBR Shader & Material Ball Studio (640x360)\n"
        "Usage: materialcraft [--help | --self-test]\n"
        "\n"
        "Options:\n"
        "  -h, --help       Show this help and exit\n"
        "  --self-test      Render Brushed Gold offscreen, export test BMP & MAT\n"
        "\n"
        "Interactive Controls:\n"
        "  Click Viewport   Aim interactive studio Key Light direction\n"
        "  Space            Toggle Key Light Auto-Orbit\n"
        "  1 .. 6           Load material presets (Gold/Chrome/Clay/Emerald/Carbon/Cobalt)\n"
        "  g / Tab          Cycle geometry (Sphere / Cylinder / Rounded Cube)\n"
        "  b                Cycle procedural bump (Checker / Brushed / Hammered / Dimpled)\n"
        "  e                Cycle studio environment (Studio / Sunset / Cyber)\n"
        "  [ / ]            Decrease / increase Roughness\n"
        "  - / =            Decrease / increase Metallic\n"
        "  , / .            Rotate Key Light azimuth left / right\n"
        "  r                Reset Key Light to default studio position\n"
        "  s                Export shaded render to /home/user/materialcraft.bmp\n"
        "  m                Save material preset to /home/user/material.mat\n"
        "  q / Esc          Quit cleanly\n"
    );
}

static int mc_run_self_test(void) {
    /* Allocate offscreen framebuffer & scratch without opening a canvas window */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("materialcraft: alloc fb failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("materialcraft: alloc io scratch failed\n");
            return 1;
        }
    }

    mc_init_luts();
    mc_init_state(&mc_st);
    mc_apply_preset(&mc_st, 0); /* Brushed Gold */
    mc_st.shape = SHAPE_SPHERE;
    mc_st.env = ENV_STUDIO;

    /* Render full Brushed Gold material ball offscreen */
    mc_render_viewport(&mc_st);

    /* Verify rendered viewport contains genuine shaded golden pixels & variance */
    unsigned center_px = ag_getpx(VP_X + VP_W / 2, VP_Y + VP_H / 2);
    unsigned corner_px = ag_getpx(VP_X + 4, VP_Y + 4);
    int max_lum = 0, min_lum = 255;
    for (int y = 0; y < VP_H; y += 8) {
        for (int x = 0; x < VP_W; x += 8) {
            unsigned px = ag_getpx(VP_X + x, VP_Y + y);
            int lum = (int)(((px >> 16) & 255u) * 3u +
                            ((px >> 8) & 255u) * 6u + (px & 255u)) / 10;
            if (lum > max_lum) max_lum = lum;
            if (lum < min_lum) min_lum = lum;
        }
    }
    if (center_px == corner_px || (max_lum - min_lum) < 40) {
        vibe_print("materialcraft: shaded output check failed\n");
        return 1;
    }

    /* Verify all 4 procedural bump patterns produce genuine surface gradient energy */
    for (int b = 0; b < BUMP_COUNT; ++b) {
        int energy = 0;
        for (int sy = 0; sy < 8; ++sy) {
            for (int sx = 0; sx < 8; ++sx) {
                int gu = 0, gv = 0;
                mc_bump_grad(b, sx * 127 + 23, sy * 119 + 41, &gu, &gv);
                energy += ag_abs(gu) + ag_abs(gv);
            }
        }
        if (energy < 100) {
            vibe_print("materialcraft: bump pattern check failed\n");
            return 1;
        }
    }

    /* Export test shaded render BMP */
    const char *bmp_path = "/home/user/materialcraft-test.bmp";
    long bmp_rc = ag_save_bmp_region(bmp_path, VP_X, VP_Y, VP_W, VP_H);
    if (bmp_rc < 0 && bmp_rc != -VIBE_EEXIST) {
        vibe_print("materialcraft: BMP export failed\n");
        return 1;
    }

    /* Export test material preset MAT */
    const char *mat_path = "/home/user/materialcraft-test.mat";
    long mat_rc = mc_save_mat_path(&mc_st, mat_path);
    if (mat_rc < 0 && mat_rc != -VIBE_EEXIST) {
        vibe_print("materialcraft: MAT export failed\n");
        return 1;
    }

    /* Verify exported BMP header & file size using full VIBE_IO_MAX buffer */
    long read_n = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
    if (read_n < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 2) != (unsigned)read_n) {
        vibe_print("materialcraft: BMP readback verify failed\n");
        return 1;
    }

    vibe_print("materialcraft: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            mc_print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return mc_run_self_test();
        }
        vibe_print("materialcraft: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\nRun 'materialcraft --help' for usage.\n");
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("materialcraft: failed to open 640x360 canvas\n");
        return 1;
    }

    mc_init_luts();
    mc_init_state(&mc_st);
    ag_clear(AG_BG);

    int vp_dirty = 1;
    int ui_dirty = 1;
    int want_bmp = 0;
    int want_mat = 0;
    long last_ms = vibe_clock_ms();

    for (;;) {
        /* 1. Drain keyboard input */
        for (int ki = 0; ki < 16; ++ki) {
            long key = vibe_key();
            if (key < 0) return 0;
            if (key == 0) break;

            if (key == 'q' || key == 'Q' || key == 27) {
                return 0;
            } else if (key == ' ') {
                mc_st.orbit ^= 1;
                mc_st.light_az_mdeg = mc_st.light_az * 1000;
                mc_set_status(&mc_st, mc_st.orbit ? "Key Light Auto-Orbit: ON"
                                                  : "Key Light Auto-Orbit: OFF",
                              (const char *)0);
                vp_dirty = 1;
                ui_dirty = 1;
            } else if (key >= '1' && key <= '6') {
                mc_apply_preset(&mc_st, (int)(key - '1'));
                vp_dirty = 1;
                ui_dirty = 1;
            } else if (key == 'g' || key == 'G' || key == '\t') {
                mc_st.shape = (mc_st.shape + 1) % SHAPE_COUNT;
                mc_set_status(&mc_st, "Geometry: ", mc_shape_names[mc_st.shape]);
                vp_dirty = 1;
                ui_dirty = 1;
            } else if (key == 'b' || key == 'B') {
                mc_st.bump_type = (mc_st.bump_type + 1) % BUMP_COUNT;
                if (mc_st.bump_depth == 0) mc_st.bump_depth = 35;
                mc_st.preset = -1;
                mc_set_status(&mc_st, "Bump Map: ", mc_bump_names[mc_st.bump_type]);
                vp_dirty = 1;
                ui_dirty = 1;
            } else if (key == 'e' || key == 'E') {
                mc_st.env = (mc_st.env + 1) % ENV_COUNT;
                mc_set_status(&mc_st, "Environment: ", mc_env_names[mc_st.env]);
                vp_dirty = 1;
                ui_dirty = 1;
            } else if (key == 's' || key == 'S') {
                want_bmp = 1;
                vp_dirty = 1;
                ui_dirty = 1;
            } else if (key == 'm' || key == 'M') {
                want_mat = 1;
                ui_dirty = 1;
            } else if (key == 'r' || key == 'R') {
                mc_st.orbit = 0;
                mc_st.light_az = -38;
                mc_st.light_el = 40;
                mc_st.light_az_mdeg = mc_st.light_az * 1000;
                mc_set_status(&mc_st, "Key Light reset to studio default", (const char *)0);
                vp_dirty = 1;
                ui_dirty = 1;
            } else if (key == '[') {
                mc_st.roughness = ag_clamp(mc_st.roughness - 5, 5, 100);
                mc_st.preset = -1;
                vp_dirty = 1; ui_dirty = 1;
            } else if (key == ']') {
                mc_st.roughness = ag_clamp(mc_st.roughness + 5, 5, 100);
                mc_st.preset = -1;
                vp_dirty = 1; ui_dirty = 1;
            } else if (key == '-') {
                mc_st.metallic = ag_clamp(mc_st.metallic - 5, 0, 100);
                mc_st.preset = -1;
                vp_dirty = 1; ui_dirty = 1;
            } else if (key == '=' || key == '+') {
                mc_st.metallic = ag_clamp(mc_st.metallic + 5, 0, 100);
                mc_st.preset = -1;
                vp_dirty = 1; ui_dirty = 1;
            } else if (key == ',') {
                mc_st.orbit = 0;
                mc_st.light_az -= 12;
                if (mc_st.light_az < -180) mc_st.light_az += 360;
                mc_st.light_az_mdeg = mc_st.light_az * 1000;
                vp_dirty = 1; ui_dirty = 1;
            } else if (key == '.') {
                mc_st.orbit = 0;
                mc_st.light_az += 12;
                if (mc_st.light_az > 180) mc_st.light_az -= 360;
                mc_st.light_az_mdeg = mc_st.light_az * 1000;
                vp_dirty = 1; ui_dirty = 1;
            }
        }

        /* 2. Drain mouse clicks */
        for (int ci = 0; ci < 8; ++ci) {
            long clk = vibe_click();
            if (clk < 0) return 0;
            if (clk == 0) break;

            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();

            if (ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
                /* Interactive Key Light aiming from viewport click */
                int dx = mx - (VP_X + VP_W / 2);
                int dy = (VP_Y + VP_H / 2) - my;
                mc_st.light_az = ag_clamp((dx * 115) / (VP_W / 2), -125, 125);
                mc_st.light_el = ag_clamp((dy * 75) / (VP_H / 2) + 18, -18, 84);
                mc_st.light_az_mdeg = mc_st.light_az * 1000;
                mc_st.orbit = 0;
                mc_set_status(&mc_st, "Key Light aimed interactively", (const char *)0);
                vp_dirty = 1;
                ui_dirty = 1;
            } else {
                int act = mc_draw_ui(&mc_st, 1, mx, my);
                if (act & 1) vp_dirty = 1;
                if (act & 2) { want_bmp = 1; vp_dirty = 1; }
                if (act & 4) want_mat = 1;
                ui_dirty = 1;
            }
        }

        /* 3. Smooth real-time Key Light Auto-Orbit */
        long now = vibe_clock_ms();
        if (mc_st.orbit) {
            long dt = now - last_ms;
            if (dt < 0 || dt > 250) dt = 25;
            if (dt > 0) {
                mc_st.light_az_mdeg += (int)(dt * 48L); /* ~48 deg/sec */
                while (mc_st.light_az_mdeg > 180000) mc_st.light_az_mdeg -= 360000;
                while (mc_st.light_az_mdeg < -180000) mc_st.light_az_mdeg += 360000;
                mc_st.light_az = mc_st.light_az_mdeg / 1000;
                vp_dirty = 1;
                ui_dirty = 1;
            }
        }
        last_ms = now;

        /* 4. Render clean viewport, handle clean exports, then overlay HUD & UI */
        if (want_mat) {
            mc_export_mat_interactive(&mc_st);
            want_mat = 0;
            ui_dirty = 1;
        }

        if (vp_dirty) {
            mc_render_viewport(&mc_st);
            if (want_bmp) {
                mc_export_bmp_interactive(&mc_st);
                want_bmp = 0;
            }
            mc_draw_viewport_overlay(&mc_st);
            vp_dirty = 0;
            ui_dirty = 1;
        }

        if (ui_dirty) {
            mc_draw_ui(&mc_st, 0, 0, 0);
            if (ag_present() < 0) return 0;
            ui_dirty = 0;
        }

        vibe_sleep(mc_st.orbit ? 12u : 16u);
    }
}
