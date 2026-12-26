/* VibeTracer - Interactive 3D Whitted Raytracing Studio (640x360)
 * Native x86-64 ELF64 graphical application for VibeOS.
 * Pure 64-bit integer fixed-point (Q16) 3D ray-sphere & ray-plane engine
 * with real shadow rays, 0/1/2-bounce recursive reflections, Phong specular
 * highlights, procedural checkerboard floor with horizon fog, sky dome,
 * progressive 220x154 -> 440x308 HQ refine, and 24-bit BMP export.
 * Zero host libc, zero libm; uses art_gfx.h and vibe_util.h directly. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Viewport & Panel Geometry (640x360 ArtCraft Studio Layout) --- */
#define STAGE_X 6
#define STAGE_Y 29
#define STAGE_W 440
#define STAGE_H 308
#define LIVE_W  (STAGE_W / 2) /* 220 */
#define LIVE_H  (STAGE_H / 2) /* 154 */
#define HQ_SLICE_ROWS 14      /* 308 / 14 = 22 smooth responsive slices */

#define PANEL_X 452
#define PANEL_Y 28
#define PANEL_W 183
#define PANEL_H 310

#define NUM_SCENES  4
#define MAX_SPHERES 6
#define MAX_LIGHTS  4

/* --- Q16 Fixed-Point Math (64-bit signed, zero FPU/libm dependencies) --- */
typedef long long fp;
typedef unsigned long long u64;

#define FP_SHIFT 16
#define FP_ONE   65536LL
#define FP_HALF  32768LL
#define FP_F(num, den) (((fp)(num) * FP_ONE) / (fp)(den))

#define T_EPS       160LL                /* ~0.0024 world units */
#define SHADOW_EPS  256LL                /* ~0.0039 normal offset */
#define T_FLOOR_MAX (54LL * FP_ONE)      /* Horizon fade cutoff */
#define T_INF       (1000LL * FP_ONE)
#define FOG_START   (13LL * FP_ONE)
#define FOG_END     (52LL * FP_ONE)

/* 12-bit linear HDR color channel scale (4096 = 1.0) */
#define C_ONE 4096

typedef struct {
    fp x, y, z;
} Vec3;

typedef struct {
    int r, g, b;
} Color;

typedef struct {
    Color albedo;     /* Base diffuse color (0..4096) */
    Color spec_tint;  /* Specular & metallic reflection tint (0..4096) */
    Color emissive;   /* Self-illumination (0..8192+) */
    int refl;         /* Base reflectivity (0..4096) */
    int spec_str;     /* Specular highlight strength (0..4096) */
    int spec_shifts;  /* Shininess exponent = 2^spec_shifts (4..7 => 16..128) */
    int metallic;     /* 1 = tint reflections by spec_tint, 0 = neutral Fresnel */
} Material;

typedef struct {
    Vec3 c;           /* Current world center */
    fp r;             /* Radius */
    fp r2;            /* Precomputed r^2 (Q16) */
    fp inv_r;         /* Precomputed 1/r (Q16) */
    Material mat;
    /* Orbit animation parameters */
    fp orbit_rad;     /* Horizontal orbit radius (0 = stationary) */
    fp base_y;        /* Resting / center height */
    fp bob_amp;       /* Vertical bob amplitude */
    int base_deg16;   /* Initial angle in 1/16 degrees */
    int speed_mul;    /* Phase multiplier */
    int active;
} Sphere;

typedef struct {
    Vec3 pos;         /* World position */
    Color col;        /* Light radiance (0..8192) */
    int directional;  /* 1 = pos is unit direction toward distant sun */
    int emitter_idx;  /* Sphere index that emits this light (-1 if none) */
    int active;
} Light;

typedef struct {
    const char *name;
    const char *short_name;
    Sphere spheres[MAX_SPHERES];
    int num_spheres;
    Light lights[MAX_LIGHTS];
    int num_lights;
    /* Sky dome */
    Color sky_horizon;
    Color sky_zenith;
    Color sky_glow;
    Color sun_col;
    Vec3 sun_dir;
    int has_sun_disc;
    int has_stars;
    /* Checkerboard floor */
    Color floor_a;
    Color floor_b;
    Color ambient;
    int floor_refl;
    int floor_spec;
    /* Default camera framing */
    Vec3 cam_target;
    fp cam_dist;
    int def_yaw;
    int def_pitch;
    int def_fov;
} Scene;

typedef struct {
    Vec3 pos;
    Vec3 fwd;
    Vec3 right;
    Vec3 up;
    Vec3 u_vec;
    Vec3 v_vec;
} Camera;

/* --- Application Global State --- */
static unsigned *hq_buf = (unsigned *)0;
static Scene g_scene;

static int g_scene_idx   = 0;
static int g_yaw_deg16   = -22 * 16; /* 1/16 degree units for silky auto-orbit */
static int g_yaw_slider  = -22;      /* -180..180 */
static int g_pitch_deg   = 22;       /* 5..65 */
static int g_fov_deg     = 50;       /* 30..90 */
static int g_max_bounces = 2;        /* 0, 1, or 2 */
static int g_shadows_on  = 1;        /* 0 or 1 */
static int g_auto_orbit  = 1;        /* 1 = live 220x154 orbit, 0 = paused -> HQ */
static int g_orbit_phase = 0;        /* 1/16 degrees */

/* Progressive HQ refinement state */
static int g_hq_row      = 0;
static int g_hq_done     = 0;
static int g_hq_active   = 0;
static unsigned g_ray_count  = 0;
static unsigned g_last_rays  = 0;
static unsigned g_last_ms    = 0;
static unsigned g_hq_rays    = 0;
static unsigned g_hq_ms      = 0;

/* Toast notification */
static char g_toast[64];
static unsigned g_toast_until = 0;

static const char *const g_scene_btn[NUM_SCENES] = {
    "1 CHROME", "2 ECLIPSE", "3 PRISM", "4 NEON"
};

/* --- Fixed-Point & Vector Primitives --- */

static inline fp fp_mul(fp a, fp b) {
    return (a * b) >> FP_SHIFT;
}

static inline fp fp_div(fp a, fp b) {
    return (a * FP_ONE) / b;
}

static inline u64 isqrt64(u64 n) {
    if (n <= 1ull) return n;
    int bit = 63 - __builtin_clzll(n);
    u64 x = 1ull << ((bit >> 1) + 1);
    for (;;) {
        u64 y = (x + n / x) >> 1;
        if (y >= x) return x;
        x = y;
    }
}

/* Sub-degree Q16 sine/cosine using art_gfx.h quarter-wave table */
static fp sin_q16(int deg16) {
    int m = deg16 % (360 * 16);
    if (m < 0) m += 360 * 16;
    int d0 = m >> 4;
    int frac = m & 15;
    int s0 = ag_sin256(d0);
    int s1 = ag_sin256(d0 + 1);
    return (fp)(s0 * (16 - frac) + s1 * frac) * 16LL;
}

static fp cos_q16(int deg16) {
    return sin_q16(deg16 + 90 * 16);
}

static inline int fp_floor_int(fp v) {
    if (v >= 0) return (int)(v >> FP_SHIFT);
    return -(int)(((-v) + (FP_ONE - 1LL)) >> FP_SHIFT);
}

static inline Vec3 v3(fp x, fp y, fp z) {
    Vec3 r = { x, y, z };
    return r;
}

static inline Vec3 v3_add(Vec3 a, Vec3 b) {
    Vec3 r = { a.x + b.x, a.y + b.y, a.z + b.z };
    return r;
}

static inline Vec3 v3_sub(Vec3 a, Vec3 b) {
    Vec3 r = { a.x - b.x, a.y - b.y, a.z - b.z };
    return r;
}

static inline Vec3 v3_scale(Vec3 a, fp s) {
    Vec3 r = { (a.x * s) >> FP_SHIFT, (a.y * s) >> FP_SHIFT, (a.z * s) >> FP_SHIFT };
    return r;
}

static inline fp v3_dot(Vec3 a, Vec3 b) {
    return (a.x * b.x + a.y * b.y + a.z * b.z) >> FP_SHIFT;
}

static inline Vec3 v3_cross(Vec3 a, Vec3 b) {
    Vec3 r = {
        (a.y * b.z - a.z * b.y) >> FP_SHIFT,
        (a.z * b.x - a.x * b.z) >> FP_SHIFT,
        (a.x * b.y - a.y * b.x) >> FP_SHIFT
    };
    return r;
}

static inline fp v3_len(Vec3 a) {
    u64 l2 = (u64)(a.x * a.x) + (u64)(a.y * a.y) + (u64)(a.z * a.z);
    return (fp)isqrt64(l2);
}

static inline Vec3 v3_norm(Vec3 a) {
    fp len = v3_len(a);
    if (len <= 1LL) return v3(0, FP_ONE, 0);
    Vec3 r = { (a.x * FP_ONE) / len, (a.y * FP_ONE) / len, (a.z * FP_ONE) / len };
    return r;
}

static inline Vec3 v3_reflect(Vec3 d, Vec3 n) {
    fp dn2 = v3_dot(d, n) * 2LL;
    Vec3 r = {
        d.x - ((n.x * dn2) >> FP_SHIFT),
        d.y - ((n.y * dn2) >> FP_SHIFT),
        d.z - ((n.z * dn2) >> FP_SHIFT)
    };
    return r;
}

