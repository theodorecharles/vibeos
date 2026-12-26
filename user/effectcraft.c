/* EffectCraft — Real-Time Procedural Shader & VFX Generator Studio for VibeOS
 * Native x86-64 ELF64 graphical application (640x360, pure integer math).
 *
 * 8 Real-Time Procedural Shaders:
 *   1. Plasma          (multi-harmonic sine interference + cycling LUT)
 *   2. Metaballs       (4 orbiting potential fields + glowing iso-contour)
 *   3. Warp Tunnel     (polar atan2 / reciprocal-radius perspective tunnel)
 *   4. Doom Fire       (classic cellular heat-propagation flame simulation)
 *   5. Water Ripple    (2-buffer wave equation — click viewport to drop waves)
 *   6. 3D Starfield    (perspective depth-trailed stars with warp steering)
 *   7. Kaleidoscope    (6-fold dihedral symmetrical evolving geometric mandala)
 *   8. Mandelbrot Zoom (Q36.28 fixed-point fractal zoomer — click to re-center)
 *
 * CLI Modes:
 *   --help       Print usage and keyboard shortcuts
 *   --self-test  Render Plasma + Metaballs offscreen, save BMP, print OK
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* Viewport geometry inside the 640x360 studio frame */
#define VP_X 98
#define VP_Y 29
#define VP_W 440
#define VP_H 308

/* Logical 2x-upscaled shader grid (220x154 -> exact 2x -> 440x308) */
#define SH_W 220
#define SH_H 154
#define SH_PIX (SH_W * SH_H)

/* Oversized polar tunnel lookup table for smooth dynamic center sway */
#define TUN_PAD 20
#define TUN_W (SH_W + TUN_PAD * 2)
#define TUN_H (SH_H + TUN_PAD * 2)

/* Fixed-point precision for 64-bit Mandelbrot explorer */
#define FP_BITS 28
#define FP_ONE  (1LL << FP_BITS)

/* Starfield star count */
#define NUM_STARS 280

enum EcEffect {
    EFFECT_PLASMA = 0,
    EFFECT_METABALLS,
    EFFECT_TUNNEL,
    EFFECT_FIRE,
    EFFECT_RIPPLE,
    EFFECT_STARFIELD,
    EFFECT_KALEIDOSCOPE,
    EFFECT_MANDELBROT,
    EFFECT_COUNT
};

enum EcPalette {
    PAL_NEON = 0,
    PAL_FIRE,
    PAL_OCEAN,
    PAL_AURORA,
    PAL_MONO,
    PAL_COUNT
};

struct EcStar {
    int x;
    int y;
    int z;
    int prev_z;
    unsigned char tint;
};

/* Precomputed integer math & shader tables */
static int sin_lut[256];
static int kal_cos[90];
static int kal_sin[90];
static unsigned pal_lut[256];

static unsigned char  tunnel_ang[TUN_W * TUN_H];
static unsigned short tunnel_dist[TUN_W * TUN_H];
static unsigned char  tunnel_shade[TUN_W * TUN_H];

static unsigned short kal_ang[SH_PIX];
static unsigned char  kal_rad[SH_PIX];

/* Stateful simulation buffers */
static unsigned char fire_buf[SH_PIX];
static short rip_a[SH_PIX];
static short rip_b[SH_PIX];
static int rip_flip = 0;
static struct EcStar stars[NUM_STARS];

/* Fast xorshift32 PRNG */
static unsigned rng_state = 0x51a7f3c9u;

