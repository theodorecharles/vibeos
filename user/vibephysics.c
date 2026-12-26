/* VibePhysics — Real-Time 4-Mode 2D Physics & Cellular Sandbox Studio for VibeOS
 * Native x86-64 ELF64 freestanding application (640x360, pure integer fixed-point math).
 *
 * 4 Interactive Physics Labs (tabs 1..4):
 *   1. Falling Sand Alchemy  (160x100 cellular automata scaled 3x into 480x300 viewport)
 *      Materials: Sand, Water, Stone, Fire, Plant, Acid, Erase (+ Steam/Ember reactions)
 *   2. Verlet Cloth & Rope   (14x9 spring-constraint Verlet grid, pinned top corners,
 *      live Gravity & Wind sliders, click for Impulse or Tear mode, cloth/rope presets)
 *   3. Elastic Spheres       (16 shaded spheres, exact 2D elastic impulse resolution,
 *      sub-stepped wall & pair collisions, Gravity & Bounciness sliders, click cue launch)
 *   4. N-Body Gravity        (central/binary stars + orbiting planets, symplectic leapfrog
 *      integration, glowing orbital trails, click to spawn tangential orbiting planet)
 *
 * CLI Modes:
 *   --help       Print usage and keyboard controls
 *   --self-test  Step 30 frames of all 4 labs offscreen, save BMP, print OK
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* ---- Studio Frame & Viewport Geometry (640x360) ---- */
#define VP_X         6
#define VP_Y         33
#define VP_W         480
#define VP_H         300

#define SIDE_X       492
#define SIDE_Y       24
#define SIDE_W       148
#define SIDE_H       318

/* ---- Lab Identifiers ---- */
enum VpLab {
    LAB_SAND = 0,
    LAB_CLOTH,
    LAB_SPHERES,
    LAB_NBODY,
    LAB_COUNT
};

/* ---- Lab 1: Falling Sand Alchemy Constants ---- */
#define SAND_W       160
#define SAND_H       100
#define SAND_CELLS   (SAND_W * SAND_H)

enum SandMat {
    MAT_EMPTY = 0,
    MAT_SAND,
    MAT_WATER,
    MAT_STONE,
    MAT_FIRE,
    MAT_PLANT,
    MAT_ACID,
    MAT_STEAM,
    MAT_EMBER
};

enum SandBrush {
    BRUSH_SAND = 0,
    BRUSH_WATER,
    BRUSH_STONE,
    BRUSH_FIRE,
    BRUSH_PLANT,
    BRUSH_ACID,
    BRUSH_ERASE,
    BRUSH_COUNT
};

/* ---- Lab 2: Verlet Cloth Constants ---- */
#define CLOTH_COLS    14
#define CLOTH_ROWS    9
#define CLOTH_NODES   (CLOTH_COLS * CLOTH_ROWS)
#define CLOTH_MAX_SP  256
#define FP_SHIFT      8
#define FP_ONE        (1 << FP_SHIFT)

/* ---- Lab 3: Elastic Spheres Constants ---- */
#define NUM_SPHERES   16
#define SPHERE_SUB    4
#define MAX_SPARKS    16
#define CUE_TAIL_LEN  12

/* ---- Lab 4: N-Body Gravity Constants ---- */
#define MAX_BODIES    24
#define TRAIL_LEN     64
#define NB_SHIFT      12
#define NB_ONE        (1 << NB_SHIFT)
#define NB_SOFT_PX    12
#define NB_SOFT2      (NB_SOFT_PX * NB_SOFT_PX)
#define BG_STAR_CNT   72

/* ---- Struct Definitions ---- */
struct ClothNode {
    int x, y;
    int ox, oy;
    unsigned char pinned;
    unsigned char active;
};

struct ClothSpring {
    unsigned short a;
    unsigned short b;
    int rest;
    unsigned char intact;
};

struct Sphere {
    int x, y;
    int vx, vy;
    int r;
    int mass;
    unsigned color;
    unsigned char is_cue;
    unsigned char flash;
};

struct SparkRing {
    int x, y;
    int life;
    int max_life;
    unsigned color;
};

struct NBody {
    int x, y;
    int vx, vy;
    int ax, ay;
    int mass;
    int radius;
    unsigned color;
    unsigned char active;
    unsigned char is_star;
    unsigned short trail_head;
    unsigned short trail_count;
    short trail_x[TRAIL_LEN];
    short trail_y[TRAIL_LEN];
};

/* ---- Static Simulation Storage ---- */
static unsigned char sand_mat[SAND_CELLS];
static unsigned char sand_life[SAND_CELLS];
static unsigned char sand_stamp[SAND_CELLS];
static unsigned char sand_tick = 1;

static struct ClothNode cloth_nodes[CLOTH_NODES];
static struct ClothSpring cloth_springs[CLOTH_MAX_SP];
static short cloth_hsp[CLOTH_NODES];
static short cloth_vsp[CLOTH_NODES];
static int cloth_spring_count = 0;

static struct Sphere spheres[NUM_SPHERES];
static struct SparkRing sparks[MAX_SPARKS];
static short cue_tail_x[CUE_TAIL_LEN];
static short cue_tail_y[CUE_TAIL_LEN];
static int cue_tail_count = 0;
static int cue_shot_x0 = 0, cue_shot_y0 = 0;
static int cue_shot_x1 = 0, cue_shot_y1 = 0;
static int cue_shot_timer = 0;

static struct NBody bodies[MAX_BODIES];
static int body_next_slot = 7;

/* Background starfield for N-Body */
static short bg_star_x[BG_STAR_CNT];
static short bg_star_y[BG_STAR_CNT];
static unsigned char bg_star_b[BG_STAR_CNT];

/* Studio State */
static struct {
    int lab;
    int paused;
    int fps;
    unsigned frame_count;

    /* Sand Lab */
    int sand_brush;
    int sand_brush_sz;
    int sand_gravity;
    int sand_preset;
    int sand_faucet;
    int sand_particles;

    /* Cloth Lab */
    int cloth_gravity;
    int cloth_wind;
    int cloth_stiff;
    int cloth_tear_mode;
    int cloth_preset;
    int cloth_phase;
    int cloth_intact_cnt;
    int cloth_fx_x, cloth_fx_y, cloth_fx_timer, cloth_fx_tear;

    /* Elastic Spheres Lab */
    int sphere_gravity;
    int sphere_bounce;
    int sphere_cue_spd;
    int sphere_preset;
    unsigned sphere_hits;
    unsigned sphere_ke;

    /* N-Body Lab */
    int nb_gravity;
    int nb_star_mass;
    int nb_trail_len;
    int nb_preset;
    int nb_show_trails;
    int nb_show_vectors;
    int nb_step_tick;
    int nb_active_cnt;
    int nb_fx_x, nb_fx_y, nb_fx_timer;
    unsigned nb_fx_col;

    /* Click reticle & Toast / Capture */
    int click_fx_x, click_fx_y, click_fx_timer;
    int capture_seq;
    int capture_flash;
    char toast[96];
    int toast_timer;
} st;

/* ---- Deterministic Xorshift32 PRNG ---- */
static unsigned rng_state = 0x73b91d45u;

static unsigned vp_rand(void) {
    unsigned x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

/* Exact 64-bit integer floor square root (pure shift-subtract, zero division) */
static unsigned long long vp_isqrt64(unsigned long long n) {
    if (n == 0ull) return 0ull;
    unsigned long long bit = 1ull << 62;
    while (bit > n) bit >>= 2;
    unsigned long long res = 0ull;
    while (bit != 0ull) {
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

/* ---- Label & Palette Tables ---- */
static const char *const lab_tabs[LAB_COUNT] = {
    "1:Sand", "2:Cloth", "3:Spheres", "4:Gravity"
};

static const char *const lab_titles[LAB_COUNT] = {
    "SAND ALCHEMY", "VERLET CLOTH", "ELASTIC SPHERES", "N-BODY GRAVITY"
};

static const unsigned lab_accents[LAB_COUNT] = {
    0xf59e0bu, 0x38bdf8u, 0x22c55eu, 0xa855f7u
};

static const char *const brush_names[BRUSH_COUNT] = {
    "Sand", "Water", "Stone", "Fire", "Plant", "Acid", "Erase"
};

static const unsigned brush_colors[BRUSH_COUNT] = {
    0xfacc15u, 0x38bdf8u, 0x94a3b8u, 0xf97316u, 0x22c55eu, 0xa3e635u, 0x475569u
};

static const unsigned char brush_to_mat[BRUSH_COUNT] = {
    MAT_SAND, MAT_WATER, MAT_STONE, MAT_FIRE, MAT_PLANT, MAT_ACID, MAT_EMPTY
};

static const char *const sand_preset_names[4] = {
    "Basin", "Glass", "Caves", "Forest"
};

static const unsigned sphere_palette[NUM_SPHERES] = {
    0xf8fafcu, /* 0: Ivory Cue Sphere */
    0xfacc15u, /* 1: Gold */
    0x38bdf8u, /* 2: Sky */
    0xef4444u, /* 3: Crimson */
    0xa855f7u, /* 4: Violet */
    0xf97316u, /* 5: Orange */
    0x22c55eu, /* 6: Emerald */
    0xec4899u, /* 7: Rose */
    0x14b8a6u, /* 8: Teal */
    0x6366f1u, /* 9: Indigo */
    0xeab308u, /* 10: Amber */
    0x06b6d4u, /* 11: Cyan */
    0x84cc16u, /* 12: Lime */
    0xf43f5eu, /* 13: Coral */
    0x8b5cf6u, /* 14: Purple */
    0x60a5fau  /* 15: Azure */
};

static const unsigned planet_palette[12] = {
    0x38bdf8u, 0x22c55eu, 0xf43f5eu, 0xa855f7u,
    0xf59e0bu, 0x14b8a6u, 0xec4899u, 0x84cc16u,
    0x60a5fau, 0xfb923cu, 0xc084fcu, 0x2dd4bfu
};

/* ---- Toast Helper ---- */
static void vp_set_toast(const char *msg, int frames) {
    ag_scpy(st.toast, msg, (int)sizeof(st.toast));
    st.toast_timer = frames;
}

/* ---- Viewport-Clipped Drawing Primitives (0..VP_W-1, 0..VP_H-1) ---- */
static inline void vp_px(int x, int y, unsigned rgb) {
    if ((unsigned)x < (unsigned)VP_W && (unsigned)y < (unsigned)VP_H) {
        ag_fb[(VP_Y + y) * AG_W + (VP_X + x)] = rgb & 0xffffffu;
    }
}

static inline void vp_px_a(int x, int y, unsigned rgb, int a) {
    if ((unsigned)x < (unsigned)VP_W && (unsigned)y < (unsigned)VP_H) {
        unsigned *p = &ag_fb[(VP_Y + y) * AG_W + (VP_X + x)];
        *p = ag_blend(*p, rgb, a);
    }
}

static void vp_clear(unsigned rgb) {
    rgb &= 0xffffffu;
    for (int y = 0; y < VP_H; ++y) {
        unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = 0; x < VP_W; ++x) row[x] = rgb;
    }
}

static void vp_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    if ((x0 < -32 && x1 < -32) || (x0 > VP_W + 32 && x1 > VP_W + 32) ||
        (y0 < -32 && y1 < -32) || (y0 > VP_H + 32 && y1 > VP_H + 32)) {
        return;
    }
    if (ag_abs(x1 - x0) > 640 || ag_abs(y1 - y0) > 640) return;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vp_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    if ((x0 < -32 && x1 < -32) || (x0 > VP_W + 32 && x1 > VP_W + 32) ||
        (y0 < -32 && y1 < -32) || (y0 > VP_H + 32 && y1 > VP_H + 32)) {
        return;
    }
    if (ag_abs(x1 - x0) > 640 || ag_abs(y1 - y0) > 640) return;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vp_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_fill_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { vp_px(cx, cy, rgb); return; }
    rgb &= 0xffffffu;
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)VP_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, VP_W - 1);
        unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = x0; x <= x1; ++x) row[x] = rgb;
    }
}

static void vp_fill_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (a <= 0) return;
    if (a >= 255) { vp_fill_circle(cx, cy, r, rgb); return; }
    if (r <= 0) { vp_px_a(cx, cy, rgb, a); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)VP_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, VP_W - 1);
        unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
    }
}

static void vp_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { vp_px(cx, cy, rgb); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        vp_px(cx + x, cy + y, rgb); vp_px(cx + y, cy + x, rgb);
        vp_px(cx - y, cy + x, rgb); vp_px(cx - x, cy + y, rgb);
        vp_px(cx - x, cy - y, rgb); vp_px(cx - y, cy - x, rgb);
        vp_px(cx + y, cy - x, rgb); vp_px(cx + x, cy - y, rgb);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void vp_tri_a(int x0, int y0, int x1, int y1, int x2, int y2,
                     unsigned rgb, int a) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    int y_start = ag_max(y0, 0);
    int y_end = ag_min(y2, VP_H - 1);
    for (int y = y_start; y <= y_end; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, 0);
        int xb = ag_min(bx, VP_W - 1);
        unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = xa; x <= xb; ++x) row[x] = ag_blend(row[x], rgb, a);
    }
}

/* =========================================================================
 * LAB 1: FALLING SAND ALCHEMY (160x100 -> 3x scaled 480x300)
 * ========================================================================= */

static inline int sand_in(int x, int y) {
    return (unsigned)x < (unsigned)SAND_W && (unsigned)y < (unsigned)SAND_H;
}

static unsigned char sand_init_life(unsigned char mat) {
    unsigned r = vp_rand();
    switch (mat) {
    case MAT_SAND:  return (unsigned char)(r & 31u);
    case MAT_WATER: return (unsigned char)(r & 31u);
    case MAT_STONE: return (unsigned char)(r & 31u);
    case MAT_FIRE:  return (unsigned char)(28u + (r % 38u));
    case MAT_PLANT: return (unsigned char)(r & 31u);
    case MAT_ACID:  return (unsigned char)(r & 31u);
    case MAT_STEAM: return (unsigned char)(45u + (r % 55u));
    case MAT_EMBER: return (unsigned char)(32u + (r % 36u));
    default:        return 0;
    }
}

static void sand_set(int x, int y, unsigned char mat) {
    if (!sand_in(x, y)) return;
    int idx = y * SAND_W + x;
    sand_mat[idx] = mat;
    sand_life[idx] = sand_init_life(mat);
}

static void sand_clear_grid(void) {
    vu_memset(sand_mat, 0, sizeof(sand_mat));
    vu_memset(sand_life, 0, sizeof(sand_life));
    vu_memset(sand_stamp, 0, sizeof(sand_stamp));
    sand_tick = 1;
    st.sand_particles = 0;
}

static void sand_fill_rect(int x0, int y0, int w, int h, unsigned char mat) {
    for (int y = y0; y < y0 + h; ++y) {
        for (int x = x0; x < x0 + w; ++x) {
            sand_set(x, y, mat);
        }
    }
}