/* Fast specular exponent x^(2^shifts) for x in [0, FP_ONE] */
static inline fp fp_pow_spec(fp x, int shifts) {
    for (int i = 0; i < shifts; ++i) {
        x = (x * x) >> FP_SHIFT;
        if (x == 0) return 0;
    }
    return x;
}

/* --- Linear HDR Color & Filmic Tone Mapping --- */

static inline Color col_rgb(int r, int g, int b) {
    Color c = { r, g, b };
    return c;
}

/* Construct linear 12-bit color from 0..255 sRGB-like byte triplet */
static inline Color col_u8(int r, int g, int b) {
    Color c = { r << 4, g << 4, b << 4 };
    return c;
}

static inline Color col_lerp(Color a, Color b, int f) {
    int inv = C_ONE - f;
    Color c = {
        (a.r * inv + b.r * f) >> 12,
        (a.g * inv + b.g * f) >> 12,
        (a.b * inv + b.b * f) >> 12
    };
    return c;
}

/* Soft-shoulder filmic tone map from 12-bit linear HDR to 8-bit display RGB */
static inline int tonemap_ch(int v) {
    if (v <= 0) return 0;
    if (v <= 3072) return (v * 210) / 3072;
    int ex = v - 3072;
    int hi = 210 + (45 * ex) / (ex + 1350);
    return hi > 255 ? 255 : hi;
}

static inline unsigned col_pack(Color c) {
    unsigned r = (unsigned)tonemap_ch(c.r);
    unsigned g = (unsigned)tonemap_ch(c.g);
    unsigned b = (unsigned)tonemap_ch(c.b);
    return (r << 16) | (g << 8) | b;
}

/* --- Small String Helpers --- */

static void str_append(char *dst, int cap, const char *src) {
    int len = ag_slen(dst);
    int i = 0;
    while (src && src[i] && len + i < cap - 1) {
        dst[len + i] = src[i];
        ++i;
    }
    dst[len + i] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_append(dst, cap, tmp);
}

static void set_toast(const char *msg, unsigned duration_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    g_toast_until = (unsigned)now + duration_ms;
}

/* --- Scene Definitions (4 Distinct Raytracing Showcases) --- */

static void set_sphere(Sphere *s, Vec3 c, fp r, Material m,
                       fp orbit_rad, fp bob_amp, int base_deg, int speed_mul) {
    s->c = c;
    s->r = r;
    s->r2 = fp_mul(r, r);
    s->inv_r = fp_div(FP_ONE, r);
    s->mat = m;
    s->orbit_rad = orbit_rad;
    s->base_y = c.y;
    s->bob_amp = bob_amp;
    s->base_deg16 = base_deg * 16;
    s->speed_mul = speed_mul;
    s->active = 1;
}

static void update_scene_orbits(Scene *sc, int phase16) {
    for (int i = 0; i < sc->num_spheres; ++i) {
        Sphere *s = &sc->spheres[i];
        if (!s->active || s->orbit_rad == 0) continue;
        int ang = s->base_deg16 + phase16 * s->speed_mul;
        s->c.x = fp_mul(s->orbit_rad, cos_q16(ang));
        s->c.z = fp_mul(s->orbit_rad, sin_q16(ang));
        if (s->bob_amp != 0) {
            s->c.y = s->base_y + fp_mul(s->bob_amp, sin_q16(ang * 2));
            if (s->c.y < s->r + FP_F(2, 100)) s->c.y = s->r + FP_F(2, 100);
        }
    }
    /* Keep emitter-attached lights locked to their glowing spheres */
    for (int l = 0; l < sc->num_lights; ++l) {
        int idx = sc->lights[l].emitter_idx;
        if (sc->lights[l].active && idx >= 0 && idx < sc->num_spheres) {
            sc->lights[l].pos = sc->spheres[idx].c;
        }
    }
}

