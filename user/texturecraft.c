/* TextureCraft -- Procedural Tileable PBR Texture Generator Studio for VibeOS
 * Native x86-64 ELF64 freestanding C99 graphical application (640x360).
 * Pure integer math, zero libc, seamless 128x128 synthesis, Sobel normal maps,
 * 2x2 tiled seamlessness checker, and exact 128x128 24-bit BMP export. */

#include "art_gfx.h"
#include "vibe_util.h"

#define TEX_SZ      128
#define TEX_MASK    127
#define TEX_PIXELS  (TEX_SZ * TEX_SZ)
#define BMP_128_SZ  (54u + (unsigned)TEX_SZ * (unsigned)TEX_SZ * 3u)

enum GenId {
    GEN_FBM = 0,
    GEN_WOOD,
    GEN_MARBLE,
    GEN_BRICK,
    GEN_VORONOI,
    GEN_METAL,
    GEN_HEX,
    GEN_PCB,
    GEN_COUNT
};

enum ViewMode {
    VIEW_ALBEDO = 0,
    VIEW_HEIGHT,
    VIEW_NORMAL,
    VIEW_COUNT
};

static const char *const GEN_NAMES[GEN_COUNT] = {
    "1. fBm Noise",
    "2. Wood Grain",
    "3. Marble Veins",
    "4. Brick Mortar",
    "5. Voronoi Cobble",
    "6. Brushed Metal",
    "7. Hex Tech Grid",
    "8. Circuit PCB"
};

static const char *const GEN_SHORT[GEN_COUNT] = {
    "FBM NOISE",
    "WOOD GRAIN",
    "MARBLE VEINS",
    "BRICK MORTAR",
    "VORONOI COBBLE",
    "BRUSHED METAL",
    "HEX TECH GRID",
    "CIRCUIT PCB"
};

static const char *const VIEW_NAMES[VIEW_COUNT] = {
    "Albedo (Color)",
    "Heightmap (Gray)",
    "Normal Map (Sobel)"
};

static const char *const VIEW_SHORT[VIEW_COUNT] = {
    "ALBEDO",
    "HEIGHT",
    "NORMAL"
};

typedef struct {
    int gen;
    int view;
    int scale;      /* 1..8 */
    int octaves;    /* 1..6 */
    int contrast;   /* 20..200 */
    int hue;        /* 0..360 */
    int seed;       /* 1..999 */
    int show_grid;  /* 0/1 seam guides */
    int tile_ox;    /* 2x2 preview pan offset X (0..127) */
    int tile_oy;    /* 2x2 preview pan offset Y (0..127) */
    int pick_x;     /* inspected texel X (-1 if none) */
    int pick_y;     /* inspected texel Y */
    int export_seq; /* increments after first export */
    int h_min;
    int h_max;
    int h_mean;
    unsigned rng;
    char status[80];
} AppState;

static unsigned char tex_height[TEX_PIXELS];
static unsigned tex_albedo[TEX_PIXELS];
static unsigned tex_normal[TEX_PIXELS];
static unsigned tex_half[64 * 64];

/* =========================================================================
 * Pure Integer Math & Periodic Noise Primitives
 * ========================================================================= */

static unsigned hash2(int x, int y, unsigned seed) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static int fade256(int t) {
    t = ag_clamp(t, 0, 256);
    return (t * t * (768 - 2 * t)) >> 16;
}

/* Smooth linearly interpolated sine over 0..4095 -> returns -256..+256.
 * Because 128 * 32 = 4096, any integer multiple of (x * 32) wraps seamlessly! */
static int sin_q1(int p) {
    if (p <= 0) return 0;
    if (p >= 1024) return 256;
    int idx_fp = p * 90;
    int idx = idx_fp >> 10;
    int frac = idx_fp & 1023;
    int v0 = (int)ag_sin_q[idx];
    int v1 = (int)ag_sin_q[idx + 1];
    return v0 + (((v1 - v0) * frac) >> 10);
}

static int sin_4096(int a) {
    int u = (int)((unsigned)a & 4095u);
    int q = u >> 10;
    int p = u & 1023;
    switch (q) {
    case 0: return sin_q1(p);
    case 1: return sin_q1(1024 - p);
    case 2: return -sin_q1(p);
    default: return -sin_q1(1024 - p);
    }
}

static int cos_4096(int a) {
    return sin_4096(a + 1024);
}

/* Seamlessly tileable 2D value noise with independent X/Y integer periods.
 * Coordinates u, v are fixed-point in 0..32767 (128 pixels * 256 subpixels). */
static int tile_noise_xy(int u, int v, int px, int py, unsigned seed) {
    int wu = (int)((unsigned)u & 32767u);
    int wv = (int)((unsigned)v & 32767u);
    px = ag_clamp(px, 1, 128);
    py = ag_clamp(py, 1, 128);

    int lu = (wu * px) >> 7;
    int lv = (wv * py) >> 7;
    int ix = lu >> 8;
    int iy = lv >> 8;
    int fx = fade256(lu & 255);
    int fy = fade256(lv & 255);

    int x0 = ix % px;
    int y0 = iy % py;
    int x1 = (x0 + 1 == px) ? 0 : (x0 + 1);
    int y1 = (y0 + 1 == py) ? 0 : (y0 + 1);

    int n00 = (int)(hash2(x0, y0, seed) & 255u);
    int n10 = (int)(hash2(x1, y0, seed) & 255u);
    int n01 = (int)(hash2(x0, y1, seed) & 255u);
    int n11 = (int)(hash2(x1, y1, seed) & 255u);

    int nx0 = n00 + (((n10 - n00) * fx) >> 8);
    int nx1 = n01 + (((n11 - n01) * fx) >> 8);
    return nx0 + (((nx1 - nx0) * fy) >> 8);
}

static int tile_noise_fp(int u, int v, int period, unsigned seed) {
    return tile_noise_xy(u, v, period, period, seed);
}

static int tile_fbm_fp(int u, int v, int base_period, int octaves, unsigned seed) {
    int sum = 0;
    int amp = 128;
    int amp_sum = 0;
    int p = ag_clamp(base_period, 1, 64);
    octaves = ag_clamp(octaves, 1, 6);
    for (int o = 0; o < octaves; ++o) {
        sum += tile_noise_fp(u, v, p, seed + (unsigned)o * 101u) * amp;
        amp_sum += amp;
        p = ag_min(p * 2, 128);
        amp >>= 1;
        if (amp < 4) amp = 4;
    }
    return sum / amp_sum;
}

static int tile_turb_fp(int u, int v, int base_period, int octaves, unsigned seed) {
    int sum = 0;
    int amp = 128;
    int amp_sum = 0;
    int p = ag_clamp(base_period, 1, 64);
    octaves = ag_clamp(octaves, 1, 6);
    for (int o = 0; o < octaves; ++o) {
        int n = tile_noise_fp(u, v, p, seed + (unsigned)o * 137u);
        int ridge = ag_abs(n - 128) * 2;
        if (ridge > 255) ridge = 255;
        sum += ridge * amp;
        amp_sum += amp;
        p = ag_min(p * 2, 128);
        amp >>= 1;
        if (amp < 4) amp = 4;
    }
    return sum / amp_sum;
}

static int apply_contrast(int v, int contrast) {
    return ag_clamp(128 + ((v - 128) * contrast) / 100, 0, 255);
}

static unsigned ramp3(unsigned c0, unsigned c1, unsigned c2, int v) {
    v = ag_clamp(v, 0, 255);
    if (v < 128) return ag_blend(c0, c1, v * 2);
    return ag_blend(c1, c2, (v - 128) * 2);
}

