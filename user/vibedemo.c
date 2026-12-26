/* VibeDemo — 60 FPS Oldschool Demoscene Showcase for VibeOS
 * Pure bare-metal x86-64 freestanding C99 / integer fixed-point graphics (640x360).
 *
 * 5 Auto-Sequenced Demoscene Parts (auto-advances every 6 seconds):
 *   1. Copperbar & Starfield Intro   — Amiga raster copperbars, 3D starfield, pulsing VIBEOS logo
 *   2. 3D Vector Cube & Plasma Sky   — Real-time flat-shaded 3D double-cube, plasma sky, live FPS
 *   3. Cyber Warp Tunnel             — Blazing-fast polar warp tunnel with concentric neon rings
 *   4. Rotozoomer & Metaballs        — Fixed-point affine checkerboard + liquid neon metaballs
 *   5. Grand Finale Fireworks        — Glowing fireworks bursts over the VibeOS skyline & water
 *
 * Persistent bottom Rainbow Sine-Wave Greeting Scroller undulating via ag_sin256.
 *
 * CLI Modes:
 *   --help       Print usage and controls
 *   --self-test  Render all 5 scenes offscreen, verify pixels, save BMP, print OK
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* Half-resolution grid for 2x2 upscaled pixel-shader scenes (320x180 -> 640x360) */
#define HALF_W 320
#define HALF_H 180

/* Padded polar warp tunnel lookup table for smooth Lissajous sway */
#define TUN_PAD_X 48
#define TUN_PAD_Y 32
#define TUN_W (HALF_W + TUN_PAD_X * 2)
#define TUN_H (HALF_H + TUN_PAD_Y * 2)

/* Scene sequencing */
#define SCENE_COUNT        5
#define SCENE_DURATION_MS  6000u
#define TRANSITION_MS      360u

/* Bottom sine-wave greeting scroller band */
#define SCROLL_TOP_Y       314
#define SCROLL_H           (AG_H - SCROLL_TOP_Y)

/* Scene 1 entities */
#define NUM_STARS          300
#define NUM_COPPERBARS     8

/* Scene 4 entities */
#define NUM_METABALLS      5
#define MB_LUT_SIZE        4096

/* Scene 5 entities */
#define NUM_SKY_STARS      96
#define NUM_BUILDINGS      22
#define MAX_ROCKETS        12
#define MAX_PARTICLES      560
#define WATERLINE_Y        298

enum VdScene {
    SCENE_COPPERBAR = 0,
    SCENE_VECTOR3D,
    SCENE_TUNNEL,
    SCENE_ROTO_META,
    SCENE_FIREWORKS
};

static const char *const scene_titles[SCENE_COUNT] = {
    "1/5 COPPERBAR & STARFIELD",
    "2/5 3D DOUBLE-CUBE & PLASMA",
    "3/5 CYBER WARP TUNNEL",
    "4/5 ROTOZOOM & METABALLS",
    "5/5 FIREWORKS FINALE"
};

static const char scroll_greeting[] =
    "*** VIBEOS 2026 *** PURE BARE-METAL X86-64 OS *** "
    "ARTCRAFT SUITE + VIBE 0.1 + VIBEUI + 60 FPS CANVAS BLIT ***   ";

/* ============================================================================
 * 1. Fast Integer Math, PRNG, Color Blending & Primitive Helpers
 * ============================================================================ */

static int vd_sin_lut[256];
static unsigned pal_plasma[256];
static unsigned pal_tunnel[256];
static unsigned pal_rainbow[256];
static unsigned short mb_inv_lut[MB_LUT_SIZE];

/* Dynamically allocated tunnel LUTs (via vibe_alloc) */
static unsigned char  *tun_ang   = (unsigned char *)0;
static unsigned short *tun_dist  = (unsigned short *)0;
static unsigned char  *tun_shade = (unsigned char *)0;

static unsigned vd_rng_state = 0x9e3779b9u;

static unsigned vd_rand(void) {
    unsigned x = vd_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    vd_rng_state = x;
    return x;
}

static inline int vd_sin(int a) {
    return vd_sin_lut[a & 255];
}

static inline int vd_cos(int a) {
    return vd_sin_lut[(a + 64) & 255];
}

static inline unsigned vd_scale_rgb(unsigned c, int k) {
    if (k <= 0) return 0u;
    if (k >= 256) return c & 0xffffffu;
    unsigned r = (((c >> 16) & 255u) * (unsigned)k) >> 8;
    unsigned g = (((c >> 8) & 255u) * (unsigned)k) >> 8;
    unsigned b = ((c & 255u) * (unsigned)k) >> 8;
    return (r << 16) | (g << 8) | b;
}

static inline unsigned vd_add_rgb(unsigned a, unsigned b) {
    unsigned r = ((a >> 16) & 255u) + ((b >> 16) & 255u);
    unsigned g = ((a >> 8) & 255u) + ((b >> 8) & 255u);
    unsigned bl = (a & 255u) + (b & 255u);
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (bl > 255u) bl = 255u;
    return (r << 16) | (g << 8) | bl;
}

static inline unsigned vd_mix_rgb(unsigned a, unsigned b, int t) {
    if (t <= 0) return a & 0xffffffu;
    if (t >= 256) return b & 0xffffffu;
    int it = 256 - t;
    unsigned r = ((((a >> 16) & 255u) * (unsigned)it) + (((b >> 16) & 255u) * (unsigned)t)) >> 8;
    unsigned g = ((((a >> 8) & 255u) * (unsigned)it) + (((b >> 8) & 255u) * (unsigned)t)) >> 8;
    unsigned bl = (((a & 255u) * (unsigned)it) + ((b & 255u) * (unsigned)t)) >> 8;
    return (r << 16) | (g << 8) | bl;
}

static inline void vd_px_add(int x, int y, unsigned rgb) {
    if ((unsigned)x < (unsigned)AG_W && (unsigned)y < (unsigned)AG_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = vd_add_rgb(*p, rgb);
    }
}