static void build_scene(Scene *sc, int idx, int reset_cam) {
    vu_memset(sc, 0, sizeof(*sc));
    if (idx < 0 || idx >= NUM_SCENES) idx = 0;

    if (idx == 0) {
        /* Scene 1: CHROME GALLERY - Large mirror sphere + ruby, cobalt, gold, emerald */
        sc->name = "CHROME GALLERY";
        sc->short_name = "CHROME";
        sc->sky_horizon = col_u8(126, 176, 226);
        sc->sky_zenith  = col_u8(18, 46, 108);
        sc->sky_glow    = col_u8(90, 112, 138);
        sc->sun_col     = col_rgb(4900, 4550, 3950);
        sc->sun_dir     = v3_norm(v3(FP_F(65, 10), FP_F(85, 10), FP_F(55, 10)));
        sc->has_sun_disc = 1;
        sc->has_stars   = 0;

        sc->floor_a     = col_u8(224, 230, 238);
        sc->floor_b     = col_u8(32, 42, 60);
        sc->ambient     = col_rgb(760, 860, 1040);
        sc->floor_refl  = 1024; /* 25% polished reflection */
        sc->floor_spec  = 1100;

        sc->cam_target  = v3(0, FP_F(110, 100), 0);
        sc->cam_dist    = FP_F(675, 100);
        sc->def_yaw     = -18;
        sc->def_pitch   = 22;
        sc->def_fov     = 50;

        Material chrome = {
            col_u8(228, 236, 246), col_rgb(3960, 4020, 4096), col_rgb(0, 0, 0),
            3480, 3800, 6, 1
        };
        Material ruby = {
            col_u8(224, 30, 56), col_rgb(4096, 2200, 2400), col_rgb(0, 0, 0),
            1920, 3200, 5, 1
        };
        Material cobalt = {
            col_u8(34, 108, 242), col_rgb(2450, 3200, 4096), col_rgb(0, 0, 0),
            1980, 3200, 5, 1
        };
        Material gold = {
            col_u8(244, 188, 48), col_rgb(4096, 3420, 1800), col_rgb(0, 0, 0),
            2760, 3600, 6, 1
        };
        Material emerald = {
            col_u8(28, 206, 112), col_rgb(2200, 4096, 2900), col_rgb(0, 0, 0),
            2100, 3100, 5, 1
        };

        sc->num_spheres = 5;
        set_sphere(&sc->spheres[0], v3(0, FP_F(132, 100), 0), FP_F(132, 100),
                   chrome, 0, 0, 0, 0);
        set_sphere(&sc->spheres[1], v3(0, FP_F(64, 100), 0), FP_F(62, 100),
                   ruby, FP_F(255, 100), FP_F(12, 100), 18, 1);
        set_sphere(&sc->spheres[2], v3(0, FP_F(64, 100), 0), FP_F(62, 100),
                   cobalt, FP_F(255, 100), FP_F(12, 100), 138, 1);
        set_sphere(&sc->spheres[3], v3(0, FP_F(72, 100), 0), FP_F(68, 100),
                   gold, FP_F(262, 100), FP_F(10, 100), 218, 1);
        set_sphere(&sc->spheres[4], v3(0, FP_F(44, 100), 0), FP_F(42, 100),
                   emerald, FP_F(315, 100), FP_F(8, 100), 72, -1);

        sc->num_lights = 2;
        sc->lights[0].pos = v3(FP_F(65, 10), FP_F(92, 10), FP_F(55, 10));
        sc->lights[0].col = col_rgb(4600, 4420, 4120);
        sc->lights[0].directional = 0;
        sc->lights[0].emitter_idx = -1;
        sc->lights[0].active = 1;

        sc->lights[1].pos = v3(FP_F(-68, 10), FP_F(52, 10), FP_F(-45, 10));
        sc->lights[1].col = col_rgb(1550, 2150, 3250);
        sc->lights[1].directional = 0;
        sc->lights[1].emitter_idx = -1;
        sc->lights[1].active = 1;
    } else if (idx == 1) {
        /* Scene 2: SOLAR ECLIPSE - Glowing central orb + 4 reflective moons */
        sc->name = "SOLAR ECLIPSE";
        sc->short_name = "ECLIPSE";
        sc->sky_horizon = col_u8(54, 28, 44);
        sc->sky_zenith  = col_u8(6, 9, 22);
        sc->sky_glow    = col_u8(120, 56, 26);
        sc->sun_col     = col_rgb(0, 0, 0);
        sc->sun_dir     = v3(0, FP_ONE, 0);
        sc->has_sun_disc = 0;
        sc->has_stars   = 1;

        sc->floor_a     = col_u8(46, 54, 74);
        sc->floor_b     = col_u8(14, 18, 28);
        sc->ambient     = col_rgb(380, 400, 520);
        sc->floor_refl  = 1480; /* 36% glossy obsidian reflection */
        sc->floor_spec  = 1800;

        sc->cam_target  = v3(0, FP_F(145, 100), 0);
        sc->cam_dist    = FP_F(680, 100);
        sc->def_yaw     = 14;
        sc->def_pitch   = 17;
        sc->def_fov     = 52;

        Material sun_orb = {
            col_u8(255, 172, 48), col_rgb(4096, 3600, 2200), col_rgb(9200, 4900, 1150),
            240, 1200, 4, 0
        };
        Material eclipse_moon = {
            col_u8(68, 76, 94), col_rgb(3400, 3550, 3900), col_rgb(0, 0, 0),
            3180, 3800, 6, 1
        };
        Material silver_moon = {
            col_u8(232, 238, 248), col_rgb(3950, 4020, 4096), col_rgb(0, 0, 0),
            3450, 3900, 6, 1
        };
        Material copper_moon = {
            col_u8(238, 128, 56), col_rgb(4096, 2800, 1700), col_rgb(0, 0, 0),
            2700, 3500, 5, 1
        };
        Material ice_moon = {
            col_u8(96, 188, 250), col_rgb(2600, 3650, 4096), col_rgb(0, 0, 0),
            2620, 3500, 6, 1
        };

        sc->num_spheres = 5;
        set_sphere(&sc->spheres[0], v3(0, FP_F(165, 100), 0), FP_F(94, 100),
                   sun_orb, 0, 0, 0, 0);
        set_sphere(&sc->spheres[1], v3(0, FP_F(162, 100), 0), FP_F(44, 100),
                   eclipse_moon, FP_F(188, 100), FP_F(10, 100), 68, 2);
        set_sphere(&sc->spheres[2], v3(0, FP_F(102, 100), 0), FP_F(54, 100),
                   silver_moon, FP_F(265, 100), FP_F(18, 100), 175, 1);
        set_sphere(&sc->spheres[3], v3(0, FP_F(212, 100), 0), FP_F(48, 100),
                   copper_moon, FP_F(285, 100), FP_F(20, 100), 285, 1);
        set_sphere(&sc->spheres[4], v3(0, FP_F(72, 100), 0), FP_F(58, 100),
                   ice_moon, FP_F(325, 100), FP_F(10, 100), 15, -1);

        sc->num_lights = 2;
        /* Point light right inside the glowing central sun orb */
        sc->lights[0].pos = sc->spheres[0].c;
        sc->lights[0].col = col_rgb(6600, 4600, 2250);
        sc->lights[0].directional = 0;
        sc->lights[0].emitter_idx = 0;
        sc->lights[0].active = 1;

        /* Cool cosmic rim light for metallic silhouettes */
        sc->lights[1].pos = v3(FP_F(-65, 10), FP_F(82, 10), FP_F(60, 10));
        sc->lights[1].col = col_rgb(1380, 1780, 2950);
        sc->lights[1].directional = 0;
        sc->lights[1].emitter_idx = -1;
        sc->lights[1].active = 1;
    } else if (idx == 2) {
        /* Scene 3: PRISM STACK - Exact tetrahedral pyramid of 4 glossy metallic spheres */
        sc->name = "PRISM STACK";
        sc->short_name = "PRISM";
        sc->sky_horizon = col_u8(186, 198, 220);
        sc->sky_zenith  = col_u8(38, 58, 94);
        sc->sky_glow    = col_u8(96, 86, 120);
        sc->sun_col     = col_rgb(4700, 4600, 4300);
        sc->sun_dir     = v3_norm(v3(FP_F(55, 10), FP_F(92, 10), FP_F(52, 10)));
        sc->has_sun_disc = 1;
        sc->has_stars   = 0;

        sc->floor_a     = col_u8(228, 224, 214);
        sc->floor_b     = col_u8(38, 42, 54);
        sc->ambient     = col_rgb(780, 820, 940);
        sc->floor_refl  = 1120; /* 27% gallery marble polish */
        sc->floor_spec  = 1250;

        sc->cam_target  = v3(0, FP_F(165, 100), 0);
        sc->cam_dist    = FP_F(660, 100);
        sc->def_yaw     = -14;
        sc->def_pitch   = 20;
        sc->def_fov     = 48;

        /* R = 1.05 -> base circumradius = 2*R/sqrt(3) = 1.2124, apex y = R + 2*R*sqrt(2/3) = 2.7646 */
        fp R = FP_F(105, 100);
        fp r_base = FP_F(12124, 10000);
        fp apex_y = FP_F(27646, 10000);

        Material chrome = {
            col_u8(236, 240, 248), col_rgb(4000, 4040, 4096), col_rgb(0, 0, 0),
            3440, 3900, 6, 1
        };
        Material gold = {
            col_u8(248, 196, 56), col_rgb(4096, 3450, 1850), col_rgb(0, 0, 0),
            2960, 3750, 6, 1
        };
        Material ruby = {
            col_u8(232, 36, 68), col_rgb(4096, 2200, 2500), col_rgb(0, 0, 0),
            2580, 3550, 6, 1
        };
        Material emerald = {
            col_u8(32, 218, 120), col_rgb(2300, 4096, 2950), col_rgb(0, 0, 0),
            2820, 3700, 6, 1
        };

        sc->num_spheres = 4;
        set_sphere(&sc->spheres[0], v3(0, R, 0), R, chrome, r_base, 0, 90, 1);
        set_sphere(&sc->spheres[1], v3(0, R, 0), R, gold,   r_base, 0, 210, 1);
        set_sphere(&sc->spheres[2], v3(0, R, 0), R, ruby,   r_base, 0, 330, 1);
        set_sphere(&sc->spheres[3], v3(0, apex_y, 0), R, emerald, 0, 0, 0, 0);

        sc->num_lights = 2;
        sc->lights[0].pos = v3(FP_F(58, 10), FP_F(94, 10), FP_F(55, 10));
        sc->lights[0].col = col_rgb(4750, 4550, 4280);
        sc->lights[0].directional = 0;
        sc->lights[0].emitter_idx = -1;
        sc->lights[0].active = 1;

        sc->lights[1].pos = v3(FP_F(-62, 10), FP_F(58, 10), FP_F(-52, 10));
        sc->lights[1].col = col_rgb(1900, 2380, 3350);
        sc->lights[1].directional = 0;
        sc->lights[1].emitter_idx = -1;
        sc->lights[1].active = 1;
    } else {
        /* Scene 4: NEON STUDIO - Dark moody floor + vivid cyan/magenta/amber glowing spheres */
        sc->name = "NEON STUDIO";
        sc->short_name = "NEON";
        sc->sky_horizon = col_u8(32, 18, 52);
        sc->sky_zenith  = col_u8(7, 8, 18);
        sc->sky_glow    = col_u8(78, 22, 112);
        sc->sun_col     = col_rgb(0, 0, 0);
        sc->sun_dir     = v3(0, FP_ONE, 0);
        sc->has_sun_disc = 0;
        sc->has_stars   = 1;

        sc->floor_a     = col_u8(34, 38, 54);
        sc->floor_b     = col_u8(10, 12, 18);
        sc->ambient     = col_rgb(260, 280, 390);
        sc->floor_refl  = 1760; /* 43% wet cyber-noir mirror floor */
        sc->floor_spec  = 2400;

        sc->cam_target  = v3(0, FP_F(118, 100), 0);
        sc->cam_dist    = FP_F(665, 100);
        sc->def_yaw     = 10;
        sc->def_pitch   = 22;
        sc->def_fov     = 52;

        Material obsidian_chrome = {
            col_u8(54, 62, 82), col_rgb(3880, 3960, 4096), col_rgb(0, 0, 0),
            3560, 4000, 7, 1
        };
        Material neon_cyan = {
            col_u8(32, 232, 255), col_rgb(1800, 3900, 4096), col_rgb(700, 5600, 7200),
            1350, 2600, 5, 0
        };
        Material neon_magenta = {
            col_u8(255, 38, 198), col_rgb(4096, 1800, 3600), col_rgb(7200, 820, 5400),
            1350, 2600, 5, 0
        };
        Material neon_amber = {
            col_u8(255, 168, 28), col_rgb(4096, 3300, 1500), col_rgb(7600, 4200, 520),
            1350, 2600, 5, 0
        };
        Material pearl_chrome = {
            col_u8(236, 238, 248), col_rgb(4020, 4040, 4096), col_rgb(0, 0, 0),
            3620, 4000, 7, 1
        };

        sc->num_spheres = 5;
        set_sphere(&sc->spheres[0], v3(0, FP_F(118, 100), 0), FP_F(118, 100),
                   obsidian_chrome, 0, 0, 0, 0);
        set_sphere(&sc->spheres[1], v3(0, FP_F(62, 100), 0), FP_F(56, 100),
                   neon_cyan, FP_F(248, 100), FP_F(14, 100), 34, 1);
        set_sphere(&sc->spheres[2], v3(0, FP_F(72, 100), 0), FP_F(56, 100),
                   neon_magenta, FP_F(248, 100), FP_F(14, 100), 154, 1);
        set_sphere(&sc->spheres[3], v3(0, FP_F(76, 100), 0), FP_F(58, 100),
                   neon_amber, FP_F(262, 100), FP_F(14, 100), 228, 1);
        set_sphere(&sc->spheres[4], v3(0, FP_F(244, 100), 0), FP_F(42, 100),
                   pearl_chrome, FP_F(150, 100), FP_F(12, 100), 330, -2);

        /* 3 colored point lights tied to the 3 glowing neon orbs + subtle overhead rim */
        sc->num_lights = 4;
        sc->lights[0].col = col_rgb(800, 4800, 5800);
        sc->lights[0].directional = 0;
        sc->lights[0].emitter_idx = 1;
        sc->lights[0].active = 1;

        sc->lights[1].col = col_rgb(5600, 900, 4400);
        sc->lights[1].directional = 0;
        sc->lights[1].emitter_idx = 2;
        sc->lights[1].active = 1;

        sc->lights[2].col = col_rgb(5900, 3400, 750);
        sc->lights[2].directional = 0;
        sc->lights[2].emitter_idx = 3;
        sc->lights[2].active = 1;

        sc->lights[3].pos = v3(FP_F(0, 10), FP_F(85, 10), FP_F(40, 10));
        sc->lights[3].col = col_rgb(1050, 1150, 1650);
        sc->lights[3].directional = 0;
        sc->lights[3].emitter_idx = -1;
        sc->lights[3].active = 1;
    }

    if (reset_cam) {
        g_yaw_slider = sc->def_yaw;
        g_yaw_deg16  = sc->def_yaw * 16;
        g_pitch_deg  = sc->def_pitch;
        g_fov_deg    = sc->def_fov;
    }
    update_scene_orbits(sc, g_orbit_phase);
}