static void sand_draw_line_mat(int x0, int y0, int x1, int y1, int thick, unsigned char mat) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        for (int oy = -thick; oy <= thick; ++oy) {
            for (int ox = -thick; ox <= thick; ++ox) {
                if (ox * ox + oy * oy <= thick * thick) sand_set(x0 + ox, y0 + oy, mat);
            }
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void sand_paint_brush(int gx, int gy, int brush, int radius) {
    unsigned char mat = brush_to_mat[ag_clamp(brush, 0, BRUSH_COUNT - 1)];
    int r = ag_clamp(radius, 1, 14);
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        for (int dx = -r; dx <= r; ++dx) {
            if (dx * dx + dy * dy > r2) continue;
            int x = gx + dx;
            int y = gy + dy;
            if (!sand_in(x, y)) continue;
            if (mat == MAT_EMPTY) {
                sand_set(x, y, MAT_EMPTY);
            } else if (mat == MAT_STONE || mat == MAT_PLANT) {
                sand_set(x, y, mat);
            } else {
                /* Slightly granular organic pour for liquids/powders/fire */
                if (r <= 2 || (vp_rand() % 100u) < 78u) {
                    int idx = y * SAND_W + x;
                    unsigned char cur = sand_mat[idx];
                    if (cur == MAT_EMPTY || cur == MAT_STEAM) {
                        sand_set(x, y, mat);
                    } else if (mat == MAT_FIRE && cur == MAT_PLANT) {
                        sand_set(x, y, MAT_EMBER);
                    } else if (mat == MAT_FIRE && cur == MAT_WATER) {
                        sand_set(x, y, MAT_STEAM);
                    } else if (mat == MAT_WATER && (cur == MAT_FIRE || cur == MAT_EMBER)) {
                        sand_set(x, y, MAT_STEAM);
                    }
                }
            }
        }
    }
}

static void sand_load_preset(int preset) {
    sand_clear_grid();
    st.sand_preset = preset % 4;

    if (st.sand_preset == 0) {
        /* Preset 0: Alchemy Basin — showcases Sand, Water, Stone, Fire, Plant, Acid */
        /* Left stone funnel holding golden sand */
        sand_draw_line_mat(14, 18, 34, 38, 1, MAT_STONE);
        sand_draw_line_mat(62, 18, 42, 38, 1, MAT_STONE);
        for (int y = 6; y < 34; ++y) {
            for (int x = 18; x < 58; ++x) {
                int idx = y * SAND_W + x;
                if (sand_mat[idx] == MAT_EMPTY && x > 14 + (y - 16) && x < 62 - (y - 16)) {
                    if ((vp_rand() & 3u) != 0u) sand_set(x, y, MAT_SAND);
                }
            }
        }
        /* Mid stone terrace with lush plant garden */
        sand_draw_line_mat(18, 70, 68, 74, 1, MAT_STONE);
        sand_fill_rect(72, 62, 38, 3, MAT_STONE);
        for (int s = 0; s < 5; ++s) {
            int bx = 77 + s * 7;
            sand_draw_line_mat(bx, 61, bx + (s & 1 ? 3 : -3), 42 - (s % 3) * 4, 1, MAT_PLANT);
            sand_paint_brush(bx + (s & 1 ? 3 : -3), 40 - (s % 3) * 4, BRUSH_PLANT, 4);
        }
        /* Water basin on bottom-center/right */
        sand_draw_line_mat(64, 82, 64, 98, 1, MAT_STONE);
        sand_draw_line_mat(124, 78, 124, 98, 1, MAT_STONE);
        sand_fill_rect(66, 84, 57, 14, MAT_WATER);
        /* Fire brazier beside water & plant edge */
        sand_fill_rect(108, 56, 16, 6, MAT_FIRE);
        sand_fill_rect(104, 62, 22, 3, MAT_STONE);
        /* Acid drip chamber on upper right dissolving a stone bridge */
        sand_draw_line_mat(126, 26, 152, 26, 1, MAT_STONE);
        sand_fill_rect(130, 14, 18, 10, MAT_ACID);
        sand_fill_rect(132, 48, 22, 4, MAT_STONE);
        sand_fill_rect(134, 42, 18, 6, MAT_SAND);
    } else if (st.sand_preset == 1) {
        /* Preset 1: Hourglass — classic stone hourglass + water moat */
        sand_draw_line_mat(40, 8, 76, 46, 2, MAT_STONE);
        sand_draw_line_mat(120, 8, 84, 46, 2, MAT_STONE);
        sand_draw_line_mat(76, 52, 38, 90, 2, MAT_STONE);
        sand_draw_line_mat(84, 52, 122, 90, 2, MAT_STONE);
        sand_fill_rect(38, 91, 84, 3, MAT_STONE);
        for (int y = 10; y < 44; ++y) {
            int pad = (y - 8);
            for (int x = 44 + pad; x < 116 - pad; ++x) {
                sand_set(x, y, MAT_SAND);
            }
        }
        /* Side water cascades */
        sand_fill_rect(8, 12, 20, 22, MAT_WATER);
        sand_fill_rect(132, 12, 20, 22, MAT_WATER);
        sand_draw_line_mat(6, 54, 30, 62, 1, MAT_STONE);
        sand_draw_line_mat(154, 54, 130, 62, 1, MAT_STONE);
    } else if (st.sand_preset == 2) {
        /* Preset 2: Acid Caves — stone strata corroded by glowing acid pools */
        sand_fill_rect(8, 30, 144, 5, MAT_STONE);
        sand_fill_rect(16, 54, 128, 5, MAT_STONE);
        sand_fill_rect(10, 78, 140, 5, MAT_STONE);
        sand_fill_rect(24, 14, 28, 14, MAT_ACID);
        sand_fill_rect(68, 12, 24, 16, MAT_ACID);
        sand_fill_rect(110, 16, 26, 12, MAT_ACID);
        sand_fill_rect(24, 44, 40, 10, MAT_SAND);
        sand_fill_rect(96, 44, 40, 10, MAT_WATER);
        sand_fill_rect(44, 68, 72, 10, MAT_SAND);
    } else {
        /* Preset 3: Forest Fire — dense plant grove, rain pond, and embers */
        sand_fill_rect(0, 94, SAND_W, 6, MAT_STONE);
        for (int x = 14; x < 146; x += 10) {
            int h = 34 + (int)(vp_rand() % 30u);
            sand_draw_line_mat(x, 93, x + (int)(vp_rand() % 7u) - 3, 93 - h, 1, MAT_PLANT);
            sand_paint_brush(x, 93 - h, BRUSH_PLANT, 6);
        }
        /* Rain cloud water reservoir on right */
        sand_fill_rect(108, 6, 42, 14, MAT_WATER);
        /* Ignite left edge */
        sand_paint_brush(16, 78, BRUSH_FIRE, 6);
        sand_paint_brush(24, 68, BRUSH_FIRE, 5);
    }
}

static inline void sand_swap(int idx_a, int idx_b) {
    unsigned char tm = sand_mat[idx_a];
    unsigned char tl = sand_life[idx_a];
    sand_mat[idx_a] = sand_mat[idx_b];
    sand_life[idx_a] = sand_life[idx_b];
    sand_mat[idx_b] = tm;
    sand_life[idx_b] = tl;
    sand_stamp[idx_a] = sand_tick;
    sand_stamp[idx_b] = sand_tick;
}

static void sand_step_once(void) {
    ++sand_tick;
    if (sand_tick == 0) {
        vu_memset(sand_stamp, 0, sizeof(sand_stamp));
        sand_tick = 1;
    }

    /* Optional continuous faucet from top center */
    if (st.sand_faucet && st.sand_brush != BRUSH_ERASE) {
        sand_paint_brush(SAND_W / 2, 4, st.sand_brush, ag_min(st.sand_brush_sz, 5));
    }

    int grav = st.sand_gravity;
    int frame_flip = (int)(st.frame_count & 1u);

    /* Pass 1: Bottom-to-top for falling powders, liquids, and burning embers */
    for (int y = SAND_H - 1; y >= 0; --y) {
        int dir = ((y + frame_flip) & 1) ? 1 : -1;
        int x = (dir > 0) ? 0 : (SAND_W - 1);
        for (int xi = 0; xi < SAND_W; ++xi, x += dir) {
            int idx = y * SAND_W + x;
            unsigned char m = sand_mat[idx];
            if (m == MAT_EMPTY || m == MAT_STONE || m == MAT_PLANT ||
                m == MAT_FIRE || m == MAT_STEAM) {
                continue;
            }
            if (sand_stamp[idx] == sand_tick) continue;

            if (m == MAT_EMBER) {
                if (sand_life[idx] <= 1) {
                    sand_mat[idx] = MAT_EMPTY;
                    sand_life[idx] = 0;
                    continue;
                }
                sand_life[idx] -= 1;
                /* Emit flame upward */
                if (y > 0 && sand_mat[idx - SAND_W] == MAT_EMPTY && (vp_rand() % 100u) < 48u) {
                    sand_set(x, y - 1, MAT_FIRE);
                    sand_stamp[idx - SAND_W] = sand_tick;
                }
                /* Interact with 4-neighbors */
                static const int nx4[4] = {0, 0, -1, 1};
                static const int ny4[4] = {-1, 1, 0, 0};
                int quenched = 0;
                for (int d = 0; d < 4; ++d) {
                    int tx = x + nx4[d], ty = y + ny4[d];
                    if (!sand_in(tx, ty)) continue;
                    int tidx = ty * SAND_W + tx;
                    if (sand_mat[tidx] == MAT_WATER) {
                        sand_set(x, y, MAT_STEAM);
                        sand_stamp[idx] = sand_tick;
                        quenched = 1;
                        break;
                    } else if (sand_mat[tidx] == MAT_PLANT && (vp_rand() % 100u) < 18u) {
                        sand_set(tx, ty, MAT_EMBER);
                        sand_stamp[tidx] = sand_tick;
                    }
                }
                if (quenched) continue;
                sand_stamp[idx] = sand_tick;
                continue;
            }

            /* Gravity throttle for falling materials */
            if (grav == 0) continue;
            if (grav < 50 && (int)(vp_rand() % 50u) >= grav) continue;

            if (m == MAT_SAND) {
                if (y + 1 < SAND_H) {
                    int below = idx + SAND_W;
                    unsigned char bm = sand_mat[below];
                    if (bm == MAT_EMPTY || bm == MAT_STEAM ||
                        (bm == MAT_WATER && (vp_rand() & 3u) != 0u)) {
                        sand_swap(idx, below);
                        continue;
                    }
                    int sdir = (vp_rand() & 1u) ? 1 : -1;
                    for (int t = 0; t < 2; ++t) {
                        int sx = x + (t == 0 ? sdir : -sdir);
                        if ((unsigned)sx < (unsigned)SAND_W) {
                            int diag = below + (sx - x);
                            unsigned char dm = sand_mat[diag];
                            if (dm == MAT_EMPTY || dm == MAT_STEAM ||
                                (dm == MAT_WATER && (vp_rand() & 3u) == 0u)) {
                                sand_swap(idx, diag);
                                break;
                            }
                        }
                    }
                }
            } else if (m == MAT_WATER) {
                /* Alchemy reactions with neighbors: extinguish fire -> steam, nourish plant */
                static const int nx4[4] = {0, 0, -1, 1};
                static const int ny4[4] = {-1, 1, 0, 0};
                int reacted = 0;
                for (int d = 0; d < 4; ++d) {
                    int tx = x + nx4[d], ty = y + ny4[d];
                    if (!sand_in(tx, ty)) continue;
                    int tidx = ty * SAND_W + tx;
                    unsigned char tm = sand_mat[tidx];
                    if (tm == MAT_FIRE || tm == MAT_EMBER) {
                        sand_set(tx, ty, MAT_STEAM);
                        sand_stamp[tidx] = sand_tick;
                        if ((vp_rand() % 100u) < 42u) {
                            sand_set(x, y, MAT_STEAM);
                            sand_stamp[idx] = sand_tick;
                            reacted = 1;
                            break;
                        }
                    } else if (tm == MAT_PLANT && (vp_rand() % 100u) < 2u) {
                        /* Sprout new leaf cell near plant */
                        int gx = tx + (int)(vp_rand() % 3u) - 1;
                        int gy = ty - (int)(vp_rand() & 1u);
                        if (sand_in(gx, gy) && sand_mat[gy * SAND_W + gx] == MAT_EMPTY) {
                            sand_set(gx, gy, MAT_PLANT);
                            sand_mat[idx] = MAT_EMPTY;
                            sand_life[idx] = 0;
                            reacted = 1;
                            break;
                        }
                    }
                }
                if (reacted) continue;

                /* Fall down */
                if (y + 1 < SAND_H) {
                    int below = idx + SAND_W;
                    if (sand_mat[below] == MAT_EMPTY || sand_mat[below] == MAT_STEAM) {
                        sand_swap(idx, below);
                        continue;
                    }
                    int sdir = (vp_rand() & 1u) ? 1 : -1;
                    int moved = 0;
                    for (int t = 0; t < 2; ++t) {
                        int sx = x + (t == 0 ? sdir : -sdir);
                        if ((unsigned)sx < (unsigned)SAND_W) {
                            int diag = below + (sx - x);
                            if (sand_mat[diag] == MAT_EMPTY || sand_mat[diag] == MAT_STEAM) {
                                sand_swap(idx, diag);
                                moved = 1;
                                break;
                            }
                        }
                    }
                    if (moved) continue;
                }
                /* Lateral dispersion (up to 3 cells) */
                int sdir = (vp_rand() & 1u) ? 1 : -1;
                for (int t = 0; t < 2; ++t) {
                    int step = (t == 0) ? sdir : -sdir;
                    int best = -1;
                    for (int dist = 1; dist <= 3; ++dist) {
                        int sx = x + step * dist;
                        if ((unsigned)sx >= (unsigned)SAND_W) break;
                        int sidx = y * SAND_W + sx;
                        if (sand_mat[sidx] == MAT_EMPTY) best = sidx;
                        else break;
                    }
                    if (best >= 0) {
                        sand_swap(idx, best);
                        break;
                    }
                }
            } else if (m == MAT_ACID) {
                /* Acid dissolves Stone, Sand, Plant (downward priority) */
                static const int ax4[4] = {0, -1, 1, 0};
                static const int ay4[4] = {1, 0, 0, -1};
                int dissolved = 0;
                for (int d = 0; d < 4; ++d) {
                    int tx = x + ax4[d], ty = y + ay4[d];
                    if (!sand_in(tx, ty)) continue;
                    int tidx = ty * SAND_W + tx;
                    unsigned char tm = sand_mat[tidx];
                    unsigned chance = 0;
                    if (tm == MAT_STONE) chance = 14u;
                    else if (tm == MAT_SAND) chance = 34u;
                    else if (tm == MAT_PLANT) chance = 44u;
                    if (chance > 0u && (vp_rand() % 100u) < chance) {
                        if ((vp_rand() & 3u) == 0u) {
                            sand_set(tx, ty, MAT_STEAM);
                            sand_stamp[tidx] = sand_tick;
                        } else {
                            sand_mat[tidx] = MAT_EMPTY;
                            sand_life[tidx] = 0;
                        }
                        if ((vp_rand() % 100u) < 62u) {
                            sand_mat[idx] = MAT_EMPTY;
                            sand_life[idx] = 0;
                        }
                        dissolved = 1;
                        break;
                    }
                }
                if (dissolved) continue;

                /* Liquid movement */
                if (y + 1 < SAND_H) {
                    int below = idx + SAND_W;
                    if (sand_mat[below] == MAT_EMPTY || sand_mat[below] == MAT_STEAM) {
                        sand_swap(idx, below);
                        continue;
                    }
                    int sdir = (vp_rand() & 1u) ? 1 : -1;
                    int moved = 0;
                    for (int t = 0; t < 2; ++t) {
                        int sx = x + (t == 0 ? sdir : -sdir);
                        if ((unsigned)sx < (unsigned)SAND_W) {
                            int diag = below + (sx - x);
                            if (sand_mat[diag] == MAT_EMPTY || sand_mat[diag] == MAT_STEAM) {
                                sand_swap(idx, diag);
                                moved = 1;
                                break;
                            }
                        }
                    }
                    if (moved) continue;
                }
                int sdir = (vp_rand() & 1u) ? 1 : -1;
                for (int t = 0; t < 2; ++t) {
                    int step = (t == 0) ? sdir : -sdir;
                    int best = -1;
                    for (int dist = 1; dist <= 2; ++dist) {
                        int sx = x + step * dist;
                        if ((unsigned)sx >= (unsigned)SAND_W) break;
                        int sidx = y * SAND_W + sx;
                        if (sand_mat[sidx] == MAT_EMPTY) best = sidx;
                        else break;
                    }
                    if (best >= 0) {
                        sand_swap(idx, best);
                        break;
                    }
                }
            }
        }
    }

    /* Pass 2: Top-to-bottom for rising gases (Fire & Steam) */
    for (int y = 0; y < SAND_H; ++y) {
        int dir = ((y + frame_flip) & 1) ? 1 : -1;
        int x = (dir > 0) ? 0 : (SAND_W - 1);
        for (int xi = 0; xi < SAND_W; ++xi, x += dir) {
            int idx = y * SAND_W + x;
            unsigned char m = sand_mat[idx];
            if (m != MAT_FIRE && m != MAT_STEAM) continue;
            if (sand_stamp[idx] == sand_tick) continue;

            if (m == MAT_FIRE) {
                unsigned decay = 1u + (vp_rand() & 1u);
                if (sand_life[idx] <= decay) {
                    if ((vp_rand() & 7u) == 0u) {
                        sand_set(x, y, MAT_STEAM);
                        sand_life[idx] = 22;
                    } else {
                        sand_mat[idx] = MAT_EMPTY;
                        sand_life[idx] = 0;
                    }
                    continue;
                }
                sand_life[idx] = (unsigned char)(sand_life[idx] - decay);

                /* Check neighbors for Water (quench -> steam) or Plant (ignite -> ember) */
                static const int fnx[4] = {0, 0, -1, 1};
                static const int fny[4] = {-1, 1, 0, 0};
                int quenched = 0;
                for (int d = 0; d < 4; ++d) {
                    int tx = x + fnx[d], ty = y + fny[d];
                    if (!sand_in(tx, ty)) continue;
                    int tidx = ty * SAND_W + tx;
                    unsigned char tm = sand_mat[tidx];
                    if (tm == MAT_WATER) {
                        sand_set(x, y, MAT_STEAM);
                        sand_stamp[idx] = sand_tick;
                        quenched = 1;
                        break;
                    } else if (tm == MAT_PLANT && (vp_rand() % 100u) < 35u) {
                        sand_set(tx, ty, MAT_EMBER);
                        sand_stamp[tidx] = sand_tick;
                    }
                }
                if (quenched) continue;

                /* Rise with flickering jitter */
                if (y > 0) {
                    int jitter = (int)(vp_rand() % 3u) - 1;
                    int tx = ag_clamp(x + jitter, 0, SAND_W - 1);
                    int up = (y - 1) * SAND_W + tx;
                    if (sand_mat[up] == MAT_EMPTY) {
                        sand_swap(idx, up);
                    } else if (sand_mat[(y - 1) * SAND_W + x] == MAT_EMPTY) {
                        sand_swap(idx, (y - 1) * SAND_W + x);
                    }
                }
            } else {
                /* MAT_STEAM */
                if (sand_life[idx] <= 1) {
                    if (y < 6 && (vp_rand() % 100u) < 18u) {
                        sand_set(x, y, MAT_WATER);
                    } else {
                        sand_mat[idx] = MAT_EMPTY;
                        sand_life[idx] = 0;
                    }
                    continue;
                }
                sand_life[idx] -= 1;
                if (y > 0) {
                    int jitter = (int)(vp_rand() % 3u) - 1;
                    int tx = ag_clamp(x + jitter, 0, SAND_W - 1);
                    int up = (y - 1) * SAND_W + tx;
                    if (sand_mat[up] == MAT_EMPTY || sand_mat[up] == MAT_WATER) {
                        sand_swap(idx, up);
                        continue;
                    }
                }
                int sx = x + ((vp_rand() & 1u) ? 1 : -1);
                if ((unsigned)sx < (unsigned)SAND_W) {
                    int side = y * SAND_W + sx;
                    if (sand_mat[side] == MAT_EMPTY) sand_swap(idx, side);
                }
            }
        }
    }
}

