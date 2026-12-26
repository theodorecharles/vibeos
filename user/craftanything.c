/* CraftAnything — Multi-Domain Procedural Asset & Mini-Creator Studio
 * Native VibeOS x86-64 ELF64 graphical application (640x360, pure integer math).
 *
 * 6 Procedural Asset Generators:
 *   1. Pixel Sprites        (symmetric 16x16 ships/creatures/artifacts/mechs + shading & outline)
 *   2. Planet / Terrain Map (2D fBm island heightmap, biomes, hillshade + 3D globe view)
 *   3. Dungeon Blueprint    (rooms+corridors, DFS maze, citadel, cavern + BFS path + ASCII export)
 *   4. Synth SFX Patch      (retro Laser/Coin/Explode/Powerup DSP + oscilloscope + WAV export)
 *   5. Geometric Emblem     (heraldic/tech/crest/orbital vector icon badge + multi-size preview)
 *   6. Color Theme/Palette  (VibeOS/ArtCraft dark/light semantic UI token studio + live mockup)
 */

#include "art_gfx.h"
#include "vibe_util.h"

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef unsigned long long u64;

/* =========================================================================
 * Constants & Studio Layout Geometry (640 x 360)
 * ========================================================================= */

enum {
    GEN_SPRITE  = 0,
    GEN_PLANET  = 1,
    GEN_DUNGEON = 2,
    GEN_SFX     = 3,
    GEN_EMBLEM  = 4,
    GEN_THEME   = 5,
    GEN_COUNT   = 6
};

#define STAGE_PANEL_X 8
#define STAGE_PANEL_Y 52
#define STAGE_PANEL_W 416
#define STAGE_PANEL_H 286

#define VP_X 16
#define VP_Y 74
#define VP_W 400
#define VP_H 240

#define INSP_X 430
#define INSP_Y 52
#define INSP_W 202
#define INSP_H 286

#define MAP_W 200
#define MAP_H 120

#define DG_W 49
#define DG_H 29
#define DG_MAX_ROOMS 20

#define SFX_MAX_SAMPLES 32768u

enum {
    TILE_VOID     = 0,
    TILE_WALL     = 1,
    TILE_FLOOR    = 2,
    TILE_CORRIDOR = 3,
    TILE_DOOR     = 4,
    TILE_START    = 5,
    TILE_EXIT     = 6,
    TILE_TREASURE = 7,
    TILE_WATER    = 8
};

/* =========================================================================
 * Deterministic Pure-Integer PRNG & 2D Smooth Noise
 * ========================================================================= */

typedef struct {
    u32 s;
} Rng;

static u32 rng_mix(u32 x) {
    x += 0x9e3779b9u;
    x = (x ^ (x >> 16)) * 0x85ebca6bu;
    x = (x ^ (x >> 13)) * 0xc2b2ae35u;
    return x ^ (x >> 16);
}

static void rng_seed(Rng *r, u32 seed) {
    r->s = rng_mix(seed ? seed : 1u);
    if (!r->s) r->s = 0x243f6a88u;
}

static u32 rng_next(Rng *r) {
    u32 x = r->s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    r->s = x;
    return rng_mix(x);
}

static int rng_range(Rng *r, int lo, int hi) {
    if (hi <= lo) return lo;
    return lo + (int)(rng_next(r) % (u32)(hi - lo + 1));
}

static u32 hash2d(int x, int y, u32 seed) {
    u32 h = (u32)x * 374761393u + (u32)y * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

/* 8.8 fixed-point 2D value noise with cubic smoothstep -> 0..255 */
static int noise2d_fp(int x8, int y8, u32 seed) {
    int xi = x8 >> 8;
    int yi = y8 >> 8;
    int xf = x8 & 255;
    int yf = y8 & 255;
    int u = (xf * xf * (768 - 2 * xf)) >> 16;
    int v = (yf * yf * (768 - 2 * yf)) >> 16;
    int n00 = (int)(hash2d(xi,     yi,     seed) & 255u);
    int n10 = (int)(hash2d(xi + 1, yi,     seed) & 255u);
    int n01 = (int)(hash2d(xi,     yi + 1, seed) & 255u);
    int n11 = (int)(hash2d(xi + 1, yi + 1, seed) & 255u);
    int nx0 = n00 + (((n10 - n00) * u) >> 8);
    int nx1 = n01 + (((n11 - n01) * u) >> 8);
    return nx0 + (((nx1 - nx0) * v) >> 8);
}

static int fbm2d_fp(int x8, int y8, u32 seed, int octaves, int ridged) {
    int total = 0;
    int amp = 128;
    int norm = 0;
    int freq_x = x8;
    int freq_y = y8;
    for (int o = 0; o < octaves; ++o) {
        int n = noise2d_fp(freq_x, freq_y, seed + (u32)o * 1013u);
        if (ridged) {
            int d = 128 - ag_abs(n - 128);
            n = (d * d) >> 6;
            if (n > 255) n = 255;
        }
        total += (n * amp) >> 8;
        norm += amp;
        freq_x <<= 1;
        freq_y <<= 1;
        amp >>= 1;
        if (amp < 4) break;
    }
    return norm > 0 ? ag_clamp((total * 255) / norm, 0, 255) : 128;
}

/* =========================================================================
 * String Formatting & Color Utilities
 * ========================================================================= */

static int s_append(char *dst, int pos, int cap, const char *src) {
    while (src && *src && pos < cap - 1) dst[pos++] = *src++;
    dst[pos] = 0;
    return pos;
}

static int s_append_int(char *dst, int pos, int cap, long val) {
    char tmp[24];
    ag_int_str(tmp, val);
    return s_append(dst, pos, cap, tmp);
}

static int s_append_hex6(char *dst, int pos, int cap, unsigned rgb) {
    static const char hx[] = "0123456789ABCDEF";
    if (pos < cap - 1) dst[pos++] = '#';
    for (int shift = 20; shift >= 0 && pos < cap - 1; shift -= 4) {
        dst[pos++] = hx[(rgb >> shift) & 15u];
    }
    dst[pos] = 0;
    return pos;
}

static unsigned rgb_shift_hue(unsigned rgb, int hue_deg) {
    if ((hue_deg % 360) == 0) return rgb & 0xffffffu;
    int r = (int)((rgb >> 16) & 255u);
    int g = (int)((rgb >> 8) & 255u);
    int b = (int)(rgb & 255u);
    int mx = ag_max(r, ag_max(g, b));
    int mn = ag_min(r, ag_min(g, b));
    int d = mx - mn;
    if (d == 0) return rgb & 0xffffffu;
    int h = 0;
    if (mx == r)      h = (60 * (g - b)) / d;
    else if (mx == g) h = 120 + (60 * (b - r)) / d;
    else              h = 240 + (60 * (r - g)) / d;
    if (h < 0) h += 360;
    int s = (mx > 0) ? (d * 255) / mx : 0;
    return ag_hsv(h + hue_deg, s, mx);
}

static unsigned rgb_shade(unsigned rgb, int mul256) {
    int r = (((int)((rgb >> 16) & 255u)) * mul256) >> 8;
    int g = (((int)((rgb >> 8) & 255u)) * mul256) >> 8;
    int b = (((int)(rgb & 255u)) * mul256) >> 8;
    return ag_rgb(r, g, b);
}

static int rgb_luma(unsigned rgb) {
    int r = (int)((rgb >> 16) & 255u);
    int g = (int)((rgb >> 8) & 255u);
    int b = (int)(rgb & 255u);
    return (299 * r + 587 * g + 114 * b) / 1000;
}

/* Scanline polygon rasterizer (clipped to clip rectangle) */
static void ag_fill_poly_clip(const int *vx, const int *vy, int n, unsigned rgb,
                              int cx0, int cy0, int cx1, int cy1) {
    if (n < 3 || n > 64) return;
    int min_y = vy[0], max_y = vy[0];
    for (int i = 1; i < n; ++i) {
        if (vy[i] < min_y) min_y = vy[i];
        if (vy[i] > max_y) max_y = vy[i];
    }
    if (min_y < cy0) min_y = cy0;
    if (max_y > cy1 - 1) max_y = cy1 - 1;
    if (min_y < 0) min_y = 0;
    if (max_y >= AG_H) max_y = AG_H - 1;
    int nodes[64];
    rgb &= 0xffffffu;
    for (int y = min_y; y <= max_y; ++y) {
        int count = 0;
        int j = n - 1;
        for (int i = 0; i < n; ++i) {
            int yi = vy[i], yj = vy[j];
            if ((yi < y && yj >= y) || (yj < y && yi >= y)) {
                int x = vx[i] + ((y - yi) * (vx[j] - vx[i])) / (yj - yi);
                if (count < 64) nodes[count++] = x;
            }
            j = i;
        }
        for (int i = 1; i < count; ++i) {
            int key = nodes[i];
            int k = i - 1;
            while (k >= 0 && nodes[k] > key) {
                nodes[k + 1] = nodes[k];
                --k;
            }
            nodes[k + 1] = key;
        }
        unsigned *row = ag_fb + y * AG_W;
        for (int i = 0; i + 1 < count; i += 2) {
            int xa = nodes[i];
            int xb = nodes[i + 1];
            if (xa < cx0) xa = cx0;
            if (xb > cx1 - 1) xb = cx1 - 1;
            if (xa < 0) xa = 0;
            if (xb >= AG_W) xb = AG_W - 1;
            for (int x = xa; x <= xb; ++x) row[x] = rgb;
        }
    }
}

static void ag_stroke_poly(const int *vx, const int *vy, int n, int thickness, unsigned rgb) {
    if (n < 2) return;
    for (int i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        ag_thick_line(vx[i], vy[i], vx[j], vy[j], thickness, rgb);
    }
}

/* =========================================================================
 * Studio State & Domain Data Buffers (Static BSS, Zero Stack Bloat)
 * ========================================================================= */

typedef struct {
    int mode;            /* GEN_SPRITE .. GEN_THEME */
    int preset[GEN_COUNT];
    u32 seed;
    int complexity;      /* 1..100 */
    int style;           /* 0..100 */
    int hue_shift;       /* 0..359 */
    int opt_a[GEN_COUNT];/* domain toggle 1 */
    int opt_b[GEN_COUNT];/* domain toggle 2 */
    int editing_seed;
    int selected_swatch;
    char status_msg[64];
    char last_saved[64];
} StudioState;

static StudioState st;

static const char *const GEN_TAB_NAMES[GEN_COUNT] = {
    "1:SPRITE", "2:PLANET", "3:DUNGEON", "4:SFX", "5:EMBLEM", "6:THEME"
};

static const unsigned GEN_ACCENTS[GEN_COUNT] = {
    0x38bdf8u, /* Sprite: Cyan */
    0x22c55eu, /* Planet: Emerald */
    0xf59e0bu, /* Dungeon: Amber */
    0xec4899u, /* SFX: Magenta */
    0xa855f7u, /* Emblem: Violet */
    0x14b8a6u  /* Theme: Teal */
};

static const char *const PRESET_NAMES[GEN_COUNT][4] = {
    { "STARSHIP", "CREATURE", "ARTIFACT", "MECH BOT" },
    { "ISLAND",   "PANGEA",   "ARCHIPEL", "CRATER"   },
    { "ROOMS",    "LABYRINTH","CITADEL",  "CAVERN"   },
    { "LASER",    "COIN",     "EXPLODE",  "POWERUP"  },
    { "SHIELD",   "HEX TECH", "CREST",    "ORBITAL"  },
    { "CYBER",    "SUNSET",   "FOREST",   "MONO"     }
};

static const char *const OPT_A_LABELS[GEN_COUNT] = {
    "OUTLINE", "CLOUDS", "BFS PATH", "ECHO FX", "GLOW", "LIGHT UI"
};

static const char *const OPT_B_LABELS[GEN_COUNT] = {
    "8x SHEET", "3D GLOBE", "TORCH", "22 KHZ", "6x SHEET", "POSTER"
};

/* Procedural Codename Generator */
static void make_codename(char *out, int cap, int mode, int preset, u32 seed) {
    static const char *const ADJ[16] = {
        "NOVA", "ASTRAL", "IRON", "SOLAR", "PRISM", "HYPER", "ECHO", "NEON",
        "APEX", "CRYO", "EMBER", "VELVET", "VOID", "COBALT", "GOLD", "PULSE"
    };
    static const char *const NOUNS[GEN_COUNT][4] = {
        { "VIPER",   "SPRITE",   "RELIC",    "SENTINEL" },
        { "ATOLL",   "CONTINENT","REEF",     "CALDERA"  },
        { "CRYPT",   "MAZE",     "BASTION",  "GROTTO"   },
        { "BEAM",    "CHIME",    "BLAST",    "SURGE"    },
        { "AEGIS",   "NEXUS",    "SIGIL",    "ORBIT"    },
        { "STUDIO",  "DUSK",     "CANOPY",   "SLATE"    }
    };
    Rng r;
    rng_seed(&r, seed ^ ((u32)mode * 2654435761u) ^ ((u32)preset * 97u));
    int pos = 0;
    pos = s_append(out, pos, cap, ADJ[rng_next(&r) & 15u]);
    pos = s_append(out, pos, cap, " ");
    pos = s_append(out, pos, cap, NOUNS[mode % GEN_COUNT][preset & 3]);
}

/* =========================================================================
 * GENERATOR 1: PIXEL SPRITES (16x16 Symmetric Procedural Pixel Art)
 * ========================================================================= */

typedef struct {
    u8 mask[16][16];      /* 0=empty 1=outline 2=body 3=trim 4=accent/eye/cockpit */
    unsigned px[16][16];  /* RGB color or 0xFF000000u transparent */
    unsigned pal[6];      /* outline, shadow, base, highlight, trim, glow */
    int filled_count;
    int outline_count;
} Sprite16;

static Sprite16 g_sprite;

/* Half-width (x = 0..7) role templates for 16x16 sprites:
 * 0=empty border, 1=optional wing/limb, 2=body chance, 3=core spine, 4=accent, 5=glow */
static const u8 SPR_TMPL[4][16][8] = {
    /* 0: STARSHIP */
    {
        {0,0,0,0,0,0,0,0},
        {0,0,0,0,0,0,0,2},
        {0,0,0,0,0,0,2,3},
        {0,0,0,0,0,1,2,3},
        {0,0,0,0,0,1,3,4},
        {0,0,0,0,1,2,3,4},
        {0,0,0,1,1,2,3,3},
        {0,0,1,1,2,2,3,3},
        {0,1,1,2,2,3,3,3},
        {0,1,2,2,2,3,3,3},
        {0,1,2,1,2,3,3,2},
        {0,1,1,0,1,2,3,2},
        {0,0,1,0,0,5,2,5},
        {0,0,0,0,0,5,0,5},
        {0,0,0,0,0,0,0,0},
        {0,0,0,0,0,0,0,0}
    },
    /* 1: CREATURE */
    {
        {0,0,0,0,0,0,0,0},
        {0,0,0,1,1,0,0,0},
        {0,0,1,1,2,1,1,1},
        {0,0,1,2,2,2,3,3},
        {0,0,1,2,3,3,3,3},
        {0,0,1,2,3,4,3,3},
        {0,0,1,2,3,4,3,3},
        {0,1,1,2,3,3,3,3},
        {0,1,2,2,3,3,5,5},
        {0,1,1,2,3,3,5,5},
        {0,0,1,2,2,3,5,5},
        {0,0,0,1,2,2,3,2},
        {0,0,0,1,2,1,0,0},
        {0,0,1,1,1,0,0,0},
        {0,0,0,0,0,0,0,0},
        {0,0,0,0,0,0,0,0}
    },
    /* 2: ARTIFACT (Gem / Blade / Crest) */
    {
        {0,0,0,0,0,0,0,0},
        {0,0,0,0,0,0,1,2},
        {0,0,0,0,0,1,2,3},
        {0,0,0,0,1,2,3,3},
        {0,0,0,1,2,3,4,4},
        {0,0,1,2,3,4,4,4},
        {0,1,1,2,3,4,5,5},
        {0,1,2,2,3,4,5,5},
        {0,1,1,2,3,4,5,5},
        {0,0,1,2,3,3,4,4},
        {0,0,0,1,2,2,3,3},
        {0,0,0,0,1,1,3,3},
        {0,0,0,0,1,2,3,2},
        {0,0,0,0,0,1,2,1},
        {0,0,0,0,0,0,0,0},
        {0,0,0,0,0,0,0,0}
    },
    /* 3: MECH BOT */
    {
        {0,0,0,0,0,0,0,0},
        {0,0,0,0,1,0,0,0},
        {0,0,0,0,1,2,2,2},
        {0,0,0,0,2,3,3,3},
        {0,0,0,0,2,4,4,4},
        {0,1,2,2,2,3,3,3},
        {0,1,2,2,3,3,3,3},
        {0,1,2,1,3,3,5,5},
        {0,1,1,1,2,3,3,3},
        {0,0,1,0,2,3,3,3},
        {0,0,0,0,2,2,2,2},
        {0,0,0,0,2,2,0,0},
        {0,0,0,1,2,2,0,0},
        {0,0,0,2,2,2,0,0},
        {0,0,0,0,0,0,0,0},
        {0,0,0,0,0,0,0,0}
    }
};

static void generate_sprite(Sprite16 *sp, int preset, u32 seed, int complexity,
                            int style, int hue_shift, int use_outline) {
    Rng r;
    rng_seed(&r, seed ^ ((u32)preset * 0x517cc1b7u) ^ 0x1337c0deu);
    vu_memset(sp, 0, sizeof(*sp));

    int base_hue = (int)(rng_next(&r) % 360u) + hue_shift;
    int sat = ag_clamp(135 + (complexity * 95) / 100, 90, 240);
    int trim_hue = base_hue + 35 + ((style * 145) / 100);
    int glow_hue = base_hue + 175 + rng_range(&r, -25, 25);

    unsigned c_base = ag_hsv(base_hue, sat, 205);
    unsigned c_hi   = ag_hsv(base_hue - 14, ag_max(sat - 45, 30), 252);
    unsigned c_sh   = ag_hsv(base_hue + 18, ag_min(sat + 25, 255), 118);
    unsigned c_out  = ag_hsv(base_hue + 22, ag_min(sat + 15, 220), 42);
    unsigned c_trim = ag_hsv(trim_hue, ag_min(sat + 10, 235), 215);
    unsigned c_glow = ag_hsv(glow_hue, 225, 255);

    sp->pal[0] = c_out;
    sp->pal[1] = c_sh;
    sp->pal[2] = c_base;
    sp->pal[3] = c_hi;
    sp->pal[4] = c_trim;
    sp->pal[5] = c_glow;

    int p_opt  = ag_clamp(18 + (complexity * 62) / 100, 10, 88);
    int p_body = ag_clamp(48 + (complexity * 38) / 100, 35, 92);
    int quad_sym = (preset == 2 && style >= 60) || (style >= 88);

    int y_end = quad_sym ? 8 : 15;
    for (int y = 1; y < y_end; ++y) {
        for (int x = 1; x < 8; ++x) {
            u8 t = SPR_TMPL[preset & 3][y][x];
            u8 v = 0;
            if (t == 1) {
                if (rng_range(&r, 0, 99) < p_opt) v = (rng_range(&r, 0, 99) < 35) ? 3 : 2;
            } else if (t == 2) {
                if (rng_range(&r, 0, 99) < p_body) v = (rng_range(&r, 0, 99) < 28) ? 3 : 2;
            } else if (t == 3) {
                v = (rng_range(&r, 0, 99) < 12) ? 3 : 2;
            } else if (t == 4) {
                v = 4;
            } else if (t == 5) {
                v = (rng_range(&r, 0, 99) < 65 + complexity / 4) ? 4 : 3;
            }
            sp->mask[y][x] = v;
        }
    }

    /* Optional style silhouette expansion or slimming */
    if (style > 55) {
        for (int y = 2; y < y_end - 1; ++y) {
            for (int x = 2; x < 7; ++x) {
                if (sp->mask[y][x] == 0 && sp->mask[y][x + 1] >= 2 &&
                    rng_range(&r, 0, 99) < (style - 50)) {
                    sp->mask[y][x] = 3;
                }
            }
        }
    }

    /* Remove isolated floating single pixels on the left half */
    for (int y = 1; y < y_end; ++y) {
        for (int x = 1; x < 8; ++x) {
            if (sp->mask[y][x] >= 2) {
                int nb = (sp->mask[y - 1][x] >= 2) + (sp->mask[y + 1][x] >= 2) +
                         (sp->mask[y][x - 1] >= 2) + ((x < 7) ? (sp->mask[y][x + 1] >= 2) : 1);
                if (nb == 0) sp->mask[y][x] = 0;
            }
        }
    }

    /* Mirror horizontally (and vertically if 4-way symmetry active) */
    if (quad_sym) {
        for (int y = 1; y < 8; ++y)
            for (int x = 1; x < 8; ++x)
                sp->mask[15 - y][x] = sp->mask[y][x];
    }
    for (int y = 1; y < 15; ++y)
        for (int x = 1; x < 8; ++x)
            sp->mask[y][15 - x] = sp->mask[y][x];

    /* 4-neighbor crisp outline */
    if (use_outline) {
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < 16; ++x) {
                if (sp->mask[y][x] != 0) continue;
                int adj = (y > 0  && sp->mask[y - 1][x] >= 2) ||
                          (y < 15 && sp->mask[y + 1][x] >= 2) ||
                          (x > 0  && sp->mask[y][x - 1] >= 2) ||
                          (x < 15 && sp->mask[y][x + 1] >= 2);
                if (adj) sp->mask[y][x] = 1;
            }
        }
    }

    /* Directional 2.5D shading & colorization */
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            u8 m = sp->mask[y][x];
            if (m == 0) {
                sp->px[y][x] = 0xff000000u;
                continue;
            }
            if (m == 1) {
                sp->px[y][x] = c_out;
                sp->outline_count++;
                continue;
            }
            sp->filled_count++;
            int top_open = (y == 0 || sp->mask[y - 1][x] < 2);
            int left_open = (x == 0 || sp->mask[y][x - 1] < 2);
            int bot_open = (y == 15 || sp->mask[y + 1][x] < 2);
            int right_open = (x == 15 || sp->mask[y][x + 1] < 2);
            unsigned col = c_base;
            if (m == 4) {
                col = (top_open || left_open) ? ag_blend(c_glow, 0xffffffu, 110) : c_glow;
            } else if (m == 3) {
                col = c_trim;
                if (top_open || left_open) col = ag_blend(col, 0xffffffu, 75);
                else if (bot_open || right_open) col = rgb_shade(col, 175);
            } else {
                if (top_open && left_open) col = ag_blend(c_hi, 0xffffffu, 60);
                else if (top_open || left_open) col = c_hi;
                else if (bot_open || right_open) col = c_sh;
                else {
                    /* Subtle vertical fuselage/body depth gradient */
                    int g = 255 - (y * 55) / 16;
                    col = ag_blend(c_sh, c_base, ag_clamp(g, 90, 255));
                }
            }
            sp->px[y][x] = col;
        }
    }
}