/* --- Camera Basis Builder --- */

static void build_camera(Camera *cam, const Scene *sc,
                         int yaw_deg16, int pitch_deg, int fov_deg) {
    fp cy = cos_q16(yaw_deg16);
    fp sy = sin_q16(yaw_deg16);
    fp cp = cos_q16(pitch_deg * 16);
    fp sp = sin_q16(pitch_deg * 16);

    cam->pos.x = sc->cam_target.x + fp_mul(sc->cam_dist, fp_mul(cp, sy));
    cam->pos.y = sc->cam_target.y + fp_mul(sc->cam_dist, sp);
    cam->pos.z = sc->cam_target.z + fp_mul(sc->cam_dist, fp_mul(cp, cy));
    if (cam->pos.y < FP_F(35, 100)) cam->pos.y = FP_F(35, 100);

    cam->fwd   = v3_norm(v3_sub(sc->cam_target, cam->pos));
    cam->right = v3_norm(v3_cross(cam->fwd, v3(0, FP_ONE, 0)));
    cam->up    = v3_cross(cam->right, cam->fwd);

    int half_fov16 = fov_deg * 8; /* fov / 2 in 1/16 degrees */
    fp tan_half = fp_div(sin_q16(half_fov16), cos_q16(half_fov16));
    fp aspect = fp_div((fp)STAGE_W << FP_SHIFT, (fp)STAGE_H << FP_SHIFT);
    cam->v_vec = v3_scale(cam->up, tan_half);
    cam->u_vec = v3_scale(cam->right, fp_mul(tan_half, aspect));
}

/* --- Whitted 3D Raytracing Core --- */

/* Analytic ray-sphere intersection (Q16 fixed-point, Q32 exact discriminant) */
static inline fp intersect_sphere(Vec3 ro, Vec3 rd, const Sphere *s) {
    Vec3 oc = v3_sub(ro, s->c);
    fp b = v3_dot(oc, rd);
    fp c = v3_dot(oc, oc) - s->r2;
    if (c > 0 && b > 0) return -1;
    fp disc = b * b - (c * FP_ONE);
    if (disc <= 0) return -1;
    fp sq = (fp)isqrt64((u64)disc);
    fp t = -b - sq;
    if (t > T_EPS) return t;
    t = -b + sq;
    if (t > T_EPS) return t;
    return -1;
}

/* Real shadow ray test against all occluding spheres */
static int is_in_shadow(const Scene *sc, Vec3 origin, Vec3 dir,
                        fp max_dist, int ignore_sphere) {
    ++g_ray_count;
    for (int i = 0; i < sc->num_spheres; ++i) {
        if (!sc->spheres[i].active || i == ignore_sphere) continue;
        fp t = intersect_sphere(origin, dir, &sc->spheres[i]);
        if (t > T_EPS && t < max_dist) return 1;
    }
    return 0;
}

/* Atmospheric sky dome + sun halo disc + procedural starfield */
static Color sample_sky(Vec3 dir, const Scene *sc) {
    fp y = dir.y < 0 ? 0 : dir.y;
    fp inv = FP_ONE - y;
    fp t = FP_ONE - fp_mul(inv, inv);
    int f = (int)(t >> 4);
    if (f < 0) f = 0;
    if (f > C_ONE) f = C_ONE;
    Color c = col_lerp(sc->sky_horizon, sc->sky_zenith, f);

    /* Warm/cool horizon atmospheric band */
    if (y < (FP_ONE >> 2)) {
        fp band = (FP_ONE >> 2) - y; /* 0..16384 */
        int bf = (int)((band * band) >> 16); /* 0..4096 */
        c.r += (sc->sky_glow.r * bf) >> 13;
        c.g += (sc->sky_glow.g * bf) >> 13;
        c.b += (sc->sky_glow.b * bf) >> 13;
    }

    /* Sun / softbox sky disc for reflections & atmospheric scatter */
    if (sc->has_sun_disc) {
        fp sd = v3_dot(dir, sc->sun_dir);
        if (sd > 0) {
            fp halo = fp_pow_spec(sd, 4); /* sd^16 */
            int hf = (int)(halo >> 4);
            c.r += (sc->sun_col.r * hf) >> 13;
            c.g += (sc->sun_col.g * hf) >> 13;
            c.b += (sc->sun_col.b * hf) >> 13;
            if (sd > 64250LL) {
                fp core = (sd - 64250LL) * 51LL;
                if (core > FP_ONE) core = FP_ONE;
                int cf = (int)(core >> 4);
                c.r += (sc->sun_col.r * cf) >> 10;
                c.g += (sc->sun_col.g * cf) >> 10;
                c.b += (sc->sun_col.b * cf) >> 10;
            }
        }
    }

    /* Procedural pinpoint starfield for dark cosmic/neon scenes */
    if (sc->has_stars && y > 5000LL) {
        int gx = (int)((dir.x + FP_ONE) >> 8);
        int gy = (int)((dir.y + FP_ONE) >> 8);
        int gz = (int)((dir.z + FP_ONE) >> 8);
        int fx = (int)((dir.x + FP_ONE) & 255LL) - 128;
        int fy = (int)((dir.y + FP_ONE) & 255LL) - 128;
        int fz = (int)((dir.z + FP_ONE) & 255LL) - 128;
        if (fx * fx + fy * fy + fz * fz < 2200) {
            unsigned h = ((unsigned)gx * 73856093u) ^
                         ((unsigned)gy * 19349663u) ^
                         ((unsigned)gz * 83492791u);
            h ^= h >> 13;
            h *= 1274126177u;
            h ^= h >> 16;
            if ((h & 511u) == 0u) {
                int br = 1200 + (int)((h >> 9) & 2047u);
                c.r += br;
                c.g += br + 160;
                c.b += br + 420;
            }
        }
    }
    return c;
}

/* Compute smooth Fresnel boost (Schlick-style cubic grazing boost) */
static inline int compute_fresnel_refl(int base_refl, Vec3 rd, Vec3 n) {
    if (base_refl <= 0) return 0;
    fp ndotv = -v3_dot(rd, n);
    if (ndotv < 0) ndotv = 0;
    if (ndotv > FP_ONE) ndotv = FP_ONE;
    fp om = FP_ONE - ndotv;
    fp om2 = fp_mul(om, om);
    fp om3 = fp_mul(om2, om); /* 0..65536 */
    int f = (int)(om3 >> 4);  /* 0..4096 */
    int boost = ((C_ONE - base_refl) * f) >> 13; /* up to +50% of headroom */
    int res = base_refl + boost;
    return res > 3920 ? 3920 : res;
}