static unsigned apply_color_fx(unsigned rgb, int contrast, int hue) {
    int r = (int)((rgb >> 16) & 255u);
    int g = (int)((rgb >> 8) & 255u);
    int b = (int)(rgb & 255u);

    if (contrast != 100) {
        int c_eff = 40 + (contrast * 60) / 100;
        r = apply_contrast(r, c_eff);
        g = apply_contrast(g, c_eff);
        b = apply_contrast(b, c_eff);
    }

    int h_shift = hue % 360;
    if (h_shift < 0) h_shift += 360;
    if (h_shift == 0) return ag_rgb(r, g, b);

    int maxv = ag_max(r, ag_max(g, b));
    int minv = ag_min(r, ag_min(g, b));
    int delta = maxv - minv;
    int s = (maxv > 0) ? (delta * 255) / maxv : 0;
    int h = 0;
    if (delta > 0) {
        if (maxv == r) h = (60 * (g - b)) / delta;
        else if (maxv == g) h = 120 + (60 * (b - r)) / delta;
        else h = 240 + (60 * (r - g)) / delta;
        if (h < 0) h += 360;
    }

    /* Smooth saturation lift for neutral grays so Hue Tint tints metal/marble cleanly */
    int dist0 = ag_min(h_shift, 360 - h_shift);
    int boost = (ag_min(dist0, 30) * 68) / 30;
    if (s < 42) {
        h = h_shift;
        s = ag_min(255, s + boost);
    } else {
        h = (h + h_shift) % 360;
    }
    return ag_hsv(h, s, maxv);
}

/* =========================================================================
 * 8 Seamless 128x128 Procedural Texture Generators
 * ========================================================================= */

static void gen_fbm(const AppState *st) {
    unsigned seed = (unsigned)st->seed * 977u + 13u;
    int p = 2 + st->scale;
    int warp_gain = 3 + st->octaves * 2;
    for (int y = 0; y < TEX_SZ; ++y) {
        int v = y << 8;
        for (int x = 0; x < TEX_SZ; ++x) {
            int u = x << 8;
            int wx = (tile_noise_fp(u, v, p, seed + 17u) - 128) * warp_gain;
            int wy = (tile_noise_fp(u, v, p, seed + 37u) - 128) * warp_gain;
            int h = tile_fbm_fp(u + wx, v + wy, p, st->octaves, seed);
            int hc = apply_contrast(h, st->contrast);
            tex_height[y * TEX_SZ + x] = (unsigned char)hc;

            unsigned col;
            if (hc < 85) col = ag_blend(0x1f2a38u, 0x455866u, (hc * 255) / 85);
            else if (hc < 170) col = ag_blend(0x455866u, 0x738558u, ((hc - 85) * 255) / 85);
            else col = ag_blend(0x738558u, 0xd8cdb8u, ((hc - 170) * 255) / 85);
            tex_albedo[y * TEX_SZ + x] = apply_color_fx(col, st->contrast, st->hue);
        }
    }
}

static void gen_wood(const AppState *st) {
    unsigned seed = (unsigned)st->seed * 733u + 29u;
    int cx = (int)(hash2(1, 2, seed) & 127u);
    int cy = (int)(hash2(3, 4, seed) & 127u);
    int px = 2 + st->scale;
    int py = ag_max(1, (2 + st->scale) / 2);
    int fiber_px = ag_min(96, 18 + st->octaves * 10);

    for (int y = 0; y < TEX_SZ; ++y) {
        int v = y << 8;
        int dy = (y - cy) & TEX_MASK;
        int ry = 256 - cos_4096(dy * 32);
        for (int x = 0; x < TEX_SZ; ++x) {
            int u = x << 8;
            int dx = (x - cx) & TEX_MASK;
            int rx = 256 - cos_4096(dx * 32);
            /* Smooth periodic concentric elliptical growth rings */
            int dist = (int)ag_isqrt((unsigned)(rx * 18 + ry * 3));
            int w1 = tile_noise_xy(u, v, px, py, seed + 53u) - 128;
            int w2 = (st->octaves >= 2) ? (tile_noise_xy(u, v, ag_min(px * 2, 64), ag_min(py * 2, 32), seed + 71u) - 128) : 0;
            int warp = w1 + (w2 >> 1);
            int phase = dist * (26 + st->scale * 16) + warp * (10 + st->scale * 2);
            int s = (sin_4096(phase) + 256) >> 1;
            int inv = 255 - s;
            int ring = 255 - ((inv * inv) >> 8);

            int fiber = tile_noise_xy(u, v, fiber_px, 4, seed + 91u);
            if (st->octaves >= 4) {
                int f2 = tile_noise_xy(u, v, ag_min(128, fiber_px * 2), 8, seed + 113u);
                fiber = (fiber * 2 + f2) / 3;
            }

            int grain = ag_clamp((ring * 4 + fiber) / 5, 0, 255);
            int h_raw = ag_clamp(70 + (ring * 135) / 255 + ((fiber - 128) * 50) / 255, 0, 255);
            tex_height[y * TEX_SZ + x] = (unsigned char)apply_contrast(h_raw, st->contrast);

            unsigned col = ramp3(0x482612u, 0x9e6032u, 0xdba564u, grain);
            tex_albedo[y * TEX_SZ + x] = apply_color_fx(col, st->contrast, st->hue);
        }
    }
}

static void gen_marble(const AppState *st) {
    unsigned seed = (unsigned)st->seed * 613u + 41u;
    int p = 2 + st->scale / 2;
    int freq = ag_max(1, (st->scale + 1) / 2);

    for (int y = 0; y < TEX_SZ; ++y) {
        int v = y << 8;
        for (int x = 0; x < TEX_SZ; ++x) {
            int u = x << 8;
            int t1 = tile_turb_fp(u, v, p, st->octaves, seed);
            int t2 = tile_turb_fp(u, v, ag_min(p * 2, 16), ag_max(1, st->octaves - 1), seed + 131u);
            int cloud = tile_fbm_fp(u, v, p, ag_max(2, st->octaves - 1), seed + 211u);

            int phase1 = (x + y) * freq * 32 + (t1 - 128) * (18 + st->scale * 3);
            int s1 = ag_abs(sin_4096(phase1));
            int v1 = ag_clamp((s1 * 255) >> 8, 0, 255);
            v1 = (v1 * (512 - v1)) >> 8;
            v1 = ag_clamp((v1 * (512 - v1)) >> 8, 0, 255);

            int phase2 = (x - y) * freq * 32 + (t2 - 128) * 22 + 1024;
            int s2 = ag_abs(sin_4096(phase2));
            int v2 = ag_clamp((s2 * 255) >> 8, 0, 255);
            v2 = (v2 * (512 - v2)) >> 8;

            int h_raw = ag_clamp(55 + (v1 * 175) / 255 + ((cloud - 128) >> 3), 0, 255);
            tex_height[y * TEX_SZ + x] = (unsigned char)apply_contrast(h_raw, st->contrast);

            unsigned base = ag_blend(0xcfd0ccu, 0xf4f1eau, cloud);
            int inv2 = 255 - v2;
            inv2 = (inv2 * inv2) >> 8;
            unsigned col = ag_blend(base, 0xb89660u, (inv2 * 150) >> 8);
            col = ag_blend(col, 0x2b3342u, 255 - v1);
            tex_albedo[y * TEX_SZ + x] = apply_color_fx(col, st->contrast, st->hue);
        }
    }
}