static void draw_sprite_scaled(const Sprite16 *sp, int x0, int y0, int scale, int grid) {
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 16; ++x) {
            unsigned c = sp->px[y][x];
            if (c != 0xff000000u) {
                ag_rect(x0 + x * scale, y0 + y * scale, scale, scale, c);
            }
            if (grid && scale >= 8) {
                ag_frame(x0 + x * scale, y0 + y * scale, scale, scale, 0x192233u);
            }
        }
    }
}

static void draw_checker(int x, int y, int w, int h, int cell) {
    for (int j = 0; j < h; j += cell) {
        int rh = ag_min(cell, h - j);
        for (int i = 0; i < w; i += cell) {
            int rw = ag_min(cell, w - i);
            unsigned c = (((i / cell) + (j / cell)) & 1) ? 0x131926u : 0x0e131eu;
            ag_rect(x + i, y + j, rw, rh, c);
        }
    }
}

static int render_sprite_stage(int clicked, int mx, int my) {
    int changed = 0;
    if (st.opt_b[GEN_SPRITE]) {
        /* 8x Sprite Sheet (4x2 variants) */
        draw_checker(VP_X + 1, VP_Y + 1, VP_W - 2, VP_H - 2, 10);
        for (int idx = 0; idx < 8; ++idx) {
            int col = idx & 3;
            int row = idx >> 2;
            int bx = VP_X + 14 + col * 95;
            int by = VP_Y + 12 + row * 112;
            u32 vseed = st.seed + (u32)idx;
            Sprite16 tmp;
            generate_sprite(&tmp, st.preset[GEN_SPRITE], vseed, st.complexity,
                            st.style, st.hue_shift, st.opt_a[GEN_SPRITE]);
            int sel = (idx == 0);
            ag_panel(bx, by, 86, 102, 0x0d121du, sel ? GEN_ACCENTS[GEN_SPRITE] : AG_BORDER);
            draw_sprite_scaled(&tmp, bx + 11, by + 6, 4, 0);
            char lbl[16];
            int p = 0;
            p = s_append(lbl, p, 16, "#");
            s_append_int(lbl, p, 16, (long)vseed);
            ag_text_clip(bx + 8, by + 84, 72, lbl, sel ? AG_ACCENT : AG_MUTED);
            if (clicked && ag_hit(mx, my, bx, by, 86, 102) && !sel) {
                st.seed = vseed;
                changed = 1;
            }
        }
        return changed;
    }

    /* Hero 12x view + Scale Strip + Palette + 3 Clickable Variants */
    draw_checker(VP_X + 12, VP_Y + 24, 192, 192, 12);
    ag_frame(VP_X + 11, VP_Y + 23, 194, 194, AG_BORDER2);
    draw_sprite_scaled(&g_sprite, VP_X + 12, VP_Y + 24, 12, 1);

    /* Right side info inside stage */
    int rx = VP_X + 216;
    ag_text(rx, VP_Y + 12, "ACTUAL SCALES", AG_MUTED);
    ag_panel(rx, VP_Y + 24, 174, 76, 0x0d121du, AG_BORDER);
    draw_checker(rx + 6, VP_Y + 30, 64, 64, 8);
    draw_sprite_scaled(&g_sprite, rx + 6, VP_Y + 30, 4, 0);
    ag_text(rx + 78, VP_Y + 32, "4X 64PX", AG_MUTED);
    draw_checker(rx + 78, VP_Y + 46, 32, 32, 4);
    draw_sprite_scaled(&g_sprite, rx + 78, VP_Y + 46, 2, 0);
    ag_text(rx + 122, VP_Y + 48, "2X", AG_MUTED);
    draw_checker(rx + 122, VP_Y + 62, 16, 16, 4);
    draw_sprite_scaled(&g_sprite, rx + 122, VP_Y + 62, 1, 0);
    ag_text(rx + 144, VP_Y + 66, "1X", AG_MUTED);

    /* Palette strip */
    ag_text(rx, VP_Y + 108, "SPRITE PALETTE", AG_MUTED);
    for (int i = 0; i < 6; ++i) {
        ag_swatch(rx + i * 29, VP_Y + 120, 24, g_sprite.pal[i], 0, 0, 0, 0);
    }

    /* 3 Clickable Seed Variants */
    ag_text(rx, VP_Y + 154, "CLICK VARIANT", AG_MUTED);
    for (int i = 0; i < 3; ++i) {
        u32 vseed = st.seed + (u32)(i + 1);
        int bx = rx + i * 59;
        int by = VP_Y + 166;
        Sprite16 tmp;
        generate_sprite(&tmp, st.preset[GEN_SPRITE], vseed, st.complexity,
                        st.style, st.hue_shift, st.opt_a[GEN_SPRITE]);
        ag_panel(bx, by, 54, 62, 0x0d121du, AG_BORDER);
        draw_sprite_scaled(&tmp, bx + 3, by + 3, 3, 0);
        char sbuf[10];
        sbuf[0] = '+';
        sbuf[1] = (char)('1' + i);
        sbuf[2] = 0;
        ag_text(bx + 20, by + 52, sbuf, AG_MUTED);
        if (clicked && ag_hit(mx, my, bx, by, 54, 62)) {
            st.seed = vseed;
            changed = 1;
        }
    }
    return changed;
}

/* =========================================================================
 * GENERATOR 2: PLANET / TERRAIN MAP (2D Heightmap + Biomes + 3D Globe)
 * ========================================================================= */

static u8 g_map_h[MAP_W * MAP_H];
static u8 g_map_m[MAP_W * MAP_H];
static u8 g_map_c[MAP_W * MAP_H]; /* clouds */
static int g_map_sea_level = 108;
static int g_map_land_pct = 50;
static int g_map_peak = 220;

static void generate_planet(int preset, u32 seed, int complexity, int style, int clouds_on) {
    int octaves = ag_clamp(2 + complexity / 22, 2, 6);
    int ridged = (preset == 1 && style > 45) || (preset == 3);
    int scale_fp = (preset == 2) ? 14 : ((preset == 1) ? 7 : 10);
    scale_fp += (complexity * 4) / 100;

    g_map_sea_level = ag_clamp(78 + (style * 72) / 100, 62, 165);
    if (preset == 3) g_map_sea_level = ag_clamp(42 + (style * 50) / 100, 32, 110);

    /* Procedural craters for CRATER preset */
    int cx[8], cy[8], cr[8];
    Rng r;
    rng_seed(&r, seed ^ 0x99887766u);
    for (int i = 0; i < 8; ++i) {
        cx[i] = rng_range(&r, 20, MAP_W - 21);
        cy[i] = rng_range(&r, 15, MAP_H - 16);
        cr[i] = rng_range(&r, 8, 22 + complexity / 8);
    }

    int land_cnt = 0;
    int peak = 0;
    for (int y = 0; y < MAP_H; ++y) {
        int dy = (y * 2 - MAP_H) * 256 / MAP_H; /* -256..256 */
        for (int x = 0; x < MAP_W; ++x) {
            int dx = (x * 2 - MAP_W) * 256 / MAP_W;
            int dist2 = (dx * dx + dy * dy) >> 8; /* 0..512 */
            int dist = (int)ag_isqrt((unsigned)(dist2 << 8)); /* 0..362 */

            int h = fbm2d_fp(x * scale_fp, y * scale_fp, seed, octaves, ridged);
            int m = fbm2d_fp(x * (scale_fp - 2), y * (scale_fp - 2), seed ^ 0x55aa33ccu, 3, 0);

            if (preset == 0) {
                /* Classic volcanic/continental island radial falloff */
                int fall = (dist * dist) >> 9; /* 0..256 */
                h = h + 46 - ((fall * 215) >> 8);
            } else if (preset == 1) {
                /* Broad Pangea supercontinent */
                int fall = (dist * dist) >> 10;
                h = h + 58 - ((fall * 145) >> 8);
            } else if (preset == 2) {
                /* Archipelago chains */
                int fall = (dist * dist) >> 9;
                h = h + 22 - ((fall * 125) >> 8);
            } else {
                /* Crater world */
                for (int c = 0; c < 8; ++c) {
                    int ddx = x - cx[c];
                    int ddy = y - cy[c];
                    int d2 = ddx * ddx + ddy * ddy;
                    int rad = cr[c];
                    if (d2 < (rad + 4) * (rad + 4)) {
                        int d = (int)ag_isqrt((unsigned)d2);
                        if (d < rad - 2) {
                            int bowl = ((rad - d) * 48) / rad;
                            h -= bowl;
                        } else if (d <= rad + 3) {
                            h += 28 - ag_abs(d - rad) * 7;
                        }
                    }
                }
            }

            h = ag_clamp(h, 0, 255);
            g_map_h[y * MAP_W + x] = (u8)h;
            g_map_m[y * MAP_W + x] = (u8)m;
            if (clouds_on) {
                int cl = fbm2d_fp(x * 13 + 400, y * 16 + 200, seed ^ 0xc100d5u, 3, 0);
                g_map_c[y * MAP_W + x] = (u8)cl;
            } else {
                g_map_c[y * MAP_W + x] = 0;
            }
            if (h >= g_map_sea_level) land_cnt++;
            if (h > peak) peak = h;
        }
    }
    g_map_land_pct = (land_cnt * 100) / (MAP_W * MAP_H);
    g_map_peak = peak;
}

static unsigned planet_biome_color(int h, int m, int y, int sea, int preset, int hue_shift) {
    unsigned col;
    int polar = ag_abs(y - MAP_H / 2) > (MAP_H * 43) / 100;
    if (preset == 3) {
        /* Alien crater world palette */
        if (h < sea) col = 0x1d2d44u;
        else if (h < sea + 25) col = 0x5c4033u;
        else if (h < 155) col = 0x8b5a3cu;
        else if (h < 200) col = 0xb57b52u;
        else col = 0xe2c4a8u;
    } else if (h < sea - 32) {
        col = 0x0b2545u; /* Deep ocean */
    } else if (h < sea - 10) {
        col = 0x134074u; /* Ocean */
    } else if (h < sea) {
        col = 0x2081a8u; /* Coastal shallows */
    } else if (h < sea + 7) {
        col = 0xd9c382u; /* Sand beach */
    } else if (h > 218 || (polar && h >= sea + 6 && m > 95)) {
        col = 0xebf2f7u; /* Snow / polar ice */
    } else if (h > 186) {
        col = 0x7b8288u; /* Mountain rock */
    } else if (h > 152) {
        col = (m > 125) ? 0x2f5d3au : 0x6c6b53u; /* Alpine forest / highland */
    } else {
        if (m < 85) col = 0xc6a962u;       /* Arid desert */
        else if (m < 130) col = 0x7fa64bu; /* Savanna */
        else if (m < 175) col = 0x458b3eu; /* Grassland */
        else col = 0x22693eu;              /* Dense jungle */
    }
    return rgb_shift_hue(col, hue_shift);
}