static unsigned ec_rand(void) {
    unsigned x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

/* Exact octant atan table: round(atan(i/64) * 540 / pi) for i = 0..64.
 * Maps 0..45 deg to 0..135; full 360 deg = 1080 (exact multiple of 6 and 12). */
static const unsigned char ec_atan_oct[65] = {
      0,   3,   5,   8,  11,  13,  16,  19,  21,  24,  27,  29,  32,  34,  37,  40,
     42,  45,  47,  50,  52,  54,  57,  59,  62,  64,  66,  69,  71,  73,  75,  78,
     80,  82,  84,  86,  88,  90,  92,  94,  96,  98, 100, 102, 104, 105, 107, 109,
    111, 112, 114, 116, 117, 119, 120, 122, 124, 125, 127, 128, 129, 131, 132, 134,
    135
};

static int ec_atan2_1080(int dy, int dx) {
    if (dx == 0 && dy == 0) return 0;
    int ax = ag_abs(dx);
    int ay = ag_abs(dy);
    int a;
    if (ax >= ay) {
        int num = ay * 64;
        int idx = num / ax;
        int rem = num - idx * ax;
        int v0 = (int)ec_atan_oct[idx];
        int v1 = (idx < 64) ? (int)ec_atan_oct[idx + 1] : v0;
        a = v0 + ((v1 - v0) * rem) / ax;
        if (dx >= 0 && dy >= 0) return a;
        if (dx <  0 && dy >= 0) return 540 - a;
        if (dx <  0 && dy <  0) return 540 + a;
        return (1080 - a) % 1080;
    } else {
        int num = ax * 64;
        int idx = num / ay;
        int rem = num - idx * ay;
        int v0 = (int)ec_atan_oct[idx];
        int v1 = (idx < 64) ? (int)ec_atan_oct[idx + 1] : v0;
        a = v0 + ((v1 - v0) * rem) / ay;
        if (dx >= 0 && dy >= 0) return 270 - a;
        if (dx <  0 && dy >= 0) return 270 + a;
        if (dx <  0 && dy <  0) return 810 - a;
        return (810 + a) % 1080;
    }
}

/* Studio state */
static struct {
    int effect;
    int palette;
    int speed;          /* 0..100 */
    int scale;          /* 10..100 */
    int shift;          /* 0..359 */
    int intensity;      /* 10..100 */
    int paused;

    int time_acc;       /* Accumulated animation ticks */
    int sim_acc;        /* Fractional step accumulator for fire/ripple */
    int pulse;          /* Click pulse for plasma/tunnel */

    /* Metaballs click attractor */
    int meta_attr_x;
    int meta_attr_y;
    int meta_attr_life;

    /* Water ripple auto-drop timer */
    int rip_auto_timer;

    /* Starfield steering center & clear flag */
    int star_cx;
    int star_cy;
    int star_clear;

    /* Kaleidoscope pattern variant */
    int kal_mode;

    /* Mandelbrot explorer state (Q36.28 fixed point) */
    long long mandel_cx;
    long long mandel_cy;
    long long mandel_span;
    int mandel_dir;

    /* Capture feedback toast */
    char toast[96];
    int toast_timer;
    int capture_flash;
    int capture_seq;

    /* Live FPS counter */
    int fps;
} st;

static const char *effect_labels[EFFECT_COUNT] = {
    "1 Plasma",
    "2 Metaballs",
    "3 Warp Tunnel",
    "4 Doom Fire",
    "5 Water Ripple",
    "6 3D Starfield",
    "7 Kaleidoscope",
    "8 Mandelbrot"
};

static const char *effect_subtitles[EFFECT_COUNT] = {
    "1/8 Multi-Harmonic Plasma",
    "2/8 Organic Metaballs",
    "3/8 Polar Warp Tunnel",
    "4/8 Doom Cellular Fire",
    "5/8 Wave Water Ripple",
    "6/8 3D Warp Starfield",
    "7/8 D6 Kaleidoscope",
    "8/8 Mandelbrot Fractal"
};

static const char *effect_tip1[EFFECT_COUNT] = {
    "Click view:",
    "Click view:",
    "Click view:",
    "Click view:",
    "Click view:",
    "Click view:",
    "Click view:",
    "Click view:"
};

static const char *effect_tip2[EFFECT_COUNT] = {
    "wave pulse",
    "attract orb",
    "warp surge",
    "ignite fire",
    "drop ripples",
    "steer warp",
    "morph mode",
    "zoom center"
};

static const char *palette_names[PAL_COUNT] = {
    "Neon", "Fire", "Ocean", "Aurora", "Mono"
};

static const unsigned palette_accents[PAL_COUNT] = {
    0xd946efu, 0xf97316u, 0x0ea5e9u, 0x10b981u, 0xcbd5e1u
};

/* Helper: smooth mirrored cyclic lookup into 0..255 palette */
static inline unsigned pal_cycle(int v) {
    int idx = 128 + ((sin_lut[v & 255] * 127) >> 8);
    if (idx < 0) idx = 0;
    if (idx > 255) idx = 255;
    return pal_lut[idx];
}

/* Rebuild 256-entry RGB palette LUT from active preset, Color Shift, and Intensity */
static void pal_rebuild(void) {
    int shift = st.shift;
    int inten = st.intensity;
    /* Intensity gain: 10..100 maps smoothly from dim moody (~38%) to vibrant overdrive (~118%) */
    int gain = 88 + (inten * 212) / 100;

    pal_lut[0] = 0x000000u;
    for (int t = 1; t < 256; ++t) {
        int h = 0, s = 0, v = 0;
        switch (st.palette) {
        case PAL_NEON:
            h = (200 + (t * 130) / 255 + shift) % 360;
            s = (t < 212) ? 248 : 248 - ((t - 212) * 195) / 43;
            v = (t < 20) ? (t * 4) : (80 + ((t - 20) * 175) / 235);
            break;
        case PAL_FIRE:
            h = ((t * 58) / 255 + shift) % 360;
            s = (t < 185) ? 255 : 255 - ((t - 185) * 238) / 70;
            v = (t < 32) ? (t * 3) : ag_clamp(96 + ((t - 32) * 159) / 145, 0, 255);
            break;
        case PAL_OCEAN:
            h = (234 - (t * 64) / 255 + shift) % 360;
            if (h < 0) h += 360;
            s = (t < 204) ? (220 + (t * 32) / 204) : 252 - ((t - 204) * 212) / 51;
            v = (t < 24) ? (t * 3) : (72 + ((t - 24) * 183) / 231);
            break;
        case PAL_AURORA:
            h = (128 + (t * 160) / 255 + shift) % 360;
            s = (t < 208) ? 238 : 238 - ((t - 208) * 185) / 47;
            v = (t < 22) ? (t * 3) : (66 + ((t - 22) * 189) / 233);
            break;
        default: /* PAL_MONO */
            h = shift % 360;
            s = (shift == 0) ? 0 : 56;
            v = t;
            break;
        }
        v = ag_clamp((v * gain) >> 8, 0, 255);
        pal_lut[t] = ag_hsv(h, ag_clamp(s, 0, 255), v);
    }
}

/* Precompute sine, tunnel polar, and kaleidoscope lookup tables once at startup */
static void ec_init_tables(void) {
    for (int i = 0; i < 256; ++i) {
        sin_lut[i] = ag_sin256((i * 360) / 256);
    }
    for (int s = 0; s < 90; ++s) {
        /* 0..89 maps linearly to 0..30 deg; amplify 2x (0..60 deg) for crisp petals */
        int deg = (s * 2) / 3;
        kal_cos[s] = ag_cos256(deg);
        kal_sin[s] = ag_sin256(deg);
    }

    /* Polar Warp Tunnel LUT (oversized 260x194 so center can sway dynamically) */
    int tcx = TUN_W / 2;
    int tcy = TUN_H / 2;
    for (int y = 0; y < TUN_H; ++y) {
        int dy = y - tcy;
        for (int x = 0; x < TUN_W; ++x) {
            int dx = x - tcx;
            int idx = y * TUN_W + x;
            int ang1080 = ec_atan2_1080(dy, dx);
            tunnel_ang[idx] = (unsigned char)((ang1080 * 256) / 1080);
            unsigned r2 = (unsigned)(dx * dx + dy * dy);
            unsigned r = ag_isqrt(r2);
            unsigned inv_r = 14400u / (r + 3u);
            if (inv_r > 65535u) inv_r = 65535u;
            tunnel_dist[idx] = (unsigned short)inv_r;
            /* Depth fog darkens smoothly into the vanishing point */
            int sh = (int)ag_min((int)(r * 5u), 255);
            tunnel_shade[idx] = (unsigned char)sh;
        }
    }

    /* Kaleidoscope polar LUT for 220x154 */
    int kcx = SH_W / 2;
    int kcy = SH_H / 2;
    for (int y = 0; y < SH_H; ++y) {
        int dy = y - kcy;
        for (int x = 0; x < SH_W; ++x) {
            int dx = x - kcx;
            int idx = y * SH_W + x;
            kal_ang[idx] = (unsigned short)ec_atan2_1080(dy, dx);
            unsigned r = ag_isqrt((unsigned)(dx * dx + dy * dy));
            kal_rad[idx] = (unsigned char)ag_min((int)r, 255);
        }
    }
}

/* ---- Stateful Effect Initializers & Helpers ---- */

static void fire_ignite_spot(int cx, int cy, int radius) {
    int r2 = radius * radius;
    for (int dy = -radius; dy <= radius; ++dy) {
        int y = cy + dy;
        if (y < 1 || y >= SH_H) continue;
        for (int dx = -radius; dx <= radius; ++dx) {
            int x = cx + dx;
            if (x < 0 || x >= SH_W) continue;
            if (dx * dx + dy * dy <= r2) {
                fire_buf[y * SH_W + x] = (unsigned char)(235 + (ec_rand() % 21u));
            }
        }
    }
}

static void fire_step(void) {
    /* Refresh glowing base fuel row */
    int base_min = ag_clamp(165 + (st.intensity * 70) / 100, 140, 240);
    int phase = st.time_acc * 3;
    for (int x = 0; x < SH_W; ++x) {
        int wave = (sin_lut[(x * 4 + phase) & 255] + sin_lut[(x * 9 - phase * 2) & 255]) >> 4;
        int v = base_min + wave + (int)(ec_rand() & 31u);
        fire_buf[(SH_H - 1) * SH_W + x] = (unsigned char)ag_clamp(v, 0, 255);
        /* Secondary hot coal row for denser base flames */
        if ((ec_rand() & 3u) == 0u) {
            fire_buf[(SH_H - 2) * SH_W + x] = (unsigned char)ag_clamp(v - 8, 0, 255);
        }
    }

    /* Cooling rate inversely controlled by Scale (10 = low flame, 100 = roaring tall fire) */
    static const signed char wind[4] = { -1, 0, 0, 1 };
    int cool_mul = ag_clamp(130 - st.scale, 28, 125);
    for (int y = 1; y < SH_H; ++y) {
        int row = y * SH_W;
        int dst_row = (y - 1) * SH_W;
        for (int x = 0; x < SH_W; ++x) {
            unsigned r = ec_rand();
            int src = (int)fire_buf[row + x];
            int decay = (int)(((r & 3u) * (unsigned)cool_mul) >> 6);
            if (decay == 0 && (r & 12u) == 0u) decay = 1;
            int nx = x + (int)wind[(r >> 4) & 3u];
            if (nx < 0) nx = 0;
            else if (nx >= SH_W) nx = SH_W - 1;
            int nv = src - decay;
            fire_buf[dst_row + nx] = (nv > 0) ? (unsigned char)nv : 0;
        }
    }
}

static void fire_reset(void) {
    vu_memset(fire_buf, 0, sizeof(fire_buf));
    for (int i = 0; i < 110; ++i) {
        st.time_acc += 1;
        fire_step();
    }
}

static void ripple_drop(int cx, int cy, int radius, int amp) {
    short *cur = rip_flip ? rip_b : rip_a;
    int r2 = radius * radius;
    for (int dy = -radius; dy <= radius; ++dy) {
        int y = cy + dy;
        if (y < 2 || y >= SH_H - 2) continue;
        for (int dx = -radius; dx <= radius; ++dx) {
            int x = cx + dx;
            if (x < 2 || x >= SH_W - 2) continue;
            int d2 = dx * dx + dy * dy;
            if (d2 <= r2) {
                int falloff = (amp * (r2 - d2)) / (r2 + 1);
                int idx = y * SH_W + x;
                int nv = (int)cur[idx] + falloff;
                cur[idx] = (short)ag_clamp(nv, -1800, 1800);
            }
        }
    }
}

static void ripple_step(void) {
    short *cur = rip_flip ? rip_b : rip_a;
    short *prv = rip_flip ? rip_a : rip_b;
    /* Higher Scale = lower damping = wider propagating waves */
    int damp_shift = (st.scale >= 70) ? 6 : ((st.scale >= 35) ? 5 : 4);

    for (int y = 1; y < SH_H - 1; ++y) {
        int row = y * SH_W;
        for (int x = 1; x < SH_W - 1; ++x) {
            int i = row + x;
            int nv = ((int)cur[i - 1] + (int)cur[i + 1] +
                      (int)cur[i - SH_W] + (int)cur[i + SH_W]) >> 1;
            nv -= (int)prv[i];
            nv -= (nv >> damp_shift);
            prv[i] = (short)ag_clamp(nv, -1800, 1800);
        }
    }
    rip_flip ^= 1;
}

static void ripple_reset(void) {
    vu_memset(rip_a, 0, sizeof(rip_a));
    vu_memset(rip_b, 0, sizeof(rip_b));
    rip_flip = 0;
    ripple_drop(SH_W / 2, SH_H / 2, 7, 900);
    ripple_drop(SH_W / 3, SH_H / 3, 5, 700);
    ripple_drop((SH_W * 2) / 3, (SH_H * 2) / 3, 6, 750);
    for (int i = 0; i < 14; ++i) ripple_step();
}

static void star_respawn(struct EcStar *s, int random_z) {
    int sx = (int)(ec_rand() % 65536u) - 32768;
    int sy = (int)(ec_rand() % 65536u) - 32768;
    if (ag_abs(sx) < 1200 && ag_abs(sy) < 1200) sx = 4096;
    s->x = sx;
    s->y = sy;
    s->z = random_z ? (int)(120u + (ec_rand() % 3950u)) : 4096;
    s->prev_z = s->z;
    s->tint = (unsigned char)(110u + (ec_rand() % 140u));
}

static void starfield_reset(void) {
    st.star_cx = VP_W / 2;
    st.star_cy = VP_H / 2;
    st.star_clear = 1;
    for (int i = 0; i < NUM_STARS; ++i) star_respawn(&stars[i], 1);
}

static void mandel_reset(void) {
    /* Seahorse Valley scenic anchor: (-0.743643887, +0.131825904) in Q36.28 */
    st.mandel_cx = -199620389LL;
    st.mandel_cy =   35386746LL;
    st.mandel_span = 3LL * FP_ONE;
    st.mandel_dir = 1;
}

static void ec_reset_current_effect(void) {
    st.pulse = 0;
    switch (st.effect) {
    case EFFECT_FIRE:
        fire_reset();
        break;
    case EFFECT_RIPPLE:
        ripple_reset();
        break;
    case EFFECT_STARFIELD:
        starfield_reset();
        break;
    case EFFECT_MANDELBROT:
        mandel_reset();
        break;
    case EFFECT_METABALLS:
        st.meta_attr_life = 0;
        break;
    case EFFECT_KALEIDOSCOPE:
        st.kal_mode = 0;
        break;
    default:
        break;
    }
}

static void ec_init_state(void) {
    st.effect = EFFECT_PLASMA;
    st.palette = PAL_NEON;
    st.speed = 55;
    st.scale = 50;
    st.shift = 0;
    st.intensity = 82;
    st.paused = 0;
    st.time_acc = 0;
    st.sim_acc = 0;
    st.pulse = 0;
    st.meta_attr_x = SH_W / 2;
    st.meta_attr_y = SH_H / 2;
    st.meta_attr_life = 0;
    st.rip_auto_timer = 0;
    st.kal_mode = 0;
    st.toast[0] = 0;
    st.toast_timer = 0;
    st.capture_flash = 0;
    st.capture_seq = 0;
    st.fps = 60;

    pal_rebuild();
    fire_reset();
    ripple_reset();
    starfield_reset();
    mandel_reset();
}

/* ---- 2x Scanline Writer Directly Into Viewport Framebuffer ---- */
static inline unsigned *vp_row_ptr(int sy) {
    return ag_fb + (VP_Y + sy * 2) * AG_W + VP_X;
}

static inline void vp_dup_row(int sy) {
    unsigned *r0 = ag_fb + (VP_Y + sy * 2) * AG_W + VP_X;
    unsigned *r1 = r0 + AG_W;
    for (int i = 0; i < VP_W; ++i) r1[i] = r0[i];
}

/* ---- 1. PLASMA (Multi-Harmonic Sine Interference) ---- */
static void render_plasma(void) {
    int t = st.time_acc;
    int t1 = t * 2;
    int t2 = (t * 3) >> 1;
    int t3 = t;
    int t4 = (t * 5) >> 1;
    int pshift = st.pulse * 4;

    /* Scale controls spatial harmonic frequency */
    int f1 = 1 + (st.scale * 5) / 100;
    int f2 = 1 + (st.scale * 4) / 100;
    int f3 = 2 + (st.scale * 6) / 100;

    /* Two orbiting interference centers using ag_cos256 / ag_sin256 */
    int cx1 = (SH_W / 2) + ((ag_cos256(t * 2) * 58) >> 8);
    int cy1 = (SH_H / 2) + ((ag_sin256(t * 3) * 42) >> 8);
    int cx2 = (SH_W / 2) + ((ag_sin256(t * 2 + 120) * 64) >> 8);
    int cy2 = (SH_H / 2) + ((ag_cos256(t * 4 + 45) * 46) >> 8);

    for (int y = 0; y < SH_H; ++y) {
        unsigned *dst = vp_row_ptr(y);
        int wy = sin_lut[(y * f2 + t2) & 255];
        int dy1 = y - cy1;
        int dy1_sq = dy1 * dy1;
        int dy2 = y - cy2;
        int dy2_sq = dy2 * dy2;

        for (int x = 0; x < SH_W; ++x) {
            int wx = sin_lut[(x * f1 + t1) & 255];
            int wd = sin_lut[((x + y) * f2 - t3) & 255];
            int dx1 = x - cx1;
            int dx2 = x - cx2;
            int d1 = (int)ag_isqrt((unsigned)(dx1 * dx1 + dy1_sq));
            int d2 = (int)ag_isqrt((unsigned)(dx2 * dx2 + dy2_sq));
            int wr1 = sin_lut[(d1 * f3 - t4) & 255];
            int wr2 = sin_lut[(d2 * f2 + t2) & 255];

            int sum = (wx + wy + wd + wr1 + wr2) >> 3;
            int idx = (sum + t3 + pshift) & 255;
            unsigned col = pal_cycle(idx);
            dst[x * 2] = col;
            dst[x * 2 + 1] = col;
        }
        vp_dup_row(y);
    }
}

/* ---- 2. METABALLS (4 Orbiting Potential Fields + Glowing Threshold Contour) ---- */
static void render_metaballs(void) {
    int t = st.time_acc;
    int bx[4], by[4], br[4];

    bx[0] = (SH_W / 2) + ((ag_cos256(t * 2) * 62) >> 8);
    by[0] = (SH_H / 2) + ((ag_sin256(t * 3) * 44) >> 8);
    bx[1] = (SH_W / 2) + ((ag_sin256(t * 3 + 85) * 68) >> 8);
    by[1] = (SH_H / 2) + ((ag_cos256(t * 2 + 40) * 48) >> 8);
    bx[2] = (SH_W / 2) + ((ag_cos256(t * 4 + 170) * 56) >> 8);
    by[2] = (SH_H / 2) + ((ag_sin256(t * 5 + 110) * 38) >> 8);
    bx[3] = (SH_W / 2) + ((ag_sin256(t * 2 + 250) * 52) >> 8);
    by[3] = (SH_H / 2) + ((ag_cos256(t * 4 + 210) * 42) >> 8);

    /* Gently pull orb 3 toward recent click */
    if (st.meta_attr_life > 0) {
        int k = ag_min(st.meta_attr_life * 4, 220);
        bx[3] = (bx[3] * (256 - k) + st.meta_attr_x * k) >> 8;
        by[3] = (by[3] * (256 - k) + st.meta_attr_y * k) >> 8;
    }

    int base_r = 24000 + st.scale * 900;
    br[0] = base_r;
    br[1] = (base_r * 85) / 100;
    br[2] = (base_r * 75) / 100;
    br[3] = (base_r * 92) / 100;

    int thresh = 155;
    int band = 26;

    for (int y = 0; y < SH_H; ++y) {
        unsigned *dst = vp_row_ptr(y);
        int dy2[4];
        for (int b = 0; b < 4; ++b) {
            int dy = y - by[b];
            dy2[b] = dy * dy + 12;
        }
        for (int x = 0; x < SH_W; ++x) {
            int dx0 = x - bx[0];
            int dx1 = x - bx[1];
            int dx2 = x - bx[2];
            int dx3 = x - bx[3];
            int sum = br[0] / (dx0 * dx0 + dy2[0])
                    + br[1] / (dx1 * dx1 + dy2[1])
                    + br[2] / (dx2 * dx2 + dy2[2])
                    + br[3] / (dx3 * dx3 + dy2[3]);

            int idx;
            if (sum < thresh - band) {
                /* Subtle dark ambient aura outside the blobs */
                idx = (sum * 46) / (thresh - band);
            } else if (sum < thresh + band) {
                /* Luminous electric iso-surface contour ring */
                int dist = ag_abs(sum - thresh);
                int glow = 250 - (dist * 140) / band;
                idx = ag_clamp(glow, 60, 255);
            } else {
                /* Molten organic core ramping into specular center */
                int core = 128 + ((sum - (thresh + band)) * 120) / 170;
                idx = ag_clamp(core, 128, 255);
            }
            unsigned col = pal_lut[idx];
            dst[x * 2] = col;
            dst[x * 2 + 1] = col;
        }
        vp_dup_row(y);
    }
}

/* ---- 3. WARP TUNNEL (Polar Atan2 / Reciprocal-Radius Perspective Tunnel) ---- */
static void render_tunnel(void) {
    int t = st.time_acc;
    int ox = TUN_PAD + ((ag_cos256(t * 2) * 16) >> 8);
    int oy = TUN_PAD + ((ag_sin256(t * 3) * 14) >> 8);
    int rot = (t * 2) & 255;
    int fly = (t * 5) + st.pulse * 6;
    int ring_scale = 140 + st.scale * 3;
    int twist = (sin_lut[(t * 2) & 255] * 28) >> 8;

    for (int y = 0; y < SH_H; ++y) {
        unsigned *dst = vp_row_ptr(y);
        int trow = (y + oy) * TUN_W + ox;
        for (int x = 0; x < SH_W; ++x) {
            int ti = trow + x;
            int ang = (int)tunnel_ang[ti];
            int depth = ((int)tunnel_dist[ti] * ring_scale) >> 10;
            int shade = (int)tunnel_shade[ti];

            int u = (ang * 2 + rot + ((depth * twist) >> 7)) & 255;
            int v = (depth + fly) & 255;

            /* Procedural glowing energy-ribbed tunnel texture */
            int tex = ((u ^ v) & 63) * 2
                    + ((sin_lut[(u * 2) & 255] + sin_lut[(v * 2) & 255]) >> 3) + 88;
            if ((v & 31) < 3 || (u & 31) < 2) tex += 68;
            tex = ag_clamp(tex, 0, 255);

            int idx = (tex * shade) >> 8;
            unsigned col = pal_lut[ag_clamp(idx, 0, 255)];
            dst[x * 2] = col;
            dst[x * 2 + 1] = col;
        }
        vp_dup_row(y);
    }
}

/* ---- 4. DOOM FIRE (Cellular Heat-Propagation Flame Simulation) ---- */
static void render_fire(void) {
    for (int y = 0; y < SH_H; ++y) {
        unsigned *dst = vp_row_ptr(y);
        int row = y * SH_W;
        for (int x = 0; x < SH_W; ++x) {
            unsigned col = pal_lut[fire_buf[row + x]];
            dst[x * 2] = col;
            dst[x * 2 + 1] = col;
        }
        vp_dup_row(y);
    }
}

/* ---- 5. WATER RIPPLE (2-Buffer Wave Equation + Refraction & Specular) ---- */
static void render_ripple(void) {
    const short *cur = rip_flip ? rip_b : rip_a;
    int t = st.time_acc;
    int tile = 6 + (st.scale / 12);

    for (int y = 0; y < SH_H; ++y) {
        unsigned *dst = vp_row_ptr(y);
        int ym = (y > 0) ? (y - 1) : 0;
        int yp = (y < SH_H - 1) ? (y + 1) : (SH_H - 1);
        int row = y * SH_W;

        for (int x = 0; x < SH_W; ++x) {
            int xm = (x > 0) ? (x - 1) : 0;
            int xp = (x < SH_W - 1) ? (x + 1) : (SH_W - 1);

            int h = (int)cur[row + x];
            int gx = (int)cur[row + xp] - (int)cur[row + xm];
            int gy = (int)cur[yp * SH_W + x] - (int)cur[ym * SH_W + x];

            /* Refracted procedural underwater caustic floor */
            int rx = x + (gx >> 4);
            int ry = y + (gy >> 4);
            int c1 = sin_lut[(rx * tile + t) & 255];
            int c2 = sin_lut[(ry * tile - t) & 255];
            int c3 = sin_lut[((rx + ry) * (tile >> 1) + (t >> 1)) & 255];
            int base = 82 + ((c1 + c2 + c3) >> 4);

            /* Subtle tiled pool grid lines for unmistakable refraction bending */
            if (((rx & 15) == 0) || ((ry & 15) == 0)) base += 24;

            /* Directional specular glint + wave elevation boost */
            int spec = (gx + gy) >> 2;
            int idx = ag_clamp(base + (h >> 4) + spec, 4, 255);
            unsigned col = pal_lut[idx];
            dst[x * 2] = col;
            dst[x * 2 + 1] = col;
        }
        vp_dup_row(y);
    }
}

/* ---- 6. 3D STARFIELD (Native 440x308 Perspective Depth-Trailed Stars) ---- */
static void vp_clip_line(int x0, int y0, int x1, int y1, unsigned col) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int steps = 0;
    for (;;) {
        if (x0 >= 0 && x0 < VP_W && y0 >= 0 && y0 < VP_H) {
            ag_fb[(VP_Y + y0) * AG_W + (VP_X + x0)] = col;
        }
        if (x0 == x1 && y0 == y1) break;
        if (++steps > 220) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void render_starfield(int advance) {
    /* Smoothly relax warp steering center back toward viewport center */
    if (advance) {
        st.star_cx += (VP_W / 2 - st.star_cx) / 24;
        st.star_cy += (VP_H / 2 - st.star_cy) / 24;
    }

    if (st.star_clear) {
        ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x03050bu);
        st.star_clear = 0;
    } else if (advance) {
        /* Crisp 62.5% phosphor persistence fade directly on the 440x308 viewport */
        for (int y = 0; y < VP_H; ++y) {
            unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
            for (int x = 0; x < VP_W; ++x) {
                unsigned px = row[x];
                if (px) row[x] = ((px & 0xfefefeu) >> 1) + ((px & 0xf8f8f8u) >> 3);
            }
        }
    } else {
        /* When paused, clear cleanly so parameter adjustments (Scale/Palette) redraw sharp */
        ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x03050bu);
    }

    int fov = 140 + st.scale * 4;
    int dz = 6 + (st.speed * 135) / 100;
    int cx = st.star_cx;
    int cy = st.star_cy;

    for (int i = 0; i < NUM_STARS; ++i) {
        struct EcStar *s = &stars[i];
        if (advance) {
            s->prev_z = s->z;
            s->z -= dz;
            if (s->z <= 64) {
                star_respawn(s, 0);
                continue;
            }
        }

        int sx = cx + (s->x * fov) / (s->z * 48);
        int sy = cy + (s->y * fov) / (s->z * 48);
        if (sx < -24 || sx >= VP_W + 24 || sy < -24 || sy >= VP_H + 24) {
            if (advance) star_respawn(s, 0);
            continue;
        }

        int pz = s->prev_z;
        if (pz < s->z + 24) pz = s->z + 24 + (dz >> 1);
        int px = cx + (s->x * fov) / (pz * 48);
        int py = cy + (s->y * fov) / (pz * 48);

        /* Depth brightness ramps up as stars approach the camera */
        int bright = ag_clamp(255 - ((s->z * 215) >> 12), 45, 255);
        int lut_idx = ag_clamp((bright * (int)s->tint) >> 8, 28, 255);
        unsigned trail_col = pal_lut[lut_idx];
        unsigned head_col = ag_blend(trail_col, 0xffffffu, ag_clamp((bright - 120) * 2, 0, 210));

        vp_clip_line(px, py, sx, sy, trail_col);

        /* Bright glowing star core (2x2 for mid/near stars, 3x3 cross for very close) */
        if (sx >= 1 && sx < VP_W - 1 && sy >= 1 && sy < VP_H - 1) {
            ag_fb[(VP_Y + sy) * AG_W + (VP_X + sx)] = head_col;
            if (s->z < 2000) {
                ag_fb[(VP_Y + sy) * AG_W + (VP_X + sx + 1)] = head_col;
                ag_fb[(VP_Y + sy + 1) * AG_W + (VP_X + sx)] = head_col;
                ag_fb[(VP_Y + sy + 1) * AG_W + (VP_X + sx + 1)] = trail_col;
            }
            if (s->z < 850) {
                ag_fb[(VP_Y + sy - 1) * AG_W + (VP_X + sx)] = trail_col;
                ag_fb[(VP_Y + sy) * AG_W + (VP_X + sx - 1)] = trail_col;
            }
        }
    }
}