static void vd_line_add(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int steps = 0;
    for (;;) {
        vd_px_add(x0, y0, rgb);
        if ((x0 == x1 && y0 == y1) || ++steps > 900) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vd_glow_dot(int cx, int cy, int r, unsigned rgb, int intensity) {
    if (r <= 0 || intensity <= 0) return;
    int r2 = r * r;
    int y0 = ag_max(cy - r, 0);
    int y1 = ag_min(cy + r, AG_H - 1);
    int x0 = ag_max(cx - r, 0);
    int x1 = ag_min(cx + r, AG_W - 1);
    for (int y = y0; y <= y1; ++y) {
        int dy = y - cy;
        int dy2 = dy * dy;
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) {
            int dx = x - cx;
            int d2 = dx * dx + dy2;
            if (d2 >= r2) continue;
            int f = ((r2 - d2) * 256) / r2;
            int k = ((f * f) >> 8);
            k = (k * intensity) >> 8;
            if (k > 0) row[x] = vd_add_rgb(row[x], vd_scale_rgb(rgb, k));
        }
    }
}

/* Exact octant atan2 returning 0..255 (full circle = 256) */
static const unsigned char vd_atan_oct[65] = {
     0,  1,  1,  2,  3,  3,  4,  4,  5,  6,  6,  7,  8,  8,  9,  9,
    10, 11, 11, 12, 12, 13, 14, 14, 15, 15, 16, 16, 17, 17, 18, 19,
    19, 20, 20, 21, 21, 22, 22, 23, 23, 24, 24, 24, 25, 25, 26, 26,
    27, 27, 27, 28, 28, 29, 29, 29, 30, 30, 30, 31, 31, 31, 32, 32,
    32
};

static int vd_atan2_256(int dy, int dx) {
    if (dx == 0 && dy == 0) return 0;
    int ax = ag_abs(dx), ay = ag_abs(dy);
    int a;
    if (ax >= ay) {
        int num = ay * 64;
        int idx = num / ax;
        int rem = num - idx * ax;
        int v0 = (int)vd_atan_oct[idx];
        int v1 = (idx < 64) ? (int)vd_atan_oct[idx + 1] : v0;
        a = v0 + ((v1 - v0) * rem) / ax;
        if (dx >= 0 && dy >= 0) return a & 255;
        if (dx <  0 && dy >= 0) return (128 - a) & 255;
        if (dx <  0 && dy <  0) return (128 + a) & 255;
        return (256 - a) & 255;
    } else {
        int num = ax * 64;
        int idx = num / ay;
        int rem = num - idx * ay;
        int v0 = (int)vd_atan_oct[idx];
        int v1 = (idx < 64) ? (int)vd_atan_oct[idx + 1] : v0;
        a = v0 + ((v1 - v0) * rem) / ay;
        if (dx >= 0 && dy >= 0) return (64 - a) & 255;
        if (dx <  0 && dy >= 0) return (64 + a) & 255;
        if (dx <  0 && dy <  0) return (192 - a) & 255;
        return (192 + a) & 255;
    }
}

/* ============================================================================
 * 2. Demo State & Scene Structures
 * ============================================================================ */

struct VdStar {
    int x;
    int y;
    int z;
    int prev_z;
    unsigned char tint;
};

struct VdBuilding {
    int x;
    int w;
    int h;
    int roof_type;    /* 0=flat, 1=stepped, 2=spire, 3=antenna, 4=hero VIBE tower */
    unsigned seed;
    unsigned win_col;
    int beacon_phase;
};

struct VdRocket {
    int active;
    int x, y;         /* Q8 fixed-point */
    int vx, vy;       /* Q8 fixed-point */
    int target_y;     /* pixel Y to detonate */
    int burst_style;  /* 0..3 */
    unsigned color;
    unsigned color2;
};

struct VdParticle {
    int active;
    int x, y;         /* Q8 fixed-point */
    int prev_x, prev_y;
    int vx, vy;       /* Q8 fixed-point */
    int life;
    int max_life;
    int drag;         /* 240..253 (out of 256) */
    int gravity;      /* Q8 accel */
    unsigned color;
    unsigned char kind; /* 0=spark, 1=willow, 2=crackle, 3=fountain */
};

static struct VdStar     stars[NUM_STARS];
static struct VdBuilding buildings[NUM_BUILDINGS];
static int               sky_star_x[NUM_SKY_STARS];
static int               sky_star_y[NUM_SKY_STARS];
static unsigned char     sky_star_ph[NUM_SKY_STARS];
static struct VdRocket   rockets[MAX_ROCKETS];
static struct VdParticle particles[MAX_PARTICLES];

/* Scene 4 per-frame metaball squared-distance caches */
static int mb_dx2[NUM_METABALLS][HALF_W];
static int mb_dy2[NUM_METABALLS][HALF_H];

static struct {
    int scene;
    int paused;
    int auto_advance;
    int hud_visible;
    unsigned scene_elapsed_ms;
    unsigned transition_ms;
    int trans_dir;

    /* Continuous animation clocks (Q8 tick units, ~1 tick per 16ms) */
    unsigned tick;
    unsigned scroll_px;
    int scroll_wave_deg;
    int scroll_hue;

    /* Scene 5 fireworks timers & sky flash */
    int fw_launch_cd;
    int fw_fountain_cd;
    unsigned fw_flash_rgb;
    int fw_flash_amp;
    int fw_burst_seq;

    /* Live FPS telemetry & UI toast */
    int fps;
    int capture_count;
    int toast_timer;
    char toast[72];
} st;

static void vd_set_toast(const char *msg, int frames) {
    ag_scpy(st.toast, msg, (int)sizeof(st.toast));
    st.toast_timer = frames;
}

static void vd_respawn_star(struct VdStar *s, int far_only) {
    int sx = (int)(vd_rand() % 54000u) - 27000;
    int sy = (int)(vd_rand() % 34000u) - 17000;
    if (ag_abs(sx) < 1200 && ag_abs(sy) < 900) sx += 4500;
    s->x = sx;
    s->y = sy;
    s->z = far_only ? (460 + (int)(vd_rand() % 52u)) : (32 + (int)(vd_rand() % 480u));
    s->prev_z = s->z + 8;
    s->tint = (unsigned char)(vd_rand() & 3u);
}

static void vd_init_skyline(void) {
    static const unsigned win_palette[4] = {
        0xffd266u, 0x4ee8ffu, 0xf08affu, 0xe8f2ffu
    };
    /* Left wing: 10 towers cleanly spanning x = 0..292 */
    int lx = 0;
    for (int i = 0; i < 10; ++i) {
        struct VdBuilding *b = &buildings[i];
        int remaining = 292 - lx;
        int slots = 10 - i;
        int avg = remaining / slots;
        int w = (i == 9) ? (remaining + 2) : ag_clamp(avg + (int)(vd_rand() % 9u) - 4, 22, 38);
        int dist_center = ag_abs((lx + w / 2) - 320);
        int base_h = 110 - (dist_center * 52) / 320;
        b->x = lx;
        b->w = w;
        b->h = ag_clamp(base_h + (int)(vd_rand() % 42u) - 18, 44, 126);
        b->roof_type = (int)(vd_rand() % 4u);
        b->seed = vd_rand();
        b->win_col = win_palette[vd_rand() & 3u];
        b->beacon_phase = (int)(vd_rand() & 255u);
        lx += w - 1;
    }

    /* Centerpiece Hero VibeOS Tower */
    buildings[10].x = 290;
    buildings[10].w = 60;
    buildings[10].h = 148;
    buildings[10].roof_type = 4;
    buildings[10].seed = 0x56494245u;
    buildings[10].win_col = 0x38bdf8u;
    buildings[10].beacon_phase = 0;

    /* Right wing: 11 towers cleanly spanning x = 348..642 */
    int rx = 348;
    for (int i = 11; i < NUM_BUILDINGS; ++i) {
        struct VdBuilding *b = &buildings[i];
        int remaining = 642 - rx;
        int slots = NUM_BUILDINGS - i;
        int avg = remaining / slots;
        int w = (i == NUM_BUILDINGS - 1) ? (remaining + 2) : ag_clamp(avg + (int)(vd_rand() % 9u) - 4, 22, 36);
        int dist_center = ag_abs((rx + w / 2) - 320);
        int base_h = 110 - (dist_center * 52) / 320;
        b->x = rx;
        b->w = w;
        b->h = ag_clamp(base_h + (int)(vd_rand() % 42u) - 18, 44, 126);
        b->roof_type = (int)(vd_rand() % 4u);
        b->seed = vd_rand();
        b->win_col = win_palette[vd_rand() & 3u];
        b->beacon_phase = (int)(vd_rand() & 255u);
        rx += w - 1;
    }

    for (int i = 0; i < NUM_SKY_STARS; ++i) {
        sky_star_x[i] = (int)(vd_rand() % (unsigned)AG_W);
        sky_star_y[i] = 8 + (int)(vd_rand() % 210u);
        sky_star_ph[i] = (unsigned char)(vd_rand() & 255u);
    }
}

/* Forward declarations for Scene 5 pre-seeding */
static void fw_spawn_burst(int px, int py, int style, unsigned c1, unsigned c2);
static void fw_launch_rocket(int forced_x);
static void fw_step(void);

static int vd_init_tables(void) {
    /* Smooth 256-entry sine table interpolated from ag_sin256 */
    for (int i = 0; i < 256; ++i) {
        int deg16 = (i * 360 * 16) / 256;
        int d0 = deg16 >> 4;
        int frac = deg16 & 15;
        int s0 = ag_sin256(d0);
        int s1 = ag_sin256(d0 + 1);
        vd_sin_lut[i] = s0 + (((s1 - s0) * frac) >> 4);
    }

    /* Vibrant demoscene palettes */
    for (int i = 0; i < 256; ++i) {
        /* Rainbow LUT */
        pal_rainbow[i] = ag_hsv((i * 360) / 256, 235, 255);

        /* Iridescent cyber plasma palette (seamless 256 wrap) */
        int r = 128 + ((vd_sin(i + 20) * 124) >> 8);
        int g = 112 + ((vd_sin(i * 2 + 95) * 118) >> 8);
        int b = 152 + ((vd_sin(i + 150) * 102) >> 8);
        /* Add electric highlight ridges */
        int ridge = vd_sin(i * 2 + 40);
        if (ridge > 180) {
            int boost = (ridge - 180);
            r += boost; g += boost; b += boost;
        }
        pal_plasma[i] = ag_rgb(r, g, b);

        /* Cyber neon warp tunnel palette */
        int tr = 64 + ((vd_sin(i * 2 + 190) * 140) >> 8);
        int tg = 105 + ((vd_sin(i + 35) * 145) >> 8);
        int tb = 165 + ((vd_sin(i + 90) * 90) >> 8);
        pal_tunnel[i] = ag_rgb(tr, tg, tb);
    }

    /* Zero-division reciprocal distance table for metaballs */
    for (int d = 0; d < MB_LUT_SIZE; ++d) {
        int v = 225000 / (d + 22);
        if (v > 65535) v = 65535;
        mb_inv_lut[d] = (unsigned short)v;
    }

    /* Allocate and compute polar warp tunnel LUTs */
    unsigned tun_n = (unsigned)(TUN_W * TUN_H);
    if (!tun_ang) {
        tun_ang = (unsigned char *)vibe_alloc(tun_n);
        if (!tun_ang) return -VIBE_ENOMEM;
    }
    if (!tun_dist) {
        tun_dist = (unsigned short *)vibe_alloc(tun_n * 2u);
        if (!tun_dist) return -VIBE_ENOMEM;
    }
    if (!tun_shade) {
        tun_shade = (unsigned char *)vibe_alloc(tun_n);
        if (!tun_shade) return -VIBE_ENOMEM;
    }

    int cx = TUN_W / 2;
    int cy = TUN_H / 2;
    for (int y = 0; y < TUN_H; ++y) {
        int dy = y - cy;
        int dy2 = dy * dy;
        unsigned row = (unsigned)y * (unsigned)TUN_W;
        for (int x = 0; x < TUN_W; ++x) {
            int dx = x - cx;
            unsigned r = ag_isqrt((unsigned)(dx * dx + dy2));
            unsigned idx = row + (unsigned)x;
            tun_ang[idx] = (unsigned char)vd_atan2_256(dy, dx);
            if (r > 1u) {
                unsigned d = 10800u / r;
                if (d > 65535u) d = 65535u;
                tun_dist[idx] = (unsigned short)d;
            } else {
                tun_dist[idx] = 5400u;
            }
            int sh = (int)((r * 255u) / 78u);
            if (sh > 255) sh = 255;
            tun_shade[idx] = (unsigned char)sh;
        }
    }

    return 0;
}

static void vd_reset_fireworks(void) {
    vu_memset(rockets, 0, sizeof(rockets));
    vu_memset(particles, 0, sizeof(particles));
    st.fw_launch_cd = 10;
    st.fw_fountain_cd = 0;
    st.fw_flash_rgb = 0u;
    st.fw_flash_amp = 0;
    st.fw_burst_seq = 0;

    /* Pre-seed three blooming bursts + two ascending rockets so Scene 5 opens with spectacle */
    fw_spawn_burst(185, 112, 0, 0x38bdf8u, 0xff44ccu);
    fw_spawn_burst(452, 98,  1, 0xffd233u, 0x22ff99u);
    fw_spawn_burst(320, 76,  3, 0xff33aau, 0x00eeffu);
    fw_launch_rocket(130);
    fw_launch_rocket(510);
    for (int i = 0; i < 14; ++i) fw_step();
}

static void vd_init_state(void) {
    vu_memset(&st, 0, sizeof(st));
    st.scene = SCENE_COPPERBAR;
    st.paused = 0;
    st.auto_advance = 1;
    st.hud_visible = 1;
    st.fps = 60;
    st.transition_ms = 0;

    vd_rng_state = 0x51a7f3c9u;
    for (int i = 0; i < NUM_STARS; ++i) vd_respawn_star(&stars[i], 0);
    vd_init_skyline();
    vd_reset_fireworks();
}

static void vd_switch_scene(int next_scene) {
    int target = next_scene % SCENE_COUNT;
    if (target < 0) target += SCENE_COUNT;
    st.scene = target;
    st.scene_elapsed_ms = 0u;
    st.transition_ms = TRANSITION_MS;
    st.trans_dir = (target & 1) ? 1 : -1;
    if (target == SCENE_FIREWORKS) {
        /* Guarantee immediate celebratory fireworks on entry */
        fw_spawn_burst(220 + (int)(vd_rand() % 200u), 85 + (int)(vd_rand() % 45u),
                       st.fw_burst_seq++ & 3,
                       pal_rainbow[(st.tick * 7) & 255],
                       pal_rainbow[(st.tick * 7 + 96) & 255]);
        fw_launch_rocket(140 + (int)(vd_rand() % 360u));
    }
}

/* ============================================================================
 * 3. SCENE 1 — Copperbar & Starfield Intro
 * ============================================================================ */

static void step_scene1_stars(void) {
    int speed = 6 + ((vd_sin((int)st.tick * 2) + 256) >> 7);
    for (int i = 0; i < NUM_STARS; ++i) {
        stars[i].prev_z = stars[i].z;
        stars[i].z -= speed;
        if (stars[i].z <= 14) {
            vd_respawn_star(&stars[i], 1);
        }
    }
}

static void render_scene1_copperbar(void) {
    int t = (int)st.tick;

    /* 1. Deep Amiga space backdrop gradient */
    for (int y = 0; y < AG_H; ++y) {
        int r = 4 + (y * 8) / AG_H;
        int g = 6 + ((y < 180 ? y : (AG_H - y)) * 12) / 180;
        int b = 18 + ((y < 200 ? y : (AG_H - y)) * 26) / 200;
        unsigned col = ag_rgb(r, g, b);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = 0; x < AG_W; ++x) row[x] = col;
    }

    /* Subtle retro synth horizon raster lines in background */
    for (int y = 240; y < SCROLL_TOP_Y; y += 8) {
        int glow = 18 + ((y - 240) * 28) / 80;
        ag_rect_a(0, y, AG_W, 1, 0x2266ccu, glow);
    }

    /* 2. 3D Parallax Starfield with warp velocity streaks */
    int vx = 320 + ((vd_sin(t) * 68) >> 8);
    int vy = 158 + ((vd_cos((t * 3) >> 1) * 32) >> 8);
    static const unsigned star_tints[4] = {
        0xeef6ffu, 0x66e6ffu, 0x99bbffu, 0xffe099u
    };

    for (int i = 0; i < NUM_STARS; ++i) {
        const struct VdStar *s = &stars[i];
        int z = s->z < 14 ? 14 : s->z;
        int pz = s->prev_z < 14 ? 14 : s->prev_z;
        int sx = vx + s->x / z;
        int sy = vy + s->y / z;
        if ((unsigned)sx >= (unsigned)AG_W || (unsigned)sy >= (unsigned)AG_H) continue;

        int br = ag_clamp(260 - (z >> 1), 36, 255);
        unsigned col = vd_scale_rgb(star_tints[s->tint], br);

        if (z < 170) {
            int ox = vx + s->x / pz;
            int oy = vy + s->y / pz;
            vd_line_add(ox, oy, sx, sy, vd_scale_rgb(col, 150));
            ag_rect(sx, sy, 2, 2, 0xffffffu);
            vd_px_add(sx - 1, sy, col);
            vd_px_add(sx + 2, sy, col);
            vd_px_add(sx, sy - 1, col);
            vd_px_add(sx, sy + 2, col);
        } else if (z < 330) {
            ag_rect(sx, sy, 2, 2, col);
        } else {
            ag_px(sx, sy, col);
        }
    }

    /* 3. Classic Amiga-Style Raster Rainbow Copperbars (8 depth-sorted bars) */
    static const unsigned bar_colors[NUM_COPPERBARS] = {
        0xff2055u, 0xff7711u, 0xffe022u, 0x18e866u,
        0x00ddffu, 0x3366ffu, 0x9938ffu, 0xff28ccu
    };
    int bar_y[NUM_COPPERBARS];
    int bar_z[NUM_COPPERBARS];
    int order[NUM_COPPERBARS];

    for (int i = 0; i < NUM_COPPERBARS; ++i) {
        int ph = (t * 2 + i * 22) & 255;
        bar_y[i] = 158 + ((vd_sin(ph) * 98) >> 8) + ((vd_sin((ph * 2 + 48) & 255) * 20) >> 8);
        bar_z[i] = vd_cos(ph);
        order[i] = i;
    }
    /* Sort back-to-front by virtual depth Z */
    for (int i = 1; i < NUM_COPPERBARS; ++i) {
        int key = order[i];
        int j = i - 1;
        while (j >= 0 && bar_z[order[j]] > bar_z[key]) {
            order[j + 1] = order[j];
            --j;
        }
        order[j + 1] = key;
    }

    for (int k = 0; k < NUM_COPPERBARS; ++k) {
        int idx = order[k];
        int cy = bar_y[idx];
        unsigned base = bar_colors[idx];
        int half_h = 13;
        for (int dy = -half_h; dy <= half_h; ++dy) {
            int y = cy + dy;
            if (y < 0 || y >= SCROLL_TOP_Y) continue;
            int ad = ag_abs(dy);
            unsigned line_col;
            int alpha;
            if (ad <= 2) {
                line_col = vd_mix_rgb(base, 0xffffffu, 220 - ad * 55);
                alpha = 232;
            } else if (ad <= 5) {
                line_col = vd_mix_rgb(base, 0xffffffu, 110 - (ad - 2) * 32);
                alpha = 215;
            } else {
                int shade = 255 - (ad - 5) * 26;
                line_col = vd_scale_rgb(base, shade);
                alpha = 205 - (ad - 5) * 18;
            }
            if (alpha < 20) continue;
            unsigned *row = ag_fb + y * AG_W;
            for (int x = 0; x < AG_W; ++x) row[x] = vd_mix_rgb(row[x], line_col, alpha);
        }
    }

    /* 4. Huge Pulsing Chrome-Gradient "VIBEOS" Center Logo */
    static const char logo[] = "VIBEOS";
    int pulse = vd_sin(t * 3);
    int scale_q4 = 166 + ((pulse * 28) >> 8); /* Smooth fractional 10.4x .. 12.1x scale */
    int char_step = (6 * scale_q4) >> 4;
    int total_w = 6 * char_step - (scale_q4 >> 4);
    int start_x = (AG_W - total_w) / 2;
    int glyph_h = (7 * scale_q4) >> 4;
    int base_cy = 144 - glyph_h / 2;
    unsigned aura_col = pal_rainbow[(t * 3) & 255];

    /* Pass A1: Soft dark drop shadow */
    for (int g = 0; g < 6; ++g) {
        const unsigned char *cols = ag_font5x7[(unsigned char)logo[g] - 32];
        int gx = start_x + g * char_step;
        int gy = base_cy + ((vd_sin(t * 4 + g * 34) * 9) >> 8);
        for (int ci = 0; ci < 5; ++ci) {
            unsigned char bits = cols[ci];
            int px0 = gx + ((ci * scale_q4) >> 4);
            int px1 = gx + (((ci + 1) * scale_q4) >> 4);
            int pw = ag_max(1, px1 - px0);
            for (int rj = 0; rj < 7; ++rj) {
                if (!(bits & (1u << rj))) continue;
                int py0 = gy + ((rj * scale_q4) >> 4);
                int py1 = gy + (((rj + 1) * scale_q4) >> 4);
                int ph = ag_max(1, py1 - py0);
                ag_rect_a(px0 + 6, py0 + 7, pw, ph, 0x000000u, 185);
            }
        }
    }

    /* Pass A2: Unbroken glowing neon outer rim */
    for (int g = 0; g < 6; ++g) {
        const unsigned char *cols = ag_font5x7[(unsigned char)logo[g] - 32];
        int gx = start_x + g * char_step;
        int gy = base_cy + ((vd_sin(t * 4 + g * 34) * 9) >> 8);
        for (int ci = 0; ci < 5; ++ci) {
            unsigned char bits = cols[ci];
            int px0 = gx + ((ci * scale_q4) >> 4);
            int px1 = gx + (((ci + 1) * scale_q4) >> 4);
            int pw = ag_max(1, px1 - px0);
            for (int rj = 0; rj < 7; ++rj) {
                if (!(bits & (1u << rj))) continue;
                int py0 = gy + ((rj * scale_q4) >> 4);
                int py1 = gy + (((rj + 1) * scale_q4) >> 4);
                int ph = ag_max(1, py1 - py0);
                ag_rect(px0 - 2, py0 - 2, pw + 4, ph + 4, aura_col);
            }
        }
    }

    /* Pass B: Authentic Amiga chrome sky-horizon scanline metallic fill */
    for (int g = 0; g < 6; ++g) {
        const unsigned char *cols = ag_font5x7[(unsigned char)logo[g] - 32];
        int gx = start_x + g * char_step;
        int gy = base_cy + ((vd_sin(t * 4 + g * 34) * 9) >> 8);
        for (int ci = 0; ci < 5; ++ci) {
            unsigned char bits = cols[ci];
            int px0 = ag_max(gx + ((ci * scale_q4) >> 4), 0);
            int px1 = ag_min(gx + (((ci + 1) * scale_q4) >> 4), AG_W);
            if (px0 >= px1) continue;
            for (int rj = 0; rj < 7; ++rj) {
                if (!(bits & (1u << rj))) continue;
                int py0 = ag_max(gy + ((rj * scale_q4) >> 4), 0);
                int py1 = ag_min(gy + (((rj + 1) * scale_q4) >> 4), SCROLL_TOP_Y);
                for (int y = py0; y < py1; ++y) {
                    int v = ((y - gy) * 255) / ag_max(glyph_h, 1);
                    int shimmer = (vd_sin(t * 5 + g * 28 + y * 2) >> 5);
                    v = ag_clamp(v + shimmer, 0, 255);
                    unsigned col;
                    if (v < 96) {
                        /* Metallic cobalt sky -> bright cyan */
                        col = vd_mix_rgb(0x163288u, 0x55eeffu, (v * 256) / 96);
                    } else if (v < 126) {
                        /* Blazing white chrome horizon ridge */
                        col = vd_mix_rgb(0x55eeffu, 0xffffffu, ((v - 96) * 256) / 30);
                    } else if (v < 146) {
                        /* Sharp dark metallic horizon reflection */
                        col = vd_mix_rgb(0x1e0b38u, 0x6b1888u, ((v - 126) * 256) / 20);
                    } else if (v < 205) {
                        /* Electric magenta -> warm molten gold */
                        col = vd_mix_rgb(0xdd22b8u, 0xffaa22u, ((v - 146) * 256) / 59);
                    } else {
                        /* Bright gold bottom specular rim */
                        col = vd_mix_rgb(0xffaa22u, 0xfff4b0u, ((v - 205) * 256) / 50);
                    }
                    unsigned *row = ag_fb + y * AG_W;
                    for (int x = px0; x < px1; ++x) row[x] = col;
                }
            }
        }
    }

    /* 5. Pulsing retro laser wings + subtitle */
    int wing_w = 180 + ((vd_sin(t * 4) * 58) >> 8);
    int sub_y = 224 + ((vd_cos(t * 3) * 4) >> 8);
    ag_grad_h(320 - wing_w, sub_y - 6, wing_w, 2, 0x050818u, 0x38bdf8u);
    ag_grad_h(320, sub_y - 6, wing_w, 2, 0x38bdf8u, 0x050818u);

    const char *sub = "PURE BARE-METAL X86-64 DEMOSCENE";
    int sub_w = ag_slen(sub) * 12;
    int sub_x = (AG_W - sub_w) / 2;
    ag_text_s(sub_x + 2, sub_y + 2, sub, 0x000000u, 2);
    ag_text_s(sub_x, sub_y, sub, 0xe8f6ffu, 2);

    ag_grad_h(320 - wing_w, sub_y + 18, wing_w, 2, 0x050818u, 0xff33ccu);
    ag_grad_h(320, sub_y + 18, wing_w, 2, 0xff33ccu, 0x050818u);
}