static void render_planet_stage(void) {
    int preset = st.preset[GEN_PLANET];
    int clouds = st.opt_a[GEN_PLANET];
    int globe  = st.opt_b[GEN_PLANET];
    int sea    = g_map_sea_level;

    if (globe) {
        /* 3D Shaded Planet Sphere + Procedural Starfield */
        ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x050811u);
        Rng sr;
        rng_seed(&sr, st.seed ^ 0x57a2f1e1u);
        for (int i = 0; i < 95; ++i) {
            int sx = VP_X + rng_range(&sr, 2, VP_W - 3);
            int sy = VP_Y + rng_range(&sr, 2, VP_H - 3);
            int br = rng_range(&sr, 80, 245);
            ag_px(sx, sy, ag_rgb(br, br, ag_min(255, br + 25)));
        }
        int cx = VP_X + VP_W / 2;
        int cy = VP_Y + VP_H / 2;
        int rad = 104;
        int rad2 = rad * rad;
        unsigned atmo = rgb_shift_hue(0x38bdf8u, st.hue_shift);

        for (int dy = -rad - 5; dy <= rad + 5; ++dy) {
            int py = cy + dy;
            if (py < VP_Y || py >= VP_Y + VP_H) continue;
            for (int dx = -rad - 5; dx <= rad + 5; ++dx) {
                int px = cx + dx;
                if (px < VP_X || px >= VP_X + VP_W) continue;
                int d2 = dx * dx + dy * dy;
                if (d2 > rad2) {
                    /* Atmospheric outer halo */
                    if (d2 < (rad + 5) * (rad + 5)) {
                        int d = (int)ag_isqrt((unsigned)d2) - rad;
                        int a = ag_clamp(115 - d * 24, 0, 115);
                        ag_px_a(px, py, atmo, a);
                    }
                    continue;
                }
                int dz = (int)ag_isqrt((unsigned)(rad2 - d2));
                int row_r = (int)ag_isqrt((unsigned)ag_max(1, rad2 - dy * dy));
                int u = ((dx * 95) / row_r) + 100; /* 5..195 */
                int v = ((dy * 58) / rad) + 60;    /* 2..118 */
                int mx = ag_clamp(u, 0, MAP_W - 1);
                int my = ag_clamp(v, 0, MAP_H - 1);

                int idx = my * MAP_W + mx;
                int h = g_map_h[idx];
                int m = g_map_m[idx];
                unsigned col = planet_biome_color(h, m, my, sea, preset, st.hue_shift);

                /* Cloud overlay */
                if (clouds && g_map_c[idx] > 165) {
                    int ca = ag_clamp((g_map_c[idx] - 165) * 3, 0, 220);
                    col = ag_blend(col, 0xf4f8ffu, ca);
                }

                /* Lambertian directional light from NW + ambient + atmospheric rim */
                int ndotl = (-dx * 145 - dy * 105 + dz * 180) / rad;
                int lit = ag_clamp(42 + (ndotl > 0 ? (ndotl * 235) / 256 : 0), 26, 275);
                col = rgb_shade(col, lit);
                int rim = ag_clamp(180 - (dz * 220) / rad, 0, 120);
                if (ndotl > -40 && rim > 0) col = ag_blend(col, atmo, rim);
                ag_px(px, py, col);
            }
        }
        ag_text(VP_X + 10, VP_Y + 10, "ORBITAL GLOBE VIEW", AG_MUTED);
        return;
    }

    /* 2D Cartographic Heightmap with NW Relief Hillshading (200x120 scaled 2x -> 400x240) */
    for (int y = 0; y < MAP_H; ++y) {
        int ym = ag_max(0, y - 1);
        int yp = ag_min(MAP_H - 1, y + 1);
        for (int x = 0; x < MAP_W; ++x) {
            int xm = ag_max(0, x - 1);
            int xp = ag_min(MAP_W - 1, x + 1);
            int idx = y * MAP_W + x;
            int h = g_map_h[idx];
            int m = g_map_m[idx];
            unsigned col = planet_biome_color(h, m, y, sea, preset, st.hue_shift);

            if (h >= sea) {
                /* 2D relief hillshade */
                int slx = (int)g_map_h[y * MAP_W + xp] - (int)g_map_h[y * MAP_W + xm];
                int sly = (int)g_map_h[yp * MAP_W + x] - (int)g_map_h[ym * MAP_W + x];
                int shade = ag_clamp(256 - (slx * 4 + sly * 4), 155, 325);
                col = rgb_shade(col, shade);
            } else if ((sea - h) == 1 || (sea - h) == 2) {
                /* Crisp shoreline foam */
                col = ag_blend(col, 0xd8f3ffu, 70);
            }

            if (clouds) {
                int cl = g_map_c[idx];
                int sy = ag_max(0, y - 2);
                int sx = ag_max(0, x - 2);
                if (g_map_c[sy * MAP_W + sx] > 168 && cl <= 168) {
                    col = rgb_shade(col, 190); /* Cloud shadow */
                }
                if (cl > 168) {
                    int ca = ag_clamp((cl - 168) * 3, 0, 210);
                    col = ag_blend(col, 0xf2f7ffu, ca);
                }
            }

            int px = VP_X + x * 2;
            int py = VP_Y + y * 2;
            unsigned *r0 = ag_fb + py * AG_W + px;
            unsigned *r1 = r0 + AG_W;
            r0[0] = col; r0[1] = col;
            r1[0] = col; r1[1] = col;
        }
    }

    /* Subtle map coordinate grid + compass rose */
    for (int gx = 50; gx < VP_W; gx += 50) ag_rect_a(VP_X + gx, VP_Y, 1, VP_H, 0xffffffu, 22);
    for (int gy = 48; gy < VP_H; gy += 48) ag_rect_a(VP_X, VP_Y + gy, VP_W, 1, 0xffffffu, 22);
    int cx = VP_X + VP_W - 22, cy = VP_Y + 22;
    ag_fill_circle(cx, cy, 13, 0x0b101au);
    ag_circle(cx, cy, 13, AG_BORDER2);
    ag_line(cx, cy - 9, cx, cy + 9, AG_MUTED);
    ag_line(cx - 9, cy, cx + 9, cy, AG_MUTED);
    ag_tri(cx, cy - 10, cx - 3, cy - 2, cx + 3, cy - 2, AG_ACCENT);
    ag_char(cx - 2, cy - 18, 'N', AG_TEXT, 1);
}

/* =========================================================================
 * GENERATOR 3: DUNGEON / MAZE BLUEPRINT (Rooms, DFS Maze, Citadel, Cavern)
 * ========================================================================= */

typedef struct {
    int x, y, w, h;
    int cx, cy;
} DgRoom;

static u8 g_dg[DG_W * DG_H];
static u8 g_dg_tmp[DG_W * DG_H];
static u8 g_dg_path[DG_W * DG_H];
static short g_dg_dist[DG_W * DG_H];
static short g_dg_prev[DG_W * DG_H];
static short g_dg_queue[DG_W * DG_H];
static DgRoom g_dg_rooms[DG_MAX_ROOMS];
static int g_dg_room_count = 0;
static int g_dg_door_count = 0;
static int g_dg_path_len = 0;
static int g_dg_start = -1;
static int g_dg_exit = -1;
static char g_dg_ascii[4096];

static int dg_walkable(u8 t) {
    return t == TILE_FLOOR || t == TILE_CORRIDOR || t == TILE_DOOR ||
           t == TILE_START || t == TILE_EXIT || t == TILE_TREASURE;
}

static void dg_carve_corridor(int x0, int y0, int x1, int y1, int horiz_first) {
    int x = x0, y = y0;
    if (horiz_first) {
        while (x != x1) {
            if (g_dg[y * DG_W + x] == TILE_VOID) g_dg[y * DG_W + x] = TILE_CORRIDOR;
            x += (x1 > x) ? 1 : -1;
        }
        while (y != y1) {
            if (g_dg[y * DG_W + x] == TILE_VOID) g_dg[y * DG_W + x] = TILE_CORRIDOR;
            y += (y1 > y) ? 1 : -1;
        }
    } else {
        while (y != y1) {
            if (g_dg[y * DG_W + x] == TILE_VOID) g_dg[y * DG_W + x] = TILE_CORRIDOR;
            y += (y1 > y) ? 1 : -1;
        }
        while (x != x1) {
            if (g_dg[y * DG_W + x] == TILE_VOID) g_dg[y * DG_W + x] = TILE_CORRIDOR;
            x += (x1 > x) ? 1 : -1;
        }
    }
    if (g_dg[y * DG_W + x] == TILE_VOID) g_dg[y * DG_W + x] = TILE_CORRIDOR;
}

static int dg_bfs(int src_idx) {
    for (int i = 0; i < DG_W * DG_H; ++i) {
        g_dg_dist[i] = -1;
        g_dg_prev[i] = -1;
    }
    int head = 0, tail = 0;
    g_dg_dist[src_idx] = 0;
    g_dg_queue[tail++] = (short)src_idx;
    int farthest = src_idx;
    static const int dx[4] = { 1, -1, 0, 0 };
    static const int dy[4] = { 0, 0, 1, -1 };

    while (head < tail) {
        int cur = g_dg_queue[head++];
        if (g_dg_dist[cur] > g_dg_dist[farthest]) farthest = cur;
        int x = cur % DG_W;
        int y = cur / DG_W;
        for (int d = 0; d < 4; ++d) {
            int nx = x + dx[d];
            int ny = y + dy[d];
            if (nx <= 0 || nx >= DG_W - 1 || ny <= 0 || ny >= DG_H - 1) continue;
            int ni = ny * DG_W + nx;
            if (g_dg_dist[ni] < 0 && dg_walkable(g_dg[ni])) {
                g_dg_dist[ni] = (short)(g_dg_dist[cur] + 1);
                g_dg_prev[ni] = (short)cur;
                g_dg_queue[tail++] = (short)ni;
            }
        }
    }
    return farthest;
}

static void dg_place_room(int rx, int ry, int rw, int rh) {
    if (g_dg_room_count >= DG_MAX_ROOMS) return;
    DgRoom *rm = &g_dg_rooms[g_dg_room_count++];
    rm->x = rx; rm->y = ry; rm->w = rw; rm->h = rh;
    rm->cx = rx + rw / 2;
    rm->cy = ry + rh / 2;
    for (int y = ry; y < ry + rh; ++y)
        for (int x = rx; x < rx + rw; ++x)
            g_dg[y * DG_W + x] = TILE_FLOOR;
}