/* ---- 7. KALEIDOSCOPE (6-Fold Dihedral Symmetrical Geometric Mandala) ---- */
static void render_kaleidoscope(void) {
    int t = st.time_acc;
    int rot = (t * 3) % 1080;
    int t1 = t * 2;
    int t2 = (t * 3) >> 1;
    int t3 = t;
    int sc = 18 + (st.scale * 42) / 100;
    int mode = st.kal_mode;

    for (int y = 0; y < SH_H; ++y) {
        unsigned *dst = vp_row_ptr(y);
        int row = y * SH_W;
        for (int x = 0; x < SH_W; ++x) {
            int i = row + x;
            int a = (int)kal_ang[i] + rot;
            if (a >= 1080) a -= 1080;
            /* Exact 6-fold (60 deg = 180) sector with mirror fold at 30 deg (= 90) */
            int s = a % 180;
            if (s >= 90) s = 179 - s;

            int r = (int)kal_rad[i];
            int u = (r * kal_cos[s]) >> 8;
            int v = (r * kal_sin[s]) >> 8;

            int w1 = sin_lut[(((u * sc) >> 4) + t1) & 255];
            int w2 = sin_lut[(((v * sc) >> 4) - t2) & 255];
            int w3 = sin_lut[((((u + v) * sc) >> 4) + t3) & 255];
            int w4 = sin_lut[(((r * sc) >> 4) - t1) & 255];

            int val;
            if (mode == 0) {
                /* Stained-glass geometric lotus mandala */
                int geom = (ag_abs(w1 + w2) + ag_abs(w3 - w4)) >> 2;
                int petals = sin_lut[((s * 6 + r * 2 - t2) & 255)] >> 3;
                val = geom + petals + t3;
            } else if (mode == 1) {
                /* Sharp crystalline diamond lattice */
                int d1 = ag_abs(((u * sc) >> 4) - ((v * sc) >> 4));
                int d2 = ag_abs(w1 - w3) >> 1;
                val = d1 + d2 + (w4 >> 2) + t2;
            } else {
                /* Concentric interference starburst */
                int star = ((u ^ v) * 2) + ((w1 + w2 + w4) >> 2);
                val = star + t1;
            }

            unsigned col = pal_cycle(val);
            dst[x * 2] = col;
            dst[x * 2 + 1] = col;
        }
        vp_dup_row(y);
    }
}