static void sand_step(void) {
    sand_step_once();
    if (st.sand_gravity > 75 && (st.frame_count & 1u) == 0u) {
        sand_step_once();
    }
}

static void sand_render(void) {
    int count = 0;
    unsigned fc = st.frame_count;
    for (int gy = 0; gy < SAND_H; ++gy) {
        int py0 = VP_Y + gy * 3;
        unsigned *r0 = ag_fb + py0 * AG_W + VP_X;
        unsigned *r1 = r0 + AG_W;
        unsigned *r2 = r1 + AG_W;
        int grid_y = ((gy & 15) == 0);
        for (int gx = 0; gx < SAND_W; ++gx) {
            int idx = gy * SAND_W + gx;
            unsigned char m = sand_mat[idx];
            unsigned char lv = sand_life[idx];
            unsigned col;

            if (m == MAT_EMPTY) {
                col = (grid_y || (gx & 15) == 0) ? 0x111827u : 0x0b0f19u;
            } else {
                ++count;
                switch (m) {
                case MAT_SAND: {
                    int sh = (int)(lv & 31u);
                    col = ag_rgb(218 + (sh >> 1), 168 + sh, 40 + (sh >> 1));
                    break;
                }
                case MAT_WATER: {
                    int wave = (int)(((fc >> 2) + (unsigned)gx + (unsigned)(lv & 7u)) & 7u);
                    col = ag_rgb(16 + wave * 3, 132 + wave * 6, 212 + (wave * 4));
                    break;
                }
                case MAT_STONE: {
                    int grain = (int)((lv & 15u) + (((gx ^ gy) & 3) * 3));
                    col = ag_rgb(86 + grain, 98 + grain, 118 + grain);
                    break;
                }
                case MAT_FIRE: {
                    if (lv > 44) col = ag_rgb(255, 245, 160);
                    else if (lv > 26) col = ag_rgb(255, 165 + (lv - 26) * 4, 30);
                    else col = ag_rgb(200 + lv * 2, 40 + lv * 4, 14);
                    break;
                }
                case MAT_PLANT: {
                    int sh = (int)(lv & 31u);
                    col = ag_rgb(24 + (sh >> 1), 138 + sh * 2, 52 + (sh >> 1));
                    break;
                }
                case MAT_ACID: {
                    int bub = (int)(((fc >> 1) + (unsigned)lv) & 7u);
                    col = ag_rgb(125 + bub * 10, 224 + bub * 4, 24 + bub * 8);
                    break;
                }
                case MAT_STEAM: {
                    int a = ag_clamp((int)lv * 2 + 40, 45, 195);
                    col = ag_blend(0x0b0f19u, 0xcbd5e1u, a);
                    break;
                }
                case MAT_EMBER: {
                    int glow = (int)((fc + (unsigned)lv) & 7u);
                    col = ag_rgb(235 + glow * 2, 85 + glow * 10, 22);
                    break;
                }
                default:
                    col = 0x0b0f19u;
                    break;
                }
            }

            int px = gx * 3;
            r0[px] = col; r0[px + 1] = col; r0[px + 2] = col;
            r1[px] = col; r1[px + 1] = col; r1[px + 2] = col;
            r2[px] = col; r2[px + 1] = col; r2[px + 2] = col;
        }
    }
    st.sand_particles = count;

    /* Faucet nozzle visual when enabled */
    if (st.sand_faucet) {
        int fx = VP_W / 2;
        vp_fill_circle(fx, 4, 5, brush_colors[st.sand_brush]);
        vp_circle(fx, 4, 6, 0xe8eef8u);
    }

    /* Click brush feedback reticle */
    if (st.click_fx_timer > 0) {
        int rr = ag_clamp(st.sand_brush_sz * 3, 3, 42);
        vp_circle(st.click_fx_x, st.click_fx_y, rr, brush_colors[st.sand_brush]);
        --st.click_fx_timer;
    }
}

/* =========================================================================
 * LAB 2: VERLET CLOTH & ROPE (14x9 Grid, Pinned Top Corners)
 * ========================================================================= */

static int cloth_add_spring(int a, int b, int slack_pct) {
    if (cloth_spring_count >= CLOTH_MAX_SP) return -1;
    int dx = cloth_nodes[b].x - cloth_nodes[a].x;
    int dy = cloth_nodes[b].y - cloth_nodes[a].y;
    unsigned long long d2 = (unsigned long long)((long long)dx * dx + (long long)dy * dy);
    int rest = (int)vp_isqrt64(d2);
    if (slack_pct > 0) rest += (rest * slack_pct) / 100;
    if (rest < FP_ONE) rest = FP_ONE;
    int idx = cloth_spring_count++;
    struct ClothSpring *sp = &cloth_springs[idx];
    sp->a = (unsigned short)a;
    sp->b = (unsigned short)b;
    sp->rest = rest;
    sp->intact = 1;
    return idx;
}

static void cloth_init(int preset) {
    st.cloth_preset = preset % 4;
    cloth_spring_count = 0;
    vu_memset(cloth_nodes, 0, sizeof(cloth_nodes));
    vu_memset(cloth_springs, 0, sizeof(cloth_springs));
    for (int i = 0; i < CLOTH_NODES; ++i) {
        cloth_hsp[i] = -1;
        cloth_vsp[i] = -1;
    }
    st.cloth_fx_timer = 0;

    int spacing = 22;
    int start_x = (VP_W - (CLOTH_COLS - 1) * spacing) / 2;
    int start_y = 26;

    if (st.cloth_preset == 3) {
        /* Preset 3: Twin Rope Bridge + Swinging Ropes */
        for (int c = 0; c < CLOTH_COLS; ++c) {
            int idx = c;
            int px = (start_x + c * spacing) * FP_ONE;
            int py = 96 * FP_ONE;
            cloth_nodes[idx].x = px;
            cloth_nodes[idx].y = py;
            cloth_nodes[idx].ox = px;
            cloth_nodes[idx].oy = py;
            cloth_nodes[idx].active = 1;
            cloth_nodes[idx].pinned = (c == 0 || c == CLOTH_COLS - 1) ? 1 : 0;
        }
        for (int c = 0; c < CLOTH_COLS - 1; ++c) {
            cloth_hsp[c] = (short)cloth_add_spring(c, c + 1, 6);
        }

        /* Hanging pendulum ropes from bridge */
        static const int rope_cols[3] = {3, 6, 10};
        for (int k = 0; k < 3; ++k) {
            int col = rope_cols[k];
            for (int r = 1; r < CLOTH_ROWS; ++r) {
                int idx = r * CLOTH_COLS + col;
                int px = (start_x + col * spacing + r * 6) * FP_ONE;
                int py = (96 + r * 20) * FP_ONE;
                cloth_nodes[idx].x = px;
                cloth_nodes[idx].y = py;
                cloth_nodes[idx].ox = px - 2 * FP_ONE;
                cloth_nodes[idx].oy = py;
                cloth_nodes[idx].active = 1;
                cloth_nodes[idx].pinned = 0;
                int prev = (r - 1) * CLOTH_COLS + col;
                cloth_vsp[prev] = (short)cloth_add_spring(prev, idx, 0);
            }
        }
        st.cloth_intact_cnt = cloth_spring_count;
        return;
    }

    /* Full 14x9 Verlet Cloth Grid */
    for (int r = 0; r < CLOTH_ROWS; ++r) {
        for (int c = 0; c < CLOTH_COLS; ++c) {
            int idx = r * CLOTH_COLS + c;
            int px, py;
            if (st.cloth_preset == 2) {
                /* Flag pinned on left edge */
                px = (72 + c * 24) * FP_ONE;
                py = (44 + r * 22) * FP_ONE;
            } else {
                px = (start_x + c * spacing) * FP_ONE;
                py = (start_y + r * 22) * FP_ONE;
            }
            cloth_nodes[idx].x = px;
            cloth_nodes[idx].y = py;
            cloth_nodes[idx].ox = px;
            cloth_nodes[idx].oy = py;
            cloth_nodes[idx].active = 1;
            cloth_nodes[idx].pinned = 0;

            if (st.cloth_preset == 0) {
                /* Default: Pinned top corners */
                if (r == 0 && (c == 0 || c == CLOTH_COLS - 1)) {
                    cloth_nodes[idx].pinned = 1;
                }
            } else if (st.cloth_preset == 1) {
                /* Curtain: 5 top hooks */
                if (r == 0 && (c == 0 || c == 3 || c == 6 || c == 10 || c == CLOTH_COLS - 1)) {
                    cloth_nodes[idx].pinned = 1;
                }
            } else {
                /* Flag: left mast edge */
                if (c == 0 && (r == 0 || r == 4 || r == CLOTH_ROWS - 1)) {
                    cloth_nodes[idx].pinned = 1;
                }
            }
        }
    }

    int h_slack = (st.cloth_preset == 2) ? 0 : 8;
    for (int r = 0; r < CLOTH_ROWS; ++r) {
        for (int c = 0; c < CLOTH_COLS; ++c) {
            int idx = r * CLOTH_COLS + c;
            if (c + 1 < CLOTH_COLS) {
                cloth_hsp[idx] = (short)cloth_add_spring(idx, idx + 1, h_slack);
            }
            if (r + 1 < CLOTH_ROWS) {
                cloth_vsp[idx] = (short)cloth_add_spring(idx, idx + CLOTH_COLS, 0);
            }
        }
    }
    st.cloth_intact_cnt = cloth_spring_count;
}

static void cloth_apply_gust(void) {
    int dir = st.cloth_wind >= 0 ? 1 : -1;
    for (int i = 0; i < CLOTH_NODES; ++i) {
        if (!cloth_nodes[i].active || cloth_nodes[i].pinned) continue;
        int r = i / CLOTH_COLS;
        int c = i % CLOTH_COLS;
        int push = dir * (650 + (r * 75) + (ag_sin256(c * 28) >> 1));
        cloth_nodes[i].ox -= push;
        cloth_nodes[i].oy += 140;
    }
}

static void cloth_unpin_all(void) {
    for (int i = 0; i < CLOTH_NODES; ++i) cloth_nodes[i].pinned = 0;
}

static void cloth_click(int vx, int vy) {
    int fx = vx * FP_ONE;
    int fy = vy * FP_ONE;
    st.cloth_fx_x = vx;
    st.cloth_fx_y = vy;
    st.cloth_fx_timer = 18;
    st.cloth_fx_tear = st.cloth_tear_mode;

    if (st.cloth_tear_mode) {
        int cut = 0;
        int rad = 22 * FP_ONE;
        long long rad2 = (long long)rad * rad;
        for (int i = 0; i < cloth_spring_count; ++i) {
            if (!cloth_springs[i].intact) continue;
            struct ClothNode *a = &cloth_nodes[cloth_springs[i].a];
            struct ClothNode *b = &cloth_nodes[cloth_springs[i].b];
            int mx = (a->x + b->x) >> 1;
            int my = (a->y + b->y) >> 1;
            long long dx = (long long)(mx - fx);
            long long dy = (long long)(my - fy);
            if (dx * dx + dy * dy <= rad2) {
                cloth_springs[i].intact = 0;
                ++cut;
            }
        }
        /* Also unpin a pin if directly clicked */
        for (int i = 0; i < CLOTH_NODES; ++i) {
            if (!cloth_nodes[i].active || !cloth_nodes[i].pinned) continue;
            long long dx = (long long)(cloth_nodes[i].x - fx);
            long long dy = (long long)(cloth_nodes[i].y - fy);
            if (dx * dx + dy * dy <= (long long)(12 * FP_ONE) * (12 * FP_ONE)) {
                cloth_nodes[i].pinned = 0;
                ++cut;
            }
        }
        if (cut > 0) vp_set_toast("Cloth torn!", 70);
        else vp_set_toast("Tear mode: click directly on fabric links", 80);
    } else {
        int rad = 78 * FP_ONE;
        long long rad2 = (long long)rad * rad;
        int hit = 0;
        for (int i = 0; i < CLOTH_NODES; ++i) {
            if (!cloth_nodes[i].active || cloth_nodes[i].pinned) continue;
            long long dx = (long long)(cloth_nodes[i].x - fx);
            long long dy = (long long)(cloth_nodes[i].y - fy);
            long long d2 = dx * dx + dy * dy;
            if (d2 < rad2) {
                int dist = (int)vp_isqrt64((unsigned long long)d2);
                int falloff = (rad - dist) * 256 / rad; /* 0..256 */
                int strength = (falloff * 1350) >> 8;
                if (dist < FP_ONE) {
                    cloth_nodes[i].ox -= strength;
                    cloth_nodes[i].oy += strength >> 1;
                } else {
                    cloth_nodes[i].ox -= (int)((dx * (long long)strength) / (long long)dist);
                    cloth_nodes[i].oy -= (int)((dy * (long long)strength) / (long long)dist);
                }
                ++hit;
            }
        }
        if (hit > 0) vp_set_toast("Impulse wave applied to cloth!", 65);
    }
}