static void generate_dungeon(int preset, u32 seed, int complexity, int style) {
    Rng r;
    rng_seed(&r, seed ^ ((u32)preset * 0x7f4a7c15u) ^ 0xdeadbeefu);
    vu_memset(g_dg, TILE_VOID, sizeof(g_dg));
    vu_memset(g_dg_path, 0, sizeof(g_dg_path));
    g_dg_room_count = 0;
    g_dg_door_count = 0;
    g_dg_path_len = 0;

    if (preset == 0) {
        /* ROOMS: Classic Roguelike Room-and-Corridor */
        int target = ag_clamp(5 + (complexity * 11) / 100, 5, 16);
        for (int attempt = 0; attempt < 180 && g_dg_room_count < target; ++attempt) {
            int rw = rng_range(&r, 4, 8 + (style < 50 ? 2 : 0));
            int rh = rng_range(&r, 4, 7);
            int rx = rng_range(&r, 2, DG_W - rw - 3);
            int ry = rng_range(&r, 2, DG_H - rh - 3);
            int ok = 1;
            for (int i = 0; i < g_dg_room_count; ++i) {
                DgRoom *o = &g_dg_rooms[i];
                if (rx <= o->x + o->w + 1 && rx + rw + 1 >= o->x &&
                    ry <= o->y + o->h + 1 && ry + rh + 1 >= o->y) {
                    ok = 0;
                    break;
                }
            }
            if (ok) dg_place_room(rx, ry, rw, rh);
        }
        /* Connect rooms via greedy nearest-neighbor spanning tree */
        int connected[DG_MAX_ROOMS];
        vu_memset(connected, 0, sizeof(connected));
        if (g_dg_room_count > 0) connected[0] = 1;
        for (int step = 1; step < g_dg_room_count; ++step) {
            int best_a = 0, best_b = step, best_d = 999999;
            for (int a = 0; a < g_dg_room_count; ++a) {
                if (!connected[a]) continue;
                for (int b = 0; b < g_dg_room_count; ++b) {
                    if (connected[b]) continue;
                    int d = ag_abs(g_dg_rooms[a].cx - g_dg_rooms[b].cx) +
                            ag_abs(g_dg_rooms[a].cy - g_dg_rooms[b].cy);
                    if (d < best_d) { best_d = d; best_a = a; best_b = b; }
                }
            }
            connected[best_b] = 1;
            dg_carve_corridor(g_dg_rooms[best_a].cx, g_dg_rooms[best_a].cy,
                              g_dg_rooms[best_b].cx, g_dg_rooms[best_b].cy,
                              (int)(rng_next(&r) & 1u));
        }
        /* Extra loops controlled by style */
        int loops = (style * 5) / 100;
        for (int l = 0; l < loops && g_dg_room_count >= 3; ++l) {
            int a = rng_range(&r, 0, g_dg_room_count - 1);
            int b = rng_range(&r, 0, g_dg_room_count - 1);
            if (a != b) {
                dg_carve_corridor(g_dg_rooms[a].cx, g_dg_rooms[a].cy,
                                  g_dg_rooms[b].cx, g_dg_rooms[b].cy,
                                  (int)(rng_next(&r) & 1u));
            }
        }
    } else if (preset == 1) {
        /* LABYRINTH: Iterative Randomized DFS Backtracking Maze */
        int top = 0;
        int sx = 1 + 2 * rng_range(&r, 0, (DG_W - 3) / 2);
        int sy = 1 + 2 * rng_range(&r, 0, (DG_H - 3) / 2);
        g_dg[sy * DG_W + sx] = TILE_CORRIDOR;
        g_dg_queue[top++] = (short)(sy * DG_W + sx);
        static const int dx[4] = { 2, -2, 0, 0 };
        static const int dy[4] = { 0, 0, 2, -2 };

        while (top > 0) {
            int cur = g_dg_queue[top - 1];
            int cx = cur % DG_W, cy = cur / DG_W;
            int dirs[4], ncand = 0;
            for (int d = 0; d < 4; ++d) {
                int nx = cx + dx[d], ny = cy + dy[d];
                if (nx > 0 && nx < DG_W - 1 && ny > 0 && ny < DG_H - 1 &&
                    g_dg[ny * DG_W + nx] == TILE_VOID) {
                    dirs[ncand++] = d;
                }
            }
            if (ncand == 0) {
                --top;
            } else {
                int pick = dirs[rng_range(&r, 0, ncand - 1)];
                int mx = cx + dx[pick] / 2;
                int my = cy + dy[pick] / 2;
                int nx = cx + dx[pick];
                int ny = cy + dy[pick];
                g_dg[my * DG_W + mx] = TILE_CORRIDOR;
                g_dg[ny * DG_W + nx] = TILE_CORRIDOR;
                g_dg_queue[top++] = (short)(ny * DG_W + nx);
            }
        }
        /* Braid dead-ends into loops based on style */
        int braid_pct = (style * 55) / 100;
        for (int y = 1; y < DG_H - 1; y += 2) {
            for (int x = 1; x < DG_W - 1; x += 2) {
                int exits = (g_dg[y * DG_W + x + 1] != TILE_VOID) +
                            (g_dg[y * DG_W + x - 1] != TILE_VOID) +
                            (g_dg[(y + 1) * DG_W + x] != TILE_VOID) +
                            (g_dg[(y - 1) * DG_W + x] != TILE_VOID);
                if (exits == 1 && rng_range(&r, 0, 99) < braid_pct) {
                    int wx = x + (x < DG_W - 3 ? 1 : -1);
                    if (g_dg[y * DG_W + wx] == TILE_VOID)
                        g_dg[y * DG_W + wx] = TILE_CORRIDOR;
                }
            }
        }
        /* Carve 2..5 sanctuary chambers inside maze */
        int chambers = 2 + complexity / 30;
        for (int c = 0; c < chambers; ++c) {
            int rx = 3 + 2 * rng_range(&r, 0, (DG_W - 11) / 2);
            int ry = 3 + 2 * rng_range(&r, 0, (DG_H - 9) / 2);
            dg_place_room(rx, ry, 5, 3);
        }
    } else if (preset == 2) {
        /* CITADEL: Symmetric Mirrored Fortress */
        dg_place_room(DG_W / 2 - 4, DG_H / 2 - 3, 9, 7); /* Grand Throne Hall */
        int wing_pairs = ag_clamp(2 + complexity / 25, 2, 6);
        for (int i = 0; i < wing_pairs; ++i) {
            int rw = rng_range(&r, 4, 7);
            int rh = rng_range(&r, 4, 6);
            int rx = rng_range(&r, 2, DG_W / 2 - rw - 4);
            int ry = rng_range(&r, 2, DG_H - rh - 3);
            dg_place_room(rx, ry, rw, rh);
            dg_place_room(DG_W - rx - rw, ry, rw, rh);
            dg_carve_corridor(rx + rw / 2, ry + rh / 2, DG_W / 2, DG_H / 2, i & 1);
            dg_carve_corridor(DG_W - rx - rw / 2 - 1, ry + rh / 2, DG_W / 2, DG_H / 2, i & 1);
        }
        /* Symmetric outer courtyard loop */
        if (style > 30) {
            dg_carve_corridor(4, 4, DG_W - 5, 4, 1);
            dg_carve_corridor(4, DG_H - 5, DG_W - 5, DG_H - 5, 1);
            dg_carve_corridor(4, 4, 4, DG_H - 5, 0);
            dg_carve_corridor(DG_W - 5, 4, DG_W - 5, DG_H - 5, 0);
        }
        /* Pillars inside grand hall */
        g_dg[(DG_H / 2 - 2) * DG_W + (DG_W / 2 - 2)] = TILE_VOID;
        g_dg[(DG_H / 2 - 2) * DG_W + (DG_W / 2 + 2)] = TILE_VOID;
        g_dg[(DG_H / 2 + 2) * DG_W + (DG_W / 2 - 2)] = TILE_VOID;
        g_dg[(DG_H / 2 + 2) * DG_W + (DG_W / 2 + 2)] = TILE_VOID;
    } else {
        /* CAVERN: Cellular Automata Organic Caves */
        int open_pct = ag_clamp(44 + (complexity - 50) / 5, 36, 56);
        for (int y = 2; y < DG_H - 2; ++y) {
            for (int x = 2; x < DG_W - 2; ++x) {
                g_dg[y * DG_W + x] = (rng_range(&r, 0, 99) < open_pct) ? TILE_FLOOR : TILE_VOID;
            }
        }
        for (int it = 0; it < 4; ++it) {
            vu_memset(g_dg_tmp, TILE_VOID, sizeof(g_dg_tmp));
            for (int y = 2; y < DG_H - 2; ++y) {
                for (int x = 2; x < DG_W - 2; ++x) {
                    int walls = 0;
                    for (int dy = -1; dy <= 1; ++dy)
                        for (int dx = -1; dx <= 1; ++dx)
                            if (g_dg[(y + dy) * DG_W + (x + dx)] == TILE_VOID) walls++;
                    g_dg_tmp[y * DG_W + x] = (walls >= 5) ? TILE_VOID : TILE_FLOOR;
                }
            }
            vu_memcpy(g_dg, g_dg_tmp, sizeof(g_dg));
        }
        /* Ensure central cavern exists and connect stray pockets */
        dg_place_room(DG_W / 2 - 2, DG_H / 2 - 2, 5, 5);
        dg_bfs((DG_H / 2) * DG_W + (DG_W / 2));
        for (int y = 2; y < DG_H - 2; ++y) {
            for (int x = 2; x < DG_W - 2; ++x) {
                int idx = y * DG_W + x;
                if (g_dg[idx] == TILE_FLOOR && g_dg_dist[idx] < 0) {
                    dg_carve_corridor(x, y, DG_W / 2, DG_H / 2, (x + y) & 1);
                    dg_bfs((DG_H / 2) * DG_W + (DG_W / 2));
                }
            }
        }
        /* Subterranean water pools in side pockets */
        if (style > 20) {
            for (int y = 3; y < DG_H - 3; ++y) {
                for (int x = 3; x < DG_W - 3; ++x) {
                    int idx = y * DG_W + x;
                    if (g_dg[idx] == TILE_FLOOR &&
                        noise2d_fp(x * 48, y * 48, seed ^ 0xaa11u) > 218 - style / 3) {
                        g_dg[idx] = TILE_WATER;
                    }
                }
            }
        }
    }

    /* Place Doors at crisp room-to-corridor thresholds */
    if (preset != 3) {
        for (int y = 2; y < DG_H - 2; ++y) {
            for (int x = 2; x < DG_W - 2; ++x) {
                int idx = y * DG_W + x;
                if (g_dg[idx] != TILE_CORRIDOR) continue;
                int up = g_dg[(y - 1) * DG_W + x];
                int dn = g_dg[(y + 1) * DG_W + x];
                int lf = g_dg[y * DG_W + x - 1];
                int rt = g_dg[y * DG_W + x + 1];
                int horiz_gate = (up == TILE_VOID && dn == TILE_VOID) &&
                                 ((lf == TILE_FLOOR && rt == TILE_CORRIDOR) ||
                                  (rt == TILE_FLOOR && lf == TILE_CORRIDOR));
                int vert_gate  = (lf == TILE_VOID && rt == TILE_VOID) &&
                                 ((up == TILE_FLOOR && dn == TILE_CORRIDOR) ||
                                  (dn == TILE_FLOOR && up == TILE_CORRIDOR));
                if (horiz_gate || vert_gate) {
                    g_dg[idx] = TILE_DOOR;
                    g_dg_door_count++;
                }
            }
        }
    }

    /* Build masonry walls around all walkable & water tiles */
    for (int y = 0; y < DG_H; ++y) {
        for (int x = 0; x < DG_W; ++x) {
            if (g_dg[y * DG_W + x] != TILE_VOID) continue;
            int touch = 0;
            for (int dy = -1; dy <= 1 && !touch; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = x + dx, ny = y + dy;
                    if (nx >= 0 && nx < DG_W && ny >= 0 && ny < DG_H) {
                        u8 t = g_dg[ny * DG_W + nx];
                        if (dg_walkable(t) || t == TILE_WATER) { touch = 1; break; }
                    }
                }
            }
            if (touch) g_dg[y * DG_W + x] = TILE_WALL;
        }
    }

    /* Find true graph-diameter Start & Exit via double BFS (guaranteed solvable!) */
    int seed_tile = -1;
    if (g_dg_room_count > 0) {
        seed_tile = g_dg_rooms[0].cy * DG_W + g_dg_rooms[0].cx;
    }
    if (seed_tile < 0 || !dg_walkable(g_dg[seed_tile])) {
        for (int i = 0; i < DG_W * DG_H; ++i) {
            if (dg_walkable(g_dg[i])) { seed_tile = i; break; }
        }
    }
    if (seed_tile >= 0) {
        int end_a = dg_bfs(seed_tile);
        int end_b = dg_bfs(end_a);
        g_dg_start = end_a;
        g_dg_exit  = end_b;
        g_dg_path_len = g_dg_dist[end_b];
        int cur = end_b;
        while (cur >= 0) {
            g_dg_path[cur] = 1;
            cur = g_dg_prev[cur];
        }
        g_dg[g_dg_start] = TILE_START;
        g_dg[g_dg_exit]  = TILE_EXIT;

        /* Scatter 2..4 treasure chests on reachable non-start/exit tiles */
        int loot_want = 2 + complexity / 40;
        for (int tries = 0; tries < 200 && loot_want > 0; ++tries) {
            int tx = rng_range(&r, 2, DG_W - 3);
            int ty = rng_range(&r, 2, DG_H - 3);
            int ti = ty * DG_W + tx;
            if (g_dg[ti] == TILE_FLOOR && g_dg_dist[ti] > 6 && ti != g_dg_start && ti != g_dg_exit) {
                g_dg[ti] = TILE_TREASURE;
                loot_want--;
            }
        }
    }
}

static unsigned format_dungeon_ascii(void) {
    int p = 0, cap = (int)sizeof(g_dg_ascii);
    p = s_append(g_dg_ascii, p, cap, "# CraftAnything Dungeon Blueprint\n# Preset: ");
    p = s_append(g_dg_ascii, p, cap, PRESET_NAMES[GEN_DUNGEON][st.preset[GEN_DUNGEON] & 3]);
    p = s_append(g_dg_ascii, p, cap, "  Seed: ");
    p = s_append_int(g_dg_ascii, p, cap, (long)st.seed);
    p = s_append(g_dg_ascii, p, cap, "  Size: 49x29  Rooms: ");
    p = s_append_int(g_dg_ascii, p, cap, g_dg_room_count);
    p = s_append(g_dg_ascii, p, cap, "  Doors: ");
    p = s_append_int(g_dg_ascii, p, cap, g_dg_door_count);
    p = s_append(g_dg_ascii, p, cap, "  Path: ");
    p = s_append_int(g_dg_ascii, p, cap, g_dg_path_len);
    p = s_append(g_dg_ascii, p, cap, "\n# Legend: #=Wall .=Room ,=Hall +=Door S=Start E=Exit $=Loot ~=Water\n");

    static const char ch_map[9] = { ' ', '#', '.', ',', '+', 'S', 'E', '$', '~' };
    for (int y = 0; y < DG_H; ++y) {
        for (int x = 0; x < DG_W; ++x) {
            if (p < cap - 2) g_dg_ascii[p++] = ch_map[g_dg[y * DG_W + x] % 9];
        }
        if (p < cap - 1) g_dg_ascii[p++] = '\n';
    }
    g_dg_ascii[p] = 0;
    return (unsigned)p;
}

static void render_dungeon_stage(void) {
    int show_path = st.opt_a[GEN_DUNGEON];
    int torch     = st.opt_b[GEN_DUNGEON];
    int ox = VP_X + 4;
    int oy = VP_Y + 4;

    unsigned bg_void = torch ? 0x06070au : rgb_shift_hue(0x0b1628u, st.hue_shift);
    unsigned c_wall  = torch ? 0x3b3530u : rgb_shift_hue(0x284770u, st.hue_shift);
    unsigned c_wtop  = torch ? 0x5c534au : rgb_shift_hue(0x4c7eb8u, st.hue_shift);
    unsigned c_floor = torch ? 0x26221eu : rgb_shift_hue(0x162b4au, st.hue_shift);
    unsigned c_hall  = torch ? 0x1e1b18u : rgb_shift_hue(0x12233du, st.hue_shift);
    unsigned c_door  = 0xf59e0bu;
    unsigned c_water = rgb_shift_hue(0x1d70a2u, st.hue_shift);

    ag_rect(VP_X, VP_Y, VP_W, VP_H, bg_void);

    int sx = g_dg_start >= 0 ? g_dg_start % DG_W : 0;
    int sy = g_dg_start >= 0 ? g_dg_start / DG_W : 0;
    int ex = g_dg_exit  >= 0 ? g_dg_exit  % DG_W : 0;
    int ey = g_dg_exit  >= 0 ? g_dg_exit  / DG_W : 0;

    for (int y = 0; y < DG_H; ++y) {
        for (int x = 0; x < DG_W; ++x) {
            int idx = y * DG_W + x;
            u8 t = g_dg[idx];
            int px = ox + x * 8;
            int py = oy + y * 8;

            if (t == TILE_VOID) {
                if (!torch) {
                    /* Faint blueprint grid dot */
                    ag_px(px + 4, py + 4, rgb_shift_hue(0x182b47u, st.hue_shift));
                }
                continue;
            }

            int lit = 256;
            if (torch) {
                int ds = ag_abs(x - sx) + ag_abs(y - sy);
                int de = ag_abs(x - ex) + ag_abs(y - ey);
                int dm = ag_min(ds, de);
                for (int r = 0; r < g_dg_room_count; ++r) {
                    int dr = ag_abs(x - g_dg_rooms[r].cx) + ag_abs(y - g_dg_rooms[r].cy);
                    if (dr < dm) dm = dr;
                }
                lit = ag_clamp(290 - dm * 18, 95, 290);
            }

            if (t == TILE_WALL) {
                ag_rect(px, py, 8, 8, rgb_shade(c_wall, lit));
                ag_rect(px, py, 8, 2, rgb_shade(c_wtop, lit));
                ag_px(px, py + 4, rgb_shade(bg_void, lit));
                ag_px(px + 4, py + 6, rgb_shade(bg_void, lit));
            } else if (t == TILE_FLOOR || t == TILE_START || t == TILE_EXIT || t == TILE_TREASURE) {
                ag_rect(px, py, 8, 8, rgb_shade(c_floor, lit));
                ag_frame(px, py, 8, 8, rgb_shade(ag_blend(c_floor, c_wtop, 45), lit));
            } else if (t == TILE_CORRIDOR) {
                ag_rect(px, py, 8, 8, rgb_shade(c_hall, lit));
                ag_px(px + 3, py + 3, rgb_shade(c_wtop, lit));
            } else if (t == TILE_DOOR) {
                ag_rect(px, py, 8, 8, rgb_shade(c_hall, lit));
                ag_rect(px + 1, py + 2, 6, 4, c_door);
                ag_frame(px + 1, py + 2, 6, 4, 0xfef08au);
            } else if (t == TILE_WATER) {
                ag_rect(px, py, 8, 8, rgb_shade(c_water, lit));
                ag_rect(px + 1, py + 3 + ((x + y) & 1), 4, 1, 0x93c5fdu);
            }

            /* BFS Shortest Path Highlight */
            if (show_path && g_dg_path[idx] && t != TILE_START && t != TILE_EXIT) {
                ag_rect(px + 3, py + 3, 2, 2, 0x38bdf8u);
            }

            if (t == TILE_START) {
                ag_rect(px + 1, py + 1, 6, 6, 0x16a34au);
                ag_char(px + 2, py + 1, 'S', 0xffffffu, 1);
            } else if (t == TILE_EXIT) {
                ag_rect(px + 1, py + 1, 6, 6, 0xdb2777u);
                ag_char(px + 2, py + 1, 'E', 0xffffffu, 1);
            } else if (t == TILE_TREASURE) {
                ag_rect(px + 2, py + 2, 4, 4, 0xfacc15u);
                ag_px(px + 3, py + 3, 0x713f12u);
            }
        }
    }
}

/* =========================================================================
 * GENERATOR 4: SYNTH SFX PATCH (Retro Integer DSP + Oscilloscope + WAV)
 * ========================================================================= */

static u8  g_sfx_pcm[SFX_MAX_SAMPLES];
static u32 g_sfx_len = 4410;
static u32 g_sfx_rate = 11025;
static int g_sfx_wave_id = 0; /* 0=SQR 1=SAW 2=TRI 3=SIN 4=NOISE */
static int g_sfx_f_start = 880;
static int g_sfx_f_end = 220;
static int g_sfx_dur_ms = 350;
static int g_sfx_peak_pct = 90;
static int g_sfx_bands[16];

static const char *const SFX_WAVE_NAMES[5] = {
    "SQUARE", "SAW", "TRIANGLE", "SINE", "LFSR NOISE"
};