/* ============================================================================
 * 4. SCENE 2 — 3D Vector Double-Cube & Plasma Sky
 * ============================================================================ */

struct VdVec3 {
    int x, y, z;
};

struct VdQuad3D {
    int sx[4], sy[4];
    int avg_z;
    unsigned fill_col;
    unsigned edge_col;
};

static const struct VdVec3 cube_verts[8] = {
    {-1, -1, -1}, { 1, -1, -1}, { 1,  1, -1}, {-1,  1, -1},
    {-1, -1,  1}, { 1, -1,  1}, { 1,  1,  1}, {-1,  1,  1}
};

/* Outward CCW winding when viewed from -Z toward +Z (screen +X right, +Y down) */
static const unsigned char cube_faces[6][4] = {
    {0, 1, 2, 3}, /* Front  (-Z) */
    {5, 4, 7, 6}, /* Back   (+Z) */
    {4, 0, 3, 7}, /* Left   (-X) */
    {1, 5, 6, 2}, /* Right  (+X) */
    {4, 5, 1, 0}, /* Top    (-Y) */
    {3, 2, 6, 7}  /* Bottom (+Y) */
};

static const unsigned char cube_edges[12][2] = {
    {0,1}, {1,2}, {2,3}, {3,0},
    {4,5}, {5,6}, {6,7}, {7,4},
    {0,4}, {1,5}, {2,6}, {3,7}
};

static struct VdVec3 vd_rot3d(int x, int y, int z, int rx, int ry, int rz) {
    int sx = vd_sin(rx), cx = vd_cos(rx);
    int sy = vd_sin(ry), cy = vd_cos(ry);
    int sz = vd_sin(rz), cz = vd_cos(rz);

    /* Rotate around X */
    int y1 = (y * cx - z * sx) >> 8;
    int z1 = (y * sx + z * cx) >> 8;
    /* Rotate around Y */
    int x2 = (x * cy + z1 * sy) >> 8;
    int z2 = (-x * sy + z1 * cy) >> 8;
    /* Rotate around Z */
    int x3 = (x2 * cz - y1 * sz) >> 8;
    int y3 = (x2 * sz + y1 * cz) >> 8;

    struct VdVec3 out;
    out.x = x3; out.y = y3; out.z = z2;
    return out;
}