static void cloth_step(void) {
    ++st.cloth_phase;
    int grav_acc = (st.cloth_gravity * 32) / 100;
    int wind_base = (st.cloth_wind * 26) / 100;
    int wind_mag = ag_abs(st.cloth_wind);

    /* 1. Verlet position integration */
    for (int i = 0; i < CLOTH_NODES; ++i) {
        struct ClothNode *n = &cloth_nodes[i];
        if (!n->active || n->pinned) continue;

        int vx = ((n->x - n->ox) * 990) / 1000;
        int vy = ((n->y - n->oy) * 990) / 1000;
        vx = ag_clamp(vx, -14 * FP_ONE, 14 * FP_ONE);
        vy = ag_clamp(vy, -14 * FP_ONE, 14 * FP_ONE);

        int r = i / CLOTH_COLS;
        int c = i % CLOTH_COLS;
        int gust_x = 0, gust_y = 0;
        if (wind_mag > 0) {
            int wave = ag_sin256(st.cloth_phase * 4 + c * 23 + r * 19);
            int wave2 = ag_cos256(st.cloth_phase * 3 + c * 17 - r * 27);
            gust_x = (wind_mag * wave) / 1200;
            gust_y = (wind_mag * wave2) / 2200;
        }

        n->ox = n->x;
        n->oy = n->y;
        n->x += vx + wind_base + gust_x;
        n->y += vy + grav_acc + gust_y;
    }

    /* 2. Iterative spring distance constraints + viewport bounds */
    int iters = ag_clamp(st.cloth_stiff, 2, 10);
    int min_x = 6 * FP_ONE, max_x = (VP_W - 6) * FP_ONE;
    int min_y = 6 * FP_ONE, max_y = (VP_H - 6) * FP_ONE;

    for (int it = 0; it < iters; ++it) {
        for (int i = 0; i < cloth_spring_count; ++i) {
            struct ClothSpring *sp = &cloth_springs[i];
            if (!sp->intact) continue;
            struct ClothNode *a = &cloth_nodes[sp->a];
            struct ClothNode *b = &cloth_nodes[sp->b];
            int dx = b->x - a->x;
            int dy = b->y - a->y;
            unsigned long long d2 = (unsigned long long)((long long)dx * dx + (long long)dy * dy);
            int dist = (int)vp_isqrt64(d2);
            if (dist < 1) continue;
            int diff = dist - sp->rest;
            int cx = (int)(((long long)dx * (long long)diff) / (long long)dist);
            int cy = (int)(((long long)dy * (long long)diff) / (long long)dist);

            if (!a->pinned && !b->pinned) {
                a->x += cx >> 1; a->y += cy >> 1;
                b->x -= cx >> 1; b->y -= cy >> 1;
            } else if (!a->pinned) {
                a->x += cx; a->y += cy;
            } else if (!b->pinned) {
                b->x -= cx; b->y -= cy;
            }
        }
        for (int i = 0; i < CLOTH_NODES; ++i) {
            struct ClothNode *n = &cloth_nodes[i];
            if (!n->active || n->pinned) continue;
            if (n->x < min_x) n->x = min_x;
            if (n->x > max_x) n->x = max_x;
            if (n->y < min_y) n->y = min_y;
            if (n->y > max_y) n->y = max_y;
        }
    }
}

static inline int cloth_sp_ok(short sp_idx) {
    return sp_idx >= 0 && sp_idx < cloth_spring_count && cloth_springs[sp_idx].intact;
}

static void cloth_render(void) {
    /* Deep engineering backdrop */
    vp_clear(0x0b101bu);
    for (int y = 25; y < VP_H; y += 25) {
        for (int x = 0; x < VP_W; x += 2) vp_px(x, y, 0x121a2bu);
    }
    for (int x = 30; x < VP_W; x += 30) {
        for (int y = 0; y < VP_H; y += 2) vp_px(x, y, 0x121a2bu);
    }

    /* Animated wind streamlines when wind != 0 */
    if (st.cloth_wind != 0) {
        int spd = st.cloth_wind / 10;
        if (spd == 0) spd = (st.cloth_wind > 0) ? 1 : -1;
        int len = 18 + ag_abs(st.cloth_wind) / 3;
        for (int s = 0; s < 10; ++s) {
            int sy = 22 + s * 28;
            int sx = (s * 71 + st.cloth_phase * spd * 2) % (VP_W + len);
            if (sx < 0) sx += (VP_W + len);
            sx -= len / 2;
            vp_line_a(sx, sy, sx + len, sy, 0x38bdf8u, 48);
        }
    }

    /* Shaded fabric quads (O(1) spring lookup for full cloth presets) */
    if (st.cloth_preset != 3) {
        for (int r = 0; r < CLOTH_ROWS - 1; ++r) {
            for (int c = 0; c < CLOTH_COLS - 1; ++c) {
                int i00 = r * CLOTH_COLS + c;
                int i10 = i00 + 1;
                int i01 = i00 + CLOTH_COLS;
                int i11 = i01 + 1;
                if (!cloth_sp_ok(cloth_hsp[i00]) ||
                    !cloth_sp_ok(cloth_vsp[i00]) ||
                    !cloth_sp_ok(cloth_vsp[i10]) ||
                    !cloth_sp_ok(cloth_hsp[i01])) {
                    continue;
                }
                int x00 = cloth_nodes[i00].x >> FP_SHIFT;
                int y00 = cloth_nodes[i00].y >> FP_SHIFT;
                int x10 = cloth_nodes[i10].x >> FP_SHIFT;
                int y10 = cloth_nodes[i10].y >> FP_SHIFT;
                int x01 = cloth_nodes[i01].x >> FP_SHIFT;
                int y01 = cloth_nodes[i01].y >> FP_SHIFT;
                int x11 = cloth_nodes[i11].x >> FP_SHIFT;
                int y11 = cloth_nodes[i11].y >> FP_SHIFT;

                /* Subtle fold shading from horizontal tilt & elevation */
                int tilt = (y10 - y00) + (x01 - x00);
                int lum = ag_clamp(115 + tilt * 3 - r * 4, 48, 200);
                unsigned qcol = ag_rgb((lum * 35) >> 8, (lum * 135) >> 8, (lum * 225) >> 8);
                vp_tri_a(x00, y00, x10, y10, x11, y11, qcol, 145);
                vp_tri_a(x00, y00, x11, y11, x01, y01, qcol, 130);
            }
        }
    }

    /* Draw structural springs colored by strain */
    int intact = 0;
    for (int i = 0; i < cloth_spring_count; ++i) {
        struct ClothSpring *sp = &cloth_springs[i];
        if (!sp->intact) continue;
        ++intact;
        struct ClothNode *a = &cloth_nodes[sp->a];
        struct ClothNode *b = &cloth_nodes[sp->b];
        int dx = b->x - a->x;
        int dy = b->y - a->y;
        int dist = (int)vp_isqrt64((unsigned long long)((long long)dx * dx + (long long)dy * dy));
        int strain = ag_abs(dist - sp->rest);
        unsigned col = 0x38bdf8u;
        if (strain > (sp->rest >> 2)) col = 0xf59e0bu;
        else if (strain > (sp->rest >> 3)) col = 0xa855f7u;
        int ax = a->x >> FP_SHIFT, ay = a->y >> FP_SHIFT;
        int bx = b->x >> FP_SHIFT, by = b->y >> FP_SHIFT;
        vp_line(ax, ay, bx, by, col);
        if (st.cloth_preset == 3) {
            /* Thicker rope render */
            vp_line(ax, ay + 1, bx, by + 1, ag_blend(col, 0xffffffu, 60));
        }
    }
    st.cloth_intact_cnt = intact;

    /* Draw nodes and golden pinned anchors */
    for (int i = 0; i < CLOTH_NODES; ++i) {
        struct ClothNode *n = &cloth_nodes[i];
        if (!n->active) continue;
        int px = n->x >> FP_SHIFT;
        int py = n->y >> FP_SHIFT;
        if (n->pinned) {
            vp_fill_circle_a(px, py, 8, 0xf59e0bu, 75);
            vp_fill_circle(px, py, 4, 0xfacc15u);
            vp_circle(px, py, 5, 0xffffffu);
        } else {
            vp_fill_circle(px, py, (st.cloth_preset == 3) ? 3 : 1, 0xe8eef8u);
        }
    }

    /* Click shockwave / tear visual feedback */
    if (st.cloth_fx_timer > 0) {
        int rad = (20 - st.cloth_fx_timer) * (st.cloth_fx_tear ? 2 : 4);
        unsigned fcol = st.cloth_fx_tear ? 0xef4444u : 0x38bdf8u;
        vp_circle(st.cloth_fx_x, st.cloth_fx_y, rad, fcol);
        if (st.cloth_fx_tear) {
            vp_line(st.cloth_fx_x - 8, st.cloth_fx_y - 8,
                    st.cloth_fx_x + 8, st.cloth_fx_y + 8, 0xfca5a5u);
            vp_line(st.cloth_fx_x + 8, st.cloth_fx_y - 8,
                    st.cloth_fx_x - 8, st.cloth_fx_y + 8, 0xfca5a5u);
        }
        --st.cloth_fx_timer;
    }
}

/* =========================================================================
 * LAB 3: ELASTIC SPHERES (16 Colored Circles, Exact 2D Elastic Collisions)
 * ========================================================================= */

static void sphere_add_spark(int x, int y, unsigned color) {
    for (int i = 0; i < MAX_SPARKS; ++i) {
        if (sparks[i].life <= 0) {
            sparks[i].x = x;
            sparks[i].y = y;
            sparks[i].life = 10;
            sparks[i].max_life = 10;
            sparks[i].color = color;
            return;
        }
    }
}

static void sphere_init(int preset) {
    st.sphere_preset = preset % 4;
    st.sphere_hits = 0;
    cue_tail_count = 0;
    cue_shot_timer = 0;
    vu_memset(sparks, 0, sizeof(sparks));

    if (st.sphere_preset == 0) {
        /* Preset 0: Classic Billiard Break (15-ball rack + fast Cue Sphere) */
        st.sphere_gravity = 15;
        spheres[0].x = 74 * FP_ONE;
        spheres[0].y = 150 * FP_ONE;
        spheres[0].vx = 10 * FP_ONE;
        spheres[0].vy = -1 * FP_ONE / 4;
        spheres[0].r = 12;
        spheres[0].mass = 12 * 12;
        spheres[0].color = sphere_palette[0];
        spheres[0].is_cue = 1;
        spheres[0].flash = 0;

        int idx = 1;
        int base_x = 270;
        int base_y = 150;
        for (int col = 0; col < 5 && idx < NUM_SPHERES; ++col) {
            int count = col + 1;
            for (int row = 0; row < count && idx < NUM_SPHERES; ++row) {
                int r = 11 + (idx % 3); /* varied radii 11..13 */
                int px = base_x + col * 24;
                int py = base_y + (row * 26) - (col * 13);
                spheres[idx].x = px * FP_ONE;
                spheres[idx].y = py * FP_ONE;
                spheres[idx].vx = 0;
                spheres[idx].vy = 0;
                spheres[idx].r = r;
                spheres[idx].mass = r * r;
                spheres[idx].color = sphere_palette[idx];
                spheres[idx].is_cue = 0;
                spheres[idx].flash = 0;
                ++idx;
            }
        }
    } else if (st.sphere_preset == 1) {
        /* Preset 1: Zero-G Ideal Elastic Gas */
        st.sphere_gravity = 0;
        for (int i = 0; i < NUM_SPHERES; ++i) {
            int col = i & 3;
            int row = i >> 2;
            int r = (i == 0) ? 13 : (9 + (i % 6));
            spheres[i].x = (66 + col * 112) * FP_ONE;
            spheres[i].y = (46 + row * 70) * FP_ONE;
            int ang = (i * 67 + 25) % 360;
            int spd = 3 + (i % 4);
            spheres[i].vx = (ag_cos256(ang) * spd);
            spheres[i].vy = (ag_sin256(ang) * spd);
            spheres[i].r = r;
            spheres[i].mass = r * r;
            spheres[i].color = sphere_palette[i];
            spheres[i].is_cue = (i == 0) ? 1 : 0;
            spheres[i].flash = 0;
        }
    } else if (st.sphere_preset == 2) {
        /* Preset 2: High-Gravity Bounce Pit */
        st.sphere_gravity = 65;
        for (int i = 0; i < NUM_SPHERES; ++i) {
            int r = (i == 0) ? 13 : (10 + (i % 6));
            int col = i % 8;
            int row = i / 8;
            spheres[i].x = (44 + col * 56) * FP_ONE;
            spheres[i].y = (40 + row * 68 + (col & 1) * 18) * FP_ONE;
            spheres[i].vx = ((i & 1) ? 1 : -1) * (2 + (i % 3)) * FP_ONE;
            spheres[i].vy = -(i % 3) * FP_ONE;
            spheres[i].r = r;
            spheres[i].mass = r * r;
            spheres[i].color = sphere_palette[i];
            spheres[i].is_cue = (i == 0) ? 1 : 0;
            spheres[i].flash = 0;
        }
    } else {
        /* Preset 3: Elastic Momentum Transfer Chain */
        st.sphere_gravity = 0;
        spheres[0].x = 40 * FP_ONE;
        spheres[0].y = 150 * FP_ONE;
        spheres[0].vx = 11 * FP_ONE;
        spheres[0].vy = 0;
        spheres[0].r = 12;
        spheres[0].mass = 144;
        spheres[0].color = sphere_palette[0];
        spheres[0].is_cue = 1;
        spheres[0].flash = 0;

        for (int i = 1; i < NUM_SPHERES; ++i) {
            int row = (i <= 8) ? 0 : 1;
            int pos = (i <= 8) ? (i - 1) : (i - 9);
            int r = 12;
            spheres[i].x = (170 + pos * 26) * FP_ONE;
            spheres[i].y = (row == 0 ? 150 : 210) * FP_ONE;
            spheres[i].vx = (row == 1 && pos == 0) ? (8 * FP_ONE) : 0;
            spheres[i].vy = 0;
            spheres[i].r = r;
            spheres[i].mass = r * r;
            spheres[i].color = sphere_palette[i];
            spheres[i].is_cue = 0;
            spheres[i].flash = 0;
        }
    }
}