static void generate_sfx(int preset, u32 seed, int complexity, int style,
                         int hue_shift, int echo_on, int hi_rate) {
    Rng r;
    rng_seed(&r, seed ^ ((u32)preset * 0x2c1b3c6du) ^ 0x5f3759dfu);
    g_sfx_rate = hi_rate ? 22050u : 11025u;

    int dur_ms = 260;
    int wave = 0;
    int f_start = 880;
    int f_slide = -180;  /* Hz change over duration */
    int arp_num = 1, arp_den = 1;
    int arp2_num = 1, arp2_den = 1;
    int vib_hz = 0, vib_depth = 0;
    int duty = 32768;
    int lp_cut = 240;    /* 16..256 */
    int att_pct = 4, dec_pct = 28, sus_lvl = 140;

    if (preset == 0) {
        /* LASER */
        wave = (style < 45) ? 0 : ((style < 75) ? 1 : 2);
        f_start = rng_range(&r, 720, 1550);
        f_slide = -rng_range(&r, 480, f_start - 110);
        dur_ms  = rng_range(&r, 190, 340) + complexity * 2;
        duty    = 16384 + (style * 240);
        vib_hz  = complexity > 55 ? rng_range(&r, 12, 32) : 0;
        vib_depth = complexity > 55 ? (complexity - 45) * 2 : 0;
        att_pct = 2; dec_pct = 32; sus_lvl = 95;
    } else if (preset == 1) {
        /* COIN */
        wave = (style < 60) ? 0 : ((style < 85) ? 2 : 3);
        static const int pent[8] = { 523, 587, 659, 784, 880, 988, 1046, 1175 };
        f_start = pent[rng_next(&r) & 7u];
        f_slide = 0;
        arp_num = 4; arp_den = 3; /* Musical 4th */
        if (rng_next(&r) & 1u) { arp_num = 5; arp_den = 4; } /* Major 3rd */
        if (complexity > 50) { arp2_num = 3; arp2_den = 2; } /* 5th jump */
        dur_ms  = rng_range(&r, 260, 460);
        att_pct = 2; dec_pct = 22; sus_lvl = 165;
    } else if (preset == 2) {
        /* EXPLOSION */
        wave = 4; /* LFSR retro noise */
        f_start = rng_range(&r, 420, 980);
        f_slide = -rng_range(&r, 320, f_start - 70);
        dur_ms  = rng_range(&r, 420, 760) + complexity * 2;
        lp_cut  = ag_clamp(65 + (style * 150) / 100, 40, 230);
        att_pct = 3; dec_pct = 45; sus_lvl = 80;
    } else {
        /* POWERUP */
        wave = (style < 50) ? 0 : ((style < 80) ? 2 : 1);
        f_start = rng_range(&r, 240, 440);
        f_slide = rng_range(&r, 380, 780);
        arp_num = 5; arp_den = 4;
        arp2_num = 3; arp2_den = 2;
        dur_ms  = rng_range(&r, 380, 620) + complexity * 2;
        vib_hz  = 14 + complexity / 6;
        vib_depth = 35 + complexity / 2;
        att_pct = 6; dec_pct = 20; sus_lvl = 185;
    }

    /* Hue Shift acts as pitch transposition (-25% .. +50%) */
    int pitch_mul = 192 + (hue_shift * 192) / 360;
    f_start = ag_clamp((f_start * pitch_mul) >> 8, 95, 2400);
    f_slide = (f_slide * pitch_mul) >> 8;

    u32 count = (u32)(((u64)g_sfx_rate * (u64)dur_ms) / 1000ull);
    if (count < 1024u) count = 1024u;
    if (count > SFX_MAX_SAMPLES) count = SFX_MAX_SAMPLES;
    g_sfx_len = count;
    g_sfx_dur_ms = (int)(((u64)count * 1000ull) / (u64)g_sfx_rate);
    g_sfx_wave_id = wave;
    g_sfx_f_start = f_start;

    int att_n = (int)((count * (u32)att_pct) / 100u);
    int dec_n = (int)((count * (u32)dec_pct) / 100u);
    int rel_n = (int)((count * 35u) / 100u);
    int sus_end = (int)count - rel_n;
    if (att_n < 16) att_n = 16;
    if (dec_n < 16) dec_n = 16;
    if (sus_end < att_n + dec_n) sus_end = att_n + dec_n;

    u32 phase = 0, phase2 = 0, vib_phase = 0;
    u16 lfsr = (u16)(0xace1u ^ (u16)(seed & 0xffffu));
    if (!lfsr) lfsr = 0xace1u;
    int noise_val = 96;
    int lp_state = 0;

    int arp1_at = (int)(count * 22u / 100u);
    int arp2_at = (int)(count * 48u / 100u);
    int cur_arp_num = 1, cur_arp_den = 1;
    int last_freq = f_start;

    /* Scratch signed sample array stored transiently in g_sfx_pcm after scaling,
     * compute peak on first pass or use bounded fixed headroom + echo. */
    int delay_len = hi_rate ? 2200 : 1100;
    int max_amp = 1;

    /* Two-step: write raw centered 0..255 with headroom, then normalize */
    for (u32 i = 0; i < count; ++i) {
        if ((int)i == arp1_at) { cur_arp_num = arp_num; cur_arp_den = arp_den; }
        if ((int)i == arp2_at && arp2_num > 1) { cur_arp_num = arp2_num; cur_arp_den = arp2_den; }

        int prog = (int)(((u64)i * 256ull) / (u64)count);
        int freq = f_start + ((f_slide * prog) >> 8);
        freq = (freq * cur_arp_num) / cur_arp_den;

        if (vib_hz > 0) {
            vib_phase += (u32)(((u64)vib_hz * 65536ull) / (u64)g_sfx_rate);
            int vs = ag_sin256((int)(((vib_phase & 0xffffu) * 360u) >> 16));
            freq += (vs * vib_depth) >> 8;
        }
        freq = ag_clamp(freq, 45, 3600);
        last_freq = freq;

        u32 pinc = (u32)(((u64)freq * 65536ull) / (u64)g_sfx_rate);
        u32 prev_phase = phase;
        phase += pinc;
        phase2 += pinc * 2u; /* Overtone harmonic */

        u32 p = phase & 0xffffu;
        int s = 0;
        if (wave == 0) {
            int d = ag_clamp(duty + ((prog - 128) * (complexity / 2)), 8192, 57344);
            s = (p < (u32)d) ? 115 : -115;
        } else if (wave == 1) {
            s = (int)(p >> 8) - 128;
        } else if (wave == 2) {
            s = (p < 32768u) ? ((int)(p >> 7) - 128) : (127 - (int)((p - 32768u) >> 7));
        } else if (wave == 3) {
            s = (ag_sin256((int)((p * 360u) >> 16)) * 120) >> 8;
        } else {
            /* Clocked Galois LFSR noise + sub-bass explosion punch */
            if ((phase >> 16) != (prev_phase >> 16)) {
                u16 bit = (u16)((lfsr ^ (lfsr >> 2) ^ (lfsr >> 3) ^ (lfsr >> 5)) & 1u);
                lfsr = (u16)((lfsr >> 1) | (bit << 15));
                noise_val = (lfsr & 1u) ? 118 : -118;
            }
            int sub = (ag_sin256((int)((((phase >> 2) & 0xffffu) * 360u) >> 16)) * 55) >> 8;
            s = (noise_val * 3 + sub) >> 2;
        }

        /* Add subtle harmonic shimmer proportional to complexity */
        if (complexity > 35 && wave != 4) {
            int harm = ((phase2 & 0xffffu) < 32768u) ? 40 : -40;
            int mix = (complexity - 35) * 2; /* 0..130 */
            s = ((s * (256 - mix)) + (harm * mix)) >> 8;
        }

        /* ADSR Envelope (0..256) */
        int env;
        int ii = (int)i;
        if (ii < att_n) {
            env = (ii * 256) / att_n;
        } else if (ii < att_n + dec_n) {
            int k = ((ii - att_n) * 256) / dec_n;
            env = 256 - (((256 - sus_lvl) * k) >> 8);
        } else if (ii < sus_end) {
            env = sus_lvl;
        } else {
            int k = ((ii - sus_end) * 256) / ag_max(1, (int)count - sus_end);
            env = sus_lvl - ((sus_lvl * k) >> 8);
        }
        env = ag_clamp(env, 0, 256);

        s = (s * env) >> 8;

        /* 1-pole integer low-pass filter */
        int cut = lp_cut;
        if (preset == 2) cut = ag_clamp(lp_cut - (prog * lp_cut) / 340, 18, 256);
        lp_state += ((s - lp_state) * cut) >> 8;
        s = lp_state;

        /* Optional slapback echo feedback */
        if (echo_on && (int)i >= delay_len) {
            int prev_s = (int)g_sfx_pcm[i - (u32)delay_len] - 128;
            s = ag_clamp(s + (prev_s * 96) / 256, -124, 124);
        }

        int a = ag_abs(s);
        if (a > max_amp) max_amp = a;
        g_sfx_pcm[i] = (u8)ag_clamp(128 + s, 4, 251);
    }
    g_sfx_f_end = last_freq;

    /* Peak normalize to ~92% headroom so WAV is crisp and loud */
    if (max_amp > 4 && max_amp < 112) {
        int gain256 = (116 * 256) / max_amp;
        int new_max = 0;
        for (u32 i = 0; i < count; ++i) {
            int v = ((int)g_sfx_pcm[i] - 128) * gain256 >> 8;
            v = ag_clamp(v, -124, 124);
            if (ag_abs(v) > new_max) new_max = ag_abs(v);
            g_sfx_pcm[i] = (u8)(128 + v);
        }
        max_amp = new_max;
    }
    g_sfx_peak_pct = ag_clamp((max_amp * 100) / 127, 0, 100);

    /* Real 16-band Integer DFT Spectrum over 256 samples from active sound window */
    u32 win_start = count / 6u;
    if (win_start + 256u > count) win_start = 0;
    int max_band = 1;
    for (int b = 0; b < 16; ++b) {
        int k_cycles = 2 + b * 3 + (b * b) / 6; /* Log-ish frequency bins */
        int re = 0, im = 0;
        for (int n = 0; n < 256; ++n) {
            int smp = (int)g_sfx_pcm[win_start + (u32)n] - 128;
            int ang = (n * k_cycles * 360) >> 8;
            re += (smp * ag_cos256(ang)) >> 8;
            im += (smp * ag_sin256(ang)) >> 8;
        }
        re >>= 1;
        im >>= 1;
        int mag = (int)ag_isqrt((unsigned)(re * re + im * im));
        g_sfx_bands[b] = mag;
        if (mag > max_band) max_band = mag;
    }
    for (int b = 0; b < 16; ++b) {
        g_sfx_bands[b] = ag_clamp((g_sfx_bands[b] * 100) / max_band, 4, 100);
    }
}

static void render_sfx_stage(void) {
    unsigned accent = rgb_shift_hue(GEN_ACCENTS[GEN_SFX], st.hue_shift);
    unsigned glow   = ag_blend(accent, 0xffffffu, 90);

    /* Upper Oscilloscope Box */
    int ox = VP_X + 8, oy = VP_Y + 8, ow = VP_W - 16, oh = 122;
    ag_panel(ox, oy, ow, oh, 0x070b12u, AG_BORDER);

    /* Graticule lines */
    int mid_y = oy + oh / 2;
    for (int gx = 48; gx < ow; gx += 48) ag_rect(ox + gx, oy + 1, 1, oh - 2, 0x121a29u);
    ag_rect(ox + 1, oy + oh / 4, ow - 2, 1, 0x121a29u);
    ag_rect(ox + 1, oy + (oh * 3) / 4, ow - 2, 1, 0x121a29u);
    ag_rect(ox + 1, mid_y, ow - 2, 1, 0x22304au);

    /* Waveform min/max envelope per pixel column */
    int plot_w = ow - 8;
    int prev_ymid = mid_y;
    for (int x = 0; x < plot_w; ++x) {
        u32 s0 = (u32)(((u64)x * (u64)g_sfx_len) / (u64)plot_w);
        u32 s1 = (u32)(((u64)(x + 1) * (u64)g_sfx_len) / (u64)plot_w);
        if (s1 <= s0) s1 = s0 + 1u;
        if (s1 > g_sfx_len) s1 = g_sfx_len;
        int vmin = 255, vmax = 0;
        for (u32 s = s0; s < s1; ++s) {
            int v = (int)g_sfx_pcm[s];
            if (v < vmin) vmin = v;
            if (v > vmax) vmax = v;
        }
        int y_top = oy + 6 + ((255 - vmax) * (oh - 12)) / 255;
        int y_bot = oy + 6 + ((255 - vmin) * (oh - 12)) / 255;
        int y_mid = (y_top + y_bot) / 2;
        ag_rect(ox + 4 + x, y_top, 1, ag_max(1, y_bot - y_top + 1), accent);
        ag_line(ox + 4 + ag_max(0, x - 1), prev_ymid, ox + 4 + x, y_mid, glow);
        prev_ymid = y_mid;
    }

    ag_text(ox + 6, oy + 5, "PCM OSCILLOSCOPE", AG_MUTED);
    char tbuf[24];
    int tp = 0;
    tp = s_append_int(tbuf, tp, 24, g_sfx_dur_ms);
    s_append(tbuf, tp, 24, " MS");
    ag_text(ox + ow - ag_slen(tbuf) * 6 - 6, oy + 5, tbuf, AG_TEXT);

    /* Lower Left: 16-Band Real DFT Spectrum Analyzer */
    int sx = VP_X + 8, sy = VP_Y + 138, sw = 196, sh = 94;
    ag_panel(sx, sy, sw, sh, 0x090e18u, AG_BORDER);
    ag_text(sx + 6, sy + 6, "16-BAND DFT SPECTRUM", AG_MUTED);
    for (int b = 0; b < 16; ++b) {
        int bh = (g_sfx_bands[b] * (sh - 26)) / 100;
        int bx = sx + 8 + b * 11;
        int by = sy + sh - 8 - bh;
        unsigned bc = ag_hsv((b * 16 + st.hue_shift + 290) % 360, 210, 240);
        ag_rect(bx, by, 8, bh, bc);
        ag_rect(bx, by, 8, 2, 0xffffffu);
    }

    /* Lower Right: Synth Patch Telemetry Card */
    int ix = VP_X + 212, iy = VP_Y + 138, iw = 180, ih = 94;
    ag_panel(ix, iy, iw, ih, 0x0d1320u, AG_BORDER);
    ag_text(ix + 8, iy + 6, "SYNTH PATCH SPECS", accent);

    char line[36];
    int p = 0;
    p = s_append(line, p, 36, "WAVE : ");
    s_append(line, p, 36, SFX_WAVE_NAMES[g_sfx_wave_id % 5]);
    ag_text(ix + 8, iy + 22, line, AG_TEXT);

    p = 0;
    p = s_append(line, p, 36, "PITCH: ");
    p = s_append_int(line, p, 36, g_sfx_f_start);
    p = s_append(line, p, 36, "->");
    p = s_append_int(line, p, 36, g_sfx_f_end);
    s_append(line, p, 36, " HZ");
    ag_text(ix + 8, iy + 36, line, AG_TEXT);

    p = 0;
    p = s_append(line, p, 36, "RATE : ");
    p = s_append_int(line, p, 36, (long)g_sfx_rate);
    s_append(line, p, 36, " HZ 8U");
    ag_text(ix + 8, iy + 50, line, AG_TEXT);

    p = 0;
    p = s_append(line, p, 36, "SIZE : ");
    p = s_append_int(line, p, 36, (long)(g_sfx_len + 44u));
    s_append(line, p, 36, " B WAV");
    ag_text(ix + 8, iy + 64, line, AG_TEXT);

    p = 0;
    p = s_append(line, p, 36, "PEAK : ");
    p = s_append_int(line, p, 36, g_sfx_peak_pct);
    p = s_append(line, p, 36, "% ");
    s_append(line, p, 36, st.opt_a[GEN_SFX] ? "ECHO ON" : "DRY");
    ag_text(ix + 8, iy + 78, line, AG_OK);
}

/* =========================================================================
 * GENERATOR 5: GEOMETRIC EMBLEM / ICON (Heraldic / Tech Vector Badge)
 * ========================================================================= */

typedef struct {
    unsigned c_bg;
    unsigned c_pri;
    unsigned c_sec;
    unsigned c_trim;
    unsigned c_glow;
    int sides;
    int layers;
    int motif;
    int split_mode;
} EmblemSpec;

static EmblemSpec g_emblem;

static void build_emblem_spec(EmblemSpec *em, int preset, u32 seed,
                              int complexity, int style, int hue_shift) {
    Rng r;
    rng_seed(&r, seed ^ ((u32)preset * 0x6c8e9cf5u) ^ 0x42424242u);
    int h0 = (int)(rng_next(&r) % 360u) + hue_shift;
    int h1 = h0 + 150 + rng_range(&r, -35, 35);
    int h2 = h0 + 40 + (style / 2);

    em->c_bg   = ag_hsv(h0, 120, 48);
    em->c_pri  = ag_hsv(h0, ag_clamp(165 + complexity / 2, 130, 235), 195);
    em->c_sec  = ag_hsv(h1, 200, 225);
    em->c_trim = (rng_next(&r) & 1u) ? ag_hsv(44 + hue_shift / 4, 155, 245)
                                     : ag_hsv(h2, 65, 242);
    em->c_glow = ag_hsv(h1, 235, 255);
    em->sides  = ag_clamp(4 + (style * 8) / 100, 3, 12);
    em->layers = ag_clamp(2 + complexity / 25, 2, 5);
    em->motif  = (int)(rng_next(&r) % 4u);
    em->split_mode = (int)(rng_next(&r) % 3u);
}