static void gen_brick(const AppState *st) {
    unsigned seed = (unsigned)st->seed * 521u + 7u;
    int rows = 2 * (1 + st->scale); /* always even -> seamless running-bond stagger */
    int cols = rows / 2;
    int ry_tot = rows * 256;
    int rx_tot = cols * 256;
    int wob_p = ag_min(rows * 2, 64);
    int grit_p = ag_min(cols * 4, 32);

    for (int y = 0; y < TEX_SZ; ++y) {
        int v = y << 8;
        for (int x = 0; x < TEX_SZ; ++x) {
            int u = x << 8;
            int wobx = (tile_noise_fp(u, v, wob_p, seed + 19u) - 128) / 16;
            int woby = (tile_noise_fp(u, v, wob_p, seed + 43u) - 128) / 16;

            int ry = (y * rows * 2 + woby) % ry_tot;
            if (ry < 0) ry += ry_tot;
            int row = ry >> 8;
            int fy = ry & 255;

            int stagger = (row & 1) ? 128 : 0;
            int rx = (x * cols * 2 + stagger + wobx) % rx_tot;
            if (rx < 0) rx += rx_tot;
            int col = rx >> 8;
            int fx = rx & 255;

            /* Brick is 2:1 aspect, so double X edge distance for equal mortar width */
            int ex = ag_min(fx, 255 - fx) * 2;
            int ey = ag_min(fy, 255 - fy);
            int ed = ag_min(ex, ey);

            int bev;
            if (ed <= 20) bev = 0;
            else if (ed >= 44) bev = 256;
            else bev = fade256(((ed - 20) * 256) / 24);

            int grit = tile_fbm_fp(u, v, grit_p, st->octaves, seed + 83u);
            unsigned bh = hash2(col, row, seed + 7u);
            int b_tint = (int)(bh & 255u);
            int b_h_off = (int)((bh >> 8) & 31u) - 16;

            int h_mortar = 24 + (grit * 34) / 255;
            int h_brick = ag_clamp(182 + b_h_off + ((grit - 128) * 64) / 255, 115, 250);
            int h_raw = h_mortar + (((h_brick - h_mortar) * bev) >> 8);
            tex_height[y * TEX_SZ + x] = (unsigned char)apply_contrast(h_raw, st->contrast);

            unsigned c_mortar = ag_blend(0x747068u, 0xb4afa4u, grit);
            unsigned c_brick = ramp3(0x7a2f22u, 0xb44c34u, 0xc97044u, b_tint);
            c_brick = ag_blend(c_brick, (grit > 128) ? 0xdca480u : 0x3b1912u, ag_abs(grit - 128) / 2);
            /* Subtle ambient occlusion along bevel shoulder */
            if (bev > 0 && bev < 256) {
                c_brick = ag_blend(0x3e1d16u, c_brick, 110 + (bev * 145) / 256);
            }
            unsigned out_c = ag_blend(c_mortar, c_brick, (bev * 255) >> 8);
            tex_albedo[y * TEX_SZ + x] = apply_color_fx(out_c, st->contrast, st->hue);
        }
    }
}

static void gen_voronoi(const AppState *st) {
    unsigned seed = (unsigned)st->seed * 823u + 59u;
    int n = 2 + st->scale; /* 3..10 cells per axis -> <= 100 feature points */
    int pt_x[100], pt_y[100], cell_h[100], cell_t[100];

    for (int cy = 0; cy < n; ++cy) {
        for (int cx = 0; cx < n; ++cx) {
            int idx = cy * n + cx;
            unsigned h = hash2(cx, cy, seed);
            pt_x[idx] = 28 + (int)(h % 200u);
            pt_y[idx] = 28 + (int)((h >> 8) % 200u);
            cell_h[idx] = (int)((h >> 16) & 31u) - 16;
            cell_t[idx] = (int)((h >> 24) & 255u);
        }
    }

    int grain_p = ag_min(n * 2, 32);
    for (int y = 0; y < TEX_SZ; ++y) {
        int v = y << 8;
        int uy = y * n * 2;
        int iy = uy >> 8;
        int fy = uy & 255;
        for (int x = 0; x < TEX_SZ; ++x) {
            int u = x << 8;
            int ux = x * n * 2;
            int ix = ux >> 8;
            int fx = ux & 255;

            int d1 = 0x7fffffff;
            int d2 = 0x7fffffff;
            int best_idx = 0;

            for (int dy = -1; dy <= 1; ++dy) {
                int ny = iy + dy;
                if (ny < 0) ny += n;
                else if (ny >= n) ny -= n;
                for (int dx = -1; dx <= 1; ++dx) {
                    int nx = ix + dx;
                    if (nx < 0) nx += n;
                    else if (nx >= n) nx -= n;
                    int idx = ny * n + nx;
                    int px = dx * 256 + pt_x[idx] - fx;
                    int py = dy * 256 + pt_y[idx] - fy;
                    int dist2 = px * px + py * py;
                    if (dist2 < d1) {
                        d2 = d1;
                        d1 = dist2;
                        best_idx = idx;
                    } else if (dist2 < d2) {
                        d2 = dist2;
                    }
                }
            }

            int f1 = (int)ag_isqrt((unsigned)d1);
            int f2 = (int)ag_isqrt((unsigned)d2);
            int edge = f2 - f1;

            int dome;
            if (edge <= 12) dome = 0;
            else if (edge >= 54) dome = 256;
            else dome = fade256(((edge - 12) * 256) / 42);

            int crown = ag_clamp(255 - (f1 * 105) / 256, 135, 255);
            int grain = tile_fbm_fp(u, v, grain_p, st->octaves, seed + 149u);

            int h_gap = 18 + (grain >> 3);
            int h_stone = ag_clamp(((crown * 185) >> 8) + cell_h[best_idx] + ((grain - 128) * 52) / 255, 80, 252);
            int h_raw = h_gap + (((h_stone - h_gap) * dome) >> 8);
            tex_height[y * TEX_SZ + x] = (unsigned char)apply_contrast(h_raw, st->contrast);

            unsigned c_grout = ag_blend(0x282621u, 0x3e4a32u, grain);
            unsigned c_stone = ramp3(0x5e6570u, 0x86847eu, 0xa89882u, cell_t[best_idx]);
            c_stone = ag_blend(c_stone, (grain > 128) ? 0xd0ccc2u : 0x2c2f34u, ag_abs(grain - 128) / 2);
            unsigned out_c = ag_blend(c_grout, c_stone, (dome * 255) >> 8);
            tex_albedo[y * TEX_SZ + x] = apply_color_fx(out_c, st->contrast, st->hue);
        }
    }
}

static void gen_metal(const AppState *st) {
    unsigned seed = (unsigned)st->seed * 419u + 83u;
    int px_base = ag_max(1, (st->scale + 1) / 3);
    int py_base = ag_min(128, 40 + st->scale * 11);

    for (int y = 0; y < TEX_SZ; ++y) {
        int v = y << 8;
        int row_micro = (int)(hash2(0, y, seed + 311u) & 255u);
        for (int x = 0; x < TEX_SZ; ++x) {
            int u = x << 8;
            int sum = 0, amp = 128, amp_sum = 0;
            int px = px_base;
            int py = py_base;
            for (int o = 0; o < st->octaves; ++o) {
                sum += tile_noise_xy(u, v, px, py, seed + (unsigned)o * 79u) * amp;
                amp_sum += amp;
                px = ag_min(px * 2, 12);
                py = ag_min(py * 2, 128);
                amp = ag_max(16, (amp * 3) >> 2);
            }
            int brush = sum / amp_sum;
            /* Modulate fine single-scanline hairline scratch along X */
            int hair_env = tile_noise_xy(u, v, ag_min(px_base + 1, 6), 64, seed + 409u);
            int hair = (row_micro * hair_env) >> 8;
            int scratch = (brush * 3 + hair) >> 2;

            /* Broad anisotropic machined highlight sheen */
            int sheen_w = tile_noise_xy(u, v, 2, 2, seed + 99u);
            int sheen = (sin_4096((x * 2 + y) * 32 + (sheen_w << 3)) + 256) >> 1;

            int h_raw = ag_clamp(56 + (scratch * 136) / 255 + (sheen * 48) / 255, 0, 255);
            tex_height[y * TEX_SZ + x] = (unsigned char)apply_contrast(h_raw, st->contrast);

            int lum = ag_clamp((scratch * 165 + sheen * 90) / 255, 0, 255);
            unsigned col = ramp3(0x525c6au, 0xa8b4c2u, 0xe8eff8u, lum);
            tex_albedo[y * TEX_SZ + x] = apply_color_fx(col, st->contrast, st->hue);
        }
    }
}