/* ---- 8. MANDELBROT ZOOM (Q36.28 Fixed-Point Interactive Fractal Zoomer) ---- */
static long long mandel_effective_span(void) {
    /* Scale 50 -> 1.0x, Scale 100 -> 3.5x closer, Scale 10 -> 1.57x wider */
    long long span = (st.mandel_span * (long long)(120 - st.scale)) / 70LL;
    if (span < (FP_ONE >> 15)) span = (FP_ONE >> 15);
    return span;
}

static void render_mandelbrot(int advance) {
    if (advance && st.speed > 0) {
        long long rate = 8LL + ((long long)st.speed * 44LL) / 100LL;
        if (st.mandel_dir > 0) {
            st.mandel_span -= (st.mandel_span * rate) >> 12;
            if (st.mandel_span <= (FP_ONE >> 14)) {
                st.mandel_span = (FP_ONE >> 14);
                st.mandel_dir = -1;
            }
        } else {
            st.mandel_span += (st.mandel_span * rate) >> 12;
            if (st.mandel_span >= 3LL * FP_ONE) {
                st.mandel_span = 3LL * FP_ONE;
                st.mandel_dir = 1;
            }
        }
    }

    long long span_x = mandel_effective_span();
    long long span_y = (span_x * (long long)SH_H) / (long long)SH_W;
    long long step_x = span_x / (long long)SH_W;
    long long step_y = span_y / (long long)SH_H;
    long long x_start = st.mandel_cx - (span_x >> 1);
    long long y_start = st.mandel_cy - (span_y >> 1);

    int max_iter = 28 + (st.intensity * 56) / 100;
    int color_phase = (st.time_acc * 2) & 255;
    const long long bail = 4LL * FP_ONE;
    const long long two = 2LL * FP_ONE;
    const long long qtr = FP_ONE >> 2;
    const long long bulb_r2 = FP_ONE >> 4;

    long long ci = y_start;
    for (int y = 0; y < SH_H; ++y, ci += step_y) {
        unsigned *dst = vp_row_ptr(y);
        long long ci2 = (ci > -two && ci < two) ? ((ci * ci) >> FP_BITS) : bail;
        long long cr = x_start;

        for (int x = 0; x < SH_W; ++x, cr += step_x) {
            unsigned col;
            if (cr <= -two || cr >= two || ci <= -two || ci >= two) {
                col = pal_cycle(color_phase);
            } else {
                /* Fast O(1) main cardioid & period-2 bulb interior bailout */
                int inside = 0;
                if (cr > -FP_ONE && cr < FP_ONE && ci > -FP_ONE && ci < FP_ONE) {
                    long long r1 = cr + FP_ONE;
                    if (((r1 * r1) >> FP_BITS) + ci2 < bulb_r2) {
                        inside = 1;
                    } else {
                        long long crq = cr - qtr;
                        long long q = ((crq * crq) >> FP_BITS) + ci2;
                        if (((q * (q + crq)) >> FP_BITS) < (ci2 >> 2)) {
                            inside = 1;
                        }
                    }
                }

                if (inside) {
                    col = 0x05070fu;
                } else {
                    long long zr = 0, zi = 0, zr2 = 0, zi2 = 0;
                    int iter = 0;
                    while (iter < max_iter && zr2 + zi2 <= bail) {
                        zi = ((zr * zi) >> (FP_BITS - 1)) + ci;
                        zr = zr2 - zi2 + cr;
                        zr2 = (zr * zr) >> FP_BITS;
                        zi2 = (zi * zi) >> FP_BITS;
                        ++iter;
                    }
                    if (iter >= max_iter) {
                        col = 0x05070fu;
                    } else {
                        int cidx = (iter * 7 + color_phase) & 255;
                        col = pal_cycle(cidx);
                    }
                }
            }
            dst[x * 2] = col;
            dst[x * 2 + 1] = col;
        }
        vp_dup_row(y);
    }
}