static void draw_emblem_at(int cx, int cy, int rad, int preset, u32 seed,
                           int complexity, int style, int hue_shift, int glow_on,
                           int clip_x0, int clip_y0, int clip_x1, int clip_y1) {
    EmblemSpec em;
    build_emblem_spec(&em, preset, seed, complexity, style, hue_shift);

    /* Subtle radiant glow halo (Hero size only so sheet cards stay crisp) */
    if (glow_on && rad >= 50) {
        for (int g = 3; g >= 1; --g) {
            int gr = rad + g * 5;
            ag_circle(cx, cy, gr, ag_blend(0x0b0f17u, em.c_glow, 45 - g * 10));
        }
    }

    int vx[32], vy[32];

    if (preset == 0) {
        /* SHIELD: Smooth curved scanline heater shield with clipped heraldry */
        int w_max = (rad * 84) / 100;
        int top = cy - (rad * 86) / 100;
        int mid = cy + (rad * 8) / 100;
        int bot = cy + (rad * 94) / 100;
        int rim_w = rad >= 50 ? 4 : 2;
        int inner_off = rad >= 50 ? 9 : 4;
        unsigned c_dark = rgb_shade(em.c_pri, 175);
        unsigned c_rim_hi = ag_blend(em.c_trim, 0xffffffu, 75);

        for (int y = top; y <= bot; ++y) {
            if (y < clip_y0 || y >= clip_y1) continue;
            int hw;
            if (y <= mid) {
                hw = w_max;
            } else {
                int span = ag_max(1, bot - mid);
                int t = ((y - mid) * 256) / span; /* 0..256 */
                /* Smooth quadratic Gothic taper to pointed base */
                int curve = 256 - ((t * t) >> 8);
                hw = (w_max * curve) >> 8;
            }
            int x0 = cx - hw;
            int x1 = cx + hw;
            for (int x = x0; x <= x1; ++x) {
                if (x < clip_x0 || x >= clip_x1) continue;
                int dist_edge = ag_min(ag_min(x - x0, x1 - x), ag_min(y - top, bot - y));
                unsigned col;
                if (dist_edge < rim_w) {
                    col = (x < cx || y < cy) ? c_rim_hi : em.c_trim;
                } else if (dist_edge == inner_off && rad >= 32) {
                    col = ag_blend(em.c_pri, em.c_trim, 130);
                } else {
                    col = em.c_pri;
                    if (em.split_mode == 0) {
                        /* Per Pale / Quarterly */
                        if ((x >= cx) ^ (y >= cy && complexity > 55)) col = (complexity > 55) ? em.c_sec : c_dark;
                    } else if (em.split_mode == 1) {
                        /* Bold Heraldic Chevron */
                        int cy_band = cy - rad / 6 + (ag_abs(x - cx) * 75) / 100;
                        if (ag_abs(y - cy_band) < (rad * 18) / 100) col = em.c_sec;
                        else if (x >= cx) col = c_dark;
                    } else {
                        /* Diagonal Bend */
                        int diag = (x - cx) - (y - cy);
                        if (ag_abs(diag) < (rad * 22) / 100) col = em.c_sec;
                        else if (diag > 0) col = c_dark;
                    }
                    /* Subtle top specular enamel sheen */
                    if (y < cy - rad / 4) col = ag_blend(col, 0xffffffu, 28);
                }
                ag_px(x, y, col);
            }
        }
    } else if (preset == 1) {
        /* HEX TECH: Chamfered Hexagon + Circuit Nodes + Isometric Core */
        int n = (em.sides < 6) ? 6 : ((em.sides > 8) ? 8 : em.sides);
        for (int i = 0; i < n; ++i) {
            int ang = (i * 360) / n + 30;
            vx[i] = cx + (ag_cos256(ang) * rad) / 256;
            vy[i] = cy + (ag_sin256(ang) * rad) / 256;
        }
        ag_fill_poly_clip(vx, vy, n, em.c_bg, clip_x0, clip_y0, clip_x1, clip_y1);
        ag_stroke_poly(vx, vy, n, rad >= 50 ? 2 : 1, em.c_trim);

        /* Inner tech ring & spokes */
        int ir = (rad * 74) / 100;
        for (int i = 0; i < n; ++i) {
            int ang = (i * 360) / n + 30;
            int px = cx + (ag_cos256(ang) * ir) / 256;
            int py = cy + (ag_sin256(ang) * ir) / 256;
            ag_line(cx, cy, px, py, em.c_pri);
            if (rad >= 30) ag_fill_circle(px, py, rad >= 55 ? 4 : 2, em.c_glow);
            vx[i] = px; vy[i] = py;
        }
        ag_stroke_poly(vx, vy, n, 1, em.c_sec);

        /* Isometric 3-face cube centerpiece */
        int cr = (rad * 44) / 100;
        int top_y = cy - cr;
        int mid_x = (cr * 222) / 256;
        int mid_y = cy - cr / 2;
        int bot_y = cy + cr / 2;
        int f1x[4] = { cx, cx + mid_x, cx, cx - mid_x };
        int f1y[4] = { top_y, mid_y, cy, mid_y };
        int f2x[4] = { cx - mid_x, cx, cx, cx - mid_x };
        int f2y[4] = { mid_y, cy, cy + cr, bot_y };
        int f3x[4] = { cx, cx + mid_x, cx + mid_x, cx };
        int f3y[4] = { cy, mid_y, bot_y, cy + cr };
        ag_fill_poly_clip(f1x, f1y, 4, ag_blend(em.c_sec, 0xffffffu, 70), clip_x0, clip_y0, clip_x1, clip_y1);
        ag_fill_poly_clip(f2x, f2y, 4, em.c_pri, clip_x0, clip_y0, clip_x1, clip_y1);
        ag_fill_poly_clip(f3x, f3y, 4, rgb_shade(em.c_pri, 155), clip_x0, clip_y0, clip_x1, clip_y1);
    } else if (preset == 2) {
        /* CREST: Multi-Layered Starburst Medallion */
        int pts = ag_clamp(em.sides, 4, 12);
        int inner_r = (rad * (38 + (complexity / 4))) / 100;
        for (int i = 0; i < pts * 2; ++i) {
            int ang = (i * 180) / pts - 90;
            int rr = (i & 1) ? inner_r : rad;
            vx[i] = cx + (ag_cos256(ang) * rr) / 256;
            vy[i] = cy + (ag_sin256(ang) * rr) / 256;
        }
        ag_fill_poly_clip(vx, vy, pts * 2, em.c_pri, clip_x0, clip_y0, clip_x1, clip_y1);
        ag_stroke_poly(vx, vy, pts * 2, 1, em.c_trim);

        /* Second rotated star layer */
        for (int i = 0; i < pts * 2; ++i) {
            int ang = (i * 180) / pts - 90 + (180 / pts);
            int rr = (i & 1) ? ((rad * 30) / 100) : ((rad * 72) / 100);
            vx[i] = cx + (ag_cos256(ang) * rr) / 256;
            vy[i] = cy + (ag_sin256(ang) * rr) / 256;
        }
        ag_fill_poly_clip(vx, vy, pts * 2, em.c_sec, clip_x0, clip_y0, clip_x1, clip_y1);
        ag_fill_circle(cx, cy, (rad * 32) / 100, em.c_bg);
        ag_circle(cx, cy, (rad * 32) / 100, em.c_trim);
    } else {
        /* ORBITAL: Sci-Fi Astrolabe & Planetary Ring Emblem */
        ag_fill_circle(cx, cy, (rad * 88) / 100, em.c_bg);
        ag_circle(cx, cy, (rad * 88) / 100, em.c_trim);
        ag_circle(cx, cy, (rad * 82) / 100, em.c_pri);

        int orbits = ag_clamp(2 + complexity / 35, 2, 4);
        for (int o = 0; o < orbits; ++o) {
            int tilt = o * (180 / orbits) + (style * 90) / 100;
            int ct = ag_cos256(tilt), st_v = ag_sin256(tilt);
            int rx = (rad * 82) / 100;
            int ry = (rad * 30) / 100;
            int prev_x = 0, prev_y = 0;
            unsigned oc = (o & 1) ? em.c_glow : em.c_sec;
            for (int a = 0; a <= 360; a += 10) {
                int ex = (ag_cos256(a) * rx) / 256;
                int ey = (ag_sin256(a) * ry) / 256;
                int px = cx + (ex * ct - ey * st_v) / 256;
                int py = cy + (ex * st_v + ey * ct) / 256;
                if (a > 0) ag_line(prev_x, prev_y, px, py, oc);
                prev_x = px; prev_y = py;
            }
            /* Orbiting satellite node */
            int sa = 45 + o * 115;
            int ex = (ag_cos256(sa) * rx) / 256;
            int ey = (ag_sin256(sa) * ry) / 256;
            int sx = cx + (ex * ct - ey * st_v) / 256;
            int sy = cy + (ex * st_v + ey * ct) / 256;
            ag_fill_circle(sx, sy, rad >= 50 ? 5 : 2, em.c_trim);
        }
        ag_fill_circle(cx, cy, (rad * 30) / 100, em.c_pri);
        ag_fill_circle(cx - rad / 12, cy - rad / 12, (rad * 12) / 100, ag_blend(em.c_pri, 0xffffffu, 110));
    }

    /* Central Heraldic / Tech Sigil Motif (for Shield & Crest) */
    if (preset == 0 || preset == 2) {
        int mr = (rad * (preset == 0 ? 34 : 20)) / 100;
        if (em.motif == 0) {
            /* 4-point North Star */
            for (int i = 0; i < 8; ++i) {
                int ang = i * 45 - 90;
                int rr = (i & 1) ? (mr * 35) / 100 : mr;
                vx[i] = cx + (ag_cos256(ang) * rr) / 256;
                vy[i] = cy + (ag_sin256(ang) * rr) / 256;
            }
            ag_fill_poly_clip(vx, vy, 8, em.c_trim, clip_x0, clip_y0, clip_x1, clip_y1);
        } else if (em.motif == 1) {
            /* Diamond Jewel */
            int dx[4] = { cx, cx + (mr * 70)/100, cx, cx - (mr * 70)/100 };
            int dy[4] = { cy - mr, cy, cy + mr, cy };
            ag_fill_poly_clip(dx, dy, 4, em.c_glow, clip_x0, clip_y0, clip_x1, clip_y1);
            ag_stroke_poly(dx, dy, 4, 1, 0xffffffu);
        } else if (em.motif == 2) {
            /* Twin Wings / Upward Delta */
            int dx[4] = { cx, cx + mr, cx, cx - mr };
            int dy[4] = { cy - mr, cy + (mr * 60)/100, cy + (mr * 15)/100, cy + (mr * 60)/100 };
            ag_fill_poly_clip(dx, dy, 4, em.c_trim, clip_x0, clip_y0, clip_x1, clip_y1);
        } else {
            /* Crosshair Ring */
            ag_circle(cx, cy, mr, em.c_trim);
            ag_fill_circle(cx, cy, mr / 2, em.c_glow);
            ag_line(cx - mr, cy, cx + mr, cy, em.c_trim);
            ag_line(cx, cy - mr, cx, cy + mr, em.c_trim);
        }
    }
}

static int render_emblem_stage(int clicked, int mx, int my) {
    int changed = 0;
    build_emblem_spec(&g_emblem, st.preset[GEN_EMBLEM], st.seed,
                      st.complexity, st.style, st.hue_shift);

    if (st.opt_b[GEN_EMBLEM]) {
        /* 6x Emblem Badge Showcase Sheet (3x2) */
        ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x0a0f18u);
        for (int i = 0; i < 6; ++i) {
            int col = i % 3;
            int row = i / 3;
            int bx = VP_X + 10 + col * 128;
            int by = VP_Y + 8 + row * 114;
            u32 vseed = st.seed + (u32)i;
            int sel = (i == 0);
            ag_panel(bx, by, 122, 106, 0x0f1624u, sel ? GEN_ACCENTS[GEN_EMBLEM] : AG_BORDER);
            draw_emblem_at(bx + 61, by + 46, 36, st.preset[GEN_EMBLEM], vseed,
                           st.complexity, st.style, st.hue_shift, st.opt_a[GEN_EMBLEM],
                           bx + 2, by + 2, bx + 120, by + 90);
            char lbl[16];
            int p = s_append(lbl, 0, 16, "#");
            s_append_int(lbl, p, 16, (long)vseed);
            ag_text_clip(bx + 36, by + 92, 60, lbl, sel ? AG_ACCENT : AG_MUTED);
            if (clicked && ag_hit(mx, my, bx, by, 122, 106) && !sel) {
                st.seed = vseed;
                changed = 1;
            }
        }
        return changed;
    }

    /* Hero Vector Stage + Blueprint Guides + Multi-Size Icon Strip */
    ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x090d16u);
    int hcx = VP_X + 130, hcy = VP_Y + 120;
    for (int gx = VP_X + 20; gx < VP_X + 250; gx += 22)
        ag_rect(gx, VP_Y + 10, 1, VP_H - 20, 0x111928u);
    for (int gy = VP_Y + 14; gy < VP_Y + VP_H - 10; gy += 22)
        ag_rect(VP_X + 10, gy, 240, 1, 0x111928u);
    ag_circle(hcx, hcy, 96, 0x1a263cu);

    draw_emblem_at(hcx, hcy, 84, st.preset[GEN_EMBLEM], st.seed,
                   st.complexity, st.style, st.hue_shift, st.opt_a[GEN_EMBLEM],
                   VP_X + 4, VP_Y + 4, VP_X + 256, VP_Y + VP_H - 4);

    /* Right column: App Icon Sizes & Palette */
    int rx = VP_X + 266;
    ag_text(rx, VP_Y + 12, "ICON SCALES", AG_MUTED);
    ag_panel(rx, VP_Y + 24, 124, 134, 0x0e1422u, AG_BORDER);
    draw_emblem_at(rx + 62, VP_Y + 62, 28, st.preset[GEN_EMBLEM], st.seed,
                   st.complexity, st.style, st.hue_shift, 0,
                   rx + 2, VP_Y + 26, rx + 122, VP_Y + 104);
    ag_text(rx + 46, VP_Y + 96, "64 PX", AG_MUTED);
    draw_emblem_at(rx + 36, VP_Y + 128, 16, st.preset[GEN_EMBLEM], st.seed,
                   st.complexity, st.style, st.hue_shift, 0,
                   rx + 2, VP_Y + 108, rx + 68, VP_Y + 154);
    draw_emblem_at(rx + 90, VP_Y + 128, 10, st.preset[GEN_EMBLEM], st.seed,
                   st.complexity, st.style, st.hue_shift, 0,
                   rx + 70, VP_Y + 108, rx + 120, VP_Y + 154);
    ag_text(rx + 22, VP_Y + 148, "32", AG_MUTED);
    ag_text(rx + 84, VP_Y + 148, "16", AG_MUTED);

    ag_text(rx, VP_Y + 168, "EMBLEM TOKENS", AG_MUTED);
    unsigned toks[5] = { g_emblem.c_bg, g_emblem.c_pri, g_emblem.c_sec, g_emblem.c_trim, g_emblem.c_glow };
    for (int i = 0; i < 5; ++i) {
        ag_swatch(rx + i * 25, VP_Y + 180, 21, toks[i], 0, 0, 0, 0);
    }
    char hbuf[16];
    s_append_hex6(hbuf, 0, 16, g_emblem.c_pri);
    ag_text(rx, VP_Y + 208, hbuf, AG_TEXT);
    s_append_hex6(hbuf, 0, 16, g_emblem.c_trim);
    ag_text(rx + 60, VP_Y + 208, hbuf, AG_MUTED);
    return changed;
}

/* =========================================================================
 * GENERATOR 6: COLOR THEME & PALETTE (VibeOS / ArtCraft Token Studio)
 * ========================================================================= */

typedef struct {
    unsigned tok[12];
    int contrast_x10;
} ThemePalette;

static ThemePalette g_theme;

static const char *const THEME_TOK_NAMES[12] = {
    "BG", "SURFACE", "CARD", "BORDER",
    "TEXT", "MUTED", "ACCENT", "ACCENT2",
    "OK", "WARN", "DANGER", "GLOW"
};

static int contrast_ratio_x10(unsigned a, unsigned b) {
    int la = rgb_luma(a);
    int lb = rgb_luma(b);
    int hi = ag_max(la, lb);
    int lo = ag_min(la, lb);
    return ((hi + 13) * 10) / (lo + 13);
}

static void generate_theme(int preset, u32 seed, int complexity, int style,
                           int hue_shift, int light_mode) {
    Rng r;
    rng_seed(&r, seed ^ ((u32)preset * 0x41c64e6du) ^ 0x77e3e001u);

    int base_h = 210;
    int sat_bg = 65;
    int sat_ac = 205;
    if (preset == 0) { /* CYBER */
        base_h = 200 + rng_range(&r, -25, 45);
        sat_bg = 85;
        sat_ac = 230;
    } else if (preset == 1) { /* SUNSET */
        base_h = 335 + rng_range(&r, -25, 40);
        sat_bg = 78;
        sat_ac = 215;
    } else if (preset == 2) { /* FOREST */
        base_h = 142 + rng_range(&r, -22, 32);
        sat_bg = 68;
        sat_ac = 185;
    } else { /* MONO */
        base_h = 215 + rng_range(&r, -30, 30);
        sat_bg = 18;
        sat_ac = 165;
    }

    base_h = (base_h + hue_shift) % 360;
    sat_ac = ag_clamp((sat_ac * (55 + complexity)) / 100, 60, 250);
    int bg_tint = ag_clamp((sat_bg * (40 + complexity)) / 100, 10, 125);

    /* Harmony rule from style slider: Analogous / Split / Triadic / Complement */
    int sec_off = (style < 25) ? 32 : ((style < 50) ? 120 : ((style < 75) ? 155 : 180));
    int acc_h = (base_h + ((preset == 3) ? rng_range(&r, 0, 359) : rng_range(&r, -18, 28))) % 360;
    int acc2_h = (acc_h + sec_off) % 360;

    if (!light_mode) {
        g_theme.tok[0] = ag_hsv(base_h, bg_tint, 24);                     /* BG */
        g_theme.tok[1] = ag_hsv(base_h, ag_max(bg_tint - 8, 8), 38);      /* SURFACE */
        g_theme.tok[2] = ag_hsv(base_h, ag_max(bg_tint - 12, 8), 54);     /* CARD */
        g_theme.tok[3] = ag_hsv(base_h, ag_max(bg_tint - 10, 10), 88);    /* BORDER */
        g_theme.tok[4] = ag_hsv(base_h, 18, 244);                         /* TEXT */
        g_theme.tok[5] = ag_hsv(base_h, 45, 162);                         /* MUTED */
        g_theme.tok[6] = ag_hsv(acc_h,  sat_ac, 248);                     /* ACCENT */
        g_theme.tok[7] = ag_hsv(acc2_h, ag_max(sat_ac - 15, 70), 238);    /* ACCENT2 */
        g_theme.tok[8] = ag_hsv(142 + (hue_shift / 12), 190, 212);        /* OK */
        g_theme.tok[9] = ag_hsv(38  + (hue_shift / 12), 220, 242);        /* WARN */
        g_theme.tok[10]= ag_hsv(356 + (hue_shift / 12), 205, 238);        /* DANGER */
        g_theme.tok[11]= ag_hsv(acc_h,  ag_min(sat_ac + 15, 255), 115);   /* GLOW */
    } else {
        g_theme.tok[0] = ag_hsv(base_h, ag_min(bg_tint / 3, 24), 246);    /* BG */
        g_theme.tok[1] = ag_hsv(base_h, ag_min(bg_tint / 4, 18), 255);    /* SURFACE */
        g_theme.tok[2] = ag_hsv(base_h, ag_min(bg_tint / 2, 34), 236);    /* CARD */
        g_theme.tok[3] = ag_hsv(base_h, ag_min(bg_tint / 2, 48), 192);    /* BORDER */
        g_theme.tok[4] = ag_hsv(base_h, 45, 28);                          /* TEXT */
        g_theme.tok[5] = ag_hsv(base_h, 38, 102);                         /* MUTED */
        g_theme.tok[6] = ag_hsv(acc_h,  sat_ac, 198);                     /* ACCENT */
        g_theme.tok[7] = ag_hsv(acc2_h, ag_max(sat_ac - 15, 70), 186);    /* ACCENT2 */
        g_theme.tok[8] = ag_hsv(142 + (hue_shift / 12), 205, 165);        /* OK */
        g_theme.tok[9] = ag_hsv(36  + (hue_shift / 12), 230, 196);        /* WARN */
        g_theme.tok[10]= ag_hsv(356 + (hue_shift / 12), 215, 198);        /* DANGER */
        g_theme.tok[11]= ag_hsv(acc_h,  ag_min(sat_ac / 2, 95), 225);     /* GLOW */
    }
    g_theme.contrast_x10 = contrast_ratio_x10(g_theme.tok[4], g_theme.tok[1]);
}