static void vd_collect_cube(int radius, int ox, int oy, int oz,
                            int rx, int ry, int rz,
                            const unsigned face_cols[6],
                            struct VdQuad3D *quads, int *qcount,
                            int *out_cx, int *out_cy) {
    const int fov = 370;
    const int cam_z = 360;
    struct VdVec3 tv[8];
    int px[8], py[8];

    for (int i = 0; i < 8; ++i) {
        struct VdVec3 r = vd_rot3d(cube_verts[i].x * radius,
                                  cube_verts[i].y * radius,
                                  cube_verts[i].z * radius,
                                  rx, ry, rz);
        tv[i].x = r.x + ox;
        tv[i].y = r.y + oy;
        tv[i].z = r.z + oz;
        int dz = tv[i].z + cam_z;
        if (dz < 60) dz = 60;
        px[i] = 320 + (tv[i].x * fov) / dz;
        py[i] = 158 + (tv[i].y * fov) / dz;
    }

    int cdz = oz + cam_z;
    if (cdz < 60) cdz = 60;
    *out_cx = 320 + (ox * fov) / cdz;
    *out_cy = 158 + (oy * fov) / cdz;

    /* Unit directional light vector pointing toward top-left-front light source */
    const int lx = -100, ly = -145, lz = -185;

    for (int f = 0; f < 6; ++f) {
        int i0 = cube_faces[f][0];
        int i1 = cube_faces[f][1];
        int i2 = cube_faces[f][2];
        int i3 = cube_faces[f][3];

        /* 2D signed cross product backface cull */
        int cross2d = (px[i1] - px[i0]) * (py[i2] - py[i0]) -
                      (py[i1] - py[i0]) * (px[i2] - px[i0]);
        if (cross2d <= 0) continue;

        /* 3D outward face normal N = e2 x e1 */
        int e1x = tv[i1].x - tv[i0].x;
        int e1y = tv[i1].y - tv[i0].y;
        int e1z = tv[i1].z - tv[i0].z;
        int e2x = tv[i2].x - tv[i0].x;
        int e2y = tv[i2].y - tv[i0].y;
        int e2z = tv[i2].z - tv[i0].z;

        int nx = e2y * e1z - e2z * e1y;
        int ny = e2z * e1x - e2x * e1z;
        int nz = e2x * e1y - e2y * e1x;

        unsigned nlen = ag_isqrt((unsigned)(nx * nx + ny * ny + nz * nz));
        if (nlen == 0u) nlen = 1u;
        int unx = (nx * 256) / (int)nlen;
        int uny = (ny * 256) / (int)nlen;
        int unz = (nz * 256) / (int)nlen;

        int dot = (unx * lx + uny * ly + unz * lz) >> 8;
        int diff = ag_clamp(dot, 0, 255);
        int shade = 68 + ((diff * 188) >> 8);
        unsigned lit = vd_scale_rgb(face_cols[f], shade);

        /* Crisp specular highlight when normal aligns closely with light */
        if (diff > 165) {
            int sp = ((diff - 165) * (diff - 165)) >> 5;
            lit = vd_mix_rgb(lit, 0xffffffu, ag_min(sp, 185));
        }

        struct VdQuad3D *q = &quads[(*qcount)++];
        q->sx[0] = px[i0]; q->sy[0] = py[i0];
        q->sx[1] = px[i1]; q->sy[1] = py[i1];
        q->sx[2] = px[i2]; q->sy[2] = py[i2];
        q->sx[3] = px[i3]; q->sy[3] = py[i3];
        q->avg_z = (tv[i0].z + tv[i1].z + tv[i2].z + tv[i3].z) >> 2;
        q->fill_col = lit;
        q->edge_col = vd_mix_rgb(face_cols[f], 0xffffffu, 155);
    }
}

static void render_scene2_vector3d(void) {
    int t = (int)st.tick;

    /* 1. Glowing Real-Time 4-Harmonic Plasma Sky Backdrop (320x180 -> 2x2) */
    int t1 = (t * 2) & 255;
    int t2 = (t * 3) & 255;
    int t3 = (t * 2) & 255;
    int t4 = (t) & 255;

    for (int y = 0; y < HALF_H; ++y) {
        int dy = y - 90;
        int dy2 = dy * dy;
        int sy1 = vd_sin(y * 3 + t1);
        int sy2 = vd_sin(y * 2 - t2);
        unsigned *r0 = ag_fb + (y * 2) * AG_W;
        unsigned *r1 = r0 + AG_W;
        for (int x = 0; x < HALF_W; ++x) {
            int dx = x - 160;
            int rad = (dx * dx + dy2) >> 6;
            int v = sy1 + sy2 + vd_sin(x * 2 + t2)
                  + vd_sin(((x + y) * 2) - t1) + vd_sin(rad - t3);
            unsigned c = pal_plasma[((v >> 3) + t4) & 255];
            /* Dim slightly (~72%) so the gleaming 3D double-cube leaps out */
            c = ((c & 0xfefefeu) >> 1) + ((c & 0xfcfcfcu) >> 2);
            r0[x * 2] = c; r0[x * 2 + 1] = c;
            r1[x * 2] = c; r1[x * 2 + 1] = c;
        }
    }

    /* Soft radial spotlight glow behind the double-cube */
    vd_glow_dot(320, 158, 125, 0x38bdf8u, 52);

    /* 2. Outer Slowly Rotating Wireframe Gyro-Cube Cage */
    const int fov = 370;
    const int cam_z = 360;
    int gx[8], gy[8], gz[8];
    for (int i = 0; i < 8; ++i) {
        struct VdVec3 r = vd_rot3d(cube_verts[i].x * 116,
                                  cube_verts[i].y * 116,
                                  cube_verts[i].z * 116,
                                  (t >> 1) + 20, -t, (t * 3) >> 2);
        int dz = r.z + cam_z;
        if (dz < 60) dz = 60;
        gx[i] = 320 + (r.x * fov) / dz;
        gy[i] = 158 + (r.y * fov) / dz;
        gz[i] = r.z;
    }
    for (int e = 0; e < 12; ++e) {
        int a = cube_edges[e][0], b = cube_edges[e][1];
        int avg_z = (gz[a] + gz[b]) >> 1;
        unsigned ec = (avg_z < 0) ? 0x38e8ffu : 0x553399u;
        vd_line_add(gx[a], gy[a], gx[b], gy[b], ec);
    }

    /* 3. Orbiting Flat-Shaded 3D Double-Cube (joint Z-sorted Painter's algorithm) */
    int orbit_r = 52 + ((vd_sin(t * 2) * 34) >> 8);
    int ox = (vd_cos((t * 3) >> 1) * orbit_r) >> 8;
    int oy = (vd_sin(t * 2) * 28) >> 8;
    int oz = (vd_sin((t * 3) >> 1) * orbit_r) >> 8;

    static const unsigned cube_a_cols[6] = {
        0x18d8ffu, 0x2299ffu, 0x00eeccu, 0x4477ffu, 0x66f0ffu, 0x2255ddu
    };
    static const unsigned cube_b_cols[6] = {
        0xff33b8u, 0xff7722u, 0xffcc22u, 0xcc33ffu, 0xff5588u, 0xaa22eeu
    };

    struct VdQuad3D quads[12];
    int qcount = 0;
    int acx = 320, acy = 158, bcx = 320, bcy = 158;

    vd_collect_cube(54,  ox,  oy,  oz, t * 2, t * 3, t,
                    cube_a_cols, quads, &qcount, &acx, &acy);
    vd_collect_cube(48, -ox, -oy, -oz, -t * 3, t * 2, -t * 2,
                    cube_b_cols, quads, &qcount, &bcx, &bcy);

    /* Crackling plasma tether connecting the twin cubes */
    for (int s = 0; s < 8; ++s) {
        int x0 = acx + ((bcx - acx) * s) / 8;
        int y0 = acy + ((bcy - acy) * s) / 8;
        int x1 = acx + ((bcx - acx) * (s + 1)) / 8;
        int y1 = acy + ((bcy - acy) * (s + 1)) / 8;
        if (s > 0) y0 += (vd_sin(t * 14 + s * 45) * 6) >> 8;
        if (s < 7) y1 += (vd_sin(t * 14 + (s + 1) * 45) * 6) >> 8;
        vd_line_add(x0, y0, x1, y1, 0x77eeffu);
        vd_line_add(x0, y0 + 1, x1, y1 + 1, 0xff44ccu);
    }

    /* Sort all visible faces of BOTH cubes back-to-front (largest Z first) */
    for (int i = 1; i < qcount; ++i) {
        struct VdQuad3D key = quads[i];
        int j = i - 1;
        while (j >= 0 && quads[j].avg_z < key.avg_z) {
            quads[j + 1] = quads[j];
            --j;
        }
        quads[j + 1] = key;
    }

    /* Rasterize flat-shaded quads + luminous specular rim edges */
    for (int i = 0; i < qcount; ++i) {
        const struct VdQuad3D *q = &quads[i];
        ag_tri(q->sx[0], q->sy[0], q->sx[1], q->sy[1], q->sx[2], q->sy[2], q->fill_col);
        ag_tri(q->sx[0], q->sy[0], q->sx[2], q->sy[2], q->sx[3], q->sy[3], q->fill_col);
        ag_line(q->sx[0], q->sy[0], q->sx[1], q->sy[1], q->edge_col);
        ag_line(q->sx[1], q->sy[1], q->sx[2], q->sy[2], q->edge_col);
        ag_line(q->sx[2], q->sy[2], q->sx[3], q->sy[3], q->edge_col);
        ag_line(q->sx[3], q->sy[3], q->sx[0], q->sy[0], q->edge_col);
    }

    /* Glowing vertex flares on outer gyro cage corners */
    for (int i = 0; i < 8; ++i) {
        if (gz[i] < 40) vd_glow_dot(gx[i], gy[i], 6, 0x66f0ffu, 170);
    }

    /* 4. Live FPS Telemetry Badge (always visible in Scene 2, even with HUD hidden) */
    int bx = 468, by = 286, bw = 164, bh = 22;
    ag_rect_a(bx, by, bw, bh, 0x070c18u, 195);
    ag_frame(bx, by, bw, bh, 0x38bdf8u);
    ag_rect(bx + 3, by + 3, 3, bh - 6, (t & 16) ? 0x22c55eu : 0x38bdf8u);
    char fbuf[32];
    ag_scpy(fbuf, "3D ENGINE ", (int)sizeof(fbuf));
    int k = ag_slen(fbuf);
    k += ag_int_str(fbuf + k, st.fps);
    ag_scpy(fbuf + k, " FPS", (int)sizeof(fbuf) - k);
    ag_text(bx + 11, by + 7, fbuf, 0xe8f6ffu);
}

/* ============================================================================
 * 5. SCENE 3 — Cyber Warp Tunnel
 * ============================================================================ */