/* ---- Unified Effect Dispatcher & Simulation Advance ---- */
static void ec_step_simulation(int dt_ms) {
    if (st.paused) return;

    int step = (dt_ms * st.speed) / 16;
    if (step == 0 && st.speed > 0) step = 1;
    st.time_acc += (step + 3) >> 2;
    if (st.pulse > 0) --st.pulse;
    if (st.meta_attr_life > 0) --st.meta_attr_life;

    /* Cellular/wave simulations advance proportionally to Speed */
    st.sim_acc += st.speed;
    int substeps = 0;
    while (st.sim_acc >= 50 && substeps < 3) {
        st.sim_acc -= 50;
        ++substeps;
        if (st.effect == EFFECT_FIRE) {
            fire_step();
        } else if (st.effect == EFFECT_RIPPLE) {
            ripple_step();
        }
    }

    /* Gentle automatic raindrops in Water Ripple so scene stays vibrant */
    if (st.effect == EFFECT_RIPPLE && st.speed > 0) {
        st.rip_auto_timer += st.speed;
        if (st.rip_auto_timer >= 1400) {
            st.rip_auto_timer = 0;
            int rx = 14 + (int)(ec_rand() % (unsigned)(SH_W - 28));
            int ry = 14 + (int)(ec_rand() % (unsigned)(SH_H - 28));
            int amp = 350 + (st.intensity * 6);
            ripple_drop(rx, ry, 4 + (int)(ec_rand() % 3u), amp);
        }
    }
}