static void sphere_burst(void) {
    for (int i = 0; i < NUM_SPHERES; ++i) {
        int ang = (int)(vp_rand() % 360u);
        int spd = 4 + (int)(vp_rand() % 6u);
        spheres[i].vx += ag_cos256(ang) * spd;
        spheres[i].vy += ag_sin256(ang) * spd;
    }
}

static void sphere_launch_cue(int vx, int vy) {
    struct Sphere *cue = &spheres[0];
    int cx = ag_clamp(vx, cue->r + 2, VP_W - cue->r - 2);
    int cy = ag_clamp(vy, cue->r + 2, VP_H - cue->r - 2);
    cue->x = cx * FP_ONE;
    cue->y = cy * FP_ONE;

    /* Aim at centroid of the other 15 spheres */
    long long sum_x = 0, sum_y = 0;
    for (int i = 1; i < NUM_SPHERES; ++i) {
        sum_x += spheres[i].x;
        sum_y += spheres[i].y;
    }
    int tx = (int)(sum_x / (NUM_SPHERES - 1));
    int ty = (int)(sum_y / (NUM_SPHERES - 1));
    int dx = tx - cue->x;
    int dy = ty - cue->y;
    unsigned long long d2 = (unsigned long long)((long long)dx * dx + (long long)dy * dy);
    int dist = (int)vp_isqrt64(d2);
    if (dist < 10 * FP_ONE) {
        /* Fallback aim toward the farthest sphere */
        long long best_d2 = -1;
        for (int i = 1; i < NUM_SPHERES; ++i) {
            long long bx = spheres[i].x - cue->x;
            long long by = spheres[i].y - cue->y;
            long long bd2 = bx * bx + by * by;
            if (bd2 > best_d2) {
                best_d2 = bd2;
                dx = (int)bx;
                dy = (int)by;
            }
        }
        dist = (int)vp_isqrt64((unsigned long long)(best_d2 > 0 ? best_d2 : 1));
    }
    if (dist < 1) { dx = FP_ONE; dy = 0; dist = FP_ONE; }

    int speed = (5 + (st.sphere_cue_spd * 10) / 100) * FP_ONE;
    cue->vx = (int)(((long long)dx * (long long)speed) / (long long)dist);
    cue->vy = (int)(((long long)dy * (long long)speed) / (long long)dist);
    cue->flash = 14;
    cue_tail_count = 0;

    cue_shot_x0 = cx;
    cue_shot_y0 = cy;
    cue_shot_x1 = cx + (int)(((long long)dx * 42LL) / (long long)dist);
    cue_shot_y1 = cy + (int)(((long long)dy * 42LL) / (long long)dist);
    cue_shot_timer = 16;
    sphere_add_spark(cx, cy, 0xfacc15u);
    vp_set_toast("Cue sphere launched!", 65);
}

static void sphere_step(void) {
    int e_pct = ag_clamp(st.sphere_bounce, 10, 100);
    int grav_frame = (st.sphere_gravity * 24) / 100;

    /* Apply gravity once per frame */
    if (grav_frame > 0) {
        for (int i = 0; i < NUM_SPHERES; ++i) {
            spheres[i].vy += grav_frame;
        }
    }

    /* Sub-stepped integration & exact 2D elastic collision resolution */
    for (int sub = 0; sub < SPHERE_SUB; ++sub) {
        for (int i = 0; i < NUM_SPHERES; ++i) {
            struct Sphere *s = &spheres[i];
            /* Cap extreme velocity for stability */
            s->vx = ag_clamp(s->vx, -18 * FP_ONE, 18 * FP_ONE);
            s->vy = ag_clamp(s->vy, -18 * FP_ONE, 18 * FP_ONE);
            s->x += s->vx / SPHERE_SUB;
            s->y += s->vy / SPHERE_SUB;

            /* Wall bounce */
            int min_x = s->r * FP_ONE;
            int max_x = (VP_W - s->r) * FP_ONE;
            int min_y = s->r * FP_ONE;
            int max_y = (VP_H - s->r) * FP_ONE;

            if (s->x < min_x) {
                s->x = min_x;
                if (s->vx < 0) { s->vx = -(s->vx * e_pct) / 100; s->flash = 6; }
            } else if (s->x > max_x) {
                s->x = max_x;
                if (s->vx > 0) { s->vx = -(s->vx * e_pct) / 100; s->flash = 6; }
            }
            if (s->y < min_y) {
                s->y = min_y;
                if (s->vy < 0) { s->vy = -(s->vy * e_pct) / 100; s->flash = 6; }
            } else if (s->y > max_y) {
                s->y = max_y;
                if (s->vy > 0) {
                    s->vy = -(s->vy * e_pct) / 100;
                    if (grav_frame > 0 && ag_abs(s->vy) < grav_frame + 12) s->vy = 0;
                    else s->flash = 6;
                }
            }
        }

        /* Pairwise exact 2D elastic impulse resolution */
        for (int i = 0; i < NUM_SPHERES; ++i) {
            for (int j = i + 1; j < NUM_SPHERES; ++j) {
                struct Sphere *a = &spheres[i];
                struct Sphere *b = &spheres[j];
                int dx = b->x - a->x;
                int dy = b->y - a->y;
                int min_d = (a->r + b->r) * FP_ONE;
                long long d2 = (long long)dx * dx + (long long)dy * dy;
                long long min_d2 = (long long)min_d * min_d;
                if (d2 >= min_d2) continue;

                int dist;
                if (d2 == 0) {
                    dx = FP_ONE;
                    dy = 0;
                    dist = FP_ONE;
                } else {
                    dist = (int)vp_isqrt64((unsigned long long)d2);
                    if (dist < 1) dist = 1;
                }

                /* Unit normal scaled by 1024 */
                int nx = (int)(((long long)dx * 1024LL) / (long long)dist);
                int ny = (int)(((long long)dy * 1024LL) / (long long)dist);

                /* Inverse-mass weighted positional separation */
                int pen = (min_d - dist) + 2;
                int mtot = a->mass + b->mass;
                int sep_a = (int)(((long long)pen * (long long)b->mass) / (long long)mtot);
                int sep_b = pen - sep_a;
                a->x -= (int)(((long long)nx * (long long)sep_a) / 1024LL);
                a->y -= (int)(((long long)ny * (long long)sep_a) / 1024LL);
                b->x += (int)(((long long)nx * (long long)sep_b) / 1024LL);
                b->y += (int)(((long long)ny * (long long)sep_b) / 1024LL);

                /* Relative velocity along collision normal */
                int rvx = b->vx - a->vx;
                int rvy = b->vy - a->vy;
                long long vn = ((long long)rvx * (long long)nx +
                                (long long)rvy * (long long)ny) / 1024LL;

                if (vn < 0) {
                    long long factor = (long long)(100 + e_pct);
                    long long denom = 100LL * (long long)mtot;
                    long long dva = (factor * vn * (long long)b->mass) / denom;
                    long long dvb = -(factor * vn * (long long)a->mass) / denom;

                    a->vx += (int)((dva * (long long)nx) / 1024LL);
                    a->vy += (int)((dva * (long long)ny) / 1024LL);
                    b->vx += (int)((dvb * (long long)nx) / 1024LL);
                    b->vy += (int)((dvb * (long long)ny) / 1024LL);

                    a->flash = 10;
                    b->flash = 10;
                    ++st.sphere_hits;
                    if (-vn > FP_ONE) {
                        int cx = (a->x + ((dx * a->r) / (a->r + b->r))) >> FP_SHIFT;
                        int cy = (a->y + ((dy * a->r) / (a->r + b->r))) >> FP_SHIFT;
                        sphere_add_spark(cx, cy, ag_blend(a->color, b->color, 128));
                    }
                }
            }
        }
    }

    /* Update cue motion trail, flash timers & kinetic energy telemetry */
    if (cue_tail_count < CUE_TAIL_LEN) {
        cue_tail_x[cue_tail_count] = (short)(spheres[0].x >> FP_SHIFT);
        cue_tail_y[cue_tail_count] = (short)(spheres[0].y >> FP_SHIFT);
        ++cue_tail_count;
    } else {
        for (int i = 0; i < CUE_TAIL_LEN - 1; ++i) {
            cue_tail_x[i] = cue_tail_x[i + 1];
            cue_tail_y[i] = cue_tail_y[i + 1];
        }
        cue_tail_x[CUE_TAIL_LEN - 1] = (short)(spheres[0].x >> FP_SHIFT);
        cue_tail_y[CUE_TAIL_LEN - 1] = (short)(spheres[0].y >> FP_SHIFT);
    }

    unsigned long long ke = 0;
    for (int i = 0; i < NUM_SPHERES; ++i) {
        if (spheres[i].flash > 0) --spheres[i].flash;
        long long vx = spheres[i].vx;
        long long vy = spheres[i].vy;
        ke += ((unsigned long long)(vx * vx + vy * vy) >> 14) * (unsigned long long)spheres[i].mass;
    }
    st.sphere_ke = (unsigned)(ke >> 10);

    for (int i = 0; i < MAX_SPARKS; ++i) {
        if (sparks[i].life > 0) --sparks[i].life;
    }
    if (cue_shot_timer > 0) --cue_shot_timer;
}

static void sphere_render(void) {
    /* Arena floor with subtle precision grid */
    vp_clear(0x0a111du);
    for (int y = 30; y < VP_H; y += 30) {
        for (int x = 0; x < VP_W; x += 2) vp_px(x, y, 0x131e30u);
    }
    for (int x = 30; x < VP_W; x += 30) {
        for (int y = 0; y < VP_H; y += 2) vp_px(x, y, 0x131e30u);
    }
    /* Subtle center arena circle */
    vp_circle(VP_W / 2, VP_H / 2, 54, 0x152238u);

    /* Cue motion tail */
    for (int i = 1; i < cue_tail_count; ++i) {
        int a = (i * 150) / CUE_TAIL_LEN;
        vp_line_a(cue_tail_x[i - 1], cue_tail_y[i - 1],
                  cue_tail_x[i], cue_tail_y[i], 0xfacc15u, a);
    }

    /* Cue launch aiming flash */
    if (cue_shot_timer > 0) {
        vp_line_a(cue_shot_x0, cue_shot_y0, cue_shot_x1, cue_shot_y1,
                  0xfacc15u, cue_shot_timer * 15);
    }

    /* Impact spark rings */
    for (int i = 0; i < MAX_SPARKS; ++i) {
        if (sparks[i].life <= 0) continue;
        int rad = 4 + (sparks[i].max_life - sparks[i].life) * 2;
        vp_circle(sparks[i].x, sparks[i].y, rad, sparks[i].color);
    }

    /* Draw 16 shaded glossy spheres */
    for (int i = 0; i < NUM_SPHERES; ++i) {
        struct Sphere *s = &spheres[i];
        int cx = s->x >> FP_SHIFT;
        int cy = s->y >> FP_SHIFT;
        int r = s->r;
        unsigned base = s->color;
        unsigned dark = ag_blend(base, 0x050810u, 110);
        unsigned hi = ag_blend(base, 0xffffffu, 175);

        /* Soft drop shadow */
        vp_fill_circle_a(cx + 2, cy + 3, r, 0x020408u, 90);
        /* Main sphere body */
        vp_fill_circle(cx, cy, r, dark);
        vp_fill_circle(cx - 1, cy - 1, ag_max(r - 2, 1), base);
        /* Glossy upper-left specular highlight */
        int hx = cx - (r * 3) / 8;
        int hy = cy - (r * 3) / 8;
        vp_fill_circle(hx, hy, ag_max(r / 4, 2), hi);
        vp_px(hx - 1, hy - 1, 0xffffffu);

        /* Cue sphere gold emblem ring */
        if (s->is_cue) {
            vp_circle(cx, cy, ag_max(r - 4, 3), 0xf59e0bu);
        }

        /* Rim / impact flash highlight */
        if (s->flash > 0) {
            vp_circle(cx, cy, r, 0xffffffu);
        } else {
            vp_circle(cx, cy, r, ag_blend(base, 0xffffffu, 55));
        }
    }
}

/* =========================================================================
 * LAB 4: N-BODY GRAVITY (Central Star + Orbiting Bodies + Glowing Trails)
 * ========================================================================= */

static void nbody_init_starfield(void) {
    unsigned saved = rng_state;
    rng_state = 0x91827364u;
    for (int i = 0; i < BG_STAR_CNT; ++i) {
        bg_star_x[i] = (short)(vp_rand() % (unsigned)VP_W);
        bg_star_y[i] = (short)(vp_rand() % (unsigned)VP_H);
        bg_star_b[i] = (unsigned char)(45u + (vp_rand() % 115u));
    }
    rng_state = saved;
}

static void nbody_clear_trails(struct NBody *b) {
    b->trail_head = 0;
    b->trail_count = 0;
}

static void nbody_push_trail(struct NBody *b) {
    b->trail_x[b->trail_head] = (short)(b->x >> NB_SHIFT);
    b->trail_y[b->trail_head] = (short)(b->y >> NB_SHIFT);
    b->trail_head = (unsigned short)((b->trail_head + 1u) % TRAIL_LEN);
    if (b->trail_count < TRAIL_LEN) ++b->trail_count;
}

static int nbody_star_mass_val(void) {
    return 600 + st.nb_star_mass * 28; /* 50 -> 2000 */
}

static void nbody_compute_acc(void) {
    int g = st.nb_gravity;
    for (int i = 0; i < MAX_BODIES; ++i) {
        bodies[i].ax = 0;
        bodies[i].ay = 0;
    }

    for (int i = 0; i < MAX_BODIES; ++i) {
        if (!bodies[i].active) continue;
        for (int j = i + 1; j < MAX_BODIES; ++j) {
            if (!bodies[j].active) continue;
            long long dx = (long long)(bodies[j].x - bodies[i].x);
            long long dy = (long long)(bodies[j].y - bodies[i].y);
            unsigned long long d2_fp = (unsigned long long)(dx * dx + dy * dy);
            long long denom2 = (long long)(d2_fp >> (2 * NB_SHIFT)) + (long long)NB_SOFT2;
            unsigned long long soft_fp2 = (unsigned long long)NB_SOFT2 * (unsigned long long)NB_ONE * (unsigned long long)NB_ONE;
            long long dist_fp = (long long)vp_isqrt64(d2_fp + soft_fp2);
            if (dist_fp < 1) dist_fp = 1;

            long long den = denom2 * dist_fp;
            long long base_x = (long long)g * 16LL * dx;
            long long base_y = (long long)g * 16LL * dy;

            /* Mutual Newtonian attraction */
            int axi = (int)((base_x * (long long)bodies[j].mass) / den);
            int ayi = (int)((base_y * (long long)bodies[j].mass) / den);
            int axj = (int)((base_x * (long long)bodies[i].mass) / den);
            int ayj = (int)((base_y * (long long)bodies[i].mass) / den);

            bodies[i].ax += axi;
            bodies[i].ay += ayi;
            bodies[j].ax -= axj;
            bodies[j].ay -= ayj;
        }
    }
}

/* Compute exact circular tangential speed (Q20.12) around mass M at vector (dx, dy) */
static int nbody_circular_speed(int star_mass, long long dx, long long dy) {
    unsigned long long d2_fp = (unsigned long long)(dx * dx + dy * dy);
    long long r_fp = (long long)vp_isqrt64(d2_fp);
    if (r_fp < NB_ONE) r_fp = NB_ONE;
    long long denom2 = (long long)(d2_fp >> (2 * NB_SHIFT)) + (long long)NB_SOFT2;
    unsigned long long soft_fp2 = (unsigned long long)NB_SOFT2 * (unsigned long long)NB_ONE * (unsigned long long)NB_ONE;
    long long dist_fp = (long long)vp_isqrt64(d2_fp + soft_fp2);
    if (dist_fp < 1) dist_fp = 1;

    long long a_mag = ((long long)st.nb_gravity * 16LL * (long long)star_mass * r_fp) /
                      (denom2 * dist_fp);
    if (a_mag < 1) a_mag = 1;
    return (int)vp_isqrt64((unsigned long long)a_mag * (unsigned long long)r_fp);
}