static void render_scene3_tunnel(void) {
    int t = (int)st.tick;

    /* Dynamic Lissajous camera sway inside padded polar LUT */
    int ox = TUN_PAD_X + ((vd_sin(t * 2) * 38) >> 8);
    int oy = TUN_PAD_Y + ((vd_cos(t * 3) * 24) >> 8);
    ox = ag_clamp(ox, 0, TUN_W - HALF_W);
    oy = ag_clamp(oy, 0, TUN_H - HALF_H);

    int scroll = (t * 7) & 255;
    int twist = (vd_sin(t) >> 1) + t;
    int swirl = (vd_sin((t * 3) >> 1) * 48) >> 8;
    int ring_shift = (t * 11) & 63;
    int hue_rot = (t * 2) & 255;

    for (int y = 0; y < HALF_H; ++y) {
        unsigned row_off = (unsigned)(y + oy) * (unsigned)TUN_W + (unsigned)ox;
        unsigned *r0 = ag_fb + (y * 2) * AG_W;
        unsigned *r1 = r0 + AG_W;
        for (int x = 0; x < HALF_W; ++x) {
            unsigned idx = row_off + (unsigned)x;
            int d = (int)tun_dist[idx];
            int u = ((int)tun_ang[idx] + twist + ((d * swirl) >> 8)) & 255;
            int v = (d + scroll) & 255;
            int sh = (int)tun_shade[idx];

            /* Cyber tunnel wall panels */
            int checker = (((u >> 4) ^ (v >> 4)) & 1) ? 168 : 88;
            int grid = ((u & 15) == 0 || (v & 31) == 0) ? 70 : 0;
            int rail = ((u & 31) <= 1) ? 140 : 0;

            unsigned wall = pal_tunnel[(v + (u >> 1) + hue_rot) & 255];
            int lum = ((checker + grid) * sh) >> 8;
            unsigned col = vd_scale_rgb(wall, lum);

            if (rail) {
                col = vd_add_rgb(col, vd_scale_rgb(0x28d8ffu, (rail * sh) >> 8));
            }

            /* Concentric neon energy rings racing toward the viewer */
            int ring1 = (v + ring_shift) & 63;
            int ring2 = ((v * 2) - ring_shift) & 63;
            int rsh = sh + 64;
            if (rsh > 255) rsh = 255;

            if (ring1 < 3) {
                col = vd_add_rgb(col, vd_scale_rgb(0xb8f8ffu, rsh));
            } else if (ring1 < 7) {
                col = vd_add_rgb(col, vd_scale_rgb(0x00ccffu, (rsh * (7 - ring1)) >> 2));
            }

            if (ring2 < 3) {
                col = vd_add_rgb(col, vd_scale_rgb(0xff33ccu, rsh));
            } else if (ring2 < 6) {
                col = vd_add_rgb(col, vd_scale_rgb(0xcc22ffu, (rsh * (6 - ring2)) >> 2));
            }

            r0[x * 2] = col; r0[x * 2 + 1] = col;
            r1[x * 2] = col; r1[x * 2 + 1] = col;
        }
    }

    /* Vanishing point screen coordinates matching the LUT center */
    int vx = (TUN_W / 2 - ox) * 2;
    int vy = (TUN_H / 2 - oy) * 2;

    /* Central warp singularity core pulse */
    int core_r = 22 + ((vd_sin(t * 6) * 7) >> 8);
    vd_glow_dot(vx, vy, core_r + 18, 0x8833ffu, 115);
    vd_glow_dot(vx, vy, core_r, 0x44eeffu, 200);
    vd_glow_dot(vx, vy, 9, 0xffffffu, 240);

    /* Radial hyperspace energy streaks blasting out of the tunnel */
    for (int i = 0; i < 36; ++i) {
        int ang = (i * 7 + (t >> 1)) & 255;
        int phase = (t * 9 + i * 19) & 255;
        int r0 = 14 + (phase * phase) / 210;
        int r1 = r0 + 14 + (phase >> 3);
        if (r0 > 380) continue;
        int ca = vd_cos(ang), sa = vd_sin(ang);
        int x0 = vx + ((ca * r0) >> 8);
        int y0 = vy + ((sa * r0) >> 8);
        int x1 = vx + ((ca * r1) >> 8);
        int y1 = vy + ((sa * r1) >> 8);
        unsigned sc = (i & 1) ? 0x55eeffu : 0xff55ddu;
        vd_line_add(x0, y0, x1, y1, vd_scale_rgb(sc, ag_min(255, phase + 40)));
    }
}

/* ============================================================================
 * 6. SCENE 4 — Rotozoomer & Metaballs
 * ============================================================================ */

static void render_scene4_roto_meta(void) {
    int t = (int)st.tick;

    /* 1. Compute 5 orbiting metaballs + per-axis squared distance tables (zero div in inner loop!) */
    static const int mb_r[NUM_METABALLS] = {  20, 255, 255,  45, 175 };
    static const int mb_g[NUM_METABALLS] = { 235,  55, 205, 255,  80 };
    static const int mb_b[NUM_METABALLS] = { 255, 215,  35, 155, 255 };

    int bx[NUM_METABALLS], by[NUM_METABALLS];
    bx[0] = 160 + ((vd_cos(t * 2) * 92) >> 8);
    by[0] =  84 + ((vd_sin(t * 3) * 46) >> 8);

    bx[1] = 160 + ((vd_sin(t * 3 + 42) * 98) >> 8);
    by[1] =  84 + ((vd_cos(t * 2 + 20) * 48) >> 8);

    bx[2] = 160 + ((vd_cos(-t * 2 + 90) * 76) >> 8);
    by[2] =  84 + ((vd_sin(-t * 4 + 55) * 42) >> 8);

    bx[3] = 160 + ((vd_sin(t * 2 + 165) * 105) >> 8);
    by[3] =  84 + ((vd_sin(t * 3 + 120) * 50) >> 8);

    bx[4] = 160 + ((vd_cos(t * 4 + 200) * 58) >> 8);
    by[4] =  84 + ((vd_cos(t * 2 + 170) * 34) >> 8);

    for (int b = 0; b < NUM_METABALLS; ++b) {
        for (int x = 0; x < HALF_W; ++x) {
            int dx = x - bx[b];
            mb_dx2[b][x] = dx * dx;
        }
        for (int y = 0; y < HALF_H; ++y) {
            int dy = y - by[b];
            mb_dy2[b][y] = dy * dy;
        }
    }

    /* 2. Fixed-point Q16 affine rotozoomer parameters (unsigned wraparound) */
    int ang = (t * 2 + (vd_sin(t) >> 3)) & 255;
    int zoom = 152 + ((vd_sin((t * 3) >> 1) * 96) >> 8); /* 56 .. 248 */
    unsigned dux = (unsigned)(vd_cos(ang) * zoom);
    unsigned dvx = (unsigned)(vd_sin(ang) * zoom);
    unsigned duy = 0u - dvx;
    unsigned dvy = dux;

    unsigned pan_u = (unsigned)t * 140000u;
    unsigned pan_v = (unsigned)(vd_sin(t) * 20000);
    unsigned u_row = pan_u - 160u * dux - 90u * duy;
    unsigned v_row = pan_v - 160u * dvx - 90u * dvy;

    /* Animated beveled checkerboard tile palette */
    unsigned tile_hi = pal_rainbow[(t) & 255];
    unsigned tile_bright = vd_scale_rgb(tile_hi, 128);
    unsigned tile_bevel  = vd_scale_rgb(tile_hi, 190);
    unsigned tile_shadow = vd_scale_rgb(tile_hi, 65);
    unsigned tile_dark   = 0x0b1022u;
    unsigned tile_dark_e = 0x182548u;

    for (int y = 0; y < HALF_H; ++y) {
        unsigned u = u_row;
        unsigned v = v_row;
        unsigned *r0 = ag_fb + (y * 2) * AG_W;
        unsigned *r1 = r0 + AG_W;
        int dy0 = mb_dy2[0][y], dy1 = mb_dy2[1][y], dy2 = mb_dy2[2][y];
        int dy3 = mb_dy2[3][y], dy4 = mb_dy2[4][y];

        for (int x = 0; x < HALF_W; ++x) {
            /* Integer affine beveled checkerboard texel */
            unsigned tx = (u >> 21) & 1u;
            unsigned ty = (v >> 21) & 1u;
            unsigned fx = (u >> 16) & 31u;
            unsigned fy = (v >> 16) & 31u;
            unsigned col;

            if (tx ^ ty) {
                if (fx < 2u || fy < 2u) col = tile_bevel;
                else if (fx > 29u || fy > 29u) col = tile_shadow;
                else if (((fx ^ fy) & 15u) == 8u) col = tile_bevel;
                else col = tile_bright;
            } else {
                if (fx == 0u || fy == 0u) col = tile_dark_e;
                else if (fx == 15u && fy == 15u) col = 0x2a4478u;
                else col = tile_dark;
            }

            /* Evaluate 5 orbiting metaballs via L1-cached reciprocal LUT */
            int sum = 0, cr = 0, cg = 0, cb = 0;
            unsigned d;

            d = (unsigned)(mb_dx2[0][x] + dy0);
            if (d < (unsigned)MB_LUT_SIZE) {
                int f = (int)mb_inv_lut[d];
                sum += f; cr += f * mb_r[0]; cg += f * mb_g[0]; cb += f * mb_b[0];
            }
            d = (unsigned)(mb_dx2[1][x] + dy1);
            if (d < (unsigned)MB_LUT_SIZE) {
                int f = (int)mb_inv_lut[d];
                sum += f; cr += f * mb_r[1]; cg += f * mb_g[1]; cb += f * mb_b[1];
            }
            d = (unsigned)(mb_dx2[2][x] + dy2);
            if (d < (unsigned)MB_LUT_SIZE) {
                int f = (int)mb_inv_lut[d];
                sum += f; cr += f * mb_r[2]; cg += f * mb_g[2]; cb += f * mb_b[2];
            }
            d = (unsigned)(mb_dx2[3][x] + dy3);
            if (d < (unsigned)MB_LUT_SIZE) {
                int f = (int)mb_inv_lut[d];
                sum += f; cr += f * mb_r[3]; cg += f * mb_g[3]; cb += f * mb_b[3];
            }
            d = (unsigned)(mb_dx2[4][x] + dy4);
            if (d < (unsigned)MB_LUT_SIZE) {
                int f = (int)mb_inv_lut[d];
                sum += f; cr += f * mb_r[4]; cg += f * mb_g[4]; cb += f * mb_b[4];
            }

            if (sum >= 175) {
                if (sum < 425) {
                    /* Glowing neon plasma halo additively illuminating the rotozoomer */
                    int halo = (sum - 175); /* 0..249 */
                    int gr = ((cr / sum) * halo) >> 9;
                    int gg = ((cg / sum) * halo) >> 9;
                    int gb = ((cb / sum) * halo) >> 9;
                    col = vd_add_rgb(col, ag_rgb(gr, gg, gb));
                } else if (sum < 520) {
                    /* Razor-sharp glowing electric iso-contour shell */
                    int nr = cr / sum, ng = cg / sum, nb = cb / sum;
                    unsigned rim = vd_mix_rgb(ag_rgb(nr, ng, nb), 0xffffffu, 150);
                    col = rim;
                } else {
                    /* Glossy liquid-chrome interior reflecting the spinning checkerboard */
                    int nr = cr / sum, ng = cg / sum, nb = cb / sum;
                    unsigned base = ag_rgb(nr, ng, nb);
                    unsigned refl = vd_scale_rgb(col, 95);
                    unsigned liquid = vd_add_rgb(vd_scale_rgb(base, 195), refl);
                    if (sum > 820) {
                        int sp = ag_min((sum - 820) >> 2, 235);
                        liquid = vd_mix_rgb(liquid, 0xffffffu, sp);
                    }
                    col = liquid;
                }
            }

            r0[x * 2] = col; r0[x * 2 + 1] = col;
            r1[x * 2] = col; r1[x * 2 + 1] = col;

            u += dux;
            v += dvx;
        }
        u_row += duy;
        v_row += dvy;
    }
}

/* ============================================================================
 * 7. SCENE 5 — Grand Finale Fireworks & VibeOS Skyline
 * ============================================================================ */

static struct VdParticle *fw_alloc_particle(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (!particles[i].active) return &particles[i];
    }
    return (struct VdParticle *)0;
}