static void ec_render_effect(int advance) {
    switch (st.effect) {
    case EFFECT_PLASMA:       render_plasma(); break;
    case EFFECT_METABALLS:    render_metaballs(); break;
    case EFFECT_TUNNEL:       render_tunnel(); break;
    case EFFECT_FIRE:         render_fire(); break;
    case EFFECT_RIPPLE:       render_ripple(); break;
    case EFFECT_STARFIELD:    render_starfield(advance); break;
    case EFFECT_KALEIDOSCOPE: render_kaleidoscope(); break;
    case EFFECT_MANDELBROT:   render_mandelbrot(advance); break;
    default:                  render_plasma(); break;
    }
}

static void ec_select_effect(int idx) {
    if (idx < 0 || idx >= EFFECT_COUNT) return;
    st.effect = idx;
    if (idx == EFFECT_STARFIELD) {
        st.star_clear = 1;
    }
}

/* ---- BMP Capture Export ---- */
static void ec_set_toast(const char *msg, int frames) {
    ag_scpy(st.toast, msg, (int)sizeof(st.toast));
    st.toast_timer = frames;
}

static void ec_build_capture_path(char *out, int cap, int seq) {
    if (seq <= 0) {
        ag_scpy(out, "/home/user/effectcraft.bmp", cap);
        return;
    }
    const char *prefix = "/home/user/effectcraft-";
    int k = 0;
    while (prefix[k] && k < cap - 12) { out[k] = prefix[k]; ++k; }
    char num[16];
    ag_int_str(num, seq + 1);
    for (int i = 0; num[i] && k < cap - 6; ++i) out[k++] = num[i];
    const char *ext = ".bmp";
    for (int i = 0; ext[i] && k < cap - 1; ++i) out[k++] = ext[i];
    out[k] = 0;
}

static long ec_capture_bmp(void) {
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int tries = 0; tries < 99; ++tries) {
        ec_build_capture_path(path, (int)sizeof(path), st.capture_seq);
        rc = ag_save_bmp_region(path, VP_X, VP_Y, VP_W, VP_H);
        if (rc != -VIBE_EEXIST) break;
        ++st.capture_seq;
    }
    if (rc >= 0) {
        ++st.capture_seq;
        char msg[96];
        int k = 0;
        const char *hdr = "Saved ";
        while (hdr[k]) { msg[k] = hdr[k]; ++k; }
        for (int i = 0; path[i] && k < 72; ++i) msg[k++] = path[i];
        msg[k++] = ' '; msg[k++] = '(';
        char sz[16];
        ag_int_str(sz, rc);
        for (int i = 0; sz[i] && k < 88; ++i) msg[k++] = sz[i];
        msg[k++] = 'B'; msg[k++] = ')'; msg[k] = 0;
        ec_set_toast(msg, 180);
        st.capture_flash = 60;
    } else {
        ec_set_toast("Capture failed (check /home/user space)", 150);
    }
    return rc;
}

/* ---- Viewport Click Interactions ---- */
static void ec_handle_viewport_click(int mx, int my) {
    int vx = mx - VP_X;
    int vy = my - VP_Y;
    int sx = ag_clamp(vx / 2, 0, SH_W - 1);
    int sy = ag_clamp(vy / 2, 0, SH_H - 1);

    switch (st.effect) {
    case EFFECT_RIPPLE: {
        int amp = 850 + st.intensity * 8;
        ripple_drop(sx, sy, 7, amp);
        ec_set_toast("Water Ripple: splash dropped!", 90);
        break;
    }
    case EFFECT_MANDELBROT: {
        long long span_x = mandel_effective_span();
        long long span_y = (span_x * (long long)SH_H) / (long long)SH_W;
        st.mandel_cx += ((long long)(sx - SH_W / 2) * span_x) / (long long)SH_W;
        st.mandel_cy += ((long long)(sy - SH_H / 2) * span_y) / (long long)SH_H;
        st.mandel_span = (st.mandel_span * 52LL) / 100LL;
        if (st.mandel_span < (FP_ONE >> 14)) st.mandel_span = (FP_ONE >> 14);
        st.mandel_dir = 1;
        ec_set_toast("Mandelbrot: re-centered & zoomed 2x", 100);
        break;
    }
    case EFFECT_FIRE:
        fire_ignite_spot(sx, sy, 10);
        ec_set_toast("Doom Fire: fireball ignited!", 80);
        break;
    case EFFECT_METABALLS:
        st.meta_attr_x = sx;
        st.meta_attr_y = sy;
        st.meta_attr_life = 70;
        ec_set_toast("Metaballs: orb attracted to cursor", 80);
        break;
    case EFFECT_STARFIELD:
        st.star_cx = ag_clamp(vx, 40, VP_W - 40);
        st.star_cy = ag_clamp(vy, 30, VP_H - 30);
        ec_set_toast("Starfield: warp vector steered", 80);
        break;
    case EFFECT_KALEIDOSCOPE:
        st.kal_mode = (st.kal_mode + 1) % 3;
        ec_set_toast(st.kal_mode == 0 ? "Kaleidoscope: Lotus mode"
                   : (st.kal_mode == 1 ? "Kaleidoscope: Crystal mode"
                                       : "Kaleidoscope: Starburst mode"), 90);
        break;
    default:
        st.pulse = 28;
        ec_set_toast("Shader energy pulse triggered", 70);
        break;
    }
}