static int render_theme_stage(int clicked, int mx, int my) {
    int changed = 0;
    unsigned *t = g_theme.tok;

    if (st.opt_b[GEN_THEME]) {
        /* Full Poster Palette Card (6 big color columns) */
        int cols[6] = { 0, 1, 6, 7, 8, 9 };
        int cw = (VP_W - 12) / 6;
        ag_rect(VP_X, VP_Y, VP_W, VP_H, t[0]);
        for (int i = 0; i < 6; ++i) {
            int idx = cols[i];
            int bx = VP_X + 6 + i * cw;
            ag_rect(bx + 2, VP_Y + 8, cw - 4, VP_H - 46, t[idx]);
            ag_frame(bx + 2, VP_Y + 8, cw - 4, VP_H - 46, t[3]);
            unsigned fg = rgb_luma(t[idx]) > 135 ? 0x11151eu : 0xf4f7fcu;
            ag_text_clip(bx + 6, VP_Y + VP_H - 54, cw - 10, THEME_TOK_NAMES[idx], fg);
            char hx[12];
            s_append_hex6(hx, 0, 12, t[idx]);
            ag_text_clip(bx + 5, VP_Y + VP_H - 28, cw - 6, hx, t[4]);
            if (clicked && ag_hit(mx, my, bx + 2, VP_Y + 8, cw - 4, VP_H - 46)) {
                st.selected_swatch = idx;
                changed = 1;
            }
        }
        return changed;
    }

    /* Left Half: Live VibeOS Mini-Desktop & App Window Preview */
    int dx = VP_X + 6, dy = VP_Y + 6, dw = 192, dh = VP_H - 12;
    ag_grad_v(dx, dy, dw, dh, t[0], ag_blend(t[0], t[11], 95));
    ag_frame(dx, dy, dw, dh, t[3]);

    /* Mini top menu bar */
    ag_rect(dx + 1, dy + 1, dw - 2, 14, t[1]);
    ag_rect(dx + 1, dy + 15, dw - 2, 1, t[3]);
    ag_text(dx + 6, dy + 5, "VibeOS", t[4]);
    ag_text(dx + dw - 34, dy + 5, "12:45", t[5]);

    /* Mini App Window inside desktop */
    int wx = dx + 10, wy = dy + 24, ww = dw - 20, wh = dh - 56;
    ag_rect(wx + 3, wy + 3, ww, wh, 0x05070cu);
    ag_panel(wx, wy, ww, wh, t[1], t[3]);
    ag_rect(wx + 1, wy + 1, ww - 2, 16, t[2]);
    ag_rect(wx + 1, wy + 17, ww - 2, 1, t[3]);
    ag_fill_circle(wx + 9,  wy + 9, 3, t[10]);
    ag_fill_circle(wx + 19, wy + 9, 3, t[9]);
    ag_fill_circle(wx + 29, wy + 9, 3, t[8]);
    ag_text(wx + 40, wy + 6, "ArtCraft UI", t[4]);

    /* Mini Sidebar + Card + Controls */
    ag_rect(wx + 1, wy + 18, 42, wh - 19, ag_blend(t[0], t[1], 130));
    ag_rect(wx + 43, wy + 18, 1, wh - 19, t[3]);
    ag_rect(wx + 5, wy + 24, 34, 11, t[6]);
    ag_text(wx + 8, wy + 26, "HOME", rgb_luma(t[6]) > 140 ? 0x10141cu : 0xffffffu);
    ag_text(wx + 8, wy + 42, "DOCS", t[5]);
    ag_text(wx + 8, wy + 55, "ART",  t[5]);
    ag_text(wx + 8, wy + 68, "SYS",  t[5]);

    /* Content Area */
    int cx = wx + 50, cy = wy + 24, cw = ww - 56;
    ag_panel(cx, cy, cw, 56, t[2], t[3]);
    ag_text_clip(cx + 6, cy + 7, cw - 12, "Token Preview", t[4]);
    ag_text_clip(cx + 6, cy + 19, cw - 12, "Live contrast OK", t[5]);
    /* Progress bar */
    ag_panel(cx + 6, cy + 32, cw - 12, 8, t[0], t[3]);
    ag_rect(cx + 7, cy + 33, ((cw - 14) * 72) / 100, 6, t[6]);
    /* Pill badge */
    ag_rect(cx + 6, cy + 44, 46, 8, t[7]);
    ag_text(cx + 10, cy + 45, "ACTIVE", rgb_luma(t[7]) > 140 ? 0x10141cu : 0xffffffu);

    /* Action buttons */
    ag_panel(cx, cy + 64, 54, 18, t[6], t[6]);
    ag_text(cx + 10, cy + 70, "APPLY", rgb_luma(t[6]) > 140 ? 0x10141cu : 0xffffffu);
    ag_panel(cx + 58, cy + 64, 54, 18, t[2], t[3]);
    ag_text(cx + 66, cy + 70, "RESET", t[4]);

    /* Semantic status badges + mini toggle & input preview */
    ag_rect(cx, cy + 88, 32, 10, t[8]);
    ag_text(cx + 9, cy + 90, "OK", rgb_luma(t[8]) > 140 ? 0x10141cu : 0xffffffu);
    ag_rect(cx + 38, cy + 88, 34, 10, t[9]);
    ag_text(cx + 43, cy + 90, "WRN", rgb_luma(t[9]) > 140 ? 0x10141cu : 0xffffffu);
    ag_rect(cx + 78, cy + 88, 34, 10, t[10]);
    ag_text(cx + 83, cy + 90, "ERR", rgb_luma(t[10]) > 140 ? 0x10141cu : 0xffffffu);

    ag_panel(cx, cy + 106, cw, 24, t[2], t[3]);
    ag_text(cx + 6, cy + 114, "Glass FX", t[4]);
    ag_panel(cx + cw - 30, cy + 112, 24, 12, t[6], t[6]);
    ag_rect(cx + cw - 16, cy + 114, 8, 8, 0xffffffu);

    /* Mini Dock */
    ag_panel(dx + 42, dy + dh - 22, dw - 84, 16, t[1], t[3]);
    for (int i = 0; i < 5; ++i) {
        ag_rect(dx + 50 + i * 19, dy + dh - 19, 12, 10, t[6 + (i % 5)]);
    }

    /* Right Half: 12 Clickable Semantic Token Swatches (2x6) */
    int sx0 = VP_X + 206, sy0 = VP_Y + 6;
    for (int i = 0; i < 12; ++i) {
        int col = i & 1;
        int row = i >> 1;
        int bx = sx0 + col * 94;
        int by = sy0 + row * 38;
        int sel = (st.selected_swatch == i);
        ag_panel(bx, by, 90, 34, 0x0e1420u, sel ? AG_ACCENT : AG_BORDER);
        ag_swatch(bx + 4, by + 5, 24, t[i], sel, 0, 0, 0);
        ag_text_clip(bx + 32, by + 6, 54, THEME_TOK_NAMES[i], AG_TEXT);
        char hx[12];
        s_append_hex6(hx, 0, 12, t[i]);
        ag_text(bx + 32, by + 19, hx, AG_MUTED);
        if (clicked && ag_hit(mx, my, bx, by, 90, 34)) {
            st.selected_swatch = i;
            changed = 1;
        }
    }
    return changed;
}

/* =========================================================================
 * Master Regeneration & Export Engine
 * ========================================================================= */

static void regenerate_active(void) {
    int m = st.mode;
    int p = st.preset[m];
    if (m == GEN_SPRITE) {
        generate_sprite(&g_sprite, p, st.seed, st.complexity, st.style,
                        st.hue_shift, st.opt_a[GEN_SPRITE]);
    } else if (m == GEN_PLANET) {
        generate_planet(p, st.seed, st.complexity, st.style, st.opt_a[GEN_PLANET]);
    } else if (m == GEN_DUNGEON) {
        generate_dungeon(p, st.seed, st.complexity, st.style);
    } else if (m == GEN_SFX) {
        generate_sfx(p, st.seed, st.complexity, st.style, st.hue_shift,
                     st.opt_a[GEN_SFX], st.opt_b[GEN_SFX]);
    } else if (m == GEN_EMBLEM) {
        build_emblem_spec(&g_emblem, p, st.seed, st.complexity, st.style, st.hue_shift);
    } else if (m == GEN_THEME) {
        generate_theme(p, st.seed, st.complexity, st.style, st.hue_shift,
                       st.opt_a[GEN_THEME]);
    }
}