static void gen_hex(const AppState *st) {
    unsigned seed = (unsigned)st->seed * 647u + 101u;
    int cols = 2 + st->scale; /* 3..10 */
    int rows = (cols * 115) / 100;
    if (rows & 1) ++rows; /* even rows guarantee exact parity wrap across Y seam */
    if (rows < 4) rows = 4;

    int norm_div = rows * 128;
    for (int y = 0; y < TEX_SZ; ++y) {
        int v = y << 8;
        int vh = y * rows * 2;
        int iy = vh >> 8;
        for (int x = 0; x < TEX_SZ; ++x) {
            int u = x << 8;
            int uh = x * cols * 2;
            int ix = uh >> 8;

            int d1 = 0x7fffffff;
            int d2 = 0x7fffffff;
            int best_i = 0, best_j = 0;

            for (int cj = iy - 1; cj <= iy + 1; ++cj) {
                int cy_h = cj * 256;
                int odd = cj & 1;
                for (int ci = ix - 1; ci <= ix + 1; ++ci) {
                    int cx_h = ci * 256 + (odd ? 128 : 0);
                    /* Isotropic pixel-space metric: scale dx by rows, dy by cols */
                    int dx = ((uh - cx_h) * rows) >> 1;
                    int dy = ((vh - cy_h) * cols) >> 1;
                    int dist2 = dx * dx + dy * dy;
                    if (dist2 < d1) {
                        d2 = d1;
                        d1 = dist2;
                        best_i = ci;
                        best_j = cj;
                    } else if (dist2 < d2) {
                        d2 = dist2;
                    }
                }
            }

            int wi = best_i % cols;
            if (wi < 0) wi += cols;
            int wj = best_j % rows;
            if (wj < 0) wj += rows;

            int f1 = (int)ag_isqrt((unsigned)d1);
            int f2 = (int)ag_isqrt((unsigned)d2);
            int edge = ((f2 - f1) * 256) / norm_div; /* 0 at hex seam .. ~256 at center */

            unsigned hh = hash2(wi, wj, seed);
            int panel_h = (int)(hh & 31u) - 16;
            int panel_t = (int)((hh >> 5) & 255u);
            int accent_hex = ((hh >> 13) % 6u == 0u);
            int grain = (st->octaves >= 2) ? (tile_noise_fp(u, v, ag_min(cols * 8, 96), seed + 77u) - 128) : 0;

            int h_raw;
            unsigned col;
            if (edge < 20) {
                /* Deep channel between hex panels */
                h_raw = 20;
                col = accent_hex ? 0x164e63u : 0x101620u;
            } else if (edge < 48) {
                /* Crisp 45-degree beveled rim */
                int t = fade256(((edge - 20) * 256) / 28);
                h_raw = 20 + (((185 + panel_h) * t) >> 8);
                col = ag_blend(0x1f2937u, accent_hex ? 0x38bdf8u : 0x8ea2bcu, (t * 255) >> 8);
            } else {
                h_raw = ag_clamp(205 + panel_h + (grain * st->octaves) / 36, 120, 250);
                col = ag_blend(0x2d3848u, 0x54667eu, panel_t);
                /* Optional recessed inner sci-fi groove ring when detail >= 3 */
                if (st->octaves >= 3 && edge >= 92 && edge < 112) {
                    h_raw -= 46;
                    col = accent_hex ? 0x22d3eeu : 0x1a2330u;
                } else if (st->octaves >= 5 && f1 < norm_div / 10) {
                    /* Center hex rivet/sensor dot */
                    h_raw += 22;
                    col = accent_hex ? 0x7dd3fcu : 0x9fb2c8u;
                } else if (grain != 0) {
                    col = ag_blend(col, (grain > 0) ? 0xb4c4d8u : 0x18202cu, ag_abs(grain) / 5);
                }
            }

            tex_height[y * TEX_SZ + x] = (unsigned char)apply_contrast(h_raw, st->contrast);
            tex_albedo[y * TEX_SZ + x] = apply_color_fx(col, st->contrast, st->hue);
        }
    }
}

/* PCB Routing Helpers (Guaranteed Seamless on G x G Torus, G Even) */
static int pcb_is_ic(int bx, int by, unsigned seed) {
    return (hash2(bx, by, seed + 501u) % 9u) == 0u;
}

static int pcb_has_h(int gx, int gy, int g, unsigned seed, int octaves) {
    int nx = (gx + 1 == g) ? 0 : (gx + 1);
    if (pcb_is_ic(gx >> 1, gy >> 1, seed) && pcb_is_ic(nx >> 1, gy >> 1, seed)) return 0;
    return (hash2(gx, gy, seed + 101u) % 100u) < (unsigned)(30 + octaves * 9);
}

static int pcb_has_v(int gx, int gy, int g, unsigned seed, int octaves) {
    int ny = (gy + 1 == g) ? 0 : (gy + 1);
    if (pcb_is_ic(gx >> 1, gy >> 1, seed) && pcb_is_ic(gx >> 1, ny >> 1, seed)) return 0;
    return (hash2(gx, gy, seed + 202u) % 100u) < (unsigned)(30 + octaves * 9);
}

/* Dual-corner diagonal selector at bottom-right corner of cell (gx, gy):
 * 1 = NW-SE connects (gx,gy) <-> (gx+1,gy+1)
 * 2 = NE-SW connects (gx+1,gy) <-> (gx,gy+1)
 * 0 = none (prevents any crossing diagonals!) */
static int pcb_diag(int gx, int gy, int g, unsigned seed, int octaves) {
    int nx = (gx + 1 == g) ? 0 : (gx + 1);
    int ny = (gy + 1 == g) ? 0 : (gy + 1);
    if (pcb_is_ic(gx >> 1, gy >> 1, seed) || pcb_is_ic(nx >> 1, gy >> 1, seed) ||
        pcb_is_ic(gx >> 1, ny >> 1, seed) || pcb_is_ic(nx >> 1, ny >> 1, seed))
        return 0;
    unsigned r = hash2(gx, gy, seed + 303u) % 100u;
    unsigned th = (unsigned)(8 + octaves * 4);
    if (r < th) return 1;
    if (r < th * 2u) return 2;
    return 0;
}