/* ---- Randomize Parameters ---- */
static void ec_randomize(void) {
    st.speed = 20 + (int)(ec_rand() % 76u);
    st.scale = 18 + (int)(ec_rand() % 78u);
    st.shift = (int)(ec_rand() % 360u);
    st.intensity = 55 + (int)(ec_rand() % 46u);
    st.palette = (int)(ec_rand() % (unsigned)PAL_COUNT);
    pal_rebuild();
    ec_set_toast("Randomized shader parameters & palette", 90);
}

/* ---- Studio UI Rendering & Immediate-Mode Controls ---- */
static int ec_draw_ui(int clicked, int mx, int my, int *want_capture) {
    int keep_running = 1;
    int pal_dirty = 0;

    /* Top bar with live FPS or PAUSED badge */
    char badge[20];
    if (st.paused) {
        ag_scpy(badge, "PAUSED", (int)sizeof(badge));
    } else {
        int k = ag_int_str(badge, st.fps);
        badge[k++] = ' '; badge[k++] = 'F'; badge[k++] = 'P'; badge[k++] = 'S'; badge[k] = 0;
    }
    ag_topbar("EffectCraft", effect_subtitles[st.effect], badge);

    /* Viewport bezel strips (never overwrites viewport interior for Starfield trails) */
    ag_rect(96, 24, 444, 5, AG_BG);
    ag_rect(96, 337, 444, 5, AG_BG);
    ag_rect(96, 29, 2, 308, AG_BG);
    ag_rect(538, 29, 2, 308, AG_BG);
    ag_frame(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2, AG_BORDER2);

    /* ---- LEFT SIDEBAR: 8 Shader Effects + Live LUT Strip + Tip ---- */
    ag_rect(0, 24, 96, 318, AG_PANEL);
    ag_rect(95, 24, 1, 318, AG_BORDER);
    ag_text(7, 30, "EFFECTS [1-8]", AG_ACCENT);
    ag_rect(4, 40, 88, 1, AG_BORDER);

    for (int i = 0; i < EFFECT_COUNT; ++i) {
        int by = 43 + i * 28;
        if (ag_button(3, by, 90, 25, effect_labels[i], st.effect == i,
                      palette_accents[st.palette], clicked, mx, my)) {
            ec_select_effect(i);
        }
    }

    ag_rect(4, 268, 88, 1, AG_BORDER);
    ag_text(7, 273, "PALETTE LUT", AG_MUTED);
    ag_frame(4, 283, 88, 12, AG_BORDER);
    for (int i = 0; i < 86; ++i) {
        unsigned c = pal_lut[(i * 255) / 85];
        ag_rect(5 + i, 284, 1, 10, c);
    }

    ag_panel(4, 300, 88, 37, AG_WELL, AG_BORDER);
    ag_text(8, 304, "INTERACTIVE", AG_ACCENT);
    ag_text_clip(8, 315, 82, effect_tip1[st.effect], AG_TEXT);
    ag_text_clip(8, 325, 82, effect_tip2[st.effect], AG_MUTED);

    /* ---- RIGHT SIDEBAR: Live Sliders + Palettes + Studio Actions ---- */
    ag_rect(540, 24, 100, 318, AG_PANEL);
    ag_rect(540, 24, 1, 318, AG_BORDER);
    ag_text(546, 30, "PARAMETERS", AG_ACCENT);
    ag_rect(544, 40, 92, 1, AG_BORDER);

    ag_slider(544, 43, 92, 19, "Speed", &st.speed, 0, 100, clicked, mx, my);
    ag_slider(544, 67, 92, 19, "Scale", &st.scale, 10, 100, clicked, mx, my);
    if (ag_slider(544, 91, 92, 19, "Shift", &st.shift, 0, 359, clicked, mx, my)) {
        pal_dirty = 1;
    }
    if (ag_slider(544, 115, 92, 19, "Intensity", &st.intensity, 10, 100, clicked, mx, my)) {
        pal_dirty = 1;
    }

    ag_rect(544, 139, 92, 1, AG_BORDER);
    ag_text(546, 144, "PALETTE [P]", AG_ACCENT);

    for (int p = 0; p < PAL_COUNT; ++p) {
        int col = p & 1;
        int row = p >> 1;
        int px = 544 + col * 48;
        int py = 155 + row * 21;
        if (ag_button(px, py, 44, 18, palette_names[p], st.palette == p,
                      palette_accents[p], clicked, mx, my)) {
            st.palette = p;
            pal_dirty = 1;
        }
    }
    if (ag_button(592, 197, 44, 18, "Reset", 0, AG_WARN, clicked, mx, my)) {
        ec_reset_current_effect();
        ec_set_toast("Reset active shader state", 80);
    }

    ag_rect(544, 221, 92, 1, AG_BORDER);
    ag_text(546, 226, "STUDIO", AG_ACCENT);

    if (ag_button(544, 238, 92, 22,
                  st.paused ? "Play [Space]" : "Pause [Spc]",
                  st.paused, st.paused ? AG_WARN : AG_OK, clicked, mx, my)) {
        st.paused = !st.paused;
    }
    if (ag_button(544, 264, 92, 22,
                  st.capture_flash > 0 ? "Captured!" : "Capture [S]",
                  st.capture_flash > 0,
                  st.capture_flash > 0 ? AG_OK : AG_ACCENT2, clicked, mx, my)) {
        *want_capture = 1;
    }
    if (ag_button(544, 290, 92, 21, "Random [X]", 0, AG_ACCENT, clicked, mx, my)) {
        ec_randomize();
        pal_dirty = 0; /* already rebuilt */
    }
    if (ag_button(544, 315, 92, 22, "Quit [Q]", 0, AG_DANGER, clicked, mx, my)) {
        keep_running = 0;
    }

    if (pal_dirty) pal_rebuild();

    /* Status bar */
    const char *left_msg = (st.toast_timer > 0 && st.toast[0])
        ? st.toast
        : "[1-8] Effect  [Spc] Pause  [P] Palette  [S] Save BMP  [R] Reset  [Q] Quit";
    char right_msg[32];
    ag_scpy(right_msg, "440x308  ", (int)sizeof(right_msg));
    int rk = ag_slen(right_msg);
    const char *pn = palette_names[st.palette];
    for (int i = 0; pn[i] && rk < (int)sizeof(right_msg) - 1; ++i) right_msg[rk++] = pn[i];
    right_msg[rk] = 0;
    ag_statusbar(left_msg, right_msg);

    if (st.toast_timer > 0) --st.toast_timer;
    if (st.capture_flash > 0) --st.capture_flash;

    return keep_running;
}