/* Build unique /home/user/<base>.<ext> (auto-incrementing -2..-99 on EEXIST) */
static long save_with_auto_suffix(const char *base, const char *ext, int kind,
                                  const void *data, unsigned len,
                                  int sx, int sy, int sw, int sh,
                                  char *saved_path, int path_cap) {
    char path[64];
    for (int idx = 1; idx <= 99; ++idx) {
        int p = 0;
        p = s_append(path, p, 64, "/home/user/");
        p = s_append(path, p, 64, base);
        if (idx > 1) {
            p = s_append(path, p, 64, "-");
            p = s_append_int(path, p, 64, idx);
        }
        p = s_append(path, p, 64, ".");
        s_append(path, p, 64, ext);

        long rc;
        if (kind == 0) {
            rc = ag_save_bmp_region(path, sx, sy, sw, sh);
        } else if (kind == 1) {
            rc = ag_save_wav_u8(path, (const unsigned char *)data, len, g_sfx_rate);
        } else {
            rc = vibe_save_file(path, data, len);
        }
        if (rc >= 0) {
            ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void export_current_asset(int force_bmp) {
    char saved[64];
    saved[0] = 0;
    long rc;

    if (!force_bmp && st.mode == GEN_SFX) {
        rc = save_with_auto_suffix("crafted", "wav", 1, g_sfx_pcm, g_sfx_len,
                                   0, 0, 0, 0, saved, 64);
    } else if (!force_bmp && st.mode == GEN_DUNGEON) {
        unsigned txt_len = format_dungeon_ascii();
        rc = save_with_auto_suffix("crafted", "txt", 2, g_dg_ascii, txt_len,
                                   0, 0, 0, 0, saved, 64);
    } else {
        rc = save_with_auto_suffix("crafted", "bmp", 0, (const void *)0, 0,
                                   VP_X, VP_Y, VP_W, VP_H, saved, 64);
    }

    if (rc >= 0) {
        ag_scpy(st.last_saved, saved, 64);
        int p = s_append(st.status_msg, 0, 64, "SAVED ");
        /* Strip /home/user/ prefix for compact top badge */
        const char *short_name = saved;
        if (vu_strncmp(saved, "/home/user/", 11) == 0) short_name = saved + 11;
        s_append(st.status_msg, p, 64, short_name);
    } else {
        int p = s_append(st.status_msg, 0, 64, "EXPORT ERR ");
        s_append_int(st.status_msg, p, 64, rc);
    }
}

/* =========================================================================
 * Full Studio Chrome & Frame Renderer
 * ========================================================================= */

static void build_stage_footer(char *out, int cap) {
    int p = 0;
    if (st.mode == GEN_SPRITE) {
        p = s_append(out, p, cap, "16x16 PX  BODY:");
        p = s_append_int(out, p, cap, g_sprite.filled_count);
        p = s_append(out, p, cap, "  EDGE:");
        p = s_append_int(out, p, cap, g_sprite.outline_count);
        s_append(out, p, cap, st.opt_b[GEN_SPRITE] ? "  SHEET:8x" : "  SCALE:12x");
    } else if (st.mode == GEN_PLANET) {
        p = s_append(out, p, cap, "200x120  LAND:");
        p = s_append_int(out, p, cap, g_map_land_pct);
        p = s_append(out, p, cap, "%  SEA:");
        p = s_append_int(out, p, cap, 100 - g_map_land_pct);
        p = s_append(out, p, cap, "%  PEAK:");
        s_append_int(out, p, cap, g_map_peak);
    } else if (st.mode == GEN_DUNGEON) {
        p = s_append(out, p, cap, "49x29  ROOMS:");
        p = s_append_int(out, p, cap, g_dg_room_count);
        p = s_append(out, p, cap, "  DOORS:");
        p = s_append_int(out, p, cap, g_dg_door_count);
        p = s_append(out, p, cap, "  S->E:");
        p = s_append_int(out, p, cap, g_dg_path_len);
        s_append(out, p, cap, " STEPS");
    } else if (st.mode == GEN_SFX) {
        p = s_append(out, p, cap, SFX_WAVE_NAMES[g_sfx_wave_id % 5]);
        p = s_append(out, p, cap, "  ");
        p = s_append_int(out, p, cap, g_sfx_dur_ms);
        p = s_append(out, p, cap, "MS  ");
        p = s_append_int(out, p, cap, (long)g_sfx_len);
        s_append(out, p, cap, " SAMPLES");
    } else if (st.mode == GEN_EMBLEM) {
        p = s_append(out, p, cap, "VECTOR BADGE  SIDES:");
        p = s_append_int(out, p, cap, g_emblem.sides);
        p = s_append(out, p, cap, "  LAYERS:");
        s_append_int(out, p, cap, g_emblem.layers);
    } else {
        int sw = ag_clamp(st.selected_swatch, 0, 11);
        p = s_append(out, p, cap, THEME_TOK_NAMES[sw]);
        p = s_append(out, p, cap, " ");
        p = s_append_hex6(out, p, cap, g_theme.tok[sw]);
        p = s_append(out, p, cap, "  TEXT/SURF ");
        p = s_append_int(out, p, cap, g_theme.contrast_x10 / 10);
        p = s_append(out, p, cap, ".");
        p = s_append_int(out, p, cap, g_theme.contrast_x10 % 10);
        s_append(out, p, cap, ":1");
    }
}

/* Returns bitmask: bit0 = state changed (re-render), bit1 = exported */
static int draw_studio_frame(int clicked, int mx, int my) {
    int changed = 0;
    unsigned accent = GEN_ACCENTS[st.mode];

    ag_clear(AG_BG);

    /* Top Bar */
    char badge[32];
    if (st.status_msg[0]) {
        ag_scpy(badge, st.status_msg, 32);
    } else {
        int p = s_append(badge, 0, 32, "SEED #");
        s_append_int(badge, p, 32, (long)st.seed);
    }
    ag_topbar("CRAFTANYTHING", "Procedural Asset Studio", badge);

    /* 6 Asset Generator Tabs */
    for (int i = 0; i < GEN_COUNT; ++i) {
        int tx = 9 + i * 104;
        if (ag_button(tx, 27, 102, 21, GEN_TAB_NAMES[i],
                      st.mode == i, GEN_ACCENTS[i], clicked, mx, my)) {
            if (st.mode != i) {
                st.mode = i;
                st.editing_seed = 0;
                st.status_msg[0] = 0;
                changed = 1;
            }
        }
    }

    /* Left Stage Panel */
    ag_panel(STAGE_PANEL_X, STAGE_PANEL_Y, STAGE_PANEL_W, STAGE_PANEL_H, AG_PANEL, AG_BORDER);

    char codename[36];
    make_codename(codename, 36, st.mode, st.preset[st.mode], st.seed);
    ag_rect(STAGE_PANEL_X + 8, STAGE_PANEL_Y + 6, 4, 11, accent);
    ag_text(STAGE_PANEL_X + 16, STAGE_PANEL_Y + 8, codename, AG_TEXT);
    ag_text(STAGE_PANEL_X + STAGE_PANEL_W - 68, STAGE_PANEL_Y + 8,
            PRESET_NAMES[st.mode][st.preset[st.mode] & 3], accent);

    /* Stage Viewport Frame & Active Domain Renderer */
    ag_panel(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2, AG_WELL, AG_BORDER2);
    if (st.mode == GEN_SPRITE) {
        if (render_sprite_stage(clicked, mx, my)) changed = 1;
    } else if (st.mode == GEN_PLANET) {
        render_planet_stage();
    } else if (st.mode == GEN_DUNGEON) {
        render_dungeon_stage();
    } else if (st.mode == GEN_SFX) {
        render_sfx_stage();
    } else if (st.mode == GEN_EMBLEM) {
        if (render_emblem_stage(clicked, mx, my)) changed = 1;
    } else {
        if (render_theme_stage(clicked, mx, my)) changed = 1;
    }

    /* Stage Footer Telemetry */
    char foot[72];
    build_stage_footer(foot, 72);
    ag_text_clip(VP_X, VP_Y + VP_H + 8, VP_W, foot, AG_MUTED);

    /* Right Control Inspector */
    ag_panel(INSP_X, INSP_Y, INSP_W, INSP_H, AG_PANEL, AG_BORDER);
    int ix = INSP_X + 8;
    int iw = INSP_W - 16; /* 186 px */

    /* 1. Prompt Presets (2x2 grid) */
    ag_text(ix, INSP_Y + 8, "PROMPT PRESET", AG_MUTED);
    for (int i = 0; i < 4; ++i) {
        int col = i & 1;
        int row = i >> 1;
        int bx = ix + col * 95;
        int by = INSP_Y + 20 + row * 22;
        if (ag_button(bx, by, 91, 19, PRESET_NAMES[st.mode][i],
                      st.preset[st.mode] == i, accent, clicked, mx, my)) {
            st.preset[st.mode] = i;
            st.editing_seed = 0;
            changed = 1;
        }
    }

    /* 2. Seed Control */
    ag_text(ix, INSP_Y + 69, "SEED", AG_MUTED);
    ag_text(ix + 104, INSP_Y + 69, st.editing_seed ? "TYPE 0-9" : "[-/+] [R]",
            st.editing_seed ? AG_WARN : AG_MUTED);

    int sy = INSP_Y + 81;
    if (ag_button(ix, sy, 22, 20, "-", 0, accent, clicked, mx, my)) {
        st.seed = (st.seed > 1u) ? (st.seed - 1u) : 999999u;
        st.editing_seed = 0;
        changed = 1;
    }

    /* Seed Input Field */
    int sfx = ix + 25, sfw = 86;
    ag_panel(sfx, sy, sfw, 20, AG_WELL, st.editing_seed ? AG_WARN : AG_BORDER2);
    char sstr[16];
    int sp = s_append(sstr, 0, 16, "#");
    sp = s_append_int(sstr, sp, 16, (long)st.seed);
    if (st.editing_seed) s_append(sstr, sp, 16, "_");
    ag_text_clip(sfx + 6, sy + 7, sfw - 10, sstr, st.editing_seed ? AG_WARN : AG_TEXT);
    if (clicked && ag_hit(mx, my, sfx, sy, sfw, 20)) {
        st.editing_seed = !st.editing_seed;
        changed = 1;
    }

    if (ag_button(ix + 114, sy, 22, 20, "+", 0, accent, clicked, mx, my)) {
        st.seed = (st.seed < 999999u) ? (st.seed + 1u) : 1u;
        st.editing_seed = 0;
        changed = 1;
    }
    if (ag_button(ix + 139, sy, 47, 20, "RND", 1, AG_ACCENT2, clicked, mx, my)) {
        st.seed = 1u + (rng_mix(st.seed ^ (u32)vibe_clock_ms() ^ 0x5a5a1234u) % 999999u);
        st.editing_seed = 0;
        changed = 1;
    }

    /* 3. Parameters Sliders */
    ag_text(ix, INSP_Y + 110, "PARAMETERS", AG_MUTED);
    if (ag_slider(ix, INSP_Y + 122, iw, 21, "Complex", &st.complexity, 1, 100,
                  clicked, mx, my)) {
        st.editing_seed = 0;
        changed = 1;
    }
    if (ag_slider(ix, INSP_Y + 148, iw, 21, "Sym/Style", &st.style, 0, 100,
                  clicked, mx, my)) {
        st.editing_seed = 0;
        changed = 1;
    }
    if (ag_slider(ix, INSP_Y + 174, iw, 21, "Hue Shift", &st.hue_shift, 0, 359,
                  clicked, mx, my)) {
        st.editing_seed = 0;
        changed = 1;
    }

    /* Rainbow Hue Preview Bar */
    for (int i = 0; i < iw; ++i) {
        int h = (i * 360) / iw;
        ag_rect(ix + i, INSP_Y + 198, 1, 5, ag_hsv(h, 220, 235));
    }
    int hx = ix + (st.hue_shift * (iw - 3)) / 359;
    ag_rect(hx, INSP_Y + 197, 3, 7, 0xffffffu);

    /* 4. Domain Options / View Toggles */
    ag_text(ix, INSP_Y + 210, "VIEW & OPTIONS", AG_MUTED);
    if (ag_button(ix, INSP_Y + 222, 91, 20, OPT_A_LABELS[st.mode],
                  st.opt_a[st.mode], accent, clicked, mx, my)) {
        st.opt_a[st.mode] = !st.opt_a[st.mode];
        changed = 1;
    }
    if (ag_button(ix + 95, INSP_Y + 222, 91, 20, OPT_B_LABELS[st.mode],
                  st.opt_b[st.mode], accent, clicked, mx, my)) {
        st.opt_b[st.mode] = !st.opt_b[st.mode];
        changed = 1;
    }

    /* 5. Export Asset Action */
    const char *exp_lbl = "EXPORT BMP [S]";
    const char *exp_hint = "/home/user/crafted.bmp";
    if (st.mode == GEN_SFX) {
        exp_lbl = "EXPORT WAV [S]";
        exp_hint = "/home/user/crafted.wav";
    } else if (st.mode == GEN_DUNGEON) {
        exp_lbl = "EXPORT TXT [S]";
        exp_hint = "/home/user/crafted.txt";
    }

    int has_alt_bmp = (st.mode == GEN_SFX || st.mode == GEN_DUNGEON);
    int main_exp_w = has_alt_bmp ? 132 : iw;
    if (ag_button(ix, INSP_Y + 249, main_exp_w, 22, exp_lbl, 1, AG_OK, clicked, mx, my)) {
        export_current_asset(0);
        changed = 1;
    }
    if (has_alt_bmp) {
        if (ag_button(ix + 136, INSP_Y + 249, 50, 22, "BMP", 0, AG_ACCENT, clicked, mx, my)) {
            export_current_asset(1);
            changed = 1;
        }
    }
    ag_text_clip(ix, INSP_Y + 275, iw, st.last_saved[0] ? st.last_saved : exp_hint, AG_MUTED);

    /* Bottom Status Bar */
    ag_statusbar("1-6:Mode  P:Preset  R:Random  -/+:Seed  [/]:Cmplx  S:Export  Q/Esc:Quit",
                 "640x360 INT STUDIO");
    return changed;
}

/* =========================================================================
 * Default Studio State, CLI --help & --self-test
 * ========================================================================= */

static void init_default_state(void) {
    vu_memset(&st, 0, sizeof(st));
    st.mode = GEN_SPRITE;
    st.seed = 4096u;
    st.complexity = 64;
    st.style = 45;
    st.hue_shift = 0;
    st.opt_a[GEN_SPRITE]  = 1; /* Outline ON */
    st.opt_a[GEN_PLANET]  = 1; /* Clouds ON */
    st.opt_a[GEN_DUNGEON] = 1; /* BFS Path ON */
    st.opt_a[GEN_SFX]     = 0; /* Echo OFF */
    st.opt_a[GEN_EMBLEM]  = 1; /* Glow ON */
    st.opt_a[GEN_THEME]   = 0; /* Dark Mode default */
    st.selected_swatch = 6;    /* ACCENT swatch selected */
}

static void print_usage(void) {
    vibe_print(
        "CraftAnything - VibeOS Procedural Asset Creator Studio (640x360)\n"
        "Usage: craftanything [--help | --self-test]\n"
        "\n"
        "Generators:\n"
        "  1: Pixel Sprites    (16x16 symmetric ships/creatures/artifacts/mechs)\n"
        "  2: Planet / Terrain (2D fBm heightmap, biomes, relief & 3D globe)\n"
        "  3: Dungeon / Maze   (rooms, DFS maze, citadel, cavern + BFS + ASCII)\n"
        "  4: Synth SFX Patch  (Laser/Coin/Explode/Powerup DSP + 8-bit WAV)\n"
        "  5: Geometric Emblem (Shield/HexTech/Crest/Orbital vector icon badge)\n"
        "  6: Color Theme      (Dark/Light 12-token VibeOS UI palette studio)\n"
        "\n"
        "Controls:\n"
        "  1-6 / Tab  Switch generator       P        Cycle prompt preset\n"
        "  R          Randomize seed         - / +    Step seed (-1 / +1)\n"
        "  [ / ]      Complexity             , / .    Symmetry / Style\n"
        "  H / h      Hue shift              S / B    Export asset (BMP/WAV/TXT)\n"
        "  Q / Esc    Quit\n"
        "\n"
        "Options:\n"
        "  --help       Show this help message\n"
        "  --self-test  Offscreen Sprite + Dungeon + SFX check & file export\n"
    );
}

static int run_self_test(void) {
    /* Allocate offscreen framebuffer & IO scratch without opening canvas */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("craftanything: FAIL alloc fb\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("craftanything: FAIL alloc scratch\n");
            return 1;
        }
    }

    init_default_state();

    /* 1. Generate & validate Pixel Sprite */
    st.mode = GEN_SPRITE;
    st.preset[GEN_SPRITE] = 0;
    st.seed = 4096u;
    generate_sprite(&g_sprite, 0, st.seed, st.complexity, st.style, st.hue_shift, 1);
    if (g_sprite.filled_count < 16 || g_sprite.outline_count < 8) {
        vibe_print("craftanything: FAIL sprite generation\n");
        return 1;
    }

    /* 2. Generate & validate Dungeon (rooms, doors, solvable Start->Exit path) */
    st.mode = GEN_DUNGEON;
    st.preset[GEN_DUNGEON] = 0;
    generate_dungeon(0, st.seed, st.complexity, st.style);
    if (g_dg_room_count < 3 || g_dg_start < 0 || g_dg_exit < 0 || g_dg_path_len <= 0) {
        vibe_print("craftanything: FAIL dungeon generation\n");
        return 1;
    }
    unsigned ascii_len = format_dungeon_ascii();
    if (ascii_len < 1000u) {
        vibe_print("craftanything: FAIL dungeon ascii\n");
        return 1;
    }

    /* 3. Generate & validate Synth SFX Patch */
    st.mode = GEN_SFX;
    st.preset[GEN_SFX] = 0;
    generate_sfx(0, st.seed, st.complexity, st.style, st.hue_shift, 0, 0);
    if (g_sfx_len < 1024u || g_sfx_peak_pct < 20) {
        vibe_print("craftanything: FAIL sfx generation\n");
        return 1;
    }

    /* 4. Render offscreen studio preview (Sprite) and export BMP */
    st.mode = GEN_SPRITE;
    draw_studio_frame(0, 0, 0);
    long rc_bmp = ag_save_bmp_region("/home/user/craftanything-test.bmp", 0, 0, AG_W, AG_H);
    if (rc_bmp < 0) {
        if (rc_bmp != -VIBE_EEXIST || vibe_file_size("/home/user/craftanything-test.bmp") <= 54) {
            vibe_print("craftanything: FAIL save bmp\n");
            return 1;
        }
    }

    /* 5. Export WAV */
    long rc_wav = ag_save_wav_u8("/home/user/craftanything-test.wav",
                                 g_sfx_pcm, g_sfx_len, g_sfx_rate);
    if (rc_wav < 0) {
        if (rc_wav != -VIBE_EEXIST || vibe_file_size("/home/user/craftanything-test.wav") <= 44) {
            vibe_print("craftanything: FAIL save wav\n");
            return 1;
        }
    }

    vibe_print("craftanything: OK\n");
    return 0;
}

/* =========================================================================
 * Main Entry Point & Interactive Event Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("craftanything: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("craftanything: unable to open 640x360 canvas\n");
        return 1;
    }

    init_default_state();
    regenerate_active();

    int dirty = 1;
    int running = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;

        /* Poll keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 27 || k == 'q' || k == 'Q') {
                running = 0;
                break;
            }

            if (st.editing_seed) {
                if (k >= '0' && k <= '9') {
                    u32 d = (u32)(k - '0');
                    u32 next = (st.seed % 100000u) * 10u + d;
                    st.seed = next ? next : 1u;
                    regenerate_active();
                    dirty = 1;
                    continue;
                }
                if (k == '\b') {
                    st.seed = st.seed / 10u;
                    if (st.seed == 0u) st.seed = 1u;
                    regenerate_active();
                    dirty = 1;
                    continue;
                }
                if (k == '\n' || k == '\r') {
                    st.editing_seed = 0;
                    dirty = 1;
                    continue;
                }
                st.editing_seed = 0;
            }

            if (k >= '1' && k <= '6') {
                st.mode = (int)(k - '1');
                st.status_msg[0] = 0;
                regenerate_active();
                dirty = 1;
            } else if (k == '\t') {
                st.mode = (st.mode + 1) % GEN_COUNT;
                st.status_msg[0] = 0;
                regenerate_active();
                dirty = 1;
            } else if (k == 'p' || k == 'P') {
                st.preset[st.mode] = (st.preset[st.mode] + 1) & 3;
                regenerate_active();
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                st.seed = 1u + (rng_mix(st.seed ^ (u32)vibe_clock_ms() ^ 0x9e3779b9u) % 999999u);
                st.status_msg[0] = 0;
                regenerate_active();
                dirty = 1;
            } else if (k == '-' || k == '_') {
                st.seed = (st.seed > 1u) ? (st.seed - 1u) : 999999u;
                regenerate_active();
                dirty = 1;
            } else if (k == '+' || k == '=') {
                st.seed = (st.seed < 999999u) ? (st.seed + 1u) : 1u;
                regenerate_active();
                dirty = 1;
            } else if (k == '[') {
                st.complexity = ag_clamp(st.complexity - 8, 1, 100);
                regenerate_active();
                dirty = 1;
            } else if (k == ']') {
                st.complexity = ag_clamp(st.complexity + 8, 1, 100);
                regenerate_active();
                dirty = 1;
            } else if (k == ',') {
                st.style = ag_clamp(st.style - 8, 0, 100);
                regenerate_active();
                dirty = 1;
            } else if (k == '.') {
                st.style = ag_clamp(st.style + 8, 0, 100);
                regenerate_active();
                dirty = 1;
            } else if (k == 'h') {
                st.hue_shift = (st.hue_shift + 20) % 360;
                regenerate_active();
                dirty = 1;
            } else if (k == 'H') {
                st.hue_shift = (st.hue_shift + 340) % 360;
                regenerate_active();
                dirty = 1;
            } else if (k == 'g' || k == 'G') {
                st.opt_a[st.mode] = !st.opt_a[st.mode];
                regenerate_active();
                dirty = 1;
            } else if (k == 'v' || k == 'V') {
                st.opt_b[st.mode] = !st.opt_b[st.mode];
                regenerate_active();
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                /* Render fresh frame before capturing BMP viewport */
                draw_studio_frame(0, 0, 0);
                export_current_asset(0);
                dirty = 1;
            } else if (k == 'b' || k == 'B') {
                draw_studio_frame(0, 0, 0);
                export_current_asset(1);
                dirty = 1;
            }
        }
        if (!running) break;

        /* Poll mouse click queue */
        long c = vibe_click();
        if (c < 0) break;
        if (c > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            clicked = 1;
            mx = (int)rx;
            my = (int)ry;
            dirty = 1;
        }

        if (dirty) {
            if (draw_studio_frame(clicked, mx, my)) {
                /* Immediate-mode click mutated state: regenerate & redraw cleanly */
                regenerate_active();
                draw_studio_frame(0, 0, 0);
            }
            if (ag_present() < 0) break;
            dirty = 0;
        } else {
            vibe_sleep(16);
        }
    }

    return 0;
}