static void fw_spawn_burst(int px, int py, int style, unsigned c1, unsigned c2) {
    st.fw_flash_rgb = c1;
    st.fw_flash_amp = 64;

    if (style == 0) {
        /* Chrysanthemum radial sphere */
        for (int i = 0; i < 48; ++i) {
            struct VdParticle *p = fw_alloc_particle();
            if (!p) break;
            int ang = (i * 256) / 48 + ((int)(vd_rand() % 7u) - 3);
            int spd = 340 + (int)(vd_rand() % 290u);
            p->active = 1;
            p->x = px << 8; p->y = py << 8;
            p->prev_x = p->x; p->prev_y = p->y;
            p->vx = (vd_cos(ang) * spd) >> 8;
            p->vy = (vd_sin(ang) * spd) >> 8;
            p->max_life = 46 + (int)(vd_rand() % 26u);
            p->life = p->max_life;
            p->drag = 247;
            p->gravity = 13;
            p->color = (i & 3) == 0 ? 0xffffffu : ((i & 1) ? c1 : c2);
            p->kind = 0;
        }
    } else if (style == 1) {
        /* Concentric Double-Ring Halo */
        for (int i = 0; i < 36; ++i) {
            struct VdParticle *p = fw_alloc_particle();
            if (!p) break;
            int ang = (i * 256) / 36;
            int spd = 540;
            p->active = 1;
            p->x = px << 8; p->y = py << 8;
            p->prev_x = p->x; p->prev_y = p->y;
            p->vx = (vd_cos(ang) * spd) >> 8;
            p->vy = (vd_sin(ang) * spd) >> 8;
            p->max_life = 52;
            p->life = p->max_life;
            p->drag = 246;
            p->gravity = 11;
            p->color = c1;
            p->kind = 0;
        }
        for (int i = 0; i < 20; ++i) {
            struct VdParticle *p = fw_alloc_particle();
            if (!p) break;
            int ang = (i * 256) / 20 + 6;
            int spd = 290;
            p->active = 1;
            p->x = px << 8; p->y = py << 8;
            p->prev_x = p->x; p->prev_y = p->y;
            p->vx = (vd_cos(ang) * spd) >> 8;
            p->vy = (vd_sin(ang) * spd) >> 8;
            p->max_life = 44;
            p->life = p->max_life;
            p->drag = 248;
            p->gravity = 12;
            p->color = c2;
            p->kind = 2;
        }
    } else if (style == 2) {
        /* Golden Willow Cascade */
        for (int i = 0; i < 52; ++i) {
            struct VdParticle *p = fw_alloc_particle();
            if (!p) break;
            int ang = (int)(vd_rand() & 255u);
            int spd = 190 + (int)(vd_rand() % 340u);
            p->active = 1;
            p->x = px << 8; p->y = py << 8;
            p->prev_x = p->x; p->prev_y = p->y;
            p->vx = (vd_cos(ang) * spd) >> 8;
            p->vy = ((vd_sin(ang) * spd) >> 8) - 60;
            p->max_life = 64 + (int)(vd_rand() % 28u);
            p->life = p->max_life;
            p->drag = 249;
            p->gravity = 17;
            p->color = (i & 1) ? 0xffd855u : 0xffaa22u;
            p->kind = 1;
        }
    } else {
        /* Rainbow Cyber Starburst Crackle */
        for (int i = 0; i < 54; ++i) {
            struct VdParticle *p = fw_alloc_particle();
            if (!p) break;
            int ang = (i * 256) / 54;
            int spd = (i & 1) ? (490 + (int)(vd_rand() % 140u)) : (260 + (int)(vd_rand() % 120u));
            p->active = 1;
            p->x = px << 8; p->y = py << 8;
            p->prev_x = p->x; p->prev_y = p->y;
            p->vx = (vd_cos(ang) * spd) >> 8;
            p->vy = (vd_sin(ang) * spd) >> 8;
            p->max_life = 48 + (int)(vd_rand() % 24u);
            p->life = p->max_life;
            p->drag = 247;
            p->gravity = 14;
            p->color = pal_rainbow[(i * 5 + (int)st.tick * 3) & 255];
            p->kind = 2;
        }
    }
}

static void fw_launch_rocket(int forced_x) {
    static const unsigned fw_cols[6] = {
        0x38bdf8u, 0xff33b8u, 0xffcc22u, 0x22ff99u, 0xaa55ffu, 0xff5544u
    };
    for (int i = 0; i < MAX_ROCKETS; ++i) {
        if (!rockets[i].active) {
            struct VdRocket *r = &rockets[i];
            int sx = (forced_x > 0) ? forced_x : (68 + (int)(vd_rand() % 504u));
            r->active = 1;
            r->x = sx << 8;
            r->y = (WATERLINE_Y - 12) << 8;
            r->vx = (int)(vd_rand() % 180u) - 90;
            r->vy = -(960 + (int)(vd_rand() % 320u));
            r->target_y = 52 + (int)(vd_rand() % 96u);
            r->burst_style = st.fw_burst_seq++ & 3;
            int ci = (int)(vd_rand() % 6u);
            r->color = fw_cols[ci];
            r->color2 = fw_cols[(ci + 2) % 6];
            return;
        }
    }
}

static void fw_step(void) {
    /* Periodic automatic rocket launches */
    if (--st.fw_launch_cd <= 0) {
        fw_launch_rocket(0);
        if ((vd_rand() & 3u) == 0u) fw_launch_rocket(0); /* Occasional salvo! */
        st.fw_launch_cd = 16 + (int)(vd_rand() % 20u);
    }

    /* Continuous celebratory rooftop spark fountains anchored to skyline towers */
    if (--st.fw_fountain_cd <= 0) {
        static const int f_idx[3] = { 4, 10, 16 };
        static const unsigned fc[3] = { 0x38bdf8u, 0xffd244u, 0xff44ccu };
        for (int f = 0; f < 3; ++f) {
            struct VdParticle *p = fw_alloc_particle();
            if (!p) break;
            const struct VdBuilding *b = &buildings[f_idx[f]];
            int bx = b->x + b->w / 2;
            int by = WATERLINE_Y - b->h - ((b->roof_type == 4) ? 14 : 2);
            p->active = 1;
            p->x = bx << 8;
            p->y = by << 8;
            p->prev_x = p->x; p->prev_y = p->y;
            p->vx = (int)(vd_rand() % 220u) - 110;
            p->vy = -(310 + (int)(vd_rand() % 210u));
            p->max_life = 28 + (int)(vd_rand() % 16u);
            p->life = p->max_life;
            p->drag = 251;
            p->gravity = 22;
            p->color = (vd_rand() & 3u) == 0u ? 0xffffffu : fc[f];
            p->kind = 3;
        }
        st.fw_fountain_cd = 2;
    }

    /* Advance ascending rockets & emit glowing exhaust trails */
    for (int i = 0; i < MAX_ROCKETS; ++i) {
        struct VdRocket *r = &rockets[i];
        if (!r->active) continue;
        r->x += r->vx;
        r->y += r->vy;
        r->vy += 18;

        struct VdParticle *tr = fw_alloc_particle();
        if (tr) {
            tr->active = 1;
            tr->x = r->x; tr->y = r->y;
            tr->prev_x = r->x; tr->prev_y = r->y;
            tr->vx = ((int)(vd_rand() % 80u) - 40) - (r->vx >> 2);
            tr->vy = 60 + (int)(vd_rand() % 60u);
            tr->max_life = 14;
            tr->life = 14;
            tr->drag = 244;
            tr->gravity = 10;
            tr->color = 0xffcc66u;
            tr->kind = 3;
        }

        if ((r->y >> 8) <= r->target_y || r->vy >= -60) {
            fw_spawn_burst(r->x >> 8, r->y >> 8, r->burst_style, r->color, r->color2);
            r->active = 0;
        }
    }

    /* Advance explosion & fountain particles */
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        struct VdParticle *p = &particles[i];
        if (!p->active) continue;
        p->prev_x = p->x;
        p->prev_y = p->y;
        p->x += p->vx;
        p->y += p->vy;
        p->vx = (p->vx * p->drag) >> 8;
        p->vy = ((p->vy * p->drag) >> 8) + p->gravity;
        if (--p->life <= 0 || (p->y >> 8) >= WATERLINE_Y) {
            p->active = 0;
        }
    }

    if (st.fw_flash_amp > 0) {
        st.fw_flash_amp -= 3;
        if (st.fw_flash_amp < 0) st.fw_flash_amp = 0;
    }
}

static void render_scene5_fireworks(void) {
    int t = (int)st.tick;

    /* 1. Twilight gradient sky + dynamic detonation flash tint */
    unsigned flash_tint = vd_scale_rgb(st.fw_flash_rgb, st.fw_flash_amp);
    for (int y = 0; y < WATERLINE_Y; ++y) {
        int r = 4 + (y * 20) / WATERLINE_Y;
        int g = 6 + (y * 14) / WATERLINE_Y;
        int b = 18 + (y * 42) / WATERLINE_Y;
        /* Subtle aurora/horizon violet glow near the skyline */
        if (y > 190) {
            int h = y - 190;
            r += (h * 22) / 108;
            g += (h * 8) / 108;
            b += (h * 18) / 108;
        }
        unsigned col = ag_rgb(r, g, b);
        if (st.fw_flash_amp > 0) {
            int falloff = 256 - (y * 160) / WATERLINE_Y;
            col = vd_add_rgb(col, vd_scale_rgb(flash_tint, falloff));
        }
        unsigned *row = ag_fb + y * AG_W;
        for (int x = 0; x < AG_W; ++x) row[x] = col;
    }

    /* 2. Twinkling night stars + glowing moon */
    for (int i = 0; i < NUM_SKY_STARS; ++i) {
        int tw = 140 + ((vd_sin(t * 3 + sky_star_ph[i]) * 110) >> 8);
        ag_px(sky_star_x[i], sky_star_y[i], vd_scale_rgb(0xd8e8ffu, tw));
    }
    vd_glow_dot(88, 72, 46, 0x3b68c8u, 70);
    vd_glow_dot(88, 72, 22, 0x99ccffu, 110);
    ag_fill_circle(88, 72, 13, 0xe8f2ffu);
    ag_fill_circle(93, 69, 11, 0x0b122au); /* Stylized crescent moon */

    /* 3. Ascending rockets behind skyline for depth */
    for (int i = 0; i < MAX_ROCKETS; ++i) {
        const struct VdRocket *r = &rockets[i];
        if (!r->active) continue;
        int rx = r->x >> 8, ry = r->y >> 8;
        vd_glow_dot(rx, ry, 7, 0xffdd88u, 220);
        ag_rect(rx - 1, ry - 1, 2, 2, 0xffffffu);
    }

    /* 4. Iconic VibeOS Futuristic Cityscape Skyline */
    for (int i = 0; i < NUM_BUILDINGS; ++i) {
        const struct VdBuilding *b = &buildings[i];
        int top = WATERLINE_Y - b->h;
        unsigned body = (b->roof_type == 4) ? 0x0b1224u : 0x080d1au;
        unsigned rim  = (b->roof_type == 4) ? 0x38bdf8u : 0x1e2c4cu;

        ag_rect(b->x, top, b->w, b->h, body);
        ag_rect(b->x, top, b->w, 1, rim);
        ag_rect(b->x, top, 1, b->h, rim);
        ag_rect(b->x + b->w - 1, top, 1, b->h, 0x111a30u);

        /* Architectural crowns & antennas */
        if (b->roof_type == 1) {
            ag_rect(b->x + 5, top - 10, b->w - 10, 10, body);
            ag_rect(b->x + 5, top - 10, b->w - 10, 1, rim);
        } else if (b->roof_type == 2) {
            int mid = b->x + b->w / 2;
            ag_tri(b->x + 3, top, b->x + b->w - 4, top, mid, top - 16, body);
            ag_rect(mid, top - 28, 1, 14, rim);
            if (((t + b->beacon_phase) & 48) < 16) {
                vd_glow_dot(mid, top - 29, 4, 0xff2244u, 220);
            }
        } else if (b->roof_type == 3) {
            int mid = b->x + b->w / 2;
            ag_rect(mid, top - 22, 1, 22, 0x334468u);
            if (((t + b->beacon_phase) & 64) < 18) {
                vd_glow_dot(mid, top - 23, 4, 0xff2244u, 230);
            }
        } else if (b->roof_type == 4) {
            /* Hero VibeOS Central Spire & Illuminated "VIBE" Marquee */
            int mid = b->x + b->w / 2;
            ag_rect(b->x + 8, top - 14, b->w - 16, 14, 0x0d172eu);
            ag_rect(b->x + 8, top - 14, b->w - 16, 1, 0x38bdf8u);
            ag_rect(mid - 1, top - 44, 2, 30, 0x38bdf8u);
            /* Twin neon vertical strips */
            ag_rect(b->x + 3, top + 2, 2, b->h - 4, 0x1888ccu);
            ag_rect(b->x + b->w - 5, top + 2, 2, b->h - 4, 0x1888ccu);
            /* Pulsing crown beacon */
            int bp = 140 + ((vd_sin(t * 6) * 110) >> 8);
            vd_glow_dot(mid, top - 45, 7, 0xff2266u, bp);
            ag_rect(mid - 1, top - 46, 2, 2, 0xffffffu);
            /* Illuminated "VIBE" skyscraper sign */
            ag_rect(b->x + 7, top + 8, b->w - 14, 15, 0x060b16u);
            ag_frame(b->x + 7, top + 8, b->w - 14, 15, 0x38bdf8u);
            ag_text(b->x + 18, top + 12, "VIBE", pal_rainbow[(t * 2) & 255]);
        }

        /* Illuminated skyscraper pixel windows */
        unsigned hseed = b->seed;
        int wy_start = (b->roof_type == 4) ? (top + 28) : (top + 6);
        for (int wy = wy_start; wy < WATERLINE_Y - 5; wy += 6) {
            for (int wx = b->x + 4; wx < b->x + b->w - 5; wx += 5) {
                hseed = hseed * 1664525u + 1013904223u;
                if ((hseed & 7u) < 3u) {
                    int flicker = ((hseed >> 8) & 127u) == 0u ? ((t >> 3) & 1) : 1;
                    if (flicker) {
                        unsigned wc = ((hseed >> 16) & 3u) == 0u ? 0xffffffu : b->win_col;
                        ag_rect(wx, wy, 2, 3, vd_scale_rgb(wc, 195));
                    }
                }
            }
        }
    }

    /* 5. Glowing Firework Bursts & Rooftop Fountains sparkling across the sky */
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        const struct VdParticle *p = &particles[i];
        if (!p->active) continue;
        int px = p->x >> 8, py = p->y >> 8;
        int ox = p->prev_x >> 8, oy = p->prev_y >> 8;
        if (py >= WATERLINE_Y) continue;

        int ratio = (p->life * 256) / ag_max(p->max_life, 1);
        unsigned col = p->color;
        if (ratio > 205) {
            col = vd_mix_rgb(col, 0xffffffu, (ratio - 205) * 4);
        } else {
            col = vd_scale_rgb(col, ag_clamp(ratio + 25, 0, 255));
        }

        if (p->kind == 2 && ratio < 110 && ((t + i) & 3) == 0) {
            col = 0xffffffu;
        }

        vd_line_add(ox, oy, px, py, vd_scale_rgb(col, 190));
        if (p->kind == 1 && ratio > 80) {
            int ox2 = ox - (p->vx >> 8);
            int oy2 = oy - (p->vy >> 8);
            vd_line_add(ox2, oy2, ox, oy, vd_scale_rgb(col, 110));
        }

        if (ratio > 130 && p->kind != 3) {
            vd_glow_dot(px, py, 4, col, 170);
        } else {
            vd_px_add(px, py, col);
            vd_px_add(px + 1, py, vd_scale_rgb(col, 140));
            vd_px_add(px, py + 1, vd_scale_rgb(col, 140));
        }
    }

    /* 6. Real-Time Shimmering Water Reflection of Skyline + Live Fireworks! */
    ag_rect(0, WATERLINE_Y, AG_W, 1, 0x38bdf8u);
    for (int y = WATERLINE_Y + 1; y < AG_H; ++y) {
        int dy = y - WATERLINE_Y;
        int src_y = WATERLINE_Y - 1 - ((dy * 3) >> 1);
        if (src_y < 0) src_y = 0;
        int ripple = (vd_sin(dy * 15 + t * 5) * (2 + (dy >> 4))) >> 8;
        const unsigned *srow = ag_fb + src_y * AG_W;
        unsigned *drow = ag_fb + y * AG_W;
        int fade = ag_clamp(210 - dy * 2, 70, 210);

        for (int x = 0; x < AG_W; ++x) {
            int sx = x + ripple;
            if (sx < 0) sx = 0;
            else if (sx >= AG_W) sx = AG_W - 1;
            unsigned sc = srow[sx];
            /* Tint reflected colors with deep midnight water blue */
            unsigned r = ((((sc >> 16) & 255u) * (unsigned)(fade * 3)) >> 10);
            unsigned g = ((((sc >> 8) & 255u) * (unsigned)(fade * 4)) >> 10);
            unsigned b = (((sc & 255u) * (unsigned)(fade * 5)) >> 10) + 14u;
            if (b > 255u) b = 255u;
            drow[x] = (r << 16) | (g << 8) | b;
        }
    }
}