static void nbody_balance_momentum(void) {
    /* Zero total system momentum by adjusting primary star velocity */
    long long px = 0, py = 0;
    int star_idx = -1;
    for (int i = 0; i < MAX_BODIES; ++i) {
        if (!bodies[i].active) continue;
        if (bodies[i].is_star && star_idx < 0) {
            star_idx = i;
        } else {
            px += (long long)bodies[i].mass * (long long)bodies[i].vx;
            py += (long long)bodies[i].mass * (long long)bodies[i].vy;
        }
    }
    if (star_idx >= 0 && bodies[star_idx].mass > 0) {
        bodies[star_idx].vx = -(int)(px / (long long)bodies[star_idx].mass);
        bodies[star_idx].vy = -(int)(py / (long long)bodies[star_idx].mass);
    }
}

static void nbody_setup_planet(int idx, int cx, int cy, int r_px, int deg,
                               int mass, int rad, unsigned col, int speed_pct, int star_m) {
    struct NBody *b = &bodies[idx];
    long long dx = ((long long)ag_cos256(deg) * (long long)r_px * (long long)NB_ONE) >> 8;
    long long dy = ((long long)ag_sin256(deg) * (long long)r_px * (long long)NB_ONE) >> 8;
    b->x = cx * NB_ONE + (int)dx;
    b->y = cy * NB_ONE + (int)dy;
    int v_orb = (nbody_circular_speed(star_m, dx, dy) * speed_pct) / 100;
    long long r_fp = (long long)vp_isqrt64((unsigned long long)(dx * dx + dy * dy));
    if (r_fp < 1) r_fp = 1;
    /* Counter-clockwise tangential velocity (-dy/r, dx/r) * v_orb */
    b->vx = (int)((-dy * (long long)v_orb) / r_fp);
    b->vy = (int)((dx * (long long)v_orb) / r_fp);
    b->mass = mass;
    b->radius = rad;
    b->color = col;
    b->active = 1;
    b->is_star = 0;
    nbody_clear_trails(b);
    nbody_push_trail(b);
}

static void nbody_init(int preset) {
    st.nb_preset = preset % 4;
    st.nb_step_tick = 0;
    st.nb_fx_timer = 0;
    vu_memset(bodies, 0, sizeof(bodies));

    int cx = VP_W / 2;
    int cy = VP_H / 2;
    int sm = nbody_star_mass_val();

    if (st.nb_preset == 0) {
        /* Preset 0: Solar System — central star + 6 orbiting planets */
        bodies[0].x = cx * NB_ONE;
        bodies[0].y = cy * NB_ONE;
        bodies[0].vx = 0;
        bodies[0].vy = 0;
        bodies[0].mass = sm;
        bodies[0].radius = 11;
        bodies[0].color = 0xfde047u;
        bodies[0].active = 1;
        bodies[0].is_star = 1;
        nbody_clear_trails(&bodies[0]);
        nbody_push_trail(&bodies[0]);

        static const int radii[6]   = {38, 58, 82, 106, 128, 142};
        static const int angles[6]  = {15, 115, 220, 310, 62, 175};
        static const int masses[6]  = {16, 26, 38, 52, 24, 18};
        static const int prads[6]   = {3, 4, 5, 6, 4, 3};
        static const int spdpct[6]  = {100, 100, 100, 99, 104, 88};
        for (int i = 0; i < 6; ++i) {
            nbody_setup_planet(i + 1, cx, cy, radii[i], angles[i],
                               masses[i], prads[i], planet_palette[i], spdpct[i], sm);
        }
        nbody_balance_momentum();
        body_next_slot = 7;
    } else if (st.nb_preset == 1) {
        /* Preset 1: Binary Stars + Circumbinary Planets */
        int half_m = (sm * 62) / 100;
        int sep = 34;
        long long dx = (long long)(sep * 2) * (long long)NB_ONE;
        int v_bin = nbody_circular_speed(half_m, dx, 0) / 2;

        bodies[0].x = (cx - sep) * NB_ONE;
        bodies[0].y = cy * NB_ONE;
        bodies[0].vx = 0;
        bodies[0].vy = -v_bin;
        bodies[0].mass = half_m;
        bodies[0].radius = 9;
        bodies[0].color = 0xfde047u;
        bodies[0].active = 1;
        bodies[0].is_star = 1;
        nbody_push_trail(&bodies[0]);

        bodies[1].x = (cx + sep) * NB_ONE;
        bodies[1].y = cy * NB_ONE;
        bodies[1].vx = 0;
        bodies[1].vy = v_bin;
        bodies[1].mass = half_m;
        bodies[1].radius = 8;
        bodies[1].color = 0x38bdf8u;
        bodies[1].active = 1;
        bodies[1].is_star = 1;
        nbody_push_trail(&bodies[1]);

        int tot_m = half_m * 2;
        nbody_setup_planet(2, cx, cy, 92, 40, 22, 4, 0x22c55eu, 100, tot_m);
        nbody_setup_planet(3, cx, cy, 118, 175, 28, 5, 0xa855f7u, 100, tot_m);
        nbody_setup_planet(4, cx, cy, 138, 290, 20, 4, 0xf43f5eu, 98, tot_m);
        body_next_slot = 5;
    } else if (st.nb_preset == 2) {
        /* Preset 2: Ring Swarm — central star + 12 co-orbiting ring moons */
        bodies[0].x = cx * NB_ONE;
        bodies[0].y = cy * NB_ONE;
        bodies[0].mass = sm;
        bodies[0].radius = 11;
        bodies[0].color = 0xfde047u;
        bodies[0].active = 1;
        bodies[0].is_star = 1;
        nbody_push_trail(&bodies[0]);

        for (int i = 0; i < 12; ++i) {
            int r_px = (i & 1) ? 98 : 66;
            nbody_setup_planet(i + 1, cx, cy, r_px, i * 30,
                               14, (i & 1) ? 4 : 3, planet_palette[i % 12], 100, sm);
        }
        nbody_balance_momentum();
        body_next_slot = 13;
    } else {
        /* Preset 3: Comet Shower — inner worlds + eccentric diving comets */
        bodies[0].x = cx * NB_ONE;
        bodies[0].y = cy * NB_ONE;
        bodies[0].mass = sm;
        bodies[0].radius = 11;
        bodies[0].color = 0xfde047u;
        bodies[0].active = 1;
        bodies[0].is_star = 1;
        nbody_push_trail(&bodies[0]);

        nbody_setup_planet(1, cx, cy, 46, 30, 22, 4, 0x38bdf8u, 100, sm);
        nbody_setup_planet(2, cx, cy, 78, 180, 30, 5, 0x22c55eu, 100, sm);
        for (int i = 0; i < 5; ++i) {
            nbody_setup_planet(3 + i, cx, cy, 118 + i * 7, i * 72 + 18,
                               10, 3, (i & 1) ? 0xf59e0bu : 0xec4899u, 64, sm);
        }
        nbody_balance_momentum();
        body_next_slot = 8;
    }

    nbody_compute_acc();
}

static void nbody_update_star_masses(void) {
    int sm = nbody_star_mass_val();
    int star_cnt = 0;
    for (int i = 0; i < MAX_BODIES; ++i) {
        if (bodies[i].active && bodies[i].is_star) ++star_cnt;
    }
    int each = (star_cnt > 1) ? (sm * 62) / 100 : sm;
    for (int i = 0; i < MAX_BODIES; ++i) {
        if (bodies[i].active && bodies[i].is_star) bodies[i].mass = each;
    }
}

static void nbody_spawn_planet(int vx, int vy) {
    /* Find primary star (or center of stars) */
    long long sx = 0, sy = 0, svx = 0, svy = 0;
    int smass = 0;
    int first_free = -1;
    for (int i = 0; i < MAX_BODIES; ++i) {
        if (bodies[i].active && bodies[i].is_star) {
            sx += (long long)bodies[i].x * (long long)bodies[i].mass;
            sy += (long long)bodies[i].y * (long long)bodies[i].mass;
            svx += (long long)bodies[i].vx * (long long)bodies[i].mass;
            svy += (long long)bodies[i].vy * (long long)bodies[i].mass;
            smass += bodies[i].mass;
        }
        if (!bodies[i].active && first_free < 0) first_free = i;
    }
    if (smass <= 0) {
        sx = (long long)(VP_W / 2) * NB_ONE;
        sy = (long long)(VP_H / 2) * NB_ONE;
        smass = nbody_star_mass_val();
    } else {
        sx /= (long long)smass;
        sy /= (long long)smass;
        svx /= (long long)smass;
        svy /= (long long)smass;
    }

    int slot = first_free;
    if (slot < 0) {
        /* Recycle oldest non-star slot */
        int start_idx = (st.nb_preset == 1) ? 2 : 1;
        if (body_next_slot < start_idx || body_next_slot >= MAX_BODIES) {
            body_next_slot = start_idx;
        }
        slot = body_next_slot++;
        if (body_next_slot >= MAX_BODIES) body_next_slot = start_idx;
    }

    long long px = (long long)vx * NB_ONE;
    long long py = (long long)vy * NB_ONE;
    long long dx = px - sx;
    long long dy = py - sy;
    long long r_fp = (long long)vp_isqrt64((unsigned long long)(dx * dx + dy * dy));
    if (r_fp < 24 * NB_ONE) {
        /* Avoid spawning inside the star's core */
        dx = 34 * NB_ONE;
        dy = 0;
        px = sx + dx;
        py = sy + dy;
        r_fp = 34 * NB_ONE;
    }

    int v_orb = nbody_circular_speed(smass, dx, dy);
    unsigned col = planet_palette[(unsigned)(slot + (int)(vp_rand() % 12u)) % 12u];

    struct NBody *b = &bodies[slot];
    b->x = (int)px;
    b->y = (int)py;
    b->vx = (int)svx + (int)((-dy * (long long)v_orb) / r_fp);
    b->vy = (int)svy + (int)((dx * (long long)v_orb) / r_fp);
    b->mass = 18 + (int)(vp_rand() % 28u);
    b->radius = 3 + (b->mass > 32 ? 2 : (b->mass > 24 ? 1 : 0));
    b->color = col;
    b->active = 1;
    b->is_star = 0;
    nbody_clear_trails(b);
    nbody_push_trail(b);
    nbody_compute_acc();

    st.nb_fx_x = (int)(px >> NB_SHIFT);
    st.nb_fx_y = (int)(py >> NB_SHIFT);
    st.nb_fx_col = col;
    st.nb_fx_timer = 18;
    vp_set_toast("Spawned orbiting planet with tangential velocity!", 80);
}

static void nbody_step(void) {
    /* 2-substep Symplectic Velocity-Verlet integration */
    for (int sub = 0; sub < 2; ++sub) {
        for (int i = 0; i < MAX_BODIES; ++i) {
            if (!bodies[i].active) continue;
            bodies[i].vx += bodies[i].ax >> 2;
            bodies[i].vy += bodies[i].ay >> 2;
            bodies[i].x += bodies[i].vx >> 1;
            bodies[i].y += bodies[i].vy >> 1;
        }
        nbody_compute_acc();
        for (int i = 0; i < MAX_BODIES; ++i) {
            if (!bodies[i].active) continue;
            bodies[i].vx += bodies[i].ax >> 2;
            bodies[i].vy += bodies[i].ay >> 2;
        }
    }

    ++st.nb_step_tick;
    int push = ((st.nb_step_tick & 1) == 0);
    int cnt = 0;
    int lim_lo = -1200 * NB_ONE;
    int lim_hi_x = (VP_W + 1200) * NB_ONE;
    int lim_hi_y = (VP_H + 1200) * NB_ONE;
    for (int i = 0; i < MAX_BODIES; ++i) {
        if (!bodies[i].active) continue;
        if (!bodies[i].is_star &&
            (bodies[i].x < lim_lo || bodies[i].x > lim_hi_x ||
             bodies[i].y < lim_lo || bodies[i].y > lim_hi_y)) {
            bodies[i].active = 0;
            continue;
        }
        ++cnt;
        if (push) nbody_push_trail(&bodies[i]);
    }
    st.nb_active_cnt = cnt;
    if (st.nb_fx_timer > 0) --st.nb_fx_timer;
}

static void nbody_render(void) {
    /* Deep space backdrop */
    vp_clear(0x060913u);

    /* Twinkling background starfield */
    for (int i = 0; i < BG_STAR_CNT; ++i) {
        int tw = (int)((st.frame_count >> 2) + (unsigned)(i * 19)) & 31;
        int br = (int)bg_star_b[i] + (tw < 16 ? tw : (31 - tw)) * 2;
        br = ag_clamp(br, 35, 190);
        vp_px(bg_star_x[i], bg_star_y[i], ag_rgb((br * 210) >> 8, (br * 225) >> 8, br));
    }

    /* Subtle orbital distance rings */
    int cx = VP_W / 2, cy = VP_H / 2;
    vp_circle(cx, cy, 45, 0x0f182au);
    vp_circle(cx, cy, 90, 0x0f182au);
    vp_circle(cx, cy, 135, 0x0f182au);

    /* Glowing color orbital trails */
    if (st.nb_show_trails) {
        int max_len = ag_clamp(st.nb_trail_len, 4, TRAIL_LEN);
        for (int i = 0; i < MAX_BODIES; ++i) {
            struct NBody *b = &bodies[i];
            if (!b->active || b->trail_count < 2) continue;
            int n = ag_min((int)b->trail_count, max_len);
            int start = ((int)b->trail_head - n + TRAIL_LEN * 2) % TRAIL_LEN;
            for (int k = 1; k < n; ++k) {
                int i0 = (start + k - 1) % TRAIL_LEN;
                int i1 = (start + k) % TRAIL_LEN;
                int x0 = b->trail_x[i0], y0 = b->trail_y[i0];
                int x1 = b->trail_x[i1], y1 = b->trail_y[i1];
                if (ag_abs(x1 - x0) > 120 || ag_abs(y1 - y0) > 120) continue;
                int alpha = 28 + (k * 215) / n;
                unsigned tcol = b->color;
                /* Soft wider halo on recent bright segments */
                if (k > n / 2) {
                    vp_line_a(x0, y0 - 1, x1, y1 - 1, tcol, alpha >> 2);
                    vp_line_a(x0, y0 + 1, x1, y1 + 1, tcol, alpha >> 2);
                }
                vp_line_a(x0, y0, x1, y1, tcol, alpha);
            }
            /* Connect last recorded trail point to live position */
            int last = ((int)b->trail_head - 1 + TRAIL_LEN) % TRAIL_LEN;
            int bx = b->x >> NB_SHIFT, by = b->y >> NB_SHIFT;
            if (ag_abs(bx - b->trail_x[last]) < 80 && ag_abs(by - b->trail_y[last]) < 80) {
                vp_line_a(b->trail_x[last], b->trail_y[last], bx, by, b->color, 235);
            }
        }
    }

    /* Draw stars and planets */
    for (int i = 0; i < MAX_BODIES; ++i) {
        struct NBody *b = &bodies[i];
        if (!b->active) continue;
        int px = b->x >> NB_SHIFT;
        int py = b->y >> NB_SHIFT;

        /* Optional tangential velocity vector */
        if (st.nb_show_vectors && !b->is_star) {
            int tx = px + (b->vx >> (NB_SHIFT - 3));
            int ty = py + (b->vy >> (NB_SHIFT - 3));
            vp_line_a(px, py, tx, ty, 0xe8eef8u, 145);
        }

        if (b->is_star) {
            int pulse = (int)(ag_sin256((int)(st.frame_count * 5u)) >> 7); /* -2..2 */
            unsigned corona = (b->color == 0x38bdf8u) ? 0x0ea5e9u : 0xf97316u;
            vp_fill_circle_a(px, py, b->radius + 14 + pulse, corona, 26);
            vp_fill_circle_a(px, py, b->radius + 8 + pulse, b->color, 55);
            vp_fill_circle_a(px, py, b->radius + 3, b->color, 130);
            vp_fill_circle(px, py, b->radius, b->color);
            vp_fill_circle(px, py, ag_max(b->radius - 4, 3), 0xffffffu);
        } else {
            vp_fill_circle_a(px, py, b->radius + 3, b->color, 65);
            vp_fill_circle(px, py, b->radius, b->color);
            vp_px(px - 1, py - 1, 0xffffffu);
        }
    }

    /* Spawn burst ring */
    if (st.nb_fx_timer > 0) {
        int rr = 4 + (19 - st.nb_fx_timer) * 2;
        vp_circle(st.nb_fx_x, st.nb_fx_y, rr, st.nb_fx_col);
    }
}