static void gen_pcb(const AppState *st) {
    unsigned seed = (unsigned)st->seed * 907u + 17u;
    int g = 4 + st->scale * 2; /* 6, 8, 10, 12, 14, 16, 18, 20 (always even!) */

    for (int y = 0; y < TEX_SZ; ++y) {
        int uy = y * g * 2;
        int gy = uy >> 8;
        int fy = uy & 255;
        int gym = (gy == 0) ? (g - 1) : (gy - 1);
        for (int x = 0; x < TEX_SZ; ++x) {
            int ux = x * g * 2;
            int gx = ux >> 8;
            int fx = ux & 255;
            int gxm = (gx == 0) ? (g - 1) : (gx - 1);

            /* Subtle woven FR-4 fiberglass substrate pattern */
            int weave = ((sin_4096(x * 32 * 16) * sin_4096(y * 32 * 16)) >> 14);
            int h_raw = 72 + weave;
            unsigned col = ag_blend(0x0d4026u, 0x165936u, ag_clamp(128 + weave * 12, 0, 255));

            if (pcb_is_ic(gx >> 1, gy >> 1, seed)) {
                /* 2x2 Integrated Circuit package with silver gull-wing pins */
                int lx = (gx & 1) * 256 + fx; /* 0..511 */
                int ly = (gy & 1) * 256 + fy; /* 0..511 */

                int in_body = (lx >= 76 && lx <= 436 && ly >= 76 && ly <= 436);
                if (in_body) {
                    int edge = ag_min(ag_min(lx - 76, 436 - lx), ag_min(ly - 76, 436 - ly));
                    int b_t = (edge < 22) ? fade256((edge * 256) / 22) : 256;
                    h_raw = 90 + ((152 * b_t) >> 8);
                    col = ag_blend(0x14181fu, 0x262c36u, (b_t * 255) >> 8);
                    /* Pin-1 laser-etched orientation dot */
                    int pdx = lx - 128, pdy = ly - 128;
                    if (pdx * pdx + pdy * pdy < 26 * 26) {
                        h_raw -= 18;
                        col = 0x626e80u;
                    } else if (ly >= 236 && ly <= 276 && lx >= 152 && lx <= 360) {
                        /* Subtle silkscreen stripe across chip package */
                        col = 0x363f4eu;
                    }
                } else {
                    /* Metallic gull-wing pins aligned at 128 and 384 */
                    int on_hpin = ((ag_abs(ly - 128) < 28 || ag_abs(ly - 384) < 28) &&
                                   (lx < 76 || lx > 436));
                    int on_vpin = ((ag_abs(lx - 128) < 28 || ag_abs(lx - 384) < 28) &&
                                   (ly < 76 || ly > 436));
                    if (on_hpin || on_vpin) {
                        h_raw = 175;
                        col = 0xc8d2deu;
                    }
                }
            } else {
                int e_east  = pcb_has_h(gx, gy, g, seed, st->octaves);
                int e_west  = pcb_has_h(gxm, gy, g, seed, st->octaves);
                int e_south = pcb_has_v(gx, gy, g, seed, st->octaves);
                int e_north = pcb_has_v(gx, gym, g, seed, st->octaves);
                int e_se = (pcb_diag(gx, gy, g, seed, st->octaves) == 1);
                int e_nw = (pcb_diag(gxm, gym, g, seed, st->octaves) == 1);
                int e_sw = (pcb_diag(gxm, gy, g, seed, st->octaves) == 2);
                int e_ne = (pcb_diag(gx, gym, g, seed, st->octaves) == 2);
                int deg = e_east + e_west + e_south + e_north + e_se + e_nw + e_sw + e_ne;

                int dcx = fx - 128;
                int dcy = fy - 128;
                int d_center = (int)ag_isqrt((unsigned)(dcx * dcx + dcy * dcy));
                int d_trace = 999;

                if (e_east) {
                    int d = (fx >= 128) ? ag_abs(dcy) : d_center;
                    if (d < d_trace) d_trace = d;
                }
                if (e_west) {
                    int d = (fx <= 128) ? ag_abs(dcy) : d_center;
                    if (d < d_trace) d_trace = d;
                }
                if (e_south) {
                    int d = (fy >= 128) ? ag_abs(dcx) : d_center;
                    if (d < d_trace) d_trace = d;
                }
                if (e_north) {
                    int d = (fy <= 128) ? ag_abs(dcx) : d_center;
                    if (d < d_trace) d_trace = d;
                }
                if (e_se) {
                    int d = (fx + fy >= 256) ? ((ag_abs(fx - fy) * 181) >> 8) : d_center;
                    if (d < d_trace) d_trace = d;
                }
                if (e_nw) {
                    int d = (fx + fy <= 256) ? ((ag_abs(fx - fy) * 181) >> 8) : d_center;
                    if (d < d_trace) d_trace = d;
                }
                if (e_sw) {
                    int d = (fy >= fx) ? ((ag_abs(fx + fy - 256) * 181) >> 8) : d_center;
                    if (d < d_trace) d_trace = d;
                }
                if (e_ne) {
                    int d = (fx >= fy) ? ((ag_abs(fx + fy - 256) * 181) >> 8) : d_center;
                    if (d < d_trace) d_trace = d;
                }

                /* Raised copper traces under green solder mask */
                if (d_trace < 32) {
                    int t = (d_trace <= 20) ? 256 : fade256(((32 - d_trace) * 256) / 12);
                    h_raw = 72 + ((92 * t) >> 8);
                    col = ag_blend(col, 0x268e54u, (t * 255) >> 8);
                }

                /* ENIG gold via pads at dead-ends and selected junctions */
                int has_via = (deg == 1) || (deg > 0 && (hash2(gx, gy, seed + 404u) % 4u) == 0u);
                if (has_via && d_center < 60) {
                    if (d_center < 22) {
                        /* Drilled dark through-hole */
                        h_raw = 14;
                        col = 0x0b1016u;
                    } else if (d_center < 28) {
                        int t = fade256(((d_center - 22) * 256) / 6);
                        h_raw = 14 + ((186 * t) >> 8);
                        col = ag_blend(0x181e24u, 0xe6be4au, (t * 255) >> 8);
                    } else if (d_center < 52) {
                        h_raw = 200;
                        col = (d_center < 40) ? 0xf0ca58u : 0xc89a2eu;
                    } else {
                        int t = fade256(((60 - d_center) * 256) / 8);
                        h_raw = 72 + ((128 * t) >> 8);
                        col = ag_blend(col, 0xc89a2eu, (t * 255) >> 8);
                    }
                }
            }

            tex_height[y * TEX_SZ + x] = (unsigned char)apply_contrast(h_raw, st->contrast);
            tex_albedo[y * TEX_SZ + x] = apply_color_fx(col, st->contrast, st->hue);
        }
    }
}

/* =========================================================================
 * Seamless 3x3 Sobel Normal Map + Height Stats + Half-Res Preview
 * ========================================================================= */

static void compute_sobel_normals(AppState *st) {
    int hmin = 255, hmax = 0, hsum = 0;
    for (int i = 0; i < TEX_PIXELS; ++i) {
        int h = (int)tex_height[i];
        if (h < hmin) hmin = h;
        if (h > hmax) hmax = h;
        hsum += h;
    }
    st->h_min = hmin;
    st->h_max = hmax;
    st->h_mean = hsum / TEX_PIXELS;

    for (int y = 0; y < TEX_SZ; ++y) {
        int ym = (y - 1) & TEX_MASK;
        int yp = (y + 1) & TEX_MASK;
        const unsigned char *rm = tex_height + ym * TEX_SZ;
        const unsigned char *r0 = tex_height + y * TEX_SZ;
        const unsigned char *rp = tex_height + yp * TEX_SZ;

        for (int x = 0; x < TEX_SZ; ++x) {
            int xm = (x - 1) & TEX_MASK;
            int xp = (x + 1) & TEX_MASK;

            int tl = (int)rm[xm], t = (int)rm[x], tr = (int)rm[xp];
            int l  = (int)r0[xm],                 r  = (int)r0[xp];
            int bl = (int)rp[xm], b = (int)rp[x], br = (int)rp[xp];

            int gx = (tr + 2 * r + br) - (tl + 2 * l + bl);
            int gy = (bl + 2 * b + br) - (tl + 2 * t + tr);

            int nx = -gx * 2;
            int ny = -gy * 2;
            int nz = 384;
            int len = (int)ag_isqrt((unsigned)(nx * nx + ny * ny + nz * nz));
            if (len < 1) len = 1;

            int nr = ag_clamp(128 + (nx * 127) / len, 0, 255);
            int ng = ag_clamp(128 + (ny * 127) / len, 0, 255);
            int nb = ag_clamp(128 + (nz * 127) / len, 128, 255);
            tex_normal[y * TEX_SZ + x] = ag_rgb(nr, ng, nb);
        }
    }
}

static unsigned sample_view_pixel(int view, int idx) {
    if (view == VIEW_HEIGHT) {
        int h = (int)tex_height[idx];
        return ag_rgb(h, h, h);
    }
    if (view == VIEW_NORMAL) {
        return tex_normal[idx];
    }
    return tex_albedo[idx];
}

static void build_half_preview(int view) {
    for (int y = 0; y < 64; ++y) {
        int sy = y * 2;
        for (int x = 0; x < 64; ++x) {
            int sx = x * 2;
            unsigned p0 = sample_view_pixel(view, sy * TEX_SZ + sx);
            unsigned p1 = sample_view_pixel(view, sy * TEX_SZ + sx + 1);
            unsigned p2 = sample_view_pixel(view, (sy + 1) * TEX_SZ + sx);
            unsigned p3 = sample_view_pixel(view, (sy + 1) * TEX_SZ + sx + 1);
            int r = (int)(((p0 >> 16) & 255u) + ((p1 >> 16) & 255u) +
                          ((p2 >> 16) & 255u) + ((p3 >> 16) & 255u)) >> 2;
            int g = (int)(((p0 >> 8) & 255u) + ((p1 >> 8) & 255u) +
                          ((p2 >> 8) & 255u) + ((p3 >> 8) & 255u)) >> 2;
            int b = (int)((p0 & 255u) + (p1 & 255u) + (p2 & 255u) + (p3 & 255u)) >> 2;
            tex_half[y * 64 + x] = ag_rgb(r, g, b);
        }
    }
}