/* ---- CLI Help & Offscreen Self-Test ---- */
static void ec_print_usage(void) {
    vibe_print("EffectCraft — Real-Time Procedural Shader & VFX Studio (640x360)\n");
    vibe_print("Usage: effectcraft [--help | --self-test]\n\n");
    vibe_print("Modes:\n");
    vibe_print("  (default)    Launch interactive 640x360 shader & VFX studio\n");
    vibe_print("  --help       Print this help message and exit\n");
    vibe_print("  --self-test  Render Plasma + Metaballs offscreen, save test BMP, exit 0\n\n");
    vibe_print("Interactive Controls:\n");
    vibe_print("  1..8         Select shader (Plasma, Metaballs, Tunnel, Fire,\n");
    vibe_print("               Water Ripple, 3D Starfield, Kaleidoscope, Mandelbrot)\n");
    vibe_print("  Space        Pause / Play animation\n");
    vibe_print("  P            Cycle palette preset (Neon, Fire, Ocean, Aurora, Mono)\n");
    vibe_print("  S            Capture viewport as 24-bit BMP (/home/user/effectcraft.bmp)\n");
    vibe_print("  R            Reset current shader state\n");
    vibe_print("  X            Randomize parameters & palette\n");
    vibe_print("  [ / ]        Decrease / Increase Speed\n");
    vibe_print("  - / +        Decrease / Increase Scale/Zoom\n");
    vibe_print("  , / .        Decrease / Increase Color Shift\n");
    vibe_print("  Q / Esc      Quit cleanly\n");
}

static int ec_verify_viewport_nonuniform(void) {
    unsigned first = ag_fb[VP_Y * AG_W + VP_X];
    int diff = 0;
    for (int y = 0; y < VP_H; y += 7) {
        const unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = 0; x < VP_W; x += 11) {
            if (row[x] != first) ++diff;
        }
    }
    return diff >= 32;
}

static int ec_run_self_test(void) {
    /* Allocate offscreen framebuffer & BMP scratch without opening a GUI window */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("effectcraft: alloc fb failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("effectcraft: alloc scratch failed\n");
            return 1;
        }
    }

    ec_init_tables();
    ec_init_state();

    /* 1. Render Plasma offscreen and validate non-trivial pixel variance */
    st.effect = EFFECT_PLASMA;
    st.palette = PAL_NEON;
    st.time_acc = 24;
    pal_rebuild();
    render_plasma();
    if (!ec_verify_viewport_nonuniform()) {
        vibe_print("effectcraft: plasma render check failed\n");
        return 1;
    }

    /* 2. Render Metaballs offscreen and validate non-trivial pixel variance */
    st.effect = EFFECT_METABALLS;
    st.palette = PAL_AURORA;
    st.time_acc = 38;
    pal_rebuild();
    int dummy_cap = 0;
    ec_draw_ui(0, -1, -1, &dummy_cap);
    render_metaballs();
    if (!ec_verify_viewport_nonuniform()) {
        vibe_print("effectcraft: metaballs render check failed\n");
        return 1;
    }

    /* 3. Export 24-bit BMP to /home/user/effectcraft-test.bmp */
    const char *test_bmp = "/home/user/effectcraft-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, VP_X, VP_Y, VP_W, VP_H);
    if (rc == -VIBE_EEXIST) {
        /* If re-run in the same boot, confirm existing file is a valid BMP */
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("effectcraft: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("effectcraft: bmp export failed\n");
        return 1;
    }

    vibe_print("effectcraft: OK\n");
    return 0;
}

/* ---- Main Entry Point ---- */
int main(int argc, char **argv) {
    if (argc > 1) {
        if (vu_strcmp(argv[1], "--help") == 0 || vu_strcmp(argv[1], "-h") == 0) {
            ec_print_usage();
            return 0;
        }
        if (vu_strcmp(argv[1], "--self-test") == 0) {
            return ec_run_self_test();
        }
        vibe_print("effectcraft: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        ec_print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("effectcraft: failed to initialize 640x360 canvas\n");
        return 1;
    }

    ec_init_tables();
    ec_init_state();

    unsigned long last_ms = (unsigned long)vibe_clock_ms();
    unsigned long fps_ms = last_ms;
    int fps_frames = 0;
    int running = 1;

    while (running) {
        unsigned long frame_start = (unsigned long)vibe_clock_ms();
        unsigned long dt_ms = frame_start - last_ms;
        if (dt_ms > 80ul) dt_ms = 80ul;
        last_ms = frame_start;

        int want_capture = 0;

        /* Drain pending keyboard events */
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k >= '1' && k <= '8') {
                ec_select_effect((int)(k - '1'));
            } else if (k == ' ') {
                st.paused = !st.paused;
            } else if (k == 'p' || k == 'P') {
                st.palette = (st.palette + 1) % PAL_COUNT;
                pal_rebuild();
            } else if (k == 's' || k == 'S') {
                want_capture = 1;
            } else if (k == 'r' || k == 'R') {
                ec_reset_current_effect();
                ec_set_toast("Reset active shader state", 80);
            } else if (k == 'x' || k == 'X') {
                ec_randomize();
            } else if (k == '[') {
                st.speed = ag_clamp(st.speed - 5, 0, 100);
            } else if (k == ']') {
                st.speed = ag_clamp(st.speed + 5, 0, 100);
            } else if (k == '-') {
                st.scale = ag_clamp(st.scale - 5, 10, 100);
            } else if (k == '+' || k == '=') {
                st.scale = ag_clamp(st.scale + 5, 10, 100);
            } else if (k == ',') {
                st.shift = (st.shift + 345) % 360;
                pal_rebuild();
            } else if (k == '.') {
                st.shift = (st.shift + 15) % 360;
                pal_rebuild();
            } else if (k == '<') {
                st.intensity = ag_clamp(st.intensity - 5, 10, 100);
                pal_rebuild();
            } else if (k == '>') {
                st.intensity = ag_clamp(st.intensity + 5, 10, 100);
                pal_rebuild();
            }
        }
        if (!running) break;

        /* Poll one mouse click per frame */
        int clicked = 0, mx = -1, my = -1;
        long cl = vibe_click();
        if (cl < 0) break;
        if (cl > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
        }

        if (clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
            ec_handle_viewport_click(mx, my);
        }

        /* Draw Studio Chrome + Sidebars and process widget clicks */
        if (!ec_draw_ui(clicked, mx, my, &want_capture)) {
            break;
        }

        /* Advance physics/phase and render the active procedural shader */
        ec_step_simulation((int)(dt_ms > 0ul ? dt_ms : 16ul));
        ec_render_effect(!st.paused);

        /* Perform BMP capture AFTER rendering the latest frame into viewport */
        if (want_capture) {
            ec_capture_bmp();
            /* Immediately refresh status bar & Capture button flash */
            int ignore_cap = 0;
            ec_draw_ui(0, -1, -1, &ignore_cap);
        }

        /* Present framebuffer to VibeOS canvas */
        if (ag_present() < 0) break;

        /* Measure live FPS over 500ms windows */
        ++fps_frames;
        unsigned long now_ms = (unsigned long)vibe_clock_ms();
        unsigned long fps_dt = now_ms - fps_ms;
        if (fps_dt >= 500ul) {
            st.fps = (int)(((unsigned long)fps_frames * 1000ul) / fps_dt);
            if (st.fps > 999) st.fps = 999;
            fps_frames = 0;
            fps_ms = now_ms;
        }

        /* Cap cleanly near ~60 FPS while yielding cooperatively */
        unsigned long frame_elapsed = now_ms - frame_start;
        if (frame_elapsed < 16ul) {
            vibe_sleep((unsigned)(16ul - frame_elapsed));
        } else {
            vibe_sleep(0u);
        }
    }

    return 0;
}