/* ============================================================================
 * 8. Persistent Rainbow Sine-Wave Greeting Scroller & Scene Transitions
 * ============================================================================ */

static void render_sine_scroller(void) {
    /* Sleek translucent dark glass ticker band over bottom of screen */
    ag_rect_a(0, SCROLL_TOP_Y, AG_W, SCROLL_H, 0x050814u, 178);

    /* Animated rainbow neon top border line */
    unsigned *b0 = ag_fb + SCROLL_TOP_Y * AG_W;
    unsigned *b1 = ag_fb + (SCROLL_TOP_Y + 1) * AG_W;
    for (int x = 0; x < AG_W; ++x) {
        unsigned rc = pal_rainbow[((x >> 1) + st.scroll_hue) & 255];
        b0[x] = rc;
        b1[x] = vd_mix_rgb(b1[x], vd_scale_rgb(rc, 90), 140);
    }

    int msg_len = ag_slen(scroll_greeting);
    if (msg_len <= 0) return;

    /* Column-by-column 2x scaled pixel sine scroller undulating via ag_sin256 */
    int total_px = msg_len * 12; /* 5 glyph cols + 1 space = 6 * 2px = 12px/char */
    int scroll_mod = (int)(st.scroll_px % (unsigned)total_px);

    for (int sx = 0; sx < AG_W; sx += 2) {
        int wx = sx + scroll_mod;
        if (wx >= total_px) wx -= total_px;

        int ci = wx / 12;
        int local_col = (wx - ci * 12) >> 1; /* 0..5 */
        if (local_col >= 5) continue;

        unsigned char ch = (unsigned char)scroll_greeting[ci];
        if (ch < 32 || ch > 126) continue;
        unsigned char bits = ag_font5x7[ch - 32][local_col];
        if (!bits) continue;

        /* Smooth vertical sine undulation driven directly by ag_sin256! */
        int wave_deg = (sx * 3) / 4 + st.scroll_wave_deg;
        int base_y = (SCROLL_TOP_Y + 16) + (ag_sin256(wave_deg) * 8) / 256;

        /* Per-column rainbow hue */
        int col_hue = ((sx >> 1) + st.scroll_hue) & 255;

        for (int row = 0; row < 7; ++row) {
            if (!(bits & (1u << row))) continue;
            int py = base_y + row * 2;
            if (py < SCROLL_TOP_Y + 2 || py + 2 >= AG_H) continue;

            /* Crisp dark drop shadow */
            ag_rect(sx + 2, py + 2, 2, 2, 0x000000u);

            /* Rainbow raster pixel with glossy top specular highlight */
            unsigned rgb = pal_rainbow[(col_hue + row * 9) & 255];
            if (row <= 1) rgb = vd_mix_rgb(rgb, 0xffffffu, 115);
            ag_rect(sx, py, 2, 2, rgb);
        }
    }
}

static void render_scene_transition(void) {
    if (st.transition_ms == 0u) return;

    /* Fast stylish demoscene raster wipe & neon bloom fading out smoothly */
    int prog = (int)((st.transition_ms * 256u) / TRANSITION_MS); /* 256 -> 0 */
    int stripe_h = (prog * 12) >> 8;
    if (stripe_h > 0) {
        for (int y = 0; y < SCROLL_TOP_Y; y += 14) {
            unsigned rc = pal_rainbow[((y * 2) + st.scroll_hue) & 255];
            int y0 = (st.trans_dir > 0) ? y : (y + 14 - stripe_h);
            ag_rect_a(0, y0, AG_W, stripe_h, 0x040712u, ag_min(220, prog));
            ag_rect_a(0, y0, AG_W, 1, rc, ag_min(240, prog));
        }
    }
    if (prog > 170) {
        ag_rect_a(0, 0, AG_W, SCROLL_TOP_Y, 0xd8f4ffu, (prog - 170) * 2);
    }
}

/* ============================================================================
 * 9. Minimal Toggleable HUD, BMP Export & CLI Modes
 * ============================================================================ */

static void vd_capture_bmp(void) {
    char path[48];
    const char *base_path = "/home/user/vibedemo.bmp";
    long rc = ag_save_bmp_region(base_path, 0, 0, AG_W, AG_H);
    if (rc >= 54) {
        ++st.capture_count;
        vd_set_toast("Saved /home/user/vibedemo.bmp", 140);
        return;
    }

    if (rc == -VIBE_EEXIST) {
        /* Try numbered fallback so repeated captures always succeed */
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(path, "/home/user/vibedemo-", (int)sizeof(path));
            int k = ag_slen(path);
            k += ag_int_str(path + k, n);
            ag_scpy(path + k, ".bmp", (int)sizeof(path) - k);
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc >= 54) {
                ++st.capture_count;
                char msg[72];
                ag_scpy(msg, "Saved ", (int)sizeof(msg));
                ag_scpy(msg + 6, path, (int)sizeof(msg) - 6);
                vd_set_toast(msg, 140);
                return;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }

    vd_set_toast("BMP capture failed (check /home/user)", 140);
}

/* Returns 1 if click was consumed by a HUD control, 0 if click belongs to canvas */
static int vd_render_hud(int clicked, int mx, int my, int *want_capture) {
    int consumed = 0;

    if (st.hud_visible) {
        /* Ultra-sleek translucent top cinema overlay bar (24px) */
        ag_rect_a(0, 0, AG_W, 24, 0x080d1au, 185);
        ag_rect(0, 24, AG_W, 1, 0x1e2c48u);

        /* 6-second auto-advance progress glow line along HUD bottom edge */
        int prog_w = (int)((st.scene_elapsed_ms * (unsigned)AG_W) / SCENE_DURATION_MS);
        prog_w = ag_clamp(prog_w, 0, AG_W);
        if (prog_w > 0) {
            ag_rect(0, 24, prog_w, 1, st.paused ? AG_WARN : AG_ACCENT);
        }

        /* Left: Brand + Active Scene Title */
        ag_rect(6, 5, 3, 14, pal_rainbow[st.scroll_hue & 255]);
        ag_text(13, 8, "VIBEDEMO", 0xffffffu);
        ag_text(69, 8, scene_titles[st.scene], 0x98b4d8u);

        /* Right: Compact clickable scene pills [1]..[5] + Pause + BMP + FPS + Hide */
        int px = 342;
        for (int i = 0; i < SCENE_COUNT; ++i) {
            char lbl[2];
            lbl[0] = (char)('1' + i);
            lbl[1] = 0;
            int active = (st.scene == i);
            unsigned bg = active ? 0x1d4e80u : 0x131c30u;
            unsigned bd = active ? AG_ACCENT : 0x2c3c5cu;
            ag_panel(px, 4, 18, 16, bg, bd);
            ag_text(px + 6, 8, lbl, active ? 0xffffffu : 0x9cb0ccu);
            if (clicked && ag_hit(mx, my, px, 4, 18, 16)) {
                vd_switch_scene(i);
                consumed = 1;
            }
            px += 21;
        }

        /* Pause/Play pill */
        int pause_x = px + 4;
        ag_panel(pause_x, 4, 42, 16, st.paused ? 0x452b0au : 0x131c30u,
                 st.paused ? AG_WARN : 0x2c3c5cu);
        ag_text(pause_x + 6, 8, st.paused ? "PLAY" : "PAUS",
                st.paused ? AG_WARN : AG_TEXT);
        if (clicked && ag_hit(mx, my, pause_x, 4, 42, 16)) {
            st.paused = !st.paused;
            consumed = 1;
        }

        /* BMP capture pill */
        int bmp_x = pause_x + 46;
        ag_panel(bmp_x, 4, 34, 16, 0x131c30u, 0x2c3c5cu);
        ag_text(bmp_x + 8, 8, "BMP", AG_ACCENT2);
        if (clicked && ag_hit(mx, my, bmp_x, 4, 34, 16)) {
            *want_capture = 1;
            consumed = 1;
        }

        /* Live FPS pill */
        int fps_x = bmp_x + 38;
        char fstr[16];
        int fk = ag_int_str(fstr, st.fps);
        ag_scpy(fstr + fk, " FPS", (int)sizeof(fstr) - fk);
        unsigned fcol = (st.fps >= 45) ? AG_OK : ((st.fps >= 25) ? AG_WARN : AG_DANGER);
        ag_panel(fps_x, 4, 52, 16, 0x0c1322u, 0x283854u);
        ag_text(fps_x + 6, 8, fstr, fcol);

        /* Hide HUD button [H] */
        int hide_x = fps_x + 56;
        ag_panel(hide_x, 4, 42, 16, 0x131c30u, 0x2c3c5cu);
        ag_text(hide_x + 6, 8, "HIDE", AG_MUTED);
        if (clicked && ag_hit(mx, my, hide_x, 4, 42, 16)) {
            st.hud_visible = 0;
            consumed = 1;
        }

        /* Absorb clicks on the HUD bar itself so misclicks don't skip scenes */
        if (clicked && my < 25) consumed = 1;

        /* Subtle keybind hint pill above scroller left */
        if (st.toast_timer <= 0) {
            const char *hint = "[1-5/Click] Scene  [Spc] Pause  [H] Cinema  [S] BMP  [Q] Quit";
            int hw = ag_slen(hint) * 6 + 12;
            ag_rect_a(8, 297, hw, 13, 0x060b16u, 155);
            ag_text(14, 300, hint, 0x8ea4c4u);
        }
    }

    /* Toast notification (visible briefly even in Cinema mode on BMP capture) */
    if (st.toast_timer > 0 && st.toast[0]) {
        int tw = ag_slen(st.toast) * 6 + 16;
        int tx = 8, ty = st.hud_visible ? 295 : 8;
        ag_rect_a(tx, ty, tw, 15, 0x071422u, 210);
        ag_frame(tx, ty, tw, 15, AG_ACCENT);
        ag_text(tx + 8, ty + 4, st.toast, 0xe8f6ffu);
        --st.toast_timer;
    }

    return consumed;
}