static void synth_texture(AppState *st) {
    switch (st->gen) {
    case GEN_FBM:     gen_fbm(st); break;
    case GEN_WOOD:    gen_wood(st); break;
    case GEN_MARBLE:  gen_marble(st); break;
    case GEN_BRICK:   gen_brick(st); break;
    case GEN_VORONOI: gen_voronoi(st); break;
    case GEN_METAL:   gen_metal(st); break;
    case GEN_HEX:     gen_hex(st); break;
    case GEN_PCB:     gen_pcb(st); break;
    default:          gen_fbm(st); break;
    }
    compute_sobel_normals(st);
    build_half_preview(st->view);
}

/* =========================================================================
 * Exact 128x128 24-bit Uncompressed BMP Export (49,206 bytes <= VIBE_IO_MAX)
 * ========================================================================= */

static int ensure_io_scratch(void) {
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

static long save_tex_bmp_128(const char *path, int view) {
    if (ensure_io_scratch() < 0) return -VIBE_ENOMEM;
    unsigned char *buf = ag_io_scratch;
    for (unsigned i = 0; i < 54u; ++i) buf[i] = 0;

    unsigned stride = (unsigned)TEX_SZ * 3u; /* 384 bytes, divisible by 4 */
    unsigned pix_bytes = stride * (unsigned)TEX_SZ;
    unsigned total = 54u + pix_bytes;

    buf[0] = 'B';
    buf[1] = 'M';
    ag_wr32(buf + 2, total);
    ag_wr32(buf + 10, 54u);
    ag_wr32(buf + 14, 40u);
    ag_wr32(buf + 18, (unsigned)TEX_SZ);
    ag_wr32(buf + 22, (unsigned)TEX_SZ);
    ag_wr16(buf + 26, 1u);
    ag_wr16(buf + 28, 24u);
    ag_wr32(buf + 34, pix_bytes);
    ag_wr32(buf + 38, 2835u);
    ag_wr32(buf + 42, 2835u);

    for (int y = 0; y < TEX_SZ; ++y) {
        unsigned char *row = buf + 54u + (unsigned)(TEX_SZ - 1 - y) * stride;
        int base = y * TEX_SZ;
        for (int x = 0; x < TEX_SZ; ++x) {
            unsigned px = sample_view_pixel(view, base + x);
            row[x * 3 + 0] = (unsigned char)(px & 0xffu);
            row[x * 3 + 1] = (unsigned char)((px >> 8) & 0xffu);
            row[x * 3 + 2] = (unsigned char)((px >> 16) & 0xffu);
        }
    }
    return vibe_save_file(path, buf, total);
}

static void build_seq_path(char *out, int cap, int seq) {
    if (seq <= 1) {
        ag_scpy(out, "/home/user/texture.bmp", cap);
        return;
    }
    const char *prefix = "/home/user/texture-";
    const char *suffix = ".bmp";
    char num[16];
    ag_int_str(num, seq);
    int k = 0;
    for (int i = 0; prefix[i] && k < cap - 1; ++i) out[k++] = prefix[i];
    for (int i = 0; num[i] && k < cap - 1; ++i) out[k++] = num[i];
    for (int i = 0; suffix[i] && k < cap - 1; ++i) out[k++] = suffix[i];
    out[k] = 0;
}

static void set_status_export(AppState *st, const char *path, long rc) {
    char msg[80];
    int k = 0;
    if (rc == (long)BMP_128_SZ) {
        const char *p0 = "Saved ";
        const char *m = VIEW_SHORT[st->view];
        const char *p1 = " 128x128 -> ";
        for (int i = 0; p0[i] && k < 78; ++i) msg[k++] = p0[i];
        for (int i = 0; m[i] && k < 78; ++i) msg[k++] = m[i];
        for (int i = 0; p1[i] && k < 78; ++i) msg[k++] = p1[i];
        for (int i = 0; path[i] && k < 78; ++i) msg[k++] = path[i];
    } else {
        const char *p0 = "Export failed (err ";
        char num[16];
        ag_int_str(num, -rc);
        for (int i = 0; p0[i] && k < 78; ++i) msg[k++] = p0[i];
        for (int i = 0; num[i] && k < 78; ++i) msg[k++] = num[i];
        if (k < 78) msg[k++] = ')';
    }
    msg[k] = 0;
    ag_scpy(st->status, msg, (int)sizeof(st->status));
}

static void export_interactive(AppState *st) {
    char path[48];
    long rc = -VIBE_EEXIST;
    int start = (st->export_seq < 1) ? 1 : st->export_seq;
    for (int seq = start; seq <= 99; ++seq) {
        build_seq_path(path, (int)sizeof(path), seq);
        rc = save_tex_bmp_128(path, st->view);
        if (rc == (long)BMP_128_SZ) {
            st->export_seq = seq + 1;
            break;
        }
        if (rc != -VIBE_EEXIST) break;
    }
    set_status_export(st, path, rc);
}

/* =========================================================================
 * 640x360 Dark Studio UI & Interactive Event Handling
 * ========================================================================= */

static void append_text(char *dst, int *k, int cap, const char *s) {
    while (*s && *k < cap - 1) dst[(*k)++] = *s++;
    dst[*k] = 0;
}

static void append_num(char *dst, int *k, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    append_text(dst, k, cap, tmp);
}

static void reset_params(AppState *st) {
    st->scale = 4;
    st->octaves = 4;
    st->contrast = 100;
    st->hue = 0;
    st->seed = 1337;
    st->tile_ox = 0;
    st->tile_oy = 0;
    st->pick_x = -1;
    st->pick_y = -1;
    ag_scpy(st->status, "Reset parameters to studio defaults", (int)sizeof(st->status));
}

static void randomize_seed(AppState *st) {
    unsigned clk = (unsigned)vibe_clock_ms();
    st->rng = st->rng * 1664525u + 1013904223u + clk;
    st->seed = 1 + (int)(st->rng % 999u);
    char msg[64];
    int k = 0;
    append_text(msg, &k, (int)sizeof(msg), "Randomized seed -> ");
    append_num(msg, &k, (int)sizeof(msg), st->seed);
    ag_scpy(st->status, msg, (int)sizeof(st->status));
}

static void draw_main_viewport(const AppState *st, int vx, int vy) {
    ag_frame(vx - 1, vy - 1, 258, 258, AG_BORDER2);
    for (int ty = 0; ty < TEX_SZ; ++ty) {
        unsigned *r0 = ag_fb + (vy + ty * 2) * AG_W + vx;
        unsigned *r1 = ag_fb + (vy + ty * 2 + 1) * AG_W + vx;
        int base = ty * TEX_SZ;
        for (int tx = 0; tx < TEX_SZ; ++tx) {
            unsigned px = sample_view_pixel(st->view, base + tx);
            r0[tx * 2] = px;
            r0[tx * 2 + 1] = px;
            r1[tx * 2] = px;
            r1[tx * 2 + 1] = px;
        }
    }

    if (st->show_grid) {
        /* Quarter-division seam reference grid */
        for (int i = 64; i < 256; i += 64) {
            unsigned c = (i == 128) ? AG_ACCENT : AG_BORDER2;
            for (int k = 0; k < 256; k += 4) {
                ag_px_a(vx + i, vy + k, c, 150);
                ag_px_a(vx + k, vy + i, c, 150);
            }
        }
    }

    if (st->pick_x >= 0 && st->pick_y >= 0) {
        int px = vx + st->pick_x * 2;
        int py = vy + st->pick_y * 2;
        ag_frame(px - 2, py - 2, 6, 6, 0x000000u);
        ag_frame(px - 1, py - 1, 4, 4, 0xffffffu);
    }
}

static void draw_tiled_preview(const AppState *st, int px, int py) {
    ag_frame(px - 1, py - 1, 130, 130, AG_BORDER2);
    int ox = (st->tile_ox >> 1) & 63;
    int oy = (st->tile_oy >> 1) & 63;

    for (int j = 0; j < 128; ++j) {
        int ty = (j + oy) & 63;
        const unsigned *src = tex_half + ty * 64;
        unsigned *dst = ag_fb + (py + j) * AG_W + px;
        for (int i = 0; i < 128; ++i) {
            dst[i] = src[(i + ox) & 63];
        }
    }

    if (st->show_grid) {
        /* Dotted tile seam crosshairs at exact wrap boundaries */
        int sx = (64 - ox) & 63;
        int sy = (64 - oy) & 63;
        for (int k = 0; k < 128; k += 3) {
            ag_px(px + sx, py + k, AG_WARN);
            ag_px(px + sx + 64, py + k, AG_WARN);
            ag_px(px + k, py + sy, AG_WARN);
            ag_px(px + k, py + sy + 64, AG_WARN);
        }
    }
}

static int render_and_interact(AppState *st, int clicked, int mx, int my,
                               int *need_synth, int *need_half) {
    int dirty = 0;

    ag_clear(AG_BG);

    /* Top studio bar */
    char badge[36];
    int bk = 0;
    append_text(badge, &bk, (int)sizeof(badge), GEN_SHORT[st->gen]);
    append_text(badge, &bk, (int)sizeof(badge), " | ");
    append_text(badge, &bk, (int)sizeof(badge), VIEW_SHORT[st->view]);
    ag_topbar("TEXTURECRAFT", "Procedural PBR Studio", badge);

    /* =====================================================================
     * Left Column (x=6..155, w=150): 8 Generators + View Mode Toggle
     * ===================================================================== */
    ag_panel(6, 28, 150, 310, AG_PANEL, AG_BORDER);
    ag_text(13, 34, "GENERATORS [1-8]", AG_MUTED);
    for (int i = 0; i < GEN_COUNT; ++i) {
        int by = 45 + i * 24;
        if (ag_button(12, by, 138, 21, GEN_NAMES[i], st->gen == i, AG_ACCENT,
                      clicked, mx, my)) {
            if (st->gen != i) {
                st->gen = i;
                *need_synth = 1;
                dirty = 1;
                ag_scpy(st->status, GEN_NAMES[i], (int)sizeof(st->status));
            }
        }
    }

    ag_rect(12, 240, 138, 1, AG_BORDER);
    ag_text(13, 246, "VIEW MODE [V]", AG_MUTED);
    static const unsigned view_accents[VIEW_COUNT] = { AG_ACCENT, AG_WARN, AG_ACCENT2 };
    for (int j = 0; j < VIEW_COUNT; ++j) {
        int by = 258 + j * 25;
        if (ag_button(12, by, 138, 22, VIEW_NAMES[j], st->view == j, view_accents[j],
                      clicked, mx, my)) {
            if (st->view != j) {
                st->view = j;
                *need_half = 1;
                dirty = 1;
                ag_scpy(st->status, VIEW_NAMES[j], (int)sizeof(st->status));
            }
        }
    }

    /* =====================================================================
     * Center Column (x=162..433, w=272): 2x 256x256 Main Viewport
     * ===================================================================== */
    ag_panel(162, 28, 272, 310, AG_PANEL, AG_BORDER);
    ag_text(170, 34, GEN_SHORT[st->gen], AG_TEXT);
    ag_text(350, 34, "2x (256x256)", AG_MUTED);

    int vx = 170, vy = 47;
    draw_main_viewport(st, vx, vy);
    if (clicked && ag_hit(mx, my, vx, vy, 256, 256)) {
        st->pick_x = (mx - vx) >> 1;
        st->pick_y = (my - vy) >> 1;
        dirty = 1;
    }

    /* Bottom inspector readout + Grid + Reset buttons */
    ag_panel(170, 309, 148, 22, AG_WELL, AG_BORDER);
    char info[32];
    int ik = 0;
    if (st->pick_x >= 0 && st->pick_y >= 0) {
        int idx = st->pick_y * TEX_SZ + st->pick_x;
        int hv = (int)tex_height[idx];
        unsigned nm = tex_normal[idx];
        int nx = (int)((nm >> 16) & 255u) - 128;
        int ny = (int)((nm >> 8) & 255u) - 128;
        append_text(info, &ik, (int)sizeof(info), "H:");
        append_num(info, &ik, (int)sizeof(info), hv);
        append_text(info, &ik, (int)sizeof(info), " N(");
        append_num(info, &ik, (int)sizeof(info), nx);
        append_text(info, &ik, (int)sizeof(info), ",");
        append_num(info, &ik, (int)sizeof(info), ny);
        append_text(info, &ik, (int)sizeof(info), ")");
    } else {
        append_text(info, &ik, (int)sizeof(info), "H:");
        append_num(info, &ik, (int)sizeof(info), st->h_min);
        append_text(info, &ik, (int)sizeof(info), "..");
        append_num(info, &ik, (int)sizeof(info), st->h_max);
        append_text(info, &ik, (int)sizeof(info), " Avg:");
        append_num(info, &ik, (int)sizeof(info), st->h_mean);
    }
    ag_text_clip(175, 316, 138, info, AG_TEXT);

    if (ag_button(322, 309, 50, 22, "Grid", st->show_grid, AG_WARN, clicked, mx, my)) {
        st->show_grid ^= 1;
        dirty = 1;
    }
    if (ag_button(376, 309, 50, 22, "Reset", 0, AG_ACCENT, clicked, mx, my)) {
        reset_params(st);
        *need_synth = 1;
        dirty = 1;
    }

    /* =====================================================================
     * Right Column (x=440..633, w=194): 2x2 Seamless Tile + Sliders + Export
     * ===================================================================== */
    ag_panel(440, 28, 194, 146, AG_PANEL, AG_BORDER);
    ag_text(447, 32, "2x2 SEAMLESS TILE", AG_MUTED);
    if (st->tile_ox || st->tile_oy) {
        ag_text(572, 32, "SHIFTED", AG_WARN);
    } else {
        ag_text(576, 32, "PAN:CLK", AG_ACCENT);
    }

    int tx = 473, ty = 42;
    draw_tiled_preview(st, tx, ty);
    if (clicked && ag_hit(mx, my, tx, ty, 128, 128)) {
        st->tile_ox = (st->tile_ox + 32) & TEX_MASK;
        st->tile_oy = (st->tile_oy + 32) & TEX_MASK;
        ag_scpy(st->status, "Shifted 2x2 tile seam offset (+32,+32)", (int)sizeof(st->status));
        dirty = 1;
    }

    /* Parameters & Export Panel */
    ag_panel(440, 177, 194, 161, AG_PANEL, AG_BORDER);

    if (ag_slider(446, 182, 182, 18, "Scale", &st->scale, 1, 8, clicked, mx, my)) {
        *need_synth = 1;
        dirty = 1;
    }
    if (ag_slider(446, 203, 182, 18, "Octaves", &st->octaves, 1, 6, clicked, mx, my)) {
        *need_synth = 1;
        dirty = 1;
    }
    if (ag_slider(446, 224, 182, 18, "Contrast", &st->contrast, 20, 200, clicked, mx, my)) {
        *need_synth = 1;
        dirty = 1;
    }
    /* Hue Tint slider + mini live color swatch on right edge */
    if (ag_slider(446, 245, 162, 18, "Hue Tint", &st->hue, 0, 360, clicked, mx, my)) {
        *need_synth = 1;
        dirty = 1;
    }
    unsigned hue_sw = (st->hue == 0) ? AG_PANEL2 : ag_hsv(st->hue, 220, 240);
    if (ag_swatch(611, 246, 16, hue_sw, st->hue == 0, clicked, mx, my)) {
        if (st->hue != 0) {
            st->hue = 0;
            *need_synth = 1;
            dirty = 1;
        }
    }
    if (ag_slider(446, 266, 182, 18, "Seed", &st->seed, 1, 999, clicked, mx, my)) {
        *need_synth = 1;
        dirty = 1;
    }

    if (ag_button(446, 289, 88, 20, "Random [R]", 0, AG_ACCENT2, clicked, mx, my)) {
        randomize_seed(st);
        *need_synth = 1;
        dirty = 1;
    }
    if (ag_button(540, 289, 88, 20, "Mode [V]", 0, AG_WARN, clicked, mx, my)) {
        st->view = (st->view + 1) % VIEW_COUNT;
        *need_half = 1;
        dirty = 1;
    }
    if (ag_button(446, 313, 182, 20, "Export 128x128 BMP [S]", 0, AG_OK, clicked, mx, my)) {
        export_interactive(st);
        dirty = 1;
    }

    /* Bottom status bar */
    char right[36];
    int rk = 0;
    append_text(right, &rk, (int)sizeof(right), "128x128  Seed:");
    append_num(right, &rk, (int)sizeof(right), st->seed);
    ag_statusbar(st->status, right);

    return dirty;
}

/* =========================================================================
 * CLI Help & Offscreen Self-Test
 * ========================================================================= */

static void print_usage(void) {
    vibe_print(
        "TextureCraft - Procedural Tileable PBR Texture Studio (640x360)\n"
        "Usage:\n"
        "  texturecraft               Launch interactive studio UI\n"
        "  texturecraft --help        Print this usage message\n"
        "  texturecraft --self-test   Generate Brick + Voronoi offscreen, export BMP\n"
        "\n"
        "Studio Hotkeys:\n"
        "  1-8    Select generator (fBm, Wood, Marble, Brick, Voronoi, Metal, Hex, PCB)\n"
        "  V/Tab  Toggle view mode (Albedo / Heightmap / Normal Map)\n"
        "  R      Randomize seed\n"
        "  S      Export 128x128 24-bit BMP (/home/user/texture.bmp)\n"
        "  G      Toggle seam reference grid\n"
        "  [/]    Adjust scale    -/+  Adjust contrast    H  Step hue\n"
        "  Q/Esc  Quit\n"
    );
}

static int verify_texture_sanity(const AppState *st) {
    /* Confirm heightfield has real relief and Sobel normals are valid */
    if (st->h_max - st->h_min < 60) return 0;

    int non_flat_normals = 0;
    unsigned first_col = tex_albedo[0];
    int diff_cols = 0;
    for (int i = 0; i < TEX_PIXELS; ++i) {
        unsigned nm = tex_normal[i];
        int nr = (int)((nm >> 16) & 255u);
        int ng = (int)((nm >> 8) & 255u);
        int nb = (int)(nm & 255u);
        if (nb < 128) return 0;
        if (ag_abs(nr - 128) > 8 || ag_abs(ng - 128) > 8) ++non_flat_normals;
        if (tex_albedo[i] != first_col) ++diff_cols;
    }
    if (non_flat_normals < 200 || diff_cols < 200) return 0;
    return 1;
}

static int run_self_test(void) {
    AppState st;
    vu_memset(&st, 0, sizeof(st));
    st.view = VIEW_ALBEDO;
    st.scale = 4;
    st.octaves = 4;
    st.contrast = 100;
    st.hue = 0;
    st.seed = 1337;

    /* 1. Synthesize Brick & Mortar offscreen */
    st.gen = GEN_BRICK;
    synth_texture(&st);
    if (!verify_texture_sanity(&st)) {
        vibe_print("texturecraft: FAIL (brick sanity)\n");
        return 1;
    }

    /* 2. Synthesize Voronoi / Cellular Cobble offscreen */
    st.gen = GEN_VORONOI;
    st.seed = 4242;
    synth_texture(&st);
    if (!verify_texture_sanity(&st)) {
        vibe_print("texturecraft: FAIL (voronoi sanity)\n");
        return 1;
    }

    /* 3. Export 128x128 24-bit BMP to /home/user/texturecraft-test.bmp */
    const char *test_path = "/home/user/texturecraft-test.bmp";
    long rc = save_tex_bmp_128(test_path, VIEW_ALBEDO);
    if (rc == -VIBE_EEXIST) {
        /* If already created in a prior run, verify existing file is a valid 128x128 BMP */
        long rd = vibe_read_file(test_path, ag_io_scratch, 65536u);
        if (rd != (long)BMP_128_SZ || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != (unsigned)TEX_SZ ||
            ag_rd32(ag_io_scratch + 22) != (unsigned)TEX_SZ ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            vibe_print("texturecraft: FAIL (existing bmp invalid)\n");
            return 1;
        }
    } else if (rc != (long)BMP_128_SZ) {
        vibe_print("texturecraft: FAIL (bmp export err ");
        vu_print_i64(-rc);
        vibe_print(")\n");
        return 1;
    }

    vibe_print("texturecraft: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Main Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        vibe_print("texturecraft: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("texturecraft: failed to open 640x360 canvas\n");
        return 1;
    }

    AppState st;
    vu_memset(&st, 0, sizeof(st));
    st.gen = GEN_BRICK;
    st.view = VIEW_ALBEDO;
    st.scale = 4;
    st.octaves = 4;
    st.contrast = 100;
    st.hue = 0;
    st.seed = 1337;
    st.pick_x = -1;
    st.pick_y = -1;
    st.export_seq = 1;
    st.rng = 0x51a7c0deu ^ (unsigned)vibe_clock_ms();
    ag_scpy(st.status, "1-8 Gen | V View | R Seed | S Save BMP | G Grid | Q Quit",
            (int)sizeof(st.status));

    synth_texture(&st);
    int need_synth = 0;
    int need_half = 0;
    int dirty = 1;

    for (;;) {
        if (need_synth) {
            synth_texture(&st);
            need_synth = 0;
            need_half = 0;
            dirty = 1;
        } else if (need_half) {
            build_half_preview(st.view);
            need_half = 0;
            dirty = 1;
        }

        if (dirty) {
            render_and_interact(&st, 0, 0, 0, &need_synth, &need_half);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        /* Drain pending keyboard events */
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                quit = 1;
                break;
            } else if (k >= '1' && k <= '8') {
                int ng = (int)(k - '1');
                if (st.gen != ng) {
                    st.gen = ng;
                    need_synth = 1;
                    ag_scpy(st.status, GEN_NAMES[ng], (int)sizeof(st.status));
                }
            } else if (k == 'v' || k == 'V' || k == '\t') {
                st.view = (st.view + 1) % VIEW_COUNT;
                need_half = 1;
                ag_scpy(st.status, VIEW_NAMES[st.view], (int)sizeof(st.status));
            } else if (k == 'r' || k == 'R') {
                randomize_seed(&st);
                need_synth = 1;
            } else if (k == 's' || k == 'S') {
                export_interactive(&st);
                dirty = 1;
            } else if (k == 'g' || k == 'G') {
                st.show_grid ^= 1;
                dirty = 1;
            } else if (k == '0') {
                reset_params(&st);
                need_synth = 1;
            } else if (k == '[' && st.scale > 1) {
                st.scale--;
                need_synth = 1;
            } else if (k == ']' && st.scale < 8) {
                st.scale++;
                need_synth = 1;
            } else if (k == '-' && st.contrast > 20) {
                st.contrast = ag_max(20, st.contrast - 10);
                need_synth = 1;
            } else if ((k == '=' || k == '+') && st.contrast < 200) {
                st.contrast = ag_min(200, st.contrast + 10);
                need_synth = 1;
            } else if (k == 'h' || k == 'H') {
                st.hue = (st.hue + 30) % 360;
                need_synth = 1;
            }
        }
        if (quit) break;

        /* Drain pending mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            long mx = vibe_mouse_x();
            long my = vibe_mouse_y();
            if (mx < 0 || my < 0) { quit = 1; break; }
            if (render_and_interact(&st, 1, (int)mx, (int)my, &need_synth, &need_half)) {
                dirty = 1;
            }
        }
        if (quit) break;

        if (!dirty && !need_synth && !need_half) {
            if (vibe_sleep(16) < 0) break;
        }
    }

    return 0;
}