/* =========================================================================
 * LAB DISPATCH, CAPTURE & STUDIO UI
 * ========================================================================= */

static void vp_step_active_lab(void) {
    ++st.frame_count;
    switch (st.lab) {
    case LAB_SAND:    sand_step(); break;
    case LAB_CLOTH:   cloth_step(); break;
    case LAB_SPHERES: sphere_step(); break;
    case LAB_NBODY:   nbody_step(); break;
    default: break;
    }
}

static void vp_render_active_lab(void) {
    switch (st.lab) {
    case LAB_SAND:    sand_render(); break;
    case LAB_CLOTH:   cloth_render(); break;
    case LAB_SPHERES: sphere_render(); break;
    case LAB_NBODY:   nbody_render(); break;
    default: break;
    }
}

static void vp_reset_active_lab(void) {
    switch (st.lab) {
    case LAB_SAND:
        sand_load_preset(st.sand_preset);
        vp_set_toast("Reset Falling Sand Alchemy", 75);
        break;
    case LAB_CLOTH:
        cloth_init(st.cloth_preset);
        vp_set_toast("Reset Verlet Cloth & Rope", 75);
        break;
    case LAB_SPHERES:
        sphere_init(st.sphere_preset);
        vp_set_toast("Reset Elastic Spheres", 75);
        break;
    case LAB_NBODY:
        nbody_init(st.nb_preset);
        vp_set_toast("Reset N-Body Gravity", 75);
        break;
    default: break;
    }
}

static void vp_select_lab(int lab) {
    st.lab = ag_clamp(lab, 0, LAB_COUNT - 1);
    st.click_fx_timer = 0;
}

static void vp_handle_viewport_click(int mx, int my) {
    int vx = ag_clamp(mx - VP_X, 0, VP_W - 1);
    int vy = ag_clamp(my - VP_Y, 0, VP_H - 1);

    switch (st.lab) {
    case LAB_SAND: {
        int gx = ag_clamp(vx / 3, 0, SAND_W - 1);
        int gy = ag_clamp(vy / 3, 0, SAND_H - 1);
        sand_paint_brush(gx, gy, st.sand_brush, st.sand_brush_sz);
        st.click_fx_x = vx;
        st.click_fx_y = vy;
        st.click_fx_timer = 14;
        break;
    }
    case LAB_CLOTH:
        cloth_click(vx, vy);
        break;
    case LAB_SPHERES:
        sphere_launch_cue(vx, vy);
        break;
    case LAB_NBODY:
        nbody_spawn_planet(vx, vy);
        break;
    default: break;
    }
}

/* ---- BMP Export (/home/user/vibephysics.bmp) ---- */
static void vp_build_bmp_path(char *out, int cap, int seq) {
    if (seq <= 0) {
        ag_scpy(out, "/home/user/vibephysics.bmp", cap);
        return;
    }
    const char *prefix = "/home/user/vibephysics-";
    int k = 0;
    while (prefix[k] && k < cap - 12) { out[k] = prefix[k]; ++k; }
    char num[16];
    ag_int_str(num, seq + 1);
    for (int i = 0; num[i] && k < cap - 6; ++i) out[k++] = num[i];
    const char *ext = ".bmp";
    for (int i = 0; ext[i] && k < cap - 1; ++i) out[k++] = ext[i];
    out[k] = 0;
}

static long vp_export_bmp(void) {
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int tries = 0; tries < 99; ++tries) {
        vp_build_bmp_path(path, (int)sizeof(path), st.capture_seq);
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
        for (int i = 0; path[i] && k < 70; ++i) msg[k++] = path[i];
        msg[k++] = ' '; msg[k++] = '(';
        char sz[16];
        ag_int_str(sz, rc);
        for (int i = 0; sz[i] && k < 90; ++i) msg[k++] = sz[i];
        msg[k++] = 'B'; msg[k++] = ')'; msg[k] = 0;
        vp_set_toast(msg, 180);
        st.capture_flash = 50;
    } else {
        vp_set_toast("BMP export failed (check /home/user)", 140);
    }
    return rc;
}

/* Material button with crisp embedded color swatch */
static int vp_mat_button(int x, int y, int w, int h, const char *label,
                         unsigned swatch, int active, int clicked, int mx, int my) {
    unsigned bg = active ? ag_blend(AG_PANEL2, swatch, 80) : AG_PANEL2;
    unsigned bd = active ? swatch : AG_BORDER;
    unsigned fg = active ? 0xffffffu : AG_TEXT;
    ag_panel(x, y, w, h, bg, bd);
    if (active) ag_rect(x + 1, y + 1, w - 2, 2, swatch);
    ag_rect(x + 5, y + (h - 7) / 2, 7, 7, swatch);
    ag_frame(x + 5, y + (h - 7) / 2, 7, 7, 0x0b0f17u);
    ag_text_clip(x + 15, y + (h - 7) / 2, w - 18, label, fg);
    return clicked && ag_hit(mx, my, x, y, w, h);
}

/* ---- Draw Top Bar, Viewport Bezel, Right Sidebar & Status Bar ---- */
static int vp_draw_ui(int clicked, int mx, int my, int *want_step, int *want_save) {
    int keep_running = 1;
    unsigned accent = lab_accents[st.lab];

    /* Top Bar (0..23) with Title, 4 Lab Tabs, and Live FPS/Status Badge */
    ag_grad_h(0, 0, AG_W, 24, 0x161d2bu, 0x1e2840u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, accent);
    ag_text(14, 8, "VibePhysics", AG_TEXT);

    static const int tab_x[LAB_COUNT] = {92, 184, 278, 378};
    static const int tab_w[LAB_COUNT] = {88, 90, 96, 96};
    for (int i = 0; i < LAB_COUNT; ++i) {
        if (ag_button(tab_x[i], 3, tab_w[i], 18, lab_tabs[i],
                      st.lab == i, lab_accents[i], clicked, mx, my)) {
            vp_select_lab(i);
        }
    }

    char badge[20];
    if (st.paused) {
        ag_scpy(badge, "PAUSED", (int)sizeof(badge));
    } else {
        int k = ag_int_str(badge, st.fps);
        badge[k++] = ' '; badge[k++] = 'F'; badge[k++] = 'P'; badge[k++] = 'S'; badge[k] = 0;
    }
    int bw = ag_slen(badge) * 6;
    ag_panel(AG_W - bw - 16, 4, bw + 10, 16, AG_WELL, AG_BORDER);
    ag_text(AG_W - bw - 11, 8, badge, st.paused ? AG_WARN : accent);

    /* Viewport Bezel (surrounding 480x300 viewport at x=6, y=33) */
    ag_rect(0, 24, SIDE_X, 9, AG_BG);
    ag_rect(0, 333, SIDE_X, 9, AG_BG);
    ag_rect(0, 33, 6, VP_H, AG_BG);
    ag_rect(VP_X + VP_W, 33, SIDE_X - (VP_X + VP_W), VP_H, AG_BG);
    ag_frame(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2, AG_BORDER2);

    /* Right Studio Sidebar (x=492..639, y=24..341) */
    ag_rect(SIDE_X, SIDE_Y, SIDE_W, SIDE_H, AG_PANEL);
    ag_rect(SIDE_X, SIDE_Y, 1, SIDE_H, AG_BORDER);

    int ix = SIDE_X + 6;  /* 498 */
    int iw = SIDE_W - 12; /* 136 */
    int hw = (iw - 4) / 2; /* 66 */
    int ix2 = ix + hw + 4; /* 568 */

    ag_text(ix, 29, lab_titles[st.lab], accent);
    ag_rect(ix, 39, iw, 1, AG_BORDER);

    /* Lab-Specific Controls (y = 44..214) */
    if (st.lab == LAB_SAND) {
        ag_text(ix, 44, "MATERIALS", AG_MUTED);
        for (int b = 0; b < BRUSH_COUNT; ++b) {
            int bx = (b & 1) ? ix2 : ix;
            int by = 55 + (b >> 1) * 21;
            if (vp_mat_button(bx, by, hw, 19, brush_names[b], brush_colors[b],
                              st.sand_brush == b, clicked, mx, my)) {
                st.sand_brush = b;
            }
        }
        /* 8th slot: Cycle Preset */
        if (ag_button(ix2, 55 + 3 * 21, hw, 19, sand_preset_names[st.sand_preset],
                      0, AG_ACCENT2, clicked, mx, my)) {
            sand_load_preset(st.sand_preset + 1);
        }

        ag_rect(ix, 141, iw, 1, AG_BORDER);
        ag_slider(ix, 146, iw, 19, "Brush", &st.sand_brush_sz, 1, 12, clicked, mx, my);
        ag_slider(ix, 169, iw, 19, "Gravity", &st.sand_gravity, 0, 100, clicked, mx, my);

        if (ag_button(ix, 192, hw, 19, st.sand_faucet ? "Faucet:ON" : "Faucet",
                      st.sand_faucet, AG_OK, clicked, mx, my)) {
            st.sand_faucet = !st.sand_faucet;
        }
        if (ag_button(ix2, 192, hw, 19, "Clear", 0, AG_DANGER, clicked, mx, my)) {
            sand_clear_grid();
            vp_set_toast("Cleared sand chamber", 70);
        }
    } else if (st.lab == LAB_CLOTH) {
        ag_text(ix, 44, "CLICK TOOL [T]", AG_MUTED);
        if (ag_button(ix, 55, hw, 19, "Impulse", !st.cloth_tear_mode,
                      AG_ACCENT, clicked, mx, my)) {
            st.cloth_tear_mode = 0;
        }
        if (ag_button(ix2, 55, hw, 19, "Tear", st.cloth_tear_mode,
                      AG_DANGER, clicked, mx, my)) {
            st.cloth_tear_mode = 1;
        }

        ag_text(ix, 78, "PRESETS", AG_MUTED);
        if (ag_button(ix, 88, hw, 19, "Corners", st.cloth_preset == 0,
                      accent, clicked, mx, my)) cloth_init(0);
        if (ag_button(ix2, 88, hw, 19, "Curtain", st.cloth_preset == 1,
                      accent, clicked, mx, my)) cloth_init(1);
        if (ag_button(ix, 110, hw, 19, "Flag", st.cloth_preset == 2,
                      accent, clicked, mx, my)) cloth_init(2);
        if (ag_button(ix2, 110, hw, 19, "Rope", st.cloth_preset == 3,
                      accent, clicked, mx, my)) cloth_init(3);

        if (ag_button(ix, 132, hw, 17, "Gust!", 0, AG_WARN, clicked, mx, my)) {
            cloth_apply_gust();
            vp_set_toast("Applied wind gust!", 65);
        }
        if (ag_button(ix2, 132, hw, 17, "Drop", 0, AG_DANGER, clicked, mx, my)) {
            cloth_unpin_all();
            vp_set_toast("Unpinned cloth!", 65);
        }

        ag_slider(ix, 153, iw, 18, "Gravity", &st.cloth_gravity, 0, 100, clicked, mx, my);
        ag_slider(ix, 174, iw, 18, "Wind", &st.cloth_wind, -100, 100, clicked, mx, my);
        ag_slider(ix, 195, iw, 18, "Stiff", &st.cloth_stiff, 2, 10, clicked, mx, my);
    } else if (st.lab == LAB_SPHERES) {
        ag_text(ix, 44, "PRESETS", AG_MUTED);
        if (ag_button(ix, 55, hw, 19, "Billiards", st.sphere_preset == 0,
                      accent, clicked, mx, my)) sphere_init(0);
        if (ag_button(ix2, 55, hw, 19, "Zero-G", st.sphere_preset == 1,
                      accent, clicked, mx, my)) sphere_init(1);
        if (ag_button(ix, 77, hw, 19, "Pit", st.sphere_preset == 2,
                      accent, clicked, mx, my)) sphere_init(2);
        if (ag_button(ix2, 77, hw, 19, "Chain", st.sphere_preset == 3,
                      accent, clicked, mx, my)) sphere_init(3);

        if (ag_button(ix, 100, hw, 19, "Burst!", 0, AG_WARN, clicked, mx, my)) {
            sphere_burst();
            vp_set_toast("Energy burst applied!", 65);
        }
        if (ag_button(ix2, 100, hw, 19, "Halt V", 0, AG_ACCENT, clicked, mx, my)) {
            for (int i = 0; i < NUM_SPHERES; ++i) { spheres[i].vx = 0; spheres[i].vy = 0; }
            vp_set_toast("Zeroed sphere velocities", 65);
        }

        /* Compact live collision telemetry box */
        ag_panel(ix, 123, iw, 20, AG_WELL, AG_BORDER);
        ag_text(ix + 5, 130, "Hits:", AG_MUTED);
        ag_text_int(ix + 36, 130, (long)st.sphere_hits, AG_OK);
        ag_text(ix + 74, 130, "KE:", AG_MUTED);
        ag_text_int(ix + 93, 130, (long)st.sphere_ke, AG_ACCENT);

        ag_slider(ix, 148, iw, 19, "Gravity", &st.sphere_gravity, 0, 100, clicked, mx, my);
        ag_slider(ix, 171, iw, 19, "Bounce", &st.sphere_bounce, 10, 100, clicked, mx, my);
        ag_slider(ix, 194, iw, 19, "CueSpd", &st.sphere_cue_spd, 10, 100, clicked, mx, my);
    } else {
        ag_text(ix, 44, "SYSTEMS", AG_MUTED);
        if (ag_button(ix, 55, hw, 19, "Solar", st.nb_preset == 0,
                      accent, clicked, mx, my)) nbody_init(0);
        if (ag_button(ix2, 55, hw, 19, "Binary", st.nb_preset == 1,
                      accent, clicked, mx, my)) nbody_init(1);
        if (ag_button(ix, 77, hw, 19, "Ring", st.nb_preset == 2,
                      accent, clicked, mx, my)) nbody_init(2);
        if (ag_button(ix2, 77, hw, 19, "Comets", st.nb_preset == 3,
                      accent, clicked, mx, my)) nbody_init(3);

        if (ag_button(ix, 100, hw, 19, "Trails", st.nb_show_trails,
                      AG_ACCENT, clicked, mx, my)) {
            st.nb_show_trails = !st.nb_show_trails;
        }
        if (ag_button(ix2, 100, hw, 19, "Vectors", st.nb_show_vectors,
                      AG_OK, clicked, mx, my)) {
            st.nb_show_vectors = !st.nb_show_vectors;
        }

        ag_panel(ix, 123, iw, 20, AG_WELL, AG_BORDER);
        ag_text(ix + 5, 130, "Bodies:", AG_MUTED);
        ag_text_int(ix + 49, 130, (long)st.nb_active_cnt, accent);
        ag_text(ix + 68, 130, "/24", AG_MUTED);

        ag_slider(ix, 148, iw, 19, "Gravity", &st.nb_gravity, 10, 100, clicked, mx, my);
        if (ag_slider(ix, 171, iw, 19, "StarM", &st.nb_star_mass, 20, 100, clicked, mx, my)) {
            nbody_update_star_masses();
        }
        ag_slider(ix, 194, iw, 19, "Trail", &st.nb_trail_len, 8, TRAIL_LEN, clicked, mx, my);
    }

    /* Universal Simulation Transport & Export Controls (y = 217..338) */
    ag_rect(ix, 217, iw, 1, AG_BORDER);
    ag_text(ix, 221, "TRANSPORT", AG_MUTED);

    if (ag_button(ix, 232, hw, 21, st.paused ? "Play" : "Pause",
                  st.paused, st.paused ? AG_WARN : AG_OK, clicked, mx, my)) {
        st.paused = !st.paused;
    }
    if (ag_button(ix2, 232, hw, 21, "Step [N]", 0, AG_ACCENT, clicked, mx, my)) {
        *want_step = 1;
    }
    if (ag_button(ix, 257, hw, 21, "Reset [R]", 0, AG_WARN, clicked, mx, my)) {
        vp_reset_active_lab();
    }
    if (ag_button(ix2, 257, hw, 21, st.capture_flash > 0 ? "Saved!" : "BMP [S]",
                  st.capture_flash > 0, st.capture_flash > 0 ? AG_OK : AG_ACCENT2,
                  clicked, mx, my)) {
        *want_save = 1;
    }

    /* Context-sensitive tip card */
    ag_panel(ix, 283, iw, 31, AG_WELL, AG_BORDER);
    if (st.lab == LAB_SAND) {
        ag_text(ix + 5, 288, "Click canvas to pour", AG_TEXT);
        ag_text(ix + 5, 299, "Water+Fire->Steam!", AG_MUTED);
    } else if (st.lab == LAB_CLOTH) {
        ag_text(ix + 5, 288, st.cloth_tear_mode ? "Click cloth to TEAR" : "Click cloth: Impulse", AG_TEXT);
        ag_text(ix + 5, 299, "Links intact:", AG_MUTED);
        ag_text_int(ix + 86, 299, (long)st.cloth_intact_cnt, accent);
    } else if (st.lab == LAB_SPHERES) {
        ag_text(ix + 5, 288, "Click arena to fire", AG_TEXT);
        ag_text(ix + 5, 299, "fast elastic cue ball", AG_MUTED);
    } else {
        ag_text(ix + 5, 288, "Click space to spawn", AG_TEXT);
        ag_text(ix + 5, 299, "an orbiting planet!", AG_MUTED);
    }

    if (ag_button(ix, 318, iw, 19, "Quit [Q / Esc]", 0, AG_DANGER, clicked, mx, my)) {
        keep_running = 0;
    }

    /* Bottom Status Bar */
    const char *left_msg = (st.toast_timer > 0 && st.toast[0])
        ? st.toast
        : "[1-4] Labs  [Space] Play/Pause  [N] Step  [R] Reset  [S] Save BMP  [Q] Quit";
    char right_msg[36];
    if (st.lab == LAB_SAND) {
        ag_scpy(right_msg, "160x100 Cells: ", (int)sizeof(right_msg));
        int k = ag_slen(right_msg);
        ag_int_str(right_msg + k, (long)st.sand_particles);
    } else if (st.lab == LAB_CLOTH) {
        ag_scpy(right_msg, "14x9 Grid  Links: ", (int)sizeof(right_msg));
        int k = ag_slen(right_msg);
        ag_int_str(right_msg + k, (long)st.cloth_intact_cnt);
    } else if (st.lab == LAB_SPHERES) {
        ag_scpy(right_msg, "16 Spheres  Hits: ", (int)sizeof(right_msg));
        int k = ag_slen(right_msg);
        ag_int_str(right_msg + k, (long)st.sphere_hits);
    } else {
        ag_scpy(right_msg, "N-Body  Bodies: ", (int)sizeof(right_msg));
        int k = ag_slen(right_msg);
        ag_int_str(right_msg + k, (long)st.nb_active_cnt);
    }
    ag_statusbar(left_msg, right_msg);

    if (st.toast_timer > 0) --st.toast_timer;
    if (st.capture_flash > 0) --st.capture_flash;

    return keep_running;
}