/* Recursive Whitted raytracer (spheres + checkerboard plane + shadows + 0..2 bounces) */
static Color trace_ray(const Scene *sc, Vec3 ro, Vec3 rd, int depth,
                       int shadows_on, int max_bounces) {
    ++g_ray_count;

    fp best_t = T_INF;
    int hit_sphere = -1;
    int hit_floor = 0;

    /* 1. Intersect all spheres */
    for (int i = 0; i < sc->num_spheres; ++i) {
        if (!sc->spheres[i].active) continue;
        fp t = intersect_sphere(ro, rd, &sc->spheres[i]);
        if (t > T_EPS && t < best_t) {
            best_t = t;
            hit_sphere = i;
        }
    }

    /* 2. Intersect checkerboard floor plane y = 0 */
    if (rd.y < -64LL && ro.y > 0) {
        fp tf = ((-ro.y) * FP_ONE) / rd.y;
        if (tf > T_EPS && tf < best_t && tf < T_FLOOR_MAX) {
            best_t = tf;
            hit_sphere = -1;
            hit_floor = 1;
        }
    }

    /* 3. Sky miss */
    if (hit_sphere < 0 && !hit_floor) {
        return sample_sky(rd, sc);
    }

    /* 4. Gather hit point, normal & material properties */
    Vec3 hit_p = v3_add(ro, v3_scale(rd, best_t));
    Vec3 n;
    Color albedo, spec_tint, emissive;
    int base_refl, spec_str, spec_shifts, metallic;
    int ao = C_ONE;

    if (hit_sphere >= 0) {
        const Sphere *sp = &sc->spheres[hit_sphere];
        n = v3_scale(v3_sub(hit_p, sp->c), sp->inv_r);
        if (v3_dot(n, rd) > 0) {
            n.x = -n.x; n.y = -n.y; n.z = -n.z;
        }
        albedo      = sp->mat.albedo;
        spec_tint   = sp->mat.spec_tint;
        emissive    = sp->mat.emissive;
        base_refl   = sp->mat.refl;
        spec_str    = sp->mat.spec_str;
        spec_shifts = sp->mat.spec_shifts;
        metallic    = sp->mat.metallic;
    } else {
        /* Procedural checkerboard floor with distance anti-aliasing & tile grout */
        n = v3(0, FP_ONE, 0);
        int tx = fp_floor_int(hit_p.x);
        int tz = fp_floor_int(hit_p.z);
        Color tile = (((tx + tz) & 1) == 0) ? sc->floor_a : sc->floor_b;

        /* Crisp architectural tile grout line for nearby tiles */
        if (best_t < (16LL * FP_ONE)) {
            int fx = (int)(hit_p.x & 65535LL);
            int fz = (int)(hit_p.z & 65535LL);
            if (fx < 1500 || fx > 64036 || fz < 1500 || fz > 64036) {
                tile.r = (tile.r * 7) >> 3;
                tile.g = (tile.g * 7) >> 3;
                tile.b = (tile.b * 7) >> 3;
            }
        }

        /* Anti-alias far checkerboard toward average floor tone to eliminate moire */
        if (best_t > (10LL * FP_ONE)) {
            Color avg = {
                (sc->floor_a.r + sc->floor_b.r) >> 1,
                (sc->floor_a.g + sc->floor_b.g) >> 1,
                (sc->floor_a.b + sc->floor_b.b) >> 1
            };
            fp aa_t = (best_t - 10LL * FP_ONE) / 28LL; /* 0..FP_ONE over 28 units */
            if (aa_t > FP_ONE) aa_t = FP_ONE;
            tile = col_lerp(tile, avg, (int)(aa_t >> 4));
        }

        /* Ground contact ambient occlusion directly beneath low spheres */
        for (int i = 0; i < sc->num_spheres; ++i) {
            const Sphere *sp = &sc->spheres[i];
            if (!sp->active) continue;
            fp gap = sp->c.y - sp->r;
            if (gap > FP_ONE) continue;
            fp dx = hit_p.x - sp->c.x;
            fp dz = hit_p.z - sp->c.z;
            fp d2 = (dx * dx + dz * dz) >> FP_SHIFT;
            fp lim = sp->r2 << 1;
            if (d2 < lim && lim > 0) {
                int prox = C_ONE - (int)((d2 * (fp)C_ONE) / lim);
                int occ = (prox * 1350) >> 12;
                ao -= occ;
            }
        }
        if (ao < 1800) ao = 1800;

        albedo      = tile;
        spec_tint   = col_rgb(C_ONE, C_ONE, C_ONE);
        emissive    = col_rgb(0, 0, 0);
        base_refl   = sc->floor_refl;
        spec_str    = sc->floor_spec;
        spec_shifts = 5;
        metallic    = 0;
    }

    /* 5. Direct Illumination: Ambient + Emissive + Lights (Diffuse + Specular + Shadows) */
    Color diff_acc = {
        ((albedo.r * sc->ambient.r) >> 12) * ao >> 12,
        ((albedo.g * sc->ambient.g) >> 12) * ao >> 12,
        ((albedo.b * sc->ambient.b) >> 12) * ao >> 12
    };
    diff_acc.r += emissive.r;
    diff_acc.g += emissive.g;
    diff_acc.b += emissive.b;
    /* Volumetric limb-darkening for glowing emissive orbs (blazing core -> rich corona rim) */
    if (emissive.r > 0 || emissive.g > 0 || emissive.b > 0) {
        fp ndotv = -v3_dot(rd, n);
        if (ndotv < 0) ndotv = 0;
        if (ndotv > FP_ONE) ndotv = FP_ONE;
        int core = 1536 + (int)((ndotv * 3584LL) >> FP_SHIFT); /* 0.375 at rim .. 1.25 at center */
        int hot  = (int)(fp_pow_spec(ndotv, 2) >> 4);          /* ndotv^4 blazing core boost */
        diff_acc.r = ((emissive.r * core) >> 12) + ((emissive.r * hot) >> 12);
        diff_acc.g = ((emissive.g * core) >> 12) + ((emissive.g * hot) >> 11);
        diff_acc.b = ((emissive.b * core) >> 12) + ((emissive.b * hot) >> 11);
    }

    Color spec_acc = { 0, 0, 0 };
    Vec3 shadow_o = v3_add(hit_p, v3_scale(n, SHADOW_EPS));

    for (int li = 0; li < sc->num_lights; ++li) {
        const Light *lt = &sc->lights[li];
        if (!lt->active) continue;

        /* Skip illuminating an emissive sphere with its own internal point light */
        if (hit_sphere >= 0 && lt->emitter_idx == hit_sphere) continue;

        Vec3 ldir;
        fp ldist;
        int atten = C_ONE;

        if (lt->directional) {
            ldir = lt->pos;
            ldist = T_INF;
        } else {
            Vec3 to_l = v3_sub(lt->pos, hit_p);
            ldist = v3_len(to_l);
            if (ldist < T_EPS) continue;
            ldir = v3_scale(to_l, fp_div(FP_ONE, ldist));
            /* Smooth physical point-light distance attenuation */
            fp d2 = fp_mul(ldist, ldist);
            if (lt->emitter_idx >= 0) {
                /* Local emissive orb light: vivid nearby falloff */
                fp denom = (6LL * FP_ONE) + d2;
                atten = (int)((11LL * (fp)C_ONE * FP_ONE) / denom);
                if (atten > 6144) atten = 6144;
            } else {
                /* Studio lamp: gentle falloff across the whole stage */
                fp denom = (90LL * FP_ONE) + d2;
                atten = (int)((125LL * (fp)C_ONE * FP_ONE) / denom);
                if (atten > 4800) atten = 4800;
            }
        }

        fp ndotl = v3_dot(n, ldir);
        if (ndotl <= 0) continue;

        /* Real Shadow Ray test against all spheres */
        if (shadows_on && is_in_shadow(sc, shadow_o, ldir, ldist - T_EPS, lt->emitter_idx)) {
            continue;
        }

        /* Lambertian diffuse */
        int df = (int)(((ndotl >> 4) * (fp)atten) >> 12); /* 0..~5000 */
        int lr = (lt->col.r * df) >> 12;
        int lg = (lt->col.g * df) >> 12;
        int lb = (lt->col.b * df) >> 12;
        diff_acc.r += (albedo.r * lr) >> 12;
        diff_acc.g += (albedo.g * lg) >> 12;
        diff_acc.b += (albedo.b * lb) >> 12;

        /* Blinn-Phong specular highlight */
        if (spec_str > 0) {
            Vec3 hvec = v3_norm(v3_sub(ldir, rd));
            fp ndoth = v3_dot(n, hvec);
            if (ndoth > 0) {
                fp spow = fp_pow_spec(ndoth, spec_shifts);
                int sf = (int)((((spow >> 4) * (fp)spec_str) >> 12) * (fp)atten >> 12);
                if (sf > 0) {
                    int sr = (lt->col.r * sf) >> 12;
                    int sg = (lt->col.g * sf) >> 12;
                    int sb = (lt->col.b * sf) >> 12;
                    if (metallic) {
                        spec_acc.r += (sr * spec_tint.r) >> 12;
                        spec_acc.g += (sg * spec_tint.g) >> 12;
                        spec_acc.b += (sb * spec_tint.b) >> 12;
                    } else {
                        spec_acc.r += sr;
                        spec_acc.g += sg;
                        spec_acc.b += sb;
                    }
                }
            }
        }
    }

    Color out;
    /* 6. Real Recursive Mirror Reflections (0, 1, or 2 bounces) */
    if (base_refl > 0 && depth < max_bounces) {
        int refl = compute_fresnel_refl(base_refl, rd, n);
        int inv_r = C_ONE - refl;
        Vec3 rdir = v3_reflect(rd, n);
        Color rcol = trace_ray(sc, shadow_o, rdir, depth + 1, shadows_on, max_bounces);
        if (metallic) {
            rcol.r = (rcol.r * spec_tint.r) >> 12;
            rcol.g = (rcol.g * spec_tint.g) >> 12;
            rcol.b = (rcol.b * spec_tint.b) >> 12;
        }
        out.r = ((diff_acc.r * inv_r + rcol.r * refl) >> 12) + spec_acc.r;
        out.g = ((diff_acc.g * inv_r + rcol.g * refl) >> 12) + spec_acc.g;
        out.b = ((diff_acc.b * inv_r + rcol.b * refl) >> 12) + spec_acc.b;
    } else {
        out.r = diff_acc.r + spec_acc.r;
        out.g = diff_acc.g + spec_acc.g;
        out.b = diff_acc.b + spec_acc.b;
    }

    /* 7. Smooth Atmospheric Distance Fog seamlessly matching Sky Horizon */
    if (best_t > FOG_START) {
        fp u = fp_div(best_t - FOG_START, FOG_END - FOG_START);
        if (u > FP_ONE) u = FP_ONE;
        fp fog_fp = fp_mul(u, u);
        int fog = (int)(fog_fp >> 4);
        if (fog > C_ONE) fog = C_ONE;
        Color fog_col = {
            sc->sky_horizon.r + (sc->sky_glow.r >> 1),
            sc->sky_horizon.g + (sc->sky_glow.g >> 1),
            sc->sky_horizon.b + (sc->sky_glow.b >> 1)
        };
        out = col_lerp(out, fog_col, fog);
    }

    return out;
}

/* --- Progressive Renderer (220x154 Live -> 440x308 Crisp Refine) --- */