static void vd_step_frame(unsigned dt_ms) {
    if (st.transition_ms > 0u) {
        if (dt_ms >= st.transition_ms) st.transition_ms = 0u;
        else st.transition_ms -= dt_ms;
    }

    if (st.paused) return;

    ++st.tick;
    st.scroll_px += 2u;
    st.scroll_wave_deg = (st.scroll_wave_deg + 5) % 360;
    st.scroll_hue = (st.scroll_hue + 2) & 255;

    if (st.scene == SCENE_COPPERBAR) {
        step_scene1_stars();
    } else if (st.scene == SCENE_FIREWORKS) {
        fw_step();
    }

    if (st.auto_advance) {
        st.scene_elapsed_ms += dt_ms;
        if (st.scene_elapsed_ms >= SCENE_DURATION_MS) {
            vd_switch_scene((st.scene + 1) % SCENE_COUNT);
        }
    }
}

static void vd_render_frame(void) {
    switch (st.scene) {
    case SCENE_COPPERBAR: render_scene1_copperbar(); break;
    case SCENE_VECTOR3D:  render_scene2_vector3d();  break;
    case SCENE_TUNNEL:    render_scene3_tunnel();    break;
    case SCENE_ROTO_META: render_scene4_roto_meta(); break;
    case SCENE_FIREWORKS: render_scene5_fireworks(); break;
    default:              render_scene1_copperbar(); break;
    }

    render_scene_transition();
    render_sine_scroller();
}

static void vd_print_usage(void) {
    vibe_print("VibeDemo — 60 FPS Oldschool Demoscene Showcase for VibeOS (640x360)\n");
    vibe_print("Usage: vibedemo [--help | --self-test]\n\n");
    vibe_print("Modes:\n");
    vibe_print("  (default)    Launch full-screen 640x360 multi-part demoscene showcase\n");
    vibe_print("  --help       Print this usage guide and exit\n");
    vibe_print("  --self-test  Render all 5 scenes offscreen, verify pixels, save BMP, exit 0\n\n");
    vibe_print("5 Auto-Sequenced Demoscene Parts (advances every 6 seconds):\n");
    vibe_print("  1  Copperbar & Starfield Intro (Amiga copperbars, 3D stars, VIBEOS logo)\n");
    vibe_print("  2  3D Vector Cube & Plasma Sky (flat-shaded 3D double-cube + plasma + FPS)\n");
    vibe_print("  3  Cyber Warp Tunnel           (polar warp tunnel + concentric neon rings)\n");
    vibe_print("  4  Rotozoomer & Metaballs      (affine checkerboard + glowing metaballs)\n");
    vibe_print("  5  Grand Finale Fireworks      (fireworks fountain over VibeOS skyline)\n\n");
    vibe_print("Controls:\n");
    vibe_print("  1..5         Jump directly to Scene 1..5\n");
    vibe_print("  Click        Advance to next scene (or click HUD buttons)\n");
    vibe_print("  Space        Pause / Resume showcase\n");
    vibe_print("  A            Toggle 6-second auto-advance\n");
    vibe_print("  H            Toggle minimal HUD (pure full-screen cinema mode)\n");
    vibe_print("  S            Capture 24-bit BMP to /home/user/vibedemo.bmp\n");
    vibe_print("  Q / Esc      Quit cleanly\n");
}

static int vd_verify_frame_nonblank(void) {
    unsigned first = ag_fb[40 * AG_W + 20];
    int non_black = 0;
    int varied = 0;
    int bright = 0;
    int scroller_lit = 0;

    for (int y = 26; y < SCROLL_TOP_Y; y += 4) {
        const unsigned *row = ag_fb + y * AG_W;
        for (int x = 8; x < AG_W - 8; x += 6) {
            unsigned px = row[x];
            if (px != 0u) ++non_black;
            if (px != first) ++varied;
            unsigned r = (px >> 16) & 255u;
            unsigned g = (px >> 8) & 255u;
            unsigned b = px & 255u;
            if (r > 110u || g > 110u || b > 110u) ++bright;
        }
    }

    for (int y = SCROLL_TOP_Y + 4; y < AG_H - 2; y += 2) {
        const unsigned *row = ag_fb + y * AG_W;
        for (int x = 4; x < AG_W - 4; x += 4) {
            unsigned px = row[x];
            unsigned r = (px >> 16) & 255u;
            unsigned g = (px >> 8) & 255u;
            unsigned b = px & 255u;
            if (r > 130u || g > 130u || b > 130u) ++scroller_lit;
        }
    }

    return non_black >= 200 && varied >= 64 && bright >= 32 && scroller_lit >= 12;
}

static int vd_run_self_test(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vibedemo: alloc fb failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("vibedemo: alloc scratch failed\n");
            return 1;
        }
    }

    if (vd_init_tables() < 0) {
        vibe_print("vibedemo: init tables failed\n");
        return 1;
    }
    vd_init_state();
    st.auto_advance = 0;

    /* Render and verify non-blank varied frames across ALL 5 scenes */
    for (int s = 0; s < SCENE_COUNT; ++s) {
        st.scene = s;
        st.transition_ms = 0u;
        for (int f = 0; f < 8; ++f) {
            vd_step_frame(16u);
        }
        vd_render_frame();
        int ignore_cap = 0;
        vd_render_hud(0, -1, -1, &ignore_cap);

        if (!vd_verify_frame_nonblank()) {
            vibe_print("vibedemo: scene ");
            vibe_print_uint((unsigned long)(s + 1));
            vibe_print(" render check failed\n");
            return 1;
        }
    }

    /* Export iconic Scene 1 Copperbar + VIBEOS Logo showcase frame to test BMP */
    st.scene = SCENE_COPPERBAR;
    st.transition_ms = 0u;
    vd_render_frame();
    int dummy_cap = 0;
    vd_render_hud(0, -1, -1, &dummy_cap);

    const char *test_bmp = "/home/user/vibedemo-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibedemo: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibedemo: bmp export failed\n");
        return 1;
    }

    vibe_print("vibedemo: OK\n");
    return 0;
}

/* ============================================================================
 * 10. Main 60 FPS Showcase Loop
 * ============================================================================ */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (vu_strcmp(argv[1], "--help") == 0 || vu_strcmp(argv[1], "-h") == 0) {
            vd_print_usage();
            return 0;
        }
        if (vu_strcmp(argv[1], "--self-test") == 0) {
            return vd_run_self_test();
        }
        vibe_print("vibedemo: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        vd_print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibedemo: failed to initialize 640x360 canvas\n");
        return 1;
    }
    if (vd_init_tables() < 0) {
        vibe_print("vibedemo: out of memory for demoscene tables\n");
        return 1;
    }
    vd_init_state();

    unsigned last_ms = (unsigned)vibe_clock_ms();
    unsigned fps_ms = last_ms;
    int fps_frames = 0;
    int running = 1;

    while (running) {
        unsigned frame_start = (unsigned)vibe_clock_ms();
        unsigned dt_ms = frame_start - last_ms;
        if (dt_ms > 80u) dt_ms = 80u;
        if (dt_ms == 0u) dt_ms = 16u;
        last_ms = frame_start;

        int want_capture = 0;

        /* Drain keyboard queue */
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k >= '1' && k <= '5') {
                vd_switch_scene((int)(k - '1'));
            } else if (k == ' ') {
                st.paused = !st.paused;
                vd_set_toast(st.paused ? "Paused [Space]" : "Resumed", 70);
            } else if (k == 'h' || k == 'H') {
                st.hud_visible = !st.hud_visible;
            } else if (k == 's' || k == 'S') {
                want_capture = 1;
            } else if (k == 'a' || k == 'A') {
                st.auto_advance = !st.auto_advance;
                vd_set_toast(st.auto_advance ? "Auto-advance ON (6s)" : "Auto-advance OFF", 90);
            }
        }
        if (!running) break;

        /* Poll mouse click */
        int clicked = 0, mx = -1, my = -1;
        long cl = vibe_click();
        if (cl < 0) break;
        if (cl > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
        }

        /* Advance simulation & render active scene + persistent rainbow sine scroller */
        vd_step_frame(dt_ms);
        vd_render_frame();

        /* Render minimal toggleable HUD and handle clicks */
        int hud_consumed = vd_render_hud(clicked, mx, my, &want_capture);
        if (clicked && !hud_consumed) {
            vd_switch_scene((st.scene + 1) % SCENE_COUNT);
        }

        /* Capture full 640x360 frame to BMP after rendering */
        if (want_capture) {
            vd_capture_bmp();
            int ignore_cap = 0;
            vd_render_hud(0, -1, -1, &ignore_cap);
        }

        /* Present framebuffer cleanly via single VIBE_CANVAS_BLIT */
        if (ag_present() < 0) break;

        /* Measure real-time FPS over 500ms windows */
        ++fps_frames;
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned fps_dt = now_ms - fps_ms;
        if (fps_dt >= 500u) {
            st.fps = (int)(((unsigned)fps_frames * 1000u) / fps_dt);
            if (st.fps > 999) st.fps = 999;
            fps_frames = 0;
            fps_ms = now_ms;
        }

        /* Maintain crisp ~60 FPS pacing while yielding cooperatively */
        unsigned elapsed = now_ms - frame_start;
        if (elapsed < 16u) {
            vibe_sleep(16u - elapsed);
        } else {
            vibe_sleep(0u);
        }
    }

    return 0;
}