/* ---- Initialize Default Studio State ---- */
static void vp_init_all(void) {
    vu_memset(&st, 0, sizeof(st));
    st.lab = LAB_SAND;
    st.paused = 0;
    st.fps = 60;

    st.sand_brush = BRUSH_SAND;
    st.sand_brush_sz = 5;
    st.sand_gravity = 60;
    st.sand_preset = 0;
    st.sand_faucet = 0;

    st.cloth_gravity = 55;
    st.cloth_wind = 24;
    st.cloth_stiff = 6;
    st.cloth_tear_mode = 0;
    st.cloth_preset = 0;

    st.sphere_gravity = 15;
    st.sphere_bounce = 96;
    st.sphere_cue_spd = 70;
    st.sphere_preset = 0;

    st.nb_gravity = 50;
    st.nb_star_mass = 50;
    st.nb_trail_len = 52;
    st.nb_preset = 0;
    st.nb_show_trails = 1;
    st.nb_show_vectors = 0;

    nbody_init_starfield();
    sand_load_preset(0);
    cloth_init(0);
    sphere_init(0);
    nbody_init(0);
}

/* ---- CLI Help & Offscreen Self-Test ---- */
static void vp_print_usage(void) {
    vibe_print("VibePhysics — Real-Time 4-Mode 2D Physics & Cellular Sandbox Studio (640x360)\n");
    vibe_print("Usage: vibephysics [--help | --self-test]\n\n");
    vibe_print("Modes:\n");
    vibe_print("  (default)    Launch interactive 640x360 4-mode physics studio\n");
    vibe_print("  --help       Print this usage message and exit\n");
    vibe_print("  --self-test  Step 30 frames of all 4 labs, save test BMP, exit 0\n\n");
    vibe_print("Interactive Controls:\n");
    vibe_print("  1..4         Switch Lab: 1=Falling Sand, 2=Verlet Cloth,\n");
    vibe_print("               3=Elastic Spheres, 4=N-Body Gravity\n");
    vibe_print("  Space        Play / Pause simulation\n");
    vibe_print("  N            Single-step simulation by 1 frame\n");
    vibe_print("  R            Reset active lab to current preset\n");
    vibe_print("  S            Export viewport as 24-bit BMP (/home/user/vibephysics.bmp)\n");
    vibe_print("  T            Toggle Cloth Impulse / Tear mode (Lab 2)\n");
    vibe_print("  [ / ]        Decrease / Increase Gravity in active lab\n");
    vibe_print("  - / +        Decrease / Increase Brush Size (Lab 1) or Wind (Lab 2)\n");
    vibe_print("  Q / Esc      Quit cleanly\n");
}

static int vp_verify_viewport_nonuniform(void) {
    unsigned first = ag_fb[VP_Y * AG_W + VP_X];
    int diff = 0;
    for (int y = 0; y < VP_H; y += 6) {
        const unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = 0; x < VP_W; x += 10) {
            if (row[x] != first) ++diff;
        }
    }
    return diff >= 24;
}

static int vp_run_self_test(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vibephysics: alloc fb failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("vibephysics: alloc scratch failed\n");
            return 1;
        }
    }

    vp_init_all();
    int dummy_step = 0, dummy_save = 0;

    /* 1. Falling Sand Alchemy: 30 frames + brush pour + alchemy check */
    st.lab = LAB_SAND;
    sand_paint_brush(80, 20, BRUSH_SAND, 6);
    sand_paint_brush(112, 55, BRUSH_WATER, 4);
    for (int f = 0; f < 30; ++f) vp_step_active_lab();
    sand_render();
    if (!vp_verify_viewport_nonuniform() || st.sand_particles < 100) {
        vibe_print("vibephysics: sand self-test failed\n");
        return 1;
    }

    /* 2. Verlet Cloth & Rope: 30 frames + impulse + tear check */
    st.lab = LAB_CLOTH;
    int y_before = cloth_nodes[(CLOTH_ROWS - 1) * CLOTH_COLS + 6].y;
    for (int f = 0; f < 30; ++f) {
        if (f == 10) cloth_click(VP_W / 2, 120);
        vp_step_active_lab();
    }
    int y_after = cloth_nodes[(CLOTH_ROWS - 1) * CLOTH_COLS + 6].y;
    cloth_render();
    if (!vp_verify_viewport_nonuniform() || y_after == y_before) {
        vibe_print("vibephysics: cloth self-test failed\n");
        return 1;
    }

    /* 3. Elastic Spheres: 30 frames + collision & cue launch check */
    st.lab = LAB_SPHERES;
    for (int f = 0; f < 30; ++f) {
        if (f == 20) sphere_launch_cue(60, 210);
        vp_step_active_lab();
    }
    sphere_render();
    if (!vp_verify_viewport_nonuniform() || st.sphere_hits == 0u) {
        vibe_print("vibephysics: spheres self-test failed\n");
        return 1;
    }

    /* 4. N-Body Gravity: 30 frames + spawn orbiting planet + trails check */
    st.lab = LAB_NBODY;
    int px_before = bodies[1].x;
    nbody_spawn_planet(VP_W / 2 + 70, VP_H / 2 - 40);
    for (int f = 0; f < 30; ++f) vp_step_active_lab();
    vp_draw_ui(0, -1, -1, &dummy_step, &dummy_save);
    nbody_render();
    if (!vp_verify_viewport_nonuniform() || bodies[1].x == px_before || st.nb_active_cnt < 8) {
        vibe_print("vibephysics: nbody self-test failed\n");
        return 1;
    }

    /* Export 24-bit test BMP to /home/user/vibephysics-test.bmp */
    const char *test_bmp = "/home/user/vibephysics-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, VP_X, VP_Y, VP_W, VP_H);
    if (rc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibephysics: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibephysics: bmp export failed\n");
        return 1;
    }

    vibe_print("vibephysics: OK\n");
    return 0;
}

/* ---- Adjust Gravity Helper for '[' and ']' Keys ---- */
static void vp_nudge_gravity(int delta) {
    if (st.lab == LAB_SAND) {
        st.sand_gravity = ag_clamp(st.sand_gravity + delta, 0, 100);
    } else if (st.lab == LAB_CLOTH) {
        st.cloth_gravity = ag_clamp(st.cloth_gravity + delta, 0, 100);
    } else if (st.lab == LAB_SPHERES) {
        st.sphere_gravity = ag_clamp(st.sphere_gravity + delta, 0, 100);
    } else {
        st.nb_gravity = ag_clamp(st.nb_gravity + delta, 10, 100);
    }
}

/* ---- Main Entry Point ---- */
int main(int argc, char **argv) {
    if (argc > 1) {
        if (vu_strcmp(argv[1], "--help") == 0 || vu_strcmp(argv[1], "-h") == 0) {
            vp_print_usage();
            return 0;
        }
        if (vu_strcmp(argv[1], "--self-test") == 0) {
            return vp_run_self_test();
        }
        vibe_print("vibephysics: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        vp_print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibephysics: failed to initialize 640x360 canvas\n");
        return 1;
    }

    vp_init_all();

    unsigned long fps_ms = (unsigned long)vibe_clock_ms();
    int fps_frames = 0;
    int running = 1;

    while (running) {
        unsigned long frame_start = (unsigned long)vibe_clock_ms();
        int want_step = 0;
        int want_save = 0;

        /* Drain pending keyboard events */
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k >= '1' && k <= '4') {
                vp_select_lab((int)(k - '1'));
            } else if (k == ' ') {
                st.paused = !st.paused;
            } else if (k == 'n' || k == 'N') {
                want_step = 1;
            } else if (k == 'r' || k == 'R') {
                vp_reset_active_lab();
            } else if (k == 's' || k == 'S') {
                want_save = 1;
            } else if (k == 't' || k == 'T') {
                if (st.lab == LAB_CLOTH) {
                    st.cloth_tear_mode = !st.cloth_tear_mode;
                    vp_set_toast(st.cloth_tear_mode ? "Cloth: TEAR mode" : "Cloth: IMPULSE mode", 70);
                } else if (st.lab == LAB_NBODY) {
                    st.nb_show_trails = !st.nb_show_trails;
                }
            } else if (k == '[') {
                vp_nudge_gravity(-5);
            } else if (k == ']') {
                vp_nudge_gravity(5);
            } else if (k == '-') {
                if (st.lab == LAB_SAND) st.sand_brush_sz = ag_clamp(st.sand_brush_sz - 1, 1, 12);
                else if (st.lab == LAB_CLOTH) st.cloth_wind = ag_clamp(st.cloth_wind - 10, -100, 100);
                else if (st.lab == LAB_SPHERES) st.sphere_bounce = ag_clamp(st.sphere_bounce - 5, 10, 100);
                else st.nb_star_mass = ag_clamp(st.nb_star_mass - 5, 20, 100), nbody_update_star_masses();
            } else if (k == '+' || k == '=') {
                if (st.lab == LAB_SAND) st.sand_brush_sz = ag_clamp(st.sand_brush_sz + 1, 1, 12);
                else if (st.lab == LAB_CLOTH) st.cloth_wind = ag_clamp(st.cloth_wind + 10, -100, 100);
                else if (st.lab == LAB_SPHERES) st.sphere_bounce = ag_clamp(st.sphere_bounce + 5, 10, 100);
                else st.nb_star_mass = ag_clamp(st.nb_star_mass + 5, 20, 100), nbody_update_star_masses();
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

        if (clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
            vp_handle_viewport_click(mx, my);
        }

        /* Draw Studio Chrome + Controls and process UI interactions */
        if (!vp_draw_ui(clicked, mx, my, &want_step, &want_save)) {
            break;
        }

        /* Step simulation */
        if (want_step) {
            st.paused = 1;
            vp_step_active_lab();
            vp_set_toast("Stepped 1 frame", 55);
        } else if (!st.paused) {
            vp_step_active_lab();
        }

        /* Render active physics viewport */
        vp_render_active_lab();

        /* Export BMP after rendering latest viewport frame */
        if (want_save) {
            vp_export_bmp();
            int ig_step = 0, ig_save = 0;
            vp_draw_ui(0, -1, -1, &ig_step, &ig_save);
        }

        /* Present 640x360 canvas */
        if (ag_present() < 0) break;

        /* Live FPS measurement over 500ms windows */
        ++fps_frames;
        unsigned long now_ms = (unsigned long)vibe_clock_ms();
        unsigned long fps_dt = now_ms - fps_ms;
        if (fps_dt >= 500ul) {
            st.fps = (int)(((unsigned long)fps_frames * 1000ul) / fps_dt);
            if (st.fps > 999) st.fps = 999;
            fps_frames = 0;
            fps_ms = now_ms;
        }

        /* Smooth ~60 FPS cooperative pacing */
        unsigned long elapsed = now_ms - frame_start;
        if (elapsed < 16ul) {
            vibe_sleep((unsigned)(16ul - elapsed));
        } else {
            vibe_sleep(0u);
        }
    }

    return 0;
}