static void render_live_220x154(const Scene *sc, int shadows_on, int max_bounces) {
    Camera cam;
    build_camera(&cam, sc, g_yaw_deg16, g_pitch_deg, g_fov_deg);

    long t0 = vibe_clock_ms();
    g_ray_count = 0;

    Vec3 top_left = v3_add(v3_sub(cam.fwd, cam.u_vec), cam.v_vec);
    Vec3 step_x = v3_scale(cam.u_vec, (2LL * FP_ONE) / LIVE_W);
    Vec3 step_y = v3_scale(cam.v_vec, (-2LL * FP_ONE) / LIVE_H);

    /* Center-of-pixel half-step offset */
    Vec3 row_start = v3_add(top_left, v3_add(v3_scale(step_x, FP_HALF),
                                             v3_scale(step_y, FP_HALF)));

    for (int y = 0; y < LIVE_H; ++y) {
        Vec3 dir_raw = row_start;
        unsigned *dst0 = hq_buf + (y * 2) * STAGE_W;
        unsigned *dst1 = dst0 + STAGE_W;
        for (int x = 0; x < LIVE_W; ++x) {
            Vec3 rd = v3_norm(dir_raw);
            Color c = trace_ray(sc, cam.pos, rd, 0, shadows_on, max_bounces);
            unsigned px = col_pack(c);
            int x2 = x << 1;
            dst0[x2]     = px;
            dst0[x2 + 1] = px;
            dst1[x2]     = px;
            dst1[x2 + 1] = px;
            dir_raw = v3_add(dir_raw, step_x);
        }
        row_start = v3_add(row_start, step_y);
    }

    long t1 = vibe_clock_ms();
    g_last_rays = g_ray_count;
    g_last_ms = (t0 >= 0 && t1 >= t0) ? (unsigned)(t1 - t0) : 0u;
    g_hq_row = 0;
    g_hq_done = 0;
    g_hq_rays = 0;
    g_hq_ms = 0;
    g_hq_active = !g_auto_orbit;
}

static void render_hq_slice_440x308(const Scene *sc, int rows) {
    if (g_hq_done || g_hq_row >= STAGE_H) {
        g_hq_done = 1;
        g_hq_active = 0;
        return;
    }

    Camera cam;
    build_camera(&cam, sc, g_yaw_deg16, g_pitch_deg, g_fov_deg);

    long t0 = vibe_clock_ms();
    g_ray_count = 0;

    Vec3 top_left = v3_add(v3_sub(cam.fwd, cam.u_vec), cam.v_vec);
    Vec3 step_x = v3_scale(cam.u_vec, (2LL * FP_ONE) / STAGE_W);
    Vec3 step_y = v3_scale(cam.v_vec, (-2LL * FP_ONE) / STAGE_H);

    int y_end = g_hq_row + rows;
    if (y_end > STAGE_H) y_end = STAGE_H;

    Vec3 row_start = v3_add(top_left, v3_add(v3_scale(step_x, FP_HALF),
                                             v3_scale(step_y, FP_HALF)));
    row_start = v3_add(row_start, v3_scale(step_y, (fp)g_hq_row << FP_SHIFT));

    for (int y = g_hq_row; y < y_end; ++y) {
        Vec3 dir_raw = row_start;
        unsigned *dst = hq_buf + y * STAGE_W;
        for (int x = 0; x < STAGE_W; ++x) {
            Vec3 rd = v3_norm(dir_raw);
            Color c = trace_ray(sc, cam.pos, rd, 0, g_shadows_on, g_max_bounces);
            dst[x] = col_pack(c);
            dir_raw = v3_add(dir_raw, step_x);
        }
        row_start = v3_add(row_start, step_y);
    }

    long t1 = vibe_clock_ms();
    g_hq_rays += g_ray_count;
    if (t0 >= 0 && t1 >= t0) g_hq_ms += (unsigned)(t1 - t0);
    g_hq_row = y_end;

    if (g_hq_row >= STAGE_H) {
        g_hq_done = 1;
        g_hq_active = 0;
        g_last_rays = g_hq_rays;
        g_last_ms = g_hq_ms;
    }
}

static void blit_hq_to_stage(int show_sweep_line) {
    for (int y = 0; y < STAGE_H; ++y) {
        const unsigned *src = hq_buf + y * STAGE_W;
        unsigned *dst = ag_fb + (STAGE_Y + y) * AG_W + STAGE_X;
        for (int x = 0; x < STAGE_W; ++x) dst[x] = src[x];
    }
    /* Subtle cyan scanline progress bar while refining 440x308 HQ */
    if (show_sweep_line && g_hq_active && !g_hq_done &&
        g_hq_row > 0 && g_hq_row < STAGE_H) {
        ag_rect_a(STAGE_X, STAGE_Y + g_hq_row, STAGE_W, 1, AG_ACCENT, 190);
    }
}

/* --- BMP Export Helper (24-bit Uncompressed BMP via art_gfx.h) --- */

static long export_viewport_bmp(const char *explicit_path,
                                char *saved_path, int saved_cap) {
    /* Ensure viewport pixels are freshly blitted without sweep line */
    blit_hq_to_stage(0);

    if (explicit_path) {
        long rc = ag_save_bmp_region(explicit_path, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
        if (rc >= 0 && saved_path) ag_scpy(saved_path, explicit_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/raytrace.bmp";
    long rc = ag_save_bmp_region(base, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/raytrace-");
            str_append_int(alt, (int)sizeof(alt), n);
            str_append(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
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
    char msg[64];
    msg[0] = 0;
    if (rc >= 0) {
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), saved);
        set_toast(msg, 3200u);
    } else {
        str_append(msg, (int)sizeof(msg), "EXPORT ERR (");
        str_append_int(msg, (int)sizeof(msg), rc);
        str_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, 3200u);
    }
}

/* --- Studio Chrome & Immediate-Mode Control Panel --- */

static int render_and_handle_ui(int clicked, int mx, int my, int retrace_live) {
    int need_retrace = retrace_live;
    int do_export = 0;

    ag_clear(AG_BG);

    /* Interactive viewport click: smoothly aim camera yaw/pitch */
    if (clicked && ag_hit(mx, my, STAGE_X, STAGE_Y, STAGE_W, STAGE_H)) {
        int cx = STAGE_X + STAGE_W / 2;
        int cy = STAGE_Y + STAGE_H / 2;
        int dyaw = ((mx - cx) * 30) / (STAGE_W / 2);
        int dpitch = ((cy - my) * 16) / (STAGE_H / 2);
        g_yaw_slider += dyaw;
        if (g_yaw_slider > 180) g_yaw_slider -= 360;
        if (g_yaw_slider < -180) g_yaw_slider += 360;
        g_yaw_deg16 = g_yaw_slider * 16;
        g_pitch_deg = ag_clamp(g_pitch_deg + dpitch, 5, 65);
        need_retrace = 1;
    }

    /* Right Control Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 171 */

    /* Section 1: Scenes (1..4) */
    ag_text(ix, 33, "SCENE (1-4)", AG_MUTED);
    int sn_w = ag_slen(g_scene.short_name) * 6;
    ag_text(ix + iw - sn_w, 33, g_scene.short_name, AG_ACCENT);

    for (int i = 0; i < NUM_SCENES; ++i) {
        int bx = ix + (i & 1) * 88;
        int by = 43 + (i >> 1) * 21;
        if (ag_button(bx, by, 83, 18, g_scene_btn[i],
                      g_scene_idx == i, AG_ACCENT, clicked, mx, my)) {
            g_scene_idx = i;
            g_orbit_phase = 0;
            build_scene(&g_scene, g_scene_idx, 1);
            need_retrace = 1;
        }
    }

    ag_rect(ix, 85, iw, 1, AG_BORDER);

    /* Section 2: Camera Controls */
    ag_text(ix, 90, "CAMERA", AG_MUTED);
    ag_text(ix + iw - 54, 90, "CLK STAGE", AG_MUTED);

    if (ag_slider(ix, 100, iw, 18, "YAW", &g_yaw_slider, -180, 180,
                  clicked, mx, my)) {
        g_yaw_deg16 = g_yaw_slider * 16;
        need_retrace = 1;
    }
    if (ag_slider(ix, 121, iw, 18, "PITCH", &g_pitch_deg, 5, 65,
                  clicked, mx, my)) {
        need_retrace = 1;
    }
    if (ag_slider(ix, 142, iw, 18, "FOV", &g_fov_deg, 30, 90,
                  clicked, mx, my)) {
        need_retrace = 1;
    }

    ag_rect(ix, 163, iw, 1, AG_BORDER);

    /* Section 3: Whitted Raytracer Controls */
    ag_text(ix, 168, "REFLECTIONS", AG_MUTED);
    ag_text(ix + iw - 48, 168, "0-2 BNCE", AG_MUTED);

    static const char *const refl_lbl[3] = { "0 OFF", "1 REFL", "2 REFL" };
    for (int b = 0; b <= 2; ++b) {
        int bx = ix + b * 58;
        if (ag_button(bx, 178, 54, 18, refl_lbl[b],
                      g_max_bounces == b, AG_ACCENT2, clicked, mx, my)) {
            g_max_bounces = b;
            need_retrace = 1;
        }
    }

    if (ag_button(ix, 199, 83, 18, g_shadows_on ? "SHADOWS ON" : "SHADOWS OFF",
                  g_shadows_on, AG_ACCENT, clicked, mx, my)) {
        g_shadows_on = !g_shadows_on;
        need_retrace = 1;
    }
    if (ag_button(ix + 88, 199, 83, 18, g_auto_orbit ? "ORBIT ON" : "ORBIT OFF",
                  g_auto_orbit, AG_OK, clicked, mx, my)) {
        g_auto_orbit = !g_auto_orbit;
        if (g_auto_orbit) {
            g_hq_active = 0;
            need_retrace = 1;
        } else {
            g_hq_row = 0;
            g_hq_done = 0;
            g_hq_rays = 0;
            g_hq_ms = 0;
            g_hq_active = 1;
        }
    }

    if (ag_button(ix, 220, 83, 18, "HQ 440x308",
                  (!g_auto_orbit && (g_hq_active || g_hq_done)),
                  AG_ACCENT2, clicked, mx, my)) {
        g_auto_orbit = 0;
        g_hq_row = 0;
        g_hq_done = 0;
        g_hq_rays = 0;
        g_hq_ms = 0;
        g_hq_active = 1;
    }
    if (ag_button(ix + 88, 220, 83, 18, "RESET CAM", 0, AG_WARN,
                  clicked, mx, my)) {
        g_max_bounces = 2;
        g_shadows_on = 1;
        g_orbit_phase = 0;
        build_scene(&g_scene, g_scene_idx, 1);
        need_retrace = 1;
    }

    ag_rect(ix, 241, iw, 1, AG_BORDER);

    /* Retrace live pass before drawing telemetry & viewport */
    if (need_retrace) {
        render_live_220x154(&g_scene, g_shadows_on, g_max_bounces);
    }

    /* Section 4: Progressive HQ Status & Telemetry */
    ag_text(ix, 246, "PROGRESSIVE HQ", AG_MUTED);
    int pct = g_hq_done ? 100 : (g_hq_active ? (g_hq_row * 100) / STAGE_H : 0);
    char hq_tag[16];
    hq_tag[0] = 0;
    if (g_auto_orbit) {
        ag_scpy(hq_tag, "LIVE", (int)sizeof(hq_tag));
    } else if (g_hq_done) {
        ag_scpy(hq_tag, "100%", (int)sizeof(hq_tag));
    } else {
        str_append_int(hq_tag, (int)sizeof(hq_tag), pct);
        str_append(hq_tag, (int)sizeof(hq_tag), "%");
    }
    int ht_w = ag_slen(hq_tag) * 6;
    ag_text(ix + iw - ht_w, 246, hq_tag, g_hq_done ? AG_OK : AG_ACCENT);

    /* HQ Progress Bar */
    ag_panel(ix, 256, iw, 10, AG_WELL, AG_BORDER);
    int fill_w = (pct * (iw - 4)) / 100;
    if (fill_w > 0) {
        unsigned bar_col = g_hq_done ? AG_OK : AG_ACCENT2;
        ag_rect(ix + 2, 258, fill_w, 6, bar_col);
    } else if (g_auto_orbit) {
        /* Subtle pulsing indicator in live orbit mode */
        ag_rect(ix + 2, 258, (iw - 4) / 2, 6, ag_blend(AG_PANEL2, AG_ACCENT, 130));
    }

    /* Telemetry Readout Well */
    ag_panel(ix, 269, iw, 31, AG_WELL, AG_BORDER);
    char line1[32], line2[32];
    line1[0] = 0;
    line2[0] = 0;
    unsigned disp_rays = (g_hq_active && !g_hq_done) ? g_hq_rays : g_last_rays;
    unsigned disp_ms   = (g_hq_active && !g_hq_done) ? g_hq_ms : g_last_ms;
    str_append(line1, (int)sizeof(line1), "RAYS:");
    if (disp_rays >= 1000u) {
        str_append_int(line1, (int)sizeof(line1), (long)(disp_rays / 1000u));
        str_append(line1, (int)sizeof(line1), "K");
    } else {
        str_append_int(line1, (int)sizeof(line1), (long)disp_rays);
    }
    str_append(line1, (int)sizeof(line1), "  ");
    str_append_int(line1, (int)sizeof(line1), (long)disp_ms);
    str_append(line1, (int)sizeof(line1), "ms");
    ag_text_clip(ix + 5, 274, iw - 10, line1, AG_TEXT);

    str_append(line2, (int)sizeof(line2), g_hq_done ? "440x308 HQ" :
                                          (g_hq_active ? "440x308 .." : "220x154 LV"));
    str_append(line2, (int)sizeof(line2), " D:");
    str_append_int(line2, (int)sizeof(line2), g_max_bounces);
    str_append(line2, (int)sizeof(line2), g_shadows_on ? " SH" : " --");
    ag_text_clip(ix + 5, 286, iw - 10, line2, AG_MUTED);

    /* Export BMP button */
    if (ag_button(ix, 304, iw, 19, "EXPORT BMP (S)", 0, AG_OK,
                  clicked, mx, my)) {
        do_export = 1;
    }

    ag_text(ix + 10, 327, "SPACE:HQ  B:REFL  H:SHAD", AG_MUTED);

    /* Viewport Frame & Blit */
    ag_frame(STAGE_X - 1, STAGE_Y - 1, STAGE_W + 2, STAGE_H + 2, AG_BORDER2);
    blit_hq_to_stage(1);

    /* Export must run after viewport is blitted */
    if (do_export) {
        trigger_interactive_export();
    }

    /* Top bar & Status bar */
    long now_ms = vibe_clock_ms();
    int show_toast = (g_toast[0] != 0 && now_ms >= 0 && (unsigned)now_ms < g_toast_until);

    char pill[40];
    pill[0] = 0;
    if (show_toast) {
        ag_scpy(pill, g_toast, (int)sizeof(pill));
    } else {
        str_append(pill, (int)sizeof(pill), g_scene.short_name);
        str_append(pill, (int)sizeof(pill), " ");
        str_append(pill, (int)sizeof(pill), g_hq_done ? "HQ" : "LIVE");
        str_append(pill, (int)sizeof(pill), " R:");
        str_append_int(pill, (int)sizeof(pill), g_max_bounces);
    }
    ag_topbar("VIBETRACER", "3D Whitted Raytracer", pill);

    char right_stat[32];
    right_stat[0] = 0;
    str_append(right_stat, (int)sizeof(right_stat), g_scene.name);
    str_append(right_stat, (int)sizeof(right_stat), g_hq_done ? " [HQ]" : " [2x]");

    const char *left_stat = show_toast
        ? g_toast
        : "1-4:Scene Space:Orbit/HQ B:Refl H:Shad IJKL:Cam []:FOV S:BMP Q:Quit";
    ag_statusbar(left_stat, right_stat);

    return need_retrace;
}

/* --- Buffer Allocation, CLI & Self-Test --- */

static int alloc_buffers(int open_canvas) {
    if (!hq_buf) {
        hq_buf = (unsigned *)vibe_alloc((unsigned)(STAGE_W * STAGE_H) * 4u);
        if (!hq_buf) return -VIBE_ENOMEM;
    }
    if (open_canvas) {
        int rc = ag_init();
        if (rc < 0) return rc;
    } else {
        if (!ag_fb) {
            ag_fb = (unsigned *)vibe_alloc((unsigned)(AG_W * AG_H) * 4u);
            if (!ag_fb) return -VIBE_ENOMEM;
        }
        if (!ag_io_scratch) {
            ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
            if (!ag_io_scratch) return -VIBE_ENOMEM;
        }
    }
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "VibeTracer - Interactive 3D Whitted Raytracing Studio (640x360)\n"
        "Usage: vibetracer [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Raytrace Chrome Gallery offscreen, verify shadows &\n"
        "               reflections, export /home/user/vibetracer-test.bmp,\n"
        "               and exit 0 on success\n"
        "\n"
        "Interactive Controls:\n"
        "  1-4          Switch scene (Chrome Gallery, Solar Eclipse, Prism Stack, Neon Studio)\n"
        "  Space        Toggle Auto-Orbit (pausing triggers crisp 440x308 HQ refine)\n"
        "  b            Cycle reflection bounces (0 / 1 / 2)\n"
        "  h            Toggle real shadow rays On/Off\n"
        "  i / k        Adjust camera Pitch\n"
        "  j / l        Adjust camera Yaw\n"
        "  [ / ]        Adjust camera FOV (30..90 deg)\n"
        "  Click stage  Aim camera smoothly\n"
        "  s            Export viewport BMP (/home/user/raytrace.bmp)\n"
        "  r            Reset camera & raytracer defaults\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_buffers(0) < 0) {
        vibe_print("vibetracer: FAIL alloc\n");
        return 1;
    }

    /* 1. Sanity-check scenes 1..3 produce valid non-flat rays */
    for (int s = 1; s < NUM_SCENES; ++s) {
        g_scene_idx = s;
        g_orbit_phase = 0;
        build_scene(&g_scene, s, 1);
        Camera cam;
        build_camera(&cam, &g_scene, g_yaw_deg16, g_pitch_deg, g_fov_deg);
        unsigned first_px = 0;
        int varied = 0;
        for (int j = 0; j < 8; ++j) {
            fp vy = FP_ONE - ((fp)(j * 2 + 1) * FP_ONE) / 8LL;
            for (int i = 0; i < 8; ++i) {
                fp vx = ((fp)(i * 2 + 1) * FP_ONE) / 8LL - FP_ONE;
                Vec3 rd = v3_norm(v3_add(cam.fwd,
                                  v3_add(v3_scale(cam.u_vec, vx),
                                         v3_scale(cam.v_vec, vy))));
                unsigned px = col_pack(trace_ray(&g_scene, cam.pos, rd, 0, 1, 2));
                if (i == 0 && j == 0) first_px = px;
                else if (px != first_px) varied = 1;
            }
        }
        if (!varied) {
            vibe_print("vibetracer: FAIL scene flat\n");
            return 1;
        }
    }

    /* 2. Build Chrome Gallery (Scene 0) and raytrace offscreen */
    g_scene_idx = 0;
    g_orbit_phase = 0;
    g_max_bounces = 2;
    g_shadows_on = 1;
    g_auto_orbit = 0;
    build_scene(&g_scene, 0, 1);
    render_and_handle_ui(0, 0, 0, 1);
    blit_hq_to_stage(0);

    /* 3. Verify non-flat image & luminance dynamic range */
    int bright_cnt = 0, mid_cnt = 0, dark_cnt = 0;
    int min_lum = 999, max_lum = 0;
    for (int y = 0; y < STAGE_H; y += 2) {
        for (int x = 0; x < STAGE_W; x += 2) {
            unsigned px = ag_getpx(STAGE_X + x, STAGE_Y + y);
            int lum = (int)((px >> 16) & 255u) +
                      (int)((px >> 8) & 255u) +
                      (int)(px & 255u);
            if (lum < min_lum) min_lum = lum;
            if (lum > max_lum) max_lum = lum;
            if (lum >= 450) ++bright_cnt;
            else if (lum <= 170) ++dark_cnt;
            else ++mid_cnt;
        }
    }
    if (bright_cnt < 250 || dark_cnt < 250 || mid_cnt < 250 || (max_lum - min_lum) < 350) {
        vibe_print("vibetracer: FAIL contrast\n");
        return 1;
    }

    /* 4. Verify real shadow ray & 2-bounce reflection luminance deltas */
    Camera cam;
    build_camera(&cam, &g_scene, g_yaw_deg16, g_pitch_deg, g_fov_deg);
    long shadow_lum_diff = 0;
    int shadow_px_diff = 0;
    long refl_lum_diff = 0;
    int refl_px_diff = 0;

    for (int gy = 0; gy < 28; ++gy) {
        fp vy = FP_ONE - ((fp)(gy * 2 + 1) * FP_ONE) / 28LL;
        for (int gx = 0; gx < 36; ++gx) {
            fp vx = ((fp)(gx * 2 + 1) * FP_ONE) / 36LL - FP_ONE;
            Vec3 rd = v3_norm(v3_add(cam.fwd,
                              v3_add(v3_scale(cam.u_vec, vx),
                                     v3_scale(cam.v_vec, vy))));
            unsigned p_full  = col_pack(trace_ray(&g_scene, cam.pos, rd, 0, 1, 2));
            unsigned p_nosh  = col_pack(trace_ray(&g_scene, cam.pos, rd, 0, 0, 2));
            unsigned p_noref = col_pack(trace_ray(&g_scene, cam.pos, rd, 0, 1, 0));

            int l_full  = (int)((p_full  >> 16) & 255u) + (int)((p_full  >> 8) & 255u) + (int)(p_full  & 255u);
            int l_nosh  = (int)((p_nosh  >> 16) & 255u) + (int)((p_nosh  >> 8) & 255u) + (int)(p_nosh  & 255u);
            int l_noref = (int)((p_noref >> 16) & 255u) + (int)((p_noref >> 8) & 255u) + (int)(p_noref & 255u);

            if (l_nosh > l_full + 10) {
                shadow_lum_diff += (long)(l_nosh - l_full);
                ++shadow_px_diff;
            }
            int dr = ag_abs((int)((p_full >> 16) & 255u) - (int)((p_noref >> 16) & 255u)) +
                     ag_abs((int)((p_full >> 8)  & 255u) - (int)((p_noref >> 8)  & 255u)) +
                     ag_abs((int)(p_full & 255u)         - (int)(p_noref & 255u));
            if (dr > 15) {
                refl_lum_diff += (long)(ag_abs(l_full - l_noref) + dr);
                ++refl_px_diff;
            }
        }
    }

    if (shadow_px_diff < 12 || shadow_lum_diff < 500) {
        vibe_print("vibetracer: FAIL shadows\n");
        return 1;
    }
    if (refl_px_diff < 25 || refl_lum_diff < 1500) {
        vibe_print("vibetracer: FAIL reflections\n");
        return 1;
    }

    /* 5. Export verified Chrome Gallery BMP */
    const char *out_path = "/home/user/vibetracer-test.bmp";
    long rc = export_viewport_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibetracer: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibetracer: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibetracer: OK\n");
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
        vibe_print("vibetracer: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_buffers(1) < 0) {
        vibe_print("vibetracer: unable to open 640x360 canvas\n");
        return 1;
    }

    g_scene_idx = 0;
    g_auto_orbit = 1;
    g_max_bounces = 2;
    g_shadows_on = 1;
    g_orbit_phase = 0;
    build_scene(&g_scene, g_scene_idx, 1);

    long last_ms = vibe_clock_ms();
    if (last_ms < 0) last_ms = 0;

    int running = 1;
    int dirty_ui = 1;
    int dirty_trace = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;

        /* Drain pending keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k >= '1' && k <= '4') {
                g_scene_idx = (int)(k - '1');
                g_orbit_phase = 0;
                build_scene(&g_scene, g_scene_idx, 1);
                dirty_ui = 1;
                dirty_trace = 1;
            } else if (k == ' ') {
                g_auto_orbit = !g_auto_orbit;
                if (g_auto_orbit) {
                    g_hq_active = 0;
                    dirty_trace = 1;
                } else {
                    g_hq_row = 0;
                    g_hq_done = 0;
                    g_hq_rays = 0;
                    g_hq_ms = 0;
                    g_hq_active = 1;
                }
                dirty_ui = 1;
            } else if (k == 'b' || k == 'B') {
                g_max_bounces = (g_max_bounces + 1) % 3;
                dirty_ui = 1;
                dirty_trace = 1;
            } else if (k == 'h' || k == 'H') {
                g_shadows_on = !g_shadows_on;
                dirty_ui = 1;
                dirty_trace = 1;
            } else if (k == 'j' || k == 'J') {
                g_yaw_slider -= 10;
                if (g_yaw_slider < -180) g_yaw_slider += 360;
                g_yaw_deg16 = g_yaw_slider * 16;
                dirty_ui = 1;
                dirty_trace = 1;
            } else if (k == 'l' || k == 'L') {
                g_yaw_slider += 10;
                if (g_yaw_slider > 180) g_yaw_slider -= 360;
                g_yaw_deg16 = g_yaw_slider * 16;
                dirty_ui = 1;
                dirty_trace = 1;
            } else if (k == 'i' || k == 'I') {
                g_pitch_deg = ag_clamp(g_pitch_deg + 5, 5, 65);
                dirty_ui = 1;
                dirty_trace = 1;
            } else if (k == 'k' || k == 'K') {
                g_pitch_deg = ag_clamp(g_pitch_deg - 5, 5, 65);
                dirty_ui = 1;
                dirty_trace = 1;
            } else if (k == '[') {
                g_fov_deg = ag_clamp(g_fov_deg - 5, 30, 90);
                dirty_ui = 1;
                dirty_trace = 1;
            } else if (k == ']') {
                g_fov_deg = ag_clamp(g_fov_deg + 5, 30, 90);
                dirty_ui = 1;
                dirty_trace = 1;
            } else if (k == 's' || k == 'S') {
                trigger_interactive_export();
                dirty_ui = 1;
            } else if (k == 'r' || k == 'R') {
                g_max_bounces = 2;
                g_shadows_on = 1;
                g_orbit_phase = 0;
                build_scene(&g_scene, g_scene_idx, 1);
                dirty_ui = 1;
                dirty_trace = 1;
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
            dirty_ui = 1;
        }

        /* Advance clock for live auto-orbit or toast expiry */
        long now = vibe_clock_ms();
        if (now < 0) now = last_ms + 33;
        int dt = (int)(now - last_ms);
        last_ms = now;
        if (dt < 0 || dt > 120) dt = 33;

        if (g_auto_orbit && dt > 0) {
            /* Smooth sphere orbit (~32 deg/sec) + gentle camera orbit (~9 deg/sec) */
            int phase_step = (dt * 32 * 16) / 1000;
            if (phase_step < 4) phase_step = 4;
            g_orbit_phase = (g_orbit_phase + phase_step) % (360 * 16);

            int yaw_step = (dt * 9 * 16) / 1000;
            if (yaw_step < 1) yaw_step = 1;
            g_yaw_deg16 += yaw_step;
            if (g_yaw_deg16 > 180 * 16) g_yaw_deg16 -= 360 * 16;
            g_yaw_slider = g_yaw_deg16 / 16;

            update_scene_orbits(&g_scene, g_orbit_phase);
            dirty_ui = 1;
            dirty_trace = 1;
        }

        /* Expire toast notification cleanly */
        if (g_toast[0] != 0 && (unsigned)now >= g_toast_until) {
            g_toast[0] = 0;
            dirty_ui = 1;
        }

        /* Step progressive 440x308 HQ refine slice when paused */
        if (!g_auto_orbit && !dirty_trace && g_hq_active && !g_hq_done) {
            render_hq_slice_440x308(&g_scene, HQ_SLICE_ROWS);
            dirty_ui = 1;
        }

        if (dirty_ui || dirty_trace) {
            render_and_handle_ui(clicked, mx, my, dirty_trace);
            if (ag_present() < 0) break;
            dirty_ui = 0;
            dirty_trace = 0;
        }

        vibe_sleep((g_auto_orbit || (g_hq_active && !g_hq_done)) ? 10u : 25u);
    }

    return 0;
}
