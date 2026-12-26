/* VibeTerrain - Real-Time Hydraulic Water Erosion & Procedural Landscape
 * World Generator Studio (640x360) for VibeOS.
 * Native x86-64 ELF64 freestanding C99 application using art_gfx.h & vibe_util.h.
 *
 * Pure integer fixed-point math (zero host libc, zero FPU/libm):
 *   - 128x128 multi-octave domain-warped ridged value-noise mountain island
 *   - Real particle-based Beyer/Lague hydraulic droplet erosion engine:
 *     analytical bilinear gradients, directional inertia, velocity-dependent
 *     sediment capacity, pit filling, smooth radius-2 cone erosion brush,
 *     exact zero-loss bilinear sediment deposition, coastal alluvial deltas,
 *     and glowing river flow accumulation
 *   - 4 switchable views (1..4):
 *       1. Satellite Biome + Directional Hillshade + Glowing Rivers
 *       2. 3D Isometric Sunlit Relief Diorama (painter-sorted + strata skirt)
 *       3. Topographic Contour Map (hypsometric tints, isolines, peak markers)
 *       4. Erosion Delta Heatmap (carved rock vs deposited alluvial sediment)
 *   - Interactive controls: Erode On/Off (Space), +5,000 Raindrops Burst (b),
 *     Sea Level slider, Erosion Strength slider, New Seed Island (r),
 *     Click-to-Raise Peak / Drop Water Flood, 3D Iso Rotate (v), and 24-bit
 *     BMP export (/home/user/terrain.bmp). */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Studio Viewport & Panel Geometry (640x360) --- */
#define MAP_N      128
#define MAP_CELLS  (MAP_N * MAP_N) /* 16384 */

#define STAGE_X    6
#define STAGE_Y    28
#define STAGE_W    438
#define STAGE_H    310

#define MAP2D_SZ   304
#define MAP2D_X    (STAGE_X + 3)   /* 9 */
#define MAP2D_Y    (STAGE_Y + 3)   /* 31 */

#define CART_X     (MAP2D_X + MAP2D_SZ + 4) /* 317 */
#define CART_Y     MAP2D_Y                  /* 31 */
#define CART_W     (STAGE_X + STAGE_W - CART_X - 3) /* 124 */
#define CART_H     MAP2D_SZ                 /* 304 */

#define PANEL_X    450
#define PANEL_Y    27
#define PANEL_W    185
#define PANEL_H    312

/* --- Fixed-Point Scales --- */
#define H_SHIFT    16
#define H_ONE      65536
#define H_MAX      128000

#define POS_SHIFT  12
#define POS_ONE    4096

#define MAX_DROPLET_STEPS 52
#define FRAME_DROPLETS    220
#define BURST_DROPLETS    5000
#define FLOOD_DROPLETS    1500
#define FLOW_DECAY_PERIOD 300
#define RIVER_THRESH      950
#define BRUSH_MAX_CELLS   21
#define MAX_PEAKS         5

/* --- View Modes & Click Tools --- */
#define VIEW_BIOME   0
#define VIEW_ISO     1
#define VIEW_CONTOUR 2
#define VIEW_DELTA   3
#define NUM_VIEWS    4

#define TOOL_PEAK    0
#define TOOL_FLOOD   1

/* --- Dynamically Allocated World State --- */
typedef struct {
    int *h;             /* Current elevation (Q16: 0..H_MAX) */
    int *h_orig;        /* Pre-erosion bedrock elevation (Q16) */
    int *erosion_delta; /* Signed cumulative hydraulic delta (Q16) */
    int *flow;          /* Water flow accumulator (0..65535) */
    unsigned char *shade; /* Directional Lambertian hillshade (0..255) */
    unsigned char *slope; /* Terrain slope magnitude (0..255) */
    void *slab;
} TerrainWorld;

typedef struct {
    int gx;
    int gy;
    int h;
    int meters;
} PeakInfo;

static TerrainWorld g_world;

/* Precomputed bilinear upsampling LUTs for 128 -> 304 */
static unsigned short g_u0[MAP2D_SZ];
static unsigned short g_u1[MAP2D_SZ];
static unsigned short g_uw0[MAP2D_SZ]; /* Q8 weights summing to 256 */
static unsigned short g_uw1[MAP2D_SZ];

/* Precomputed radius-2 smooth cone erosion brush (exact sum = 4096) */
static signed char g_brush_dx[BRUSH_MAX_CELLS];
static signed char g_brush_dy[BRUSH_MAX_CELLS];
static unsigned short g_brush_w[BRUSH_MAX_CELLS];
static int g_brush_n = 0;

/* --- Simulation & UI State --- */
static int g_view = VIEW_BIOME;
static int g_iso_rot = 0;
static int g_eroding = 1;
static int g_sea_level = 34;         /* 10..70 (% of H_ONE) */
static int g_erosion_strength = 62;  /* 10..100 */
static int g_click_tool = TOOL_PEAK;
static unsigned g_seed = 1u;
static unsigned g_rng = 0x9e3779b9u;

static unsigned g_total_droplets = 0;
static int g_flow_decay_rem = FLOW_DECAY_PERIOD;
static long long g_total_eroded = 0;
static long long g_total_deposited = 0;
static long long g_init_mass_sum = 0;
static long long g_cur_mass_sum = 0;

/* Derived Terrain Telemetry */
static int g_max_h = 0;
static int g_min_h = 0;
static int g_peak_gx = 64;
static int g_peak_gy = 64;
static int g_land_pct = 0;
static int g_river_cells = 0;
static int g_max_scour = 0;
static int g_max_deposit = 0;
static int g_frame_ms = 0;
static PeakInfo g_peaks[MAX_PEAKS];
static int g_num_peaks = 0;

/* Toast notification */
static char g_toast[64];
static unsigned g_toast_until = 0;

static const char *const g_view_btn[NUM_VIEWS] = {
    "1 BIOME", "2 3D ISO", "3 CONTOUR", "4 DELTA"
};
static const char *const g_view_short[NUM_VIEWS] = {
    "BIOME", "3D ISO", "CONTOUR", "DELTA"
};
static const char *const g_view_name[NUM_VIEWS] = {
    "Satellite Biome + Hillshade",
    "3D Isometric Sunlit Relief",
    "Topographic Contour Map",
    "Erosion Delta Heatmap"
};

/* --- Small String, PRNG & Pure Integer Math Helpers --- */

static void str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n + 1 < cap) {
        dst[n++] = src[i++];
    }
    if (cap > 0) dst[n] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char buf[24];
    ag_int_str(buf, v);
    str_append(dst, cap, buf);
}

static void str_append_k(char *dst, int cap, unsigned v) {
    if (v >= 1000000u) {
        str_append_int(dst, cap, (long)(v / 1000000u));
        str_append(dst, cap, ".");
        str_append_int(dst, cap, (long)((v / 100000u) % 10u));
        str_append(dst, cap, "M");
    } else if (v >= 10000u) {
        str_append_int(dst, cap, (long)(v / 1000u));
        str_append(dst, cap, "K");
    } else if (v >= 1000u) {
        str_append_int(dst, cap, (long)(v / 1000u));
        str_append(dst, cap, ".");
        str_append_int(dst, cap, (long)((v / 100u) % 10u));
        str_append(dst, cap, "K");
    } else {
        str_append_int(dst, cap, (long)v);
    }
}

static void set_toast(const char *msg, unsigned duration_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    g_toast_until = (unsigned)now + duration_ms;
}

static inline unsigned rng_next(void) {
    unsigned x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x ? x : 0x6d2b79f5u;
    return g_rng;
}

static unsigned long long isqrt64(unsigned long long n) {
    if (n <= 1ULL) return n;
    int shift = 0;
    unsigned long long t = n;
    while (t > 1ULL) {
        t >>= 2;
        ++shift;
    }
    unsigned long long x = 1ULL << (shift + 1);
    unsigned long long y = (x + n / x) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

static inline int sea_height_q16(void) {
    return (g_sea_level * H_ONE) / 100;
}

static inline unsigned rgb_lerp(unsigned c0, unsigned c1, int t256) {
    if (t256 <= 0) return c0 & 0xffffffu;
    if (t256 >= 256) return c1 & 0xffffffu;
    int it = 256 - t256;
    int r = ((((int)(c0 >> 16) & 255) * it) + (((int)(c1 >> 16) & 255) * t256)) >> 8;
    int g = ((((int)(c0 >> 8) & 255) * it) + (((int)(c1 >> 8) & 255) * t256)) >> 8;
    int b = ((((int)c0 & 255) * it) + (((int)c1 & 255) * t256)) >> 8;
    return ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
}

/* Clipped inclusive-edge filled triangle rasterizer (zero cracks on shared verts) */
static void clip_tri(int x0, int y0, int x1, int y1, int x2, int y2,
                     unsigned rgb, int cx0, int cy0, int cx1, int cy1) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2 || y2 < cy0 || y0 >= cy1) return;

    int total_h = y2 - y0;
    int ya = ag_max(y0, cy0);
    int yb = ag_min(y2, cy1 - 1);
    rgb &= 0xffffffu;

    for (int y = ya; y <= yb; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, cx0);
        int xb = ag_min(bx, cx1 - 1);
        if (xa <= xb) {
            unsigned *row = ag_fb + y * AG_W;
            for (int x = xa; x <= xb; ++x) row[x] = rgb;
        }
    }
}

static void clip_line(int x0, int y0, int x1, int y1, unsigned rgb,
                      int cx0, int cy0, int cx1, int cy1) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (x0 >= cx0 && x0 < cx1 && y0 >= cy0 && y0 < cy1) {
            ag_fb[y0 * AG_W + x0] = rgb & 0xffffffu;
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* --- Buffer Allocation & Lookup Table Initialization --- */

static void init_upsample_lut(void) {
    /* Map 0..MAP2D_SZ-1 smoothly onto 0..(MAP_N-1) in Q8 */
    for (int p = 0; p < MAP2D_SZ; ++p) {
        int pos_q8 = (p * ((MAP_N - 1) << 8)) / (MAP2D_SZ - 1);
        int i0 = pos_q8 >> 8;
        int frac = pos_q8 & 255;
        int i1 = (i0 + 1 < MAP_N) ? (i0 + 1) : (MAP_N - 1);
        g_u0[p] = (unsigned short)i0;
        g_u1[p] = (unsigned short)i1;
        g_uw1[p] = (unsigned short)frac;
        g_uw0[p] = (unsigned short)(256 - frac);
    }
}

static void init_erosion_brush(void) {
    /* Radius-2 circular cone kernel (21 cells) normalized to exact sum = 4096 */
    int raw[BRUSH_MAX_CELLS];
    int raw_sum = 0;
    int n = 0;

    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 > 5) continue;
            int dist_q8 = (int)ag_isqrt((unsigned)(d2 << 16));
            int w = 640 - dist_q8; /* max radius ~2.50 -> 640 in Q8 */
            if (w < 24) w = 24;
            g_brush_dx[n] = (signed char)dx;
            g_brush_dy[n] = (signed char)dy;
            raw[n] = w;
            raw_sum += w;
            ++n;
        }
    }
    g_brush_n = n;

    int w_sum = 0;
    int center_idx = 0;
    for (int i = 0; i < n; ++i) {
        int wn = (raw[i] * 4096) / raw_sum;
        if (wn < 1) wn = 1;
        g_brush_w[i] = (unsigned short)wn;
        w_sum += wn;
        if (g_brush_dx[i] == 0 && g_brush_dy[i] == 0) center_idx = i;
    }
    g_brush_w[center_idx] = (unsigned short)((int)g_brush_w[center_idx] + (4096 - w_sum));
}

static int alloc_all_buffers(int open_canvas) {
    if (!g_world.slab) {
        unsigned int_bytes = (unsigned)(4 * MAP_CELLS) * (unsigned)sizeof(int);
        unsigned u8_bytes = (unsigned)(2 * MAP_CELLS);
        unsigned total = int_bytes + u8_bytes + 64u;
        unsigned char *mem = (unsigned char *)vibe_alloc(total);
        if (!mem) return -VIBE_ENOMEM;

        g_world.slab = mem;
        int *ip = (int *)mem;
        g_world.h             = ip + 0 * MAP_CELLS;
        g_world.h_orig        = ip + 1 * MAP_CELLS;
        g_world.erosion_delta = ip + 2 * MAP_CELLS;
        g_world.flow          = ip + 3 * MAP_CELLS;

        unsigned char *cp = mem + int_bytes;
        g_world.shade = cp + 0 * MAP_CELLS;
        g_world.slope = cp + 1 * MAP_CELLS;
    }

    init_upsample_lut();
    init_erosion_brush();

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

/* --- Multi-Octave Value Noise & Mountain Island Generator --- */

static inline unsigned hash2d_u16(int ix, int iy, unsigned seed) {
    unsigned h = (unsigned)ix * 374761393u + (unsigned)iy * 668265263u + seed * 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return h & 0xffffu;
}

/* Smoothstep 2D value noise at fixed-point Q12 coordinates, returns 0..65535 */
static int value_noise_q16(int fx_q12, int fy_q12, unsigned seed) {
    int ix = fx_q12 >> 12;
    int iy = fy_q12 >> 12;
    int tx = fx_q12 & 4095;
    int ty = fy_q12 & 4095;

    /* Hermite smoothstep: 3t^2 - 2t^3 in Q12 */
    int sx = (int)(((long long)tx * tx * (12288LL - 2LL * tx)) >> 24);
    int sy = (int)(((long long)ty * ty * (12288LL - 2LL * ty)) >> 24);

    int v00 = (int)hash2d_u16(ix,     iy,     seed);
    int v10 = (int)hash2d_u16(ix + 1, iy,     seed);
    int v01 = (int)hash2d_u16(ix,     iy + 1, seed);
    int v11 = (int)hash2d_u16(ix + 1, iy + 1, seed);

    int top = v00 + (int)(((long long)(v10 - v00) * sx) >> 12);
    int bot = v01 + (int)(((long long)(v11 - v01) * sx) >> 12);
    return top + (int)(((long long)(bot - top) * sy) >> 12);
}

static int fbm6_q16(int x, int y, unsigned seed) {
    /* 6 octaves across the 128x128 grid (base period 64 down to 2) */
    static const int amp[6] = { 2048, 1024, 512, 256, 128, 64 };
    int sum = 0;
    int norm = 0;
    int shift = 6; /* period 64 => x * 4096 / 64 = x << 6 */
    for (int oct = 0; oct < 6; ++oct) {
        int fx = x << shift;
        int fy = y << shift;
        int n = value_noise_q16(fx, fy, seed + (unsigned)oct * 101u);
        sum += (int)(((long long)n * amp[oct]) >> 12);
        norm += amp[oct];
        ++shift;
    }
    return (int)(((long long)sum << 12) / (long long)norm);
}

static int ridged5_q16(int x, int y, unsigned seed) {
    /* Ridged multifractal alpine mountain chains */
    static const int amp[5] = { 2048, 1080, 560, 280, 140 };
    int sum = 0;
    int norm = 0;
    int shift = 6;
    int weight = 4096;
    for (int oct = 0; oct < 5; ++oct) {
        int n = value_noise_q16(x << shift, y << shift, seed + 700u + (unsigned)oct * 137u);
        int r = 65535 - ag_abs((n << 1) - 65535); /* 0..65535 ridge peak */
        /* Sharpen ridge crest: r^2 */
        r = (int)(((long long)r * r) >> 16);
        r = (int)(((long long)r * weight) >> 12);
        weight = ag_clamp((r >> 4) + 1200, 1200, 4096);
        sum += (int)(((long long)r * amp[oct]) >> 12);
        norm += amp[oct];
        ++shift;
    }
    return (int)(((long long)sum << 12) / (long long)norm);
}

static void update_terrain_derived(void);

static void generate_island(unsigned seed) {
    g_seed = seed;
    g_rng = (seed * 747796405u + 2891336453u) | 1u;

    /* Asymmetric tectonic mountain spine + 3 massif hubs per seed */
    int ang = (int)(hash2d_u16(9, 10, seed) % 180u);
    int ca = ag_cos256(ang);
    int sa = ag_sin256(ang);

    int hub1_x = 52 + (int)(hash2d_u16(1, 2, seed) % 25u);
    int hub1_y = 50 + (int)(hash2d_u16(3, 4, seed) % 29u);
    int hub2_x = 34 + (int)(hash2d_u16(5, 6, seed) % 61u);
    int hub2_y = 34 + (int)(hash2d_u16(7, 8, seed) % 61u);
    int hub3_x = 32 + (int)(hash2d_u16(11, 12, seed) % 65u);
    int hub3_y = 32 + (int)(hash2d_u16(13, 14, seed) % 65u);

    int raw_min = 0x7fffffff;
    int raw_max = -0x7fffffff;

    for (int y = 0; y < MAP_N; ++y) {
        int row = y * MAP_N;
        for (int x = 0; x < MAP_N; ++x) {
            /* Organic domain warp for curving alpine ridges and fjords */
            int wx = (value_noise_q16(x << 6, y << 6, seed + 31u) - 32768) >> 11;
            int wy = (value_noise_q16(x << 6, y << 6, seed + 97u) - 32768) >> 11;
            int sx = x + wx;
            int sy = y + wy;

            int base_fbm = fbm6_q16(sx, sy, seed + 11u);
            int ridge = ridged5_q16(sx, sy, seed + 53u);

            /* Blend rolling foothills with sharp ridged mountain spines */
            int elev = (base_fbm * 58 + ridge * 42) / 100;

            /* Strong 2-octave coastline warp for dramatic bays, coves & peninsulas */
            int c1 = value_noise_q16(x << 6, y << 6, seed + 211u) - 32768;
            int c2 = value_noise_q16(x << 7, y << 7, seed + 307u) - 32768;
            int coast_warp = (c1 * 3 + c2) / 4; /* ~ -32768..+32768 */

            /* Slightly elliptical rotated island footprint */
            int cx = x * 2 - (MAP_N - 1);
            int cy = y * 2 - (MAP_N - 1);
            int rx = (cx * ca + cy * sa) >> 8;
            int ry = (-cx * sa + cy * ca) >> 8;
            /* Stretch along primary tectonic axis (0.86x vs 1.12x) */
            int ex = (rx * 86) / 100;
            int ey = (ry * 112) / 100;
            int dist_q12 = (int)ag_isqrt((unsigned)(ex * ex + ey * ey) << 12);
            /* Map radius ~62 cells -> 4096 */
            int r_norm = (dist_q12 * 4096) / (124 * 64);
            r_norm += (coast_warp * 1550) >> 15;
            if (r_norm < 0) r_norm = 0;

            /* Broad continental plateau with natural shelf drop-off */
            int mask = 4096 - (int)(((long long)r_norm * r_norm) >> 12);
            if (mask < 0) mask = 0;
            int dome = (int)(((long long)mask * (3400 + ((mask * 1500) >> 12))) >> 12);
            if (dome > 4800) dome = 4800;

            /* Three organic massif uplifts creating multi-peak alpine ranges */
            int d1 = (x - hub1_x) * (x - hub1_x) + (y - hub1_y) * (y - hub1_y);
            int d2 = (x - hub2_x) * (x - hub2_x) + (y - hub2_y) * (y - hub2_y);
            int d3 = (x - hub3_x) * (x - hub3_x) + (y - hub3_y) * (y - hub3_y);
            int m1 = 15500 - d1 * 14;
            if (m1 < 0) m1 = 0;
            int m2 = 12000 - d2 * 13;
            if (m2 < 0) m2 = 0;
            int m3 = 9500 - d3 * 12;
            if (m3 < 0) m3 = 0;

            /* Modulate mountain peaks by ridged noise so summits aren't smooth blobs */
            int massif = (int)(((long long)(m1 + m2 + m3) * (2400 + (ridge >> 5))) >> 12);

            int h_val = (int)(((long long)(elev + massif) * dome) >> 12);

            /* Smooth ocean border fade */
            int edge = ag_min(ag_min(x, MAP_N - 1 - x), ag_min(y, MAP_N - 1 - y));
            if (edge < 8) {
                h_val = (h_val * edge) / 8;
            }

            /* Subtle bathymetric seabed variation */
            h_val += (base_fbm >> 4);

            g_world.h[row + x] = h_val;
            if (h_val < raw_min) raw_min = h_val;
            if (h_val > raw_max) raw_max = h_val;
        }
    }

    int span = raw_max - raw_min;
    if (span < 1) span = 1;

    long long mass = 0;
    for (int i = 0; i < MAP_CELLS; ++i) {
        /* Normalize cleanly into [2800 .. 62800] (~0.043 .. 0.958 of H_ONE) */
        int norm = 2800 + (int)(((long long)(g_world.h[i] - raw_min) * 60000LL) / (long long)span);
        g_world.h[i] = norm;
        g_world.h_orig[i] = norm;
        g_world.erosion_delta[i] = 0;
        g_world.flow[i] = 0;
        mass += (long long)norm;
    }

    g_total_droplets = 0;
    g_flow_decay_rem = FLOW_DECAY_PERIOD;
    g_total_eroded = 0;
    g_total_deposited = 0;
    g_init_mass_sum = mass;
    g_cur_mass_sum = mass;

    update_terrain_derived();
}

/* --- Real Particle-Based Hydraulic Droplet Erosion Engine --- */

/* Exact zero-loss 4-corner bilinear sediment deposition (d00+d10+d01+d11 == amount) */
static void deposit_bilinear(int cx, int cy, int ox, int oy, int amount) {
    if (amount <= 0) return;
    if (cx < 0) cx = 0;
    if (cx > MAP_N - 2) cx = MAP_N - 2;
    if (cy < 0) cy = 0;
    if (cy > MAP_N - 2) cy = MAP_N - 2;

    int iox = POS_ONE - ox;
    int ioy = POS_ONE - oy;
    int w00 = (iox * ioy) >> POS_SHIFT;
    int w10 = (ox  * ioy) >> POS_SHIFT;
    int w01 = (iox * oy)  >> POS_SHIFT;

    int d00 = (int)(((long long)amount * w00) >> POS_SHIFT);
    int d10 = (int)(((long long)amount * w10) >> POS_SHIFT);
    int d01 = (int)(((long long)amount * w01) >> POS_SHIFT);
    int d11 = amount - d00 - d10 - d01;

    int i00 = cy * MAP_N + cx;
    int i10 = i00 + 1;
    int i01 = i00 + MAP_N;
    int i11 = i01 + 1;

    int idx[4] = { i00, i10, i01, i11 };
    int dd[4]  = { d00, d10, d01, d11 };

    for (int k = 0; k < 4; ++k) {
        int d = dd[k];
        if (d <= 0) continue;
        int c = idx[k];
        int nh = g_world.h[c] + d;
        if (nh > H_MAX) {
            d = H_MAX - g_world.h[c];
            if (d <= 0) continue;
            nh = H_MAX;
        }
        g_world.h[c] = nh;
        g_world.erosion_delta[c] += d;
        g_total_deposited += (long long)d;
    }
}

/* Smooth radial cone sediment deposition (for gentle alluvial deltas & settling,
 * exact zero-loss integer conservation) */
static void deposit_brush(int cx, int cy, int amount) {
    if (amount <= 0) return;
    int rem = amount;
    int center_idx = ag_clamp(cy, 0, MAP_N - 1) * MAP_N + ag_clamp(cx, 0, MAP_N - 1);

    for (int i = 0; i < g_brush_n; ++i) {
        int bx = cx + (int)g_brush_dx[i];
        int by = cy + (int)g_brush_dy[i];
        if ((unsigned)bx >= (unsigned)MAP_N || (unsigned)by >= (unsigned)MAP_N) continue;
        int d = (int)(((long long)amount * (long long)g_brush_w[i]) >> 12);
        if (d <= 0) continue;
        if (d > rem) d = rem;
        int idx = by * MAP_N + bx;
        int nh = g_world.h[idx] + d;
        if (nh > H_MAX) {
            d = H_MAX - g_world.h[idx];
            if (d <= 0) continue;
            nh = H_MAX;
        }
        g_world.h[idx] = nh;
        g_world.erosion_delta[idx] += d;
        g_total_deposited += (long long)d;
        rem -= d;
    }
    if (rem > 0) {
        int nh = g_world.h[center_idx] + rem;
        if (nh > H_MAX) rem = H_MAX - g_world.h[center_idx];
        if (rem > 0) {
            g_world.h[center_idx] += rem;
            g_world.erosion_delta[center_idx] += rem;
            g_total_deposited += (long long)rem;
        }
    }
}

/* Smooth radius-2 radial cone erosion; returns exact total amount eroded */
static int erode_brush(int cx, int cy, int amount) {
    if (amount <= 0) return 0;
    int actual = 0;
    for (int i = 0; i < g_brush_n; ++i) {
        int bx = cx + (int)g_brush_dx[i];
        int by = cy + (int)g_brush_dy[i];
        if ((unsigned)bx >= (unsigned)MAP_N || (unsigned)by >= (unsigned)MAP_N) continue;
        int d = (int)(((long long)amount * (long long)g_brush_w[i]) >> 12);
        if (d <= 0) continue;
        int idx = by * MAP_N + bx;
        int cur = g_world.h[idx];
        if (d > cur) d = cur;
        if (d <= 0) continue;
        g_world.h[idx] = cur - d;
        g_world.erosion_delta[idx] -= d;
        actual += d;
    }
    g_total_eroded += (long long)actual;
    return actual;
}

static void add_flow_bilinear(int cx, int cy, int ox, int oy, int water_add) {
    if (water_add <= 0) return;
    int iox = POS_ONE - ox;
    int ioy = POS_ONE - oy;
    int w00 = (iox * ioy) >> POS_SHIFT;
    int w10 = (ox  * ioy) >> POS_SHIFT;
    int w01 = (iox * oy)  >> POS_SHIFT;
    int w11 = POS_ONE - w00 - w10 - w01;

    int i00 = cy * MAP_N + cx;
    int idx[4] = { i00, i00 + 1, i00 + MAP_N, i00 + MAP_N + 1 };
    int ww[4]  = { w00, w10, w01, w11 };

    for (int k = 0; k < 4; ++k) {
        int add = (water_add * ww[k]) >> POS_SHIFT;
        int nf = g_world.flow[idx[k]] + add;
        if (nf > 65535) nf = 65535;
        g_world.flow[idx[k]] = nf;
    }
}

static void decay_flow_map(void) {
    /* Equilibrium decay (~13%) keeps carved river channels razor-sharp without
     * washing out surrounding green forests even after 50,000+ droplets */
    for (int i = 0; i < MAP_CELLS; ++i) {
        g_world.flow[i] = (g_world.flow[i] * 222) >> 8;
    }
}

static inline void sample_height_grad(int cx, int cy, int ox, int oy,
                                      int *out_h, int *out_gx, int *out_gy) {
    int i00 = cy * MAP_N + cx;
    int h00 = g_world.h[i00];
    int h10 = g_world.h[i00 + 1];
    int h01 = g_world.h[i00 + MAP_N];
    int h11 = g_world.h[i00 + MAP_N + 1];

    int iox = POS_ONE - ox;
    int ioy = POS_ONE - oy;

    int h_top = h00 + (int)(((long long)(h10 - h00) * ox) >> POS_SHIFT);
    int h_bot = h01 + (int)(((long long)(h11 - h01) * ox) >> POS_SHIFT);
    *out_h = h_top + (int)(((long long)(h_bot - h_top) * oy) >> POS_SHIFT);

    *out_gx = (int)(((long long)(h10 - h00) * ioy + (long long)(h11 - h01) * oy) >> POS_SHIFT);
    *out_gy = (int)(((long long)(h01 - h00) * iox + (long long)(h11 - h10) * ox) >> POS_SHIFT);
}

static void simulate_single_droplet(int start_gx, int start_gy, int localized) {
    int sea_h = sea_height_q16();
    int px, py;

    if (localized) {
        /* Flash flood cluster around clicked point */
        int jx = (int)(rng_next() % 11u) - 5;
        int jy = (int)(rng_next() % 11u) - 5;
        int gx = ag_clamp(start_gx + jx, 2, MAP_N - 4);
        int gy = ag_clamp(start_gy + jy, 2, MAP_N - 4);
        px = (gx << POS_SHIFT) + (int)(rng_next() & 4095u);
        py = (gy << POS_SHIFT) + (int)(rng_next() & 4095u);
    } else {
        /* Random raindrop across island; retry twice if deep ocean so rain
         * concentrates meaningfully on slopes, ridges, and coasts */
        px = 0;
        py = 0;
        for (int tries = 0; tries < 3; ++tries) {
            int gx = 2 + (int)(rng_next() % (unsigned)(MAP_N - 5));
            int gy = 2 + (int)(rng_next() % (unsigned)(MAP_N - 5));
            px = (gx << POS_SHIFT) + (int)(rng_next() & 4095u);
            py = (gy << POS_SHIFT) + (int)(rng_next() & 4095u);
            if (g_world.h[gy * MAP_N + gx] >= sea_h - 1200) break;
        }
    }

    int dx = 0;
    int dy = 0;
    int vel = POS_ONE;              /* 1.0 in Q12 */
    int water = localized ? 5600 : POS_ONE; /* Flood droplets carry extra volume */
    int sediment = 0;               /* Q16 mass (exact terrain height units) */

    /* Parameters scaled by Erosion Strength slider (10..100) */
    const int inertia = 720;        /* ~0.18 in Q12 for smooth meandering rivers */
    const int inv_inertia = POS_ONE - inertia;
    const int deposit_speed = 1150; /* ~0.28 in Q12 */
    int erode_speed = (g_erosion_strength * 1050) / 100; /* ~0.10..0.26 in Q12 */
    int cap_factor = 110 + g_erosion_strength * 2;       /* 130..310 (% of slope*vel*water) */

    int last_cx = px >> POS_SHIFT;
    int last_cy = py >> POS_SHIFT;
    int underwater_steps = 0;

    for (int step = 0; step < MAX_DROPLET_STEPS; ++step) {
        int cx = px >> POS_SHIFT;
        int cy = py >> POS_SHIFT;
        int ox = px & (POS_ONE - 1);
        int oy = py & (POS_ONE - 1);

        if (cx < 1 || cx >= MAP_N - 2 || cy < 1 || cy >= MAP_N - 2) break;
        last_cx = cx; last_cy = cy;

        int h_old, gx, gy;
        sample_height_grad(cx, cy, ox, oy, &h_old, &gx, &gy);

        /* Update direction with inertia and downhill gradient */
        int ndx = (int)(((long long)dx * inertia - (long long)gx * 3LL * inv_inertia) >> POS_SHIFT);
        int ndy = (int)(((long long)dy * inertia - (long long)gy * 3LL * inv_inertia) >> POS_SHIFT);

        unsigned long long len2 = (unsigned long long)((long long)ndx * ndx + (long long)ndy * ndy);
        if (len2 < 64ULL) {
            /* Gentle random nudge on dead-flat plateaus */
            int ang = (int)(rng_next() % 360u);
            dx = ag_cos256(ang) << 4;
            dy = ag_sin256(ang) << 4;
        } else {
            unsigned long long len = isqrt64(len2);
            if (len < 1ULL) len = 1ULL;
            dx = (int)(((long long)ndx << POS_SHIFT) / (long long)len);
            dy = (int)(((long long)ndy << POS_SHIFT) / (long long)len);
        }

        int nx = px + dx;
        int ny = py + dy;
        int ncx = nx >> POS_SHIFT;
        int ncy = ny >> POS_SHIFT;
        if (ncx < 1 || ncx >= MAP_N - 2 || ncy < 1 || ncy >= MAP_N - 2) break;

        int nox = nx & (POS_ONE - 1);
        int noy = ny & (POS_ONE - 1);
        int h_new, dummy_gx, dummy_gy;
        sample_height_grad(ncx, ncy, nox, noy, &h_new, &dummy_gx, &dummy_gy);

        int delta_h = h_new - h_old;

        /* Accumulate crisp river channel discharge after initial headwater steps */
        if (step >= 3 && h_old >= sea_h - 600) {
            int speed_boost = ag_clamp((vel * 24) >> POS_SHIFT, 16, 96);
            int flow_add = ((water * speed_boost) >> 11) + (localized ? 55 : 0);
            add_flow_bilinear(cx, cy, ox, oy, flow_add);
        }

        /* Entering ocean slows river smoothly over several cells, fanning out a
         * broad, realistic submerged alluvial delta instead of a sharp dike wall */
        if (h_old <= sea_h) {
            ++underwater_steps;
            if (sediment > 0) {
                int fan_dep = (sediment * 3 + 7) / 8;
                if (fan_dep < 1) fan_dep = sediment;
                deposit_brush(cx, cy, fan_dep);
                sediment -= fan_dep;
            }
            vel = (vel * 2800) >> POS_SHIFT;
            water = (water * 3400) >> POS_SHIFT;
            px = nx;
            py = ny;
            if (underwater_steps >= 6 || sediment <= 0) break;
            continue;
        }

        if (delta_h > 0) {
            /* Moving uphill into a local depression: fill basin with sediment */
            int dep = ag_min(delta_h, sediment);
            if (dep > 0) {
                deposit_bilinear(cx, cy, ox, oy, dep);
                sediment -= dep;
            }
            vel = (vel * 3200) >> POS_SHIFT;
            if (vel < 512) vel = 512;
        } else {
            /* Flowing downhill: compute velocity-weighted sediment capacity */
            int drop = -delta_h;
            int slope_eff = (drop > 64) ? drop : 64;
            long long cap_q = ((long long)slope_eff * (long long)vel) >> POS_SHIFT;
            cap_q = (cap_q * (long long)water) >> POS_SHIFT;
            int capacity = (int)((cap_q * (long long)cap_factor) / 100LL);
            if (capacity > 14000) capacity = 14000;

            if (sediment > capacity) {
                /* Over capacity -> deposit smooth alluvial fan on gentler slope */
                int dep = (int)(((long long)(sediment - capacity) * deposit_speed) >> POS_SHIFT);
                if (dep < 1) dep = 1;
                if (dep > sediment) dep = sediment;
                deposit_brush(cx, cy, dep);
                sediment -= dep;
            } else {
                /* Under capacity -> carve rock using smooth cone erosion brush */
                int want = (int)(((long long)(capacity - sediment) * erode_speed) >> POS_SHIFT);
                if (want > drop) want = drop;
                if (want > 680) want = 680;
                if (want > 0) {
                    int carved = erode_brush(cx, cy, want);
                    sediment += carved;
                }
            }

            /* Gravity acceleration downhill */
            unsigned long long v2 = (unsigned long long)((long long)vel * vel) +
                                    (unsigned long long)((long long)drop * 14000LL);
            vel = (int)isqrt64(v2);
            if (vel > 22000) vel = 22000;
            if (vel < 512) vel = 512;
        }

        /* Water evaporation (~2% per step) */
        water = (water * 4012) >> POS_SHIFT;
        px = nx;
        py = ny;
        if (water < 160) break;
    }

    /* Smoothly deposit any remaining suspended sediment at final resting point
     * for exact 0-drift global elevation conservation! */
    if (sediment > 0) {
        deposit_brush(last_cx, last_cy, sediment);
    }

    ++g_total_droplets;
    if (--g_flow_decay_rem <= 0) {
        decay_flow_map();
        g_flow_decay_rem = FLOW_DECAY_PERIOD;
    }
}

static void simulate_droplets(int count) {
    for (int i = 0; i < count; ++i) {
        simulate_single_droplet(0, 0, 0);
    }
    update_terrain_derived();
}

static void simulate_flood_at(int gx, int gy, int count) {
    for (int i = 0; i < count; ++i) {
        simulate_single_droplet(gx, gy, 1);
    }
    update_terrain_derived();
}

/* Interactive mountain peak sculpting (raises both h and h_orig cleanly) */
static void raise_mountain_peak(int gx, int gy) {
    const int rad = 11;
    const int peak_add = 9600;
    long long added = 0;

    for (int dy = -rad; dy <= rad; ++dy) {
        int y = gy + dy;
        if (y < 2 || y >= MAP_N - 2) continue;
        int row = y * MAP_N;
        for (int dx = -rad; dx <= rad; ++dx) {
            int x = gx + dx;
            if (x < 2 || x >= MAP_N - 2) continue;
            int d2 = dx * dx + dy * dy;
            if (d2 >= rad * rad) continue;
            /* Smooth cosine-like quadratic bell: (1 - d^2/r^2)^2 */
            int t = ((rad * rad - d2) * 4096) / (rad * rad);
            int w = (int)(((long long)t * t) >> 12);
            int dh = (int)(((long long)peak_add * w) >> 12);
            if (dh <= 0) continue;
            int idx = row + x;
            int nh = g_world.h[idx] + dh;
            if (nh > H_MAX) {
                dh = H_MAX - g_world.h[idx];
                nh = H_MAX;
            }
            if (dh <= 0) continue;
            g_world.h[idx] = nh;
            g_world.h_orig[idx] += dh;
            added += (long long)dh;
        }
    }
    g_init_mass_sum += added;
    update_terrain_derived();
}

/* --- Precomputed Hillshade, Slope, Peak Detection & Telemetry --- */

static void update_terrain_derived(void) {
    int sea_h = sea_height_q16();
    int max_h = -1;
    int min_h = 0x7fffffff;
    int peak_x = MAP_N / 2;
    int peak_y = MAP_N / 2;
    int land_cnt = 0;
    int river_cnt = 0;
    int max_scour = 0;
    int max_dep = 0;
    long long mass = 0;

    /* NW sun direction: L = (-165, -165, 118), |L| ~= 262 */
    for (int y = 0; y < MAP_N; ++y) {
        int ym = (y > 0) ? (y - 1) : 0;
        int yp = (y + 1 < MAP_N) ? (y + 1) : (MAP_N - 1);
        int row = y * MAP_N;
        for (int x = 0; x < MAP_N; ++x) {
            int xm = (x > 0) ? (x - 1) : 0;
            int xp = (x + 1 < MAP_N) ? (x + 1) : (MAP_N - 1);
            int idx = row + x;
            int hv = g_world.h[idx];
            mass += (long long)hv;

            if (hv > max_h) { max_h = hv; peak_x = x; peak_y = y; }
            if (hv < min_h) { min_h = hv; }
            if (hv >= sea_h) {
                ++land_cnt;
                if (g_world.flow[idx] >= RIVER_THRESH) ++river_cnt;
            }
            int ed = g_world.erosion_delta[idx];
            if (-ed > max_scour) max_scour = -ed;
            if (ed > max_dep) max_dep = ed;

            /* Central-difference gradient (scaled for crisp relief) */
            int dzx = (g_world.h[row + xp] - g_world.h[row + xm]) >> 5;
            int dzy = (g_world.h[yp * MAP_N + x] - g_world.h[ym * MAP_N + x]) >> 5;

            /* Slope magnitude (0..255) */
            unsigned sl2 = (unsigned)(dzx * dzx + dzy * dzy);
            int sl = (int)ag_isqrt(sl2);
            g_world.slope[idx] = (unsigned char)ag_clamp(sl, 0, 255);

            /* Normal N = (-dzx*4, -dzy*4, 180) */
            int nx = -dzx * 4;
            int ny = -dzy * 4;
            int nz = 180;
            unsigned nlen = ag_isqrt((unsigned)(nx * nx + ny * ny + nz * nz));
            if (nlen < 1u) nlen = 1u;
            int dot = (nx * -165 + ny * -165 + nz * 118) / (int)nlen;
            /* Map dot (~ -262 .. +262) to shade 0..255 */
            int sh = ag_clamp(128 + (dot * 124) / 262, 0, 255);
            g_world.shade[idx] = (unsigned char)sh;
        }
    }

    g_max_h = max_h;
    g_min_h = min_h;
    g_peak_gx = peak_x;
    g_peak_gy = peak_y;
    g_land_pct = (land_cnt * 100) / MAP_CELLS;
    g_river_cells = river_cnt;
    g_max_scour = max_scour;
    g_max_deposit = max_dep;
    g_cur_mass_sum = mass;

    /* Find up to MAX_PEAKS prominent local mountain summits for Contour View */
    PeakInfo cands[32];
    int nc = 0;
    int min_peak_h = sea_h + 9000;

    for (int y = 5; y < MAP_N - 5; ++y) {
        for (int x = 5; x < MAP_N - 5; ++x) {
            int hv = g_world.h[y * MAP_N + x];
            if (hv < min_peak_h) continue;
            int is_max = 1;
            for (int dy = -4; dy <= 4 && is_max; ++dy) {
                int r = (y + dy) * MAP_N;
                for (int dx = -4; dx <= 4; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    int nv = g_world.h[r + x + dx];
                    if (nv > hv || (nv == hv && (dy < 0 || (dy == 0 && dx < 0)))) {
                        is_max = 0;
                        break;
                    }
                }
            }
            if (is_max && nc < 32) {
                cands[nc].gx = x;
                cands[nc].gy = y;
                cands[nc].h = hv;
                cands[nc].meters = ((hv - sea_h) * 3800) / H_ONE;
                ++nc;
            }
        }
    }

    /* Sort candidates descending by height */
    for (int i = 0; i < nc; ++i) {
        for (int j = i + 1; j < nc; ++j) {
            if (cands[j].h > cands[i].h) {
                PeakInfo tmp = cands[i];
                cands[i] = cands[j];
                cands[j] = tmp;
            }
        }
    }

    /* Greedily pick well-spaced peaks (>= 18 cells apart) */
    g_num_peaks = 0;
    for (int i = 0; i < nc && g_num_peaks < MAX_PEAKS; ++i) {
        int ok = 1;
        for (int k = 0; k < g_num_peaks; ++k) {
            int dx = cands[i].gx - g_peaks[k].gx;
            int dy = cands[i].gy - g_peaks[k].gy;
            if (dx * dx + dy * dy < 324) { ok = 0; break; }
        }
        if (ok) {
            g_peaks[g_num_peaks++] = cands[i];
        }
    }
}

/* --- Biome, Contour & Erosion Delta Pixel Shaders --- */

static unsigned shade_biome_pixel(int hv, int sh, int sl, int fl, int ed, int sea_h) {
    int rel = hv - sea_h;
    if (rel < 0) {
        /* Ocean bathymetry: deep navy -> oceanic blue -> turquoise shelf -> surf foam */
        int depth = -rel;
        unsigned col;
        if (depth < 450) {
            col = rgb_lerp(0xa8f4f4u, 0x3ec8d0u, (depth * 256) / 450);
        } else if (depth < 2400) {
            col = rgb_lerp(0x3ec8d0u, 0x1686a8u, ((depth - 450) * 256) / 1950);
        } else if (depth < 7200) {
            col = rgb_lerp(0x1686a8u, 0x0d487eu, ((depth - 2400) * 256) / 4800);
        } else if (depth < 16000) {
            col = rgb_lerp(0x0d487eu, 0x071f44u, ((depth - 7200) * 256) / 8800);
        } else {
            col = 0x061634u;
        }
        /* Subtle underwater relief shading on shallow shelves */
        int r = (int)((col >> 16) & 255u);
        int g = (int)((col >> 8) & 255u);
        int b = (int)(col & 255u);
        int water_lit = 224 + ((sh - 128) >> 2);
        r = (r * water_lit) >> 8;
        g = (g * water_lit) >> 8;
        b = (b * water_lit) >> 8;
        /* Subtle bright river plume entering shallow turquoise water */
        if (depth < 1400 && fl > RIVER_THRESH) {
            int ra = ag_clamp(((fl - RIVER_THRESH) * (1400 - depth)) / 14000, 0, 140);
            return rgb_lerp(ag_rgb(r, g, b), 0x4ae6f8u, ra);
        }
        return ag_rgb(r, g, b);
    }

    /* Land biome gradient from shoreline to glacial summit */
    int land_span = ag_max(H_ONE - sea_h, 14000);
    int alt = (int)(((long long)rel * 1000LL) / (long long)land_span);
    unsigned base;

    if (alt < 55) {
        base = rgb_lerp(0xe4d29au, 0xc4b278u, (alt * 256) / 55);
    } else if (alt < 190) {
        base = rgb_lerp(0x6ea64eu, 0x3b7c3cu, ((alt - 55) * 256) / 135);
    } else if (alt < 440) {
        base = rgb_lerp(0x3b7c3cu, 0x1f4e32u, ((alt - 190) * 256) / 250);
    } else if (alt < 620) {
        base = rgb_lerp(0x285634u, 0x6b6e4au, ((alt - 440) * 256) / 180);
    } else if (alt < 790) {
        base = rgb_lerp(0x7c786cu, 0x5c5c64u, ((alt - 620) * 256) / 170);
    } else if (alt < 900) {
        base = rgb_lerp(0x70747cu, 0xdce8f4u, ((alt - 790) * 256) / 110);
    } else {
        base = rgb_lerp(0xdce8f4u, 0xf8fcffu, ag_min(((alt - 900) * 256) / 160, 256));
    }

    /* Exposed granite rock on steep canyon walls and alpine cliffs */
    if (sl > 46 && alt > 60) {
        int rock_a = ag_clamp((sl - 46) * 4, 0, 220);
        unsigned cliff = (alt > 760) ? 0x555c68u : 0x6c665eu;
        base = rgb_lerp(base, cliff, rock_a);
    }

    /* Warm fertile alluvial silt tint on deposited valley floors & deltas */
    if (ed > 220 && alt < 380) {
        int sed_a = ag_clamp((ed - 220) / 12, 0, 125);
        base = rgb_lerp(base, 0xb6a472u, sed_a);
    }

    /* Directional sunlight + cool atmospheric shadow hillshading */
    int br = (int)((base >> 16) & 255u);
    int bg = (int)((base >> 8) & 255u);
    int bb = (int)(base & 255u);

    /* sh in 0..255 -> brightness 108..330 in Q8, cooler shadows, warmer sun */
    int lit_r = 104 + ((sh * 224) >> 8);
    int lit_g = 108 + ((sh * 218) >> 8);
    int lit_b = 122 + ((sh * 198) >> 8);
    int r = (br * lit_r) >> 8;
    int g = (bg * lit_g) >> 8;
    int b = (bb * lit_b) >> 8;
    unsigned shaded = ag_rgb(r, g, b);

    /* Glowing blue carved river streams (crisp focused channels, never flooding plains) */
    if (fl > RIVER_THRESH) {
        int excess = fl - RIVER_THRESH;
        int ra = ag_clamp((excess * 256) / 1900, 0, 248);
        unsigned river_col = (excess > 2400)
            ? rgb_lerp(0x22b8f8u, 0xa8f6ffu, ag_min((excess - 2400) / 20, 256))
            : rgb_lerp(0x1478ccu, 0x38d4ffu, ag_min((excess * 256) / 2400, 256));
        /* Brighten rivers carved deep into alpine valleys */
        if (ed < -120 && ra < 236) ra = ag_min(ra + 28, 248);
        shaded = rgb_lerp(shaded, river_col, ra);
    }

    return shaded;
}

/* --- 2D Smooth Bilinear View Renderers (Views 1, 3, 4) --- */

static void render_map2d_biome(int vx, int vy) {
    int sea_h = sea_height_q16();
    for (int py = 0; py < MAP2D_SZ; ++py) {
        int y0 = (int)g_u0[py] * MAP_N;
        int y1 = (int)g_u1[py] * MAP_N;
        int wy0 = (int)g_uw0[py];
        int wy1 = (int)g_uw1[py];
        unsigned *dst = ag_fb + (vy + py) * AG_W + vx;

        for (int px = 0; px < MAP2D_SZ; ++px) {
            int x0 = (int)g_u0[px];
            int x1 = (int)g_u1[px];
            int wx0 = (int)g_uw0[px];
            int wx1 = (int)g_uw1[px];

            int i00 = y0 + x0, i10 = y0 + x1;
            int i01 = y1 + x0, i11 = y1 + x1;

            int hv = (int)((((long long)g_world.h[i00] * wx0 + (long long)g_world.h[i10] * wx1) * wy0 +
                            ((long long)g_world.h[i01] * wx0 + (long long)g_world.h[i11] * wx1) * wy1) >> 16);
            int sh = ((g_world.shade[i00] * wx0 + g_world.shade[i10] * wx1) * wy0 +
                      (g_world.shade[i01] * wx0 + g_world.shade[i11] * wx1) * wy1) >> 16;
            int sl = ((g_world.slope[i00] * wx0 + g_world.slope[i10] * wx1) * wy0 +
                      (g_world.slope[i01] * wx0 + g_world.slope[i11] * wx1) * wy1) >> 16;
            int fl = ((g_world.flow[i00] * wx0 + g_world.flow[i10] * wx1) * wy0 +
                      (g_world.flow[i01] * wx0 + g_world.flow[i11] * wx1) * wy1) >> 16;
            int ed = (int)((((long long)g_world.erosion_delta[i00] * wx0 + (long long)g_world.erosion_delta[i10] * wx1) * wy0 +
                            ((long long)g_world.erosion_delta[i01] * wx0 + (long long)g_world.erosion_delta[i11] * wx1) * wy1) >> 16);

            dst[px] = shade_biome_pixel(hv, sh, sl, fl, ed, sea_h);
        }
    }
}

static void render_map2d_contour(int vx, int vy) {
    int sea_h = sea_height_q16();
    const int step_h = 2600; /* ~150m minor isoline interval */
    static short prev_band[MAP2D_SZ];
    static unsigned char prev_land[MAP2D_SZ];

    for (int py = 0; py < MAP2D_SZ; ++py) {
        int y0 = (int)g_u0[py] * MAP_N;
        int y1 = (int)g_u1[py] * MAP_N;
        int wy0 = (int)g_uw0[py];
        int wy1 = (int)g_uw1[py];
        unsigned *dst = ag_fb + (vy + py) * AG_W + vx;

        int left_band = 0;
        int left_land = 0;

        for (int px = 0; px < MAP2D_SZ; ++px) {
            int x0 = (int)g_u0[px];
            int x1 = (int)g_u1[px];
            int wx0 = (int)g_uw0[px];
            int wx1 = (int)g_uw1[px];

            int i00 = y0 + x0, i10 = y0 + x1;
            int i01 = y1 + x0, i11 = y1 + x1;

            int hv = (int)((((long long)g_world.h[i00] * wx0 + (long long)g_world.h[i10] * wx1) * wy0 +
                            ((long long)g_world.h[i01] * wx0 + (long long)g_world.h[i11] * wx1) * wy1) >> 16);
            int sh = ((g_world.shade[i00] * wx0 + g_world.shade[i10] * wx1) * wy0 +
                      (g_world.shade[i01] * wx0 + g_world.shade[i11] * wx1) * wy1) >> 16;
            int fl = ((g_world.flow[i00] * wx0 + g_world.flow[i10] * wx1) * wy0 +
                      (g_world.flow[i01] * wx0 + g_world.flow[i11] * wx1) * wy1) >> 16;

            int rel = hv - sea_h;
            int is_land = (rel >= 0) ? 1 : 0;
            int band = (rel >= 0) ? (rel / step_h) : -(((-rel) / step_h) + 1);

            /* Hypsometric cartographic base tint */
            unsigned col;
            if (!is_land) {
                int d = -rel;
                if (d < 3000)      col = rgb_lerp(0x529cb2u, 0x2f7496u, (d * 256) / 3000);
                else if (d < 9000) col = rgb_lerp(0x2f7496u, 0x1b4c72u, ((d - 3000) * 256) / 6000);
                else               col = 0x143858u;
            } else {
                int span = ag_max(H_ONE - sea_h, 14000);
                int alt = (int)(((long long)rel * 1000LL) / (long long)span);
                if (alt < 180)      col = rgb_lerp(0xc8dcaeu, 0xd8e0a8u, (alt * 256) / 180);
                else if (alt < 420) col = rgb_lerp(0xd8e0a8u, 0xe4d4a2u, ((alt - 180) * 256) / 240);
                else if (alt < 680) col = rgb_lerp(0xe4d4a2u, 0xd4b68cu, ((alt - 420) * 256) / 260);
                else if (alt < 860) col = rgb_lerp(0xd4b68cu, 0xcac8c8u, ((alt - 680) * 256) / 180);
                else                col = rgb_lerp(0xcac8c8u, 0xf2f6fau, ag_min(((alt - 860) * 256) / 180, 256));

                /* Subtle Swiss-style cartographic hillshade */
                int lit = 212 + ((sh * 72) >> 8);
                int r = (((int)(col >> 16) & 255) * lit) >> 8;
                int g = (((int)(col >> 8) & 255) * lit) >> 8;
                int b = (((int)col & 255) * lit) >> 8;
                col = ag_rgb(r, g, b);
            }

            /* Crisp hydrography rivers along valley floors */
            if (is_land && fl > RIVER_THRESH) {
                int ra = ag_clamp(((fl - RIVER_THRESH) * 256) / 2600, 0, 230);
                col = rgb_lerp(col, 0x1d84dcu, ra);
            }

            /* Detect exact elevation isolines & coastline crossings */
            if (px > 0 && py > 0) {
                int coast_hit = (is_land != left_land) || (is_land != (int)prev_land[px]);
                int band_hit  = (band != left_band) || (band != (int)prev_band[px]);

                if (coast_hit) {
                    col = 0x10446eu;
                } else if (band_hit) {
                    int b_hi = ag_max(band, ag_max(left_band, (int)prev_band[px]));
                    if (!is_land) {
                        /* Subtle bathymetric contour */
                        col = rgb_lerp(col, 0x82c4dcu, 90);
                    } else if ((b_hi & 3) == 0) {
                        /* Bold index contour every 4th band */
                        col = 0x362618u;
                    } else {
                        /* Crisp minor sepia isoline */
                        col = rgb_lerp(col, 0x5c4632u, 165);
                    }
                }
            }

            /* Subtle map graticule ticks every 76px */
            if (((px % 76) == 0 && (py & 3) == 0) || ((py % 76) == 0 && (px & 3) == 0)) {
                col = rgb_lerp(col, 0x263448u, 55);
            }

            dst[px] = col;
            left_band = band;
            left_land = is_land;
            prev_band[px] = (short)band;
            prev_land[px] = (unsigned char)is_land;
        }
    }

    /* Draw prominent summit peak markers (triangle + elevation in meters) */
    for (int i = 0; i < g_num_peaks; ++i) {
        int sx = vx + (g_peaks[i].gx * (MAP2D_SZ - 1)) / (MAP_N - 1);
        int sy = vy + (g_peaks[i].gy * (MAP2D_SZ - 1)) / (MAP_N - 1);

        /* Crisp dark-rimmed crimson/white summit triangle */
        clip_tri(sx, sy - 5, sx - 5, sy + 4, sx + 5, sy + 4, 0x181410u,
                 vx, vy, vx + MAP2D_SZ, vy + MAP2D_SZ);
        clip_tri(sx, sy - 3, sx - 3, sy + 3, sx + 3, sy + 3, 0xef4444u,
                 vx, vy, vx + MAP2D_SZ, vy + MAP2D_SZ);
        ag_px(sx, sy, 0xffffffu);

        char lbl[16];
        lbl[0] = 0;
        str_append_int(lbl, (int)sizeof(lbl), g_peaks[i].meters);
        str_append(lbl, (int)sizeof(lbl), "m");

        int lw = ag_slen(lbl) * 6;
        int lx = sx + 6;
        if (lx + lw + 4 > vx + MAP2D_SZ) lx = sx - lw - 7;
        int ly = ag_clamp(sy - 4, vy + 2, vy + MAP2D_SZ - 11);

        ag_rect_a(lx - 2, ly - 1, lw + 3, 9, 0x10141du, 185);
        ag_text(lx, ly, lbl, 0xf8fafcu);
    }
}

static void render_map2d_delta(int vx, int vy) {
    int sea_h = sea_height_q16();
    static unsigned char prev_land[MAP2D_SZ];

    /* Dynamic sensitivity auto-scales cleanly from early erosion to mature canyons */
    int scale = ag_max((ag_max(g_max_scour, g_max_deposit) * 7) / 10, 900);

    for (int py = 0; py < MAP2D_SZ; ++py) {
        int y0 = (int)g_u0[py] * MAP_N;
        int y1 = (int)g_u1[py] * MAP_N;
        int wy0 = (int)g_uw0[py];
        int wy1 = (int)g_uw1[py];
        unsigned *dst = ag_fb + (vy + py) * AG_W + vx;
        int left_land = 0;

        for (int px = 0; px < MAP2D_SZ; ++px) {
            int x0 = (int)g_u0[px];
            int x1 = (int)g_u1[px];
            int wx0 = (int)g_uw0[px];
            int wx1 = (int)g_uw1[px];

            int i00 = y0 + x0, i10 = y0 + x1;
            int i01 = y1 + x0, i11 = y1 + x1;

            int hv = (int)((((long long)g_world.h[i00] * wx0 + (long long)g_world.h[i10] * wx1) * wy0 +
                            ((long long)g_world.h[i01] * wx0 + (long long)g_world.h[i11] * wx1) * wy1) >> 16);
            int sh = ((g_world.shade[i00] * wx0 + g_world.shade[i10] * wx1) * wy0 +
                      (g_world.shade[i01] * wx0 + g_world.shade[i11] * wx1) * wy1) >> 16;
            int ed = (int)((((long long)g_world.erosion_delta[i00] * wx0 + (long long)g_world.erosion_delta[i10] * wx1) * wy0 +
                            ((long long)g_world.erosion_delta[i01] * wx0 + (long long)g_world.erosion_delta[i11] * wx1) * wy1) >> 16);

            int is_land = (hv >= sea_h) ? 1 : 0;

            /* Dark shaded topographic substrate keeps terrain structure readable */
            unsigned base;
            if (!is_land) {
                int v = 18 + (sh >> 4);
                base = ag_rgb(v, v + 8, v + 22);
            } else {
                int v = 28 + ((sh * 62) >> 8);
                base = ag_rgb(v, v + 4, v + 10);
            }

            /* Diverging scientific heatmap: Crimson-Gold (Eroded) vs Teal-Cyan (Deposited) */
            if (ed < -16) {
                int mag = ag_clamp(((-ed) * 256) / scale, 0, 256);
                unsigned hot;
                if (mag < 96) {
                    hot = rgb_lerp(base, 0xdc2626u, (mag * 256) / 96);
                } else if (mag < 192) {
                    hot = rgb_lerp(0xdc2626u, 0xf97316u, ((mag - 96) * 256) / 96);
                } else {
                    hot = rgb_lerp(0xf97316u, 0xfef08au, ((mag - 192) * 256) / 64);
                }
                base = hot;
            } else if (ed > 16) {
                int mag = ag_clamp((ed * 256) / scale, 0, 256);
                unsigned cool;
                if (mag < 96) {
                    cool = rgb_lerp(base, 0x0891b2u, (mag * 256) / 96);
                } else if (mag < 192) {
                    cool = rgb_lerp(0x0891b2u, 0x38bdf8u, ((mag - 96) * 256) / 96);
                } else {
                    cool = rgb_lerp(0x38bdf8u, 0xa7f3d0u, ((mag - 192) * 256) / 64);
                }
                base = cool;
            }

            /* Crisp coastline contour so deltas along the shore stand out */
            if (px > 0 && py > 0 &&
                (is_land != left_land || is_land != (int)prev_land[px])) {
                base = rgb_lerp(base, 0xe2e8f0u, 150);
            }

            dst[px] = base;
            left_land = is_land;
            prev_land[px] = (unsigned char)is_land;
        }
    }
}

/* --- Cartographic Side Strip (Compass, Legend & Live Geological Cross-Section) --- */

static void render_cartographic_strip(int sx, int sy, int sw, int sh) {
    int sea_h = sea_height_q16();

    /* Card 1: Compass Rose & Active Map Info (h=70) */
    ag_panel(sx, sy, sw, 70, AG_WELL, AG_BORDER);
    int rcx = sx + 22;
    int rcy = sy + 34;
    ag_circle(rcx, rcy, 15, AG_BORDER2);
    ag_line(rcx, rcy - 14, rcx, rcy + 14, AG_BORDER2);
    ag_line(rcx - 14, rcy, rcx + 14, rcy, AG_BORDER2);
    /* North crimson pointer + South muted pointer */
    clip_tri(rcx, rcy - 13, rcx - 3, rcy, rcx + 3, rcy, 0xef4444u, sx, sy, sx + sw, sy + 70);
    clip_tri(rcx, rcy + 13, rcx - 3, rcy, rcx + 3, rcy, AG_MUTED, sx, sy, sx + sw, sy + 70);
    ag_text(rcx - 2, rcy - 22, "N", AG_TEXT);
    /* NW sun arrow */
    ag_fill_circle(rcx - 11, rcy - 11, 2, 0xfbbf24u);

    ag_text(sx + 44, sy + 8, g_view_short[g_view], AG_ACCENT);
    ag_text(sx + 44, sy + 20, "SUN: NW 35", AG_MUTED);
    char pk[20];
    pk[0] = 0;
    str_append(pk, (int)sizeof(pk), "MAX ");
    str_append_int(pk, (int)sizeof(pk), ((ag_max(g_max_h - sea_h, 0)) * 3800) / H_ONE);
    str_append(pk, (int)sizeof(pk), "m");
    ag_text(sx + 44, sy + 32, pk, AG_TEXT);

    /* Scale bar */
    ag_rect(sx + 44, sy + 52, 64, 2, AG_TEXT);
    ag_rect(sx + 44, sy + 49, 1, 6, AG_TEXT);
    ag_rect(sx + 76, sy + 50, 1, 5, AG_MUTED);
    ag_rect(sx + 107, sy + 49, 1, 6, AG_TEXT);
    ag_text(sx + 44, sy + 57, "0   2   4km", AG_MUTED);

    /* Card 2: View-Specific Elevation / Delta Legend (h=126) */
    int ly = sy + 74;
    int lh = 126;
    ag_panel(sx, ly, sw, lh, AG_WELL, AG_BORDER);

    if (g_view == VIEW_BIOME) {
        ag_text(sx + 6, ly + 6, "BIOME KEY", AG_MUTED);
        int bx = sx + 8;
        int by = ly + 17;
        int bh = 90;
        for (int j = 0; j < bh; ++j) {
            int hv = H_ONE - (j * H_ONE) / (bh - 1);
            unsigned c = shade_biome_pixel(hv, 165, 20, 0, 0, sea_h);
            ag_rect(bx, by + j, 14, 1, c);
        }
        ag_frame(bx, by, 14, bh, AG_BORDER2);
        /* Sea level marker tick */
        int sea_j = bh - 1 - (sea_h * (bh - 1)) / H_ONE;
        ag_rect(bx - 2, by + sea_j, 18, 1, 0x7ce8ffu);

        ag_text(bx + 20, by + 1,  "ALPINE SNOW", 0xe8f2fcu);
        ag_text(bx + 20, by + 16, "GRANITE ROCK", 0x9ca3afu);
        ag_text(bx + 20, by + 31, "PINE FOREST", 0x4ade80u);
        ag_text(bx + 20, by + 46, "BEACH SAND", 0xe4d29au);
        ag_text(bx + 20, by + 61, "CORAL SHELF", 0x38d2e0u);
        ag_text(bx + 20, by + 76, "DEEP OCEAN", 0x3b82f6u);
        /* River swatch */
        ag_rect(bx, by + 95, 14, 6, 0x38d2ffu);
        ag_frame(bx, by + 95, 14, 6, AG_BORDER2);
        ag_text(bx + 20, by + 95, "CARVED RIVER", 0x7dd3fcu);
    } else if (g_view == VIEW_CONTOUR) {
        ag_text(sx + 6, ly + 6, "TOPO LEGEND", AG_MUTED);
        int bx = sx + 8;
        int by = ly + 17;
        int bh = 62;
        for (int j = 0; j < bh; ++j) {
            int hv = H_ONE - (j * H_ONE) / (bh - 1);
            int rel = hv - sea_h;
            unsigned c;
            if (rel < 0) c = rgb_lerp(0x529cb2u, 0x143858u, ag_min(((-rel) * 256) / 14000, 256));
            else {
                int alt = (int)(((long long)rel * 1000LL) / (long long)ag_max(H_ONE - sea_h, 14000));
                if (alt < 250) c = 0xcfdcaau;
                else if (alt < 550) c = 0xe2d09eu;
                else if (alt < 820) c = 0xd0b48eu;
                else c = 0xeaf0f6u;
            }
            if ((j % 8) == 0) c = (j % 32 == 0) ? 0x362618u : rgb_lerp(c, 0x5c4632u, 160);
            ag_rect(bx, by + j, 14, 1, c);
        }
        ag_frame(bx, by, 14, bh, AG_BORDER2);
        ag_text(bx + 20, by + 2,  "INDEX 600m", AG_TEXT);
        ag_text(bx + 20, by + 16, "MINOR 150m", AG_MUTED);
        ag_text(bx + 20, by + 31, "COASTLINE", 0x60a5fau);
        ag_text(bx + 20, by + 46, "STREAMS", 0x38bdf8u);

        /* Summit count */
        clip_tri(bx + 6, by + 70, bx + 2, by + 77, bx + 10, by + 77, 0xef4444u, sx, ly, sx + sw, ly + lh);
        char pc[24];
        pc[0] = 0;
        str_append_int(pc, (int)sizeof(pc), g_num_peaks);
        str_append(pc, (int)sizeof(pc), " PEAKS FOUND");
        ag_text(bx + 18, by + 71, pc, AG_TEXT);
        ag_text(bx, by + 84, "V-CHEVRONS SHOW", AG_MUTED);
        ag_text(bx, by + 95, "CARVED VALLEYS", AG_MUTED);
    } else {
        ag_text(sx + 6, ly + 6, "EROSION DELTA", AG_MUTED);
        int bx = sx + 8;
        int by = ly + 18;
        int bh = 74;
        for (int j = 0; j < bh; ++j) {
            unsigned c;
            if (j < bh / 2) {
                int t = ((bh / 2 - j) * 256) / (bh / 2);
                c = (t < 128) ? rgb_lerp(0x283242u, 0x38bdf8u, t * 2)
                              : rgb_lerp(0x38bdf8u, 0xa7f3d0u, (t - 128) * 2);
            } else {
                int t = ((j - bh / 2) * 256) / (bh - bh / 2);
                c = (t < 128) ? rgb_lerp(0x283242u, 0xef4444u, t * 2)
                              : rgb_lerp(0xef4444u, 0xfef08au, (t - 128) * 2);
            }
            ag_rect(bx, by + j, 14, 1, c);
        }
        ag_frame(bx, by, 14, bh, AG_BORDER2);
        ag_rect(bx - 2, by + bh / 2, 18, 1, AG_TEXT);

        ag_text(bx + 20, by + 2,  "+ALLUVIAL FAN", 0x99f6e4u);
        ag_text(bx + 20, by + 16, "+SEDIMENT", 0x38bdf8u);
        ag_text(bx + 20, by + 34, " 0 NEUTRAL", AG_MUTED);
        ag_text(bx + 20, by + 50, "-ROCK SCOUR", 0xf87171u);
        ag_text(bx + 20, by + 64, "-DEEP CANYON", 0xfef08au);

        char sc[24], dp[24];
        sc[0] = 0; dp[0] = 0;
        str_append(sc, (int)sizeof(sc), "CUT -");
        str_append_int(sc, (int)sizeof(sc), (g_max_scour * 3800) / H_ONE);
        str_append(sc, (int)sizeof(sc), "m");
        str_append(dp, (int)sizeof(dp), "DEP +");
        str_append_int(dp, (int)sizeof(dp), (g_max_deposit * 3800) / H_ONE);
        str_append(dp, (int)sizeof(dp), "m");
        ag_text(bx, by + 82, sc, 0xfb923cu);
        ag_text(bx, by + 94, dp, 0x38bdf8u);
    }

    /* Card 3: Live Geological Cross-Section Profile through Peak Row */
    int py0 = ly + lh + 4;
    int ph = sy + sh - py0; /* ~100 px */
    ag_panel(sx, py0, sw, ph, AG_WELL, AG_BORDER);
    ag_text(sx + 6, py0 + 5, "CROSS-SECTION", AG_MUTED);
    char slbl[16];
    slbl[0] = 0;
    str_append(slbl, (int)sizeof(slbl), "Y=");
    str_append_int(slbl, (int)sizeof(slbl), g_peak_gy);
    ag_text(sx + sw - ag_slen(slbl) * 6 - 5, py0 + 5, slbl, AG_ACCENT);

    int gx0 = sx + 5;
    int gy0 = py0 + 18;
    int gw = sw - 10;  /* 114 px */
    int gh = ph - 32;  /* ~68 px */
    ag_rect(gx0, gy0, gw, gh, 0x080d16u);
    ag_frame(gx0, gy0, gw, gh, AG_BORDER);

    int max_plot_h = ag_max(g_max_h, H_ONE);
    int sea_py = gy0 + gh - 2 - (sea_h * (gh - 4)) / max_plot_h;
    if (sea_py < gy0 + 1) sea_py = gy0 + 1;
    if (sea_py > gy0 + gh - 2) sea_py = gy0 + gh - 2;

    /* Translucent ocean fill */
    ag_rect(gx0 + 1, sea_py, gw - 2, (gy0 + gh - 1) - sea_py, 0x0c284au);

    int row_off = g_peak_gy * MAP_N;
    int prev_orig_y = -1;
    for (int i = 1; i < gw - 1; ++i) {
        int gx = (i * (MAP_N - 1)) / (gw - 2);
        int idx = row_off + gx;
        int hv = g_world.h[idx];
        int ho = g_world.h_orig[idx];
        int ed = g_world.erosion_delta[idx];

        int cy = gy0 + gh - 2 - (hv * (gh - 4)) / max_plot_h;
        int oy = gy0 + gh - 2 - (ho * (gh - 4)) / max_plot_h;
        cy = ag_clamp(cy, gy0 + 1, gy0 + gh - 2);
        oy = ag_clamp(oy, gy0 + 1, gy0 + gh - 2);

        unsigned surf = shade_biome_pixel(hv, 175, g_world.slope[idx], g_world.flow[idx], ed, sea_h);
        /* Bedrock column fill */
        for (int y = cy; y < gy0 + gh - 1; ++y) {
            unsigned col;
            if (y == cy) col = surf;
            else if (y < cy + 4) col = rgb_lerp(surf, 0x3b352eu, 120);
            else col = 0x242934u;
            ag_px(gx0 + i, y, col);
        }

        /* Highlight carved (red) vs deposited (cyan) gap against original profile */
        if (cy > oy) {
            for (int y = oy; y < cy; ++y) ag_px(gx0 + i, y, 0x991b1bu);
        } else if (cy < oy) {
            for (int y = cy; y < oy; ++y) ag_px(gx0 + i, y, 0x0ea5e9u);
        }

        /* Original pre-erosion mountain ridge outline */
        if (prev_orig_y >= 0) {
            clip_line(gx0 + i - 1, prev_orig_y, gx0 + i, oy, 0x64748bu,
                      gx0 + 1, gy0 + 1, gx0 + gw - 1, gy0 + gh - 1);
        }
        prev_orig_y = oy;
    }

    /* Crisp sea-level horizon line */
    ag_rect(gx0 + 1, sea_py, gw - 2, 1, 0x38bdf8u);

    ag_text(sx + 5, py0 + ph - 11, "RED:CUT  CYN:DEP", AG_MUTED);

    /* Subtle slice markers on left/right edge of the 2D map */
    int mark_y = MAP2D_Y + (g_peak_gy * (MAP2D_SZ - 1)) / (MAP_N - 1);
    ag_rect(MAP2D_X - 2, mark_y - 1, 4, 3, AG_ACCENT);
    ag_rect(MAP2D_X + MAP2D_SZ - 2, mark_y - 1, 4, 3, AG_ACCENT);
}

/* --- View 2: Painter-Sorted 3D Sunlit Isometric Relief Diorama --- */

static inline void iso_rot_grid(int ix, int iy, int rot, int *ogx, int *ogy) {
    switch (rot & 3) {
    case 0: *ogx = ix;               *ogy = iy;               break;
    case 1: *ogx = MAP_N - 1 - iy;   *ogy = ix;               break;
    case 2: *ogx = MAP_N - 1 - ix;   *ogy = MAP_N - 1 - iy;   break;
    default:*ogx = iy;               *ogy = MAP_N - 1 - ix;   break;
    }
}

typedef struct {
    int cx;
    int top_y;
    int sx_q8;
    int sy_q8;
    int elev_px;
    int skirt_px;
} IsoProj;

static void compute_iso_proj(int vx, int vy, int vw, int vh, IsoProj *p) {
    int q = MAP_N - 1; /* 127 */
    int sx_q8 = ((vw - 18) << 8) / (2 * q);
    if (sx_q8 < 180) sx_q8 = 180;
    int sy_q8 = sx_q8 >> 1;
    int diam_h = (2 * q * sy_q8) >> 8;
    int elev_px = ag_clamp((vh * 28) / 100, 48, 86);
    int skirt_px = ag_clamp(vh / 18, 12, 18);

    p->cx = vx + vw / 2;
    p->sx_q8 = sx_q8;
    p->sy_q8 = sy_q8;
    p->elev_px = elev_px;
    p->skirt_px = skirt_px;

    int margin_bot = (vh - diam_h - elev_px - skirt_px) / 2;
    if (margin_bot < 8) margin_bot = 8;
    p->top_y = vy + vh - margin_bot - skirt_px - diam_h;
}

static inline void iso_project_pt(const IsoProj *p, int ix, int iy, int z_q16,
                                  int *ox, int *oy) {
    int u = ix - iy;
    int v = ix + iy;
    *ox = p->cx + ((u * p->sx_q8) >> 8);
    *oy = p->top_y + ((v * p->sy_q8) >> 8) - (int)(((long long)z_q16 * p->elev_px) >> H_SHIFT);
}

static void render_iso3d_view(int vx, int vy, int vw, int vh, int rot) {
    IsoProj pr;
    compute_iso_proj(vx, vy, vw, vh, &pr);
    int sea_h = sea_height_q16();

    /* Atmospheric alpine twilight sky gradient */
    ag_grad_v(vx, vy, vw, vh, 0x0b1324u, 0x182a46u);

    /* Subtle horizon haze glow behind island */
    int hz_y = pr.top_y + ((MAP_N * pr.sy_q8) >> 8) - 24;
    if (hz_y > vy && hz_y < vy + vh) {
        ag_rect_a(vx, hz_y, vw, ag_min(36, vy + vh - hz_y), 0x26446au, 42);
    }

    int cx0 = vx, cy0 = vy, cx1 = vx + vw, cy1 = vy + vh;

    /* Two-row vertex cache so adjacent quads share bit-exact integer coords */
    short rx[2][MAP_N];
    short ry[2][MAP_N];
    int   rh[2][MAP_N];

    for (int iy = 0; iy < MAP_N; ++iy) {
        int cur = iy & 1;
        int prv = cur ^ 1;

        for (int ix = 0; ix < MAP_N; ++ix) {
            int gx, gy;
            iso_rot_grid(ix, iy, rot, &gx, &gy);
            int hv = g_world.h[gy * MAP_N + gx];
            int surf_h = (hv > sea_h) ? hv : sea_h;
            int sx, sy;
            iso_project_pt(&pr, ix, iy, surf_h, &sx, &sy);
            rx[cur][ix] = (short)sx;
            ry[cur][ix] = (short)sy;
            rh[cur][ix] = hv;
        }

        if (iy == 0) continue;

        /* Render strip of quads in exact back-to-front painter's order */
        for (int ix = 0; ix < MAP_N - 1; ++ix) {
            int x00 = rx[prv][ix],     y00 = ry[prv][ix];
            int x10 = rx[prv][ix + 1], y10 = ry[prv][ix + 1];
            int x01 = rx[cur][ix],     y01 = ry[cur][ix];
            int x11 = rx[cur][ix + 1], y11 = ry[cur][ix + 1];

            int h00 = rh[prv][ix];
            int h10 = rh[prv][ix + 1];
            int h01 = rh[cur][ix];
            int h11 = rh[cur][ix + 1];

            int gx, gy;
            iso_rot_grid(ix, iy - 1, rot, &gx, &gy);
            int idx = gy * MAP_N + gx;
            int fl = g_world.flow[idx];
            int ed = g_world.erosion_delta[idx];
            int sl = g_world.slope[idx];
            int base_sh = g_world.shade[idx];

            /* Triangle 1: (00, 10, 11) and Triangle 2: (00, 11, 01) */
            int h_t1 = (h00 + h10 + h11) / 3;
            int h_t2 = (h00 + h11 + h01) / 3;

            unsigned col1, col2;
            if (h00 < sea_h && h10 < sea_h && h01 < sea_h && h11 < sea_h) {
                /* Shimmering flat ocean plane colored by true seabed depth */
                int wave = (((gx * 7 + gy * 13) & 15) - 8) * 2;
                col1 = shade_biome_pixel(h_t1, ag_clamp(146 + wave, 110, 190), 0, fl, 0, sea_h);
                col2 = shade_biome_pixel(h_t2, ag_clamp(138 - wave, 110, 190), 0, fl, 0, sea_h);
            } else {
                /* True 3D sculptural facet shading blended with smooth hillshade */
                int s1_dx = (h10 - h00) >> 5;
                int s1_dy = (h11 - h10) >> 5;
                int fsh1 = ag_clamp(134 + ((-s1_dx * 3 - s1_dy * 2) >> 1), 32, 248);
                int sh1 = (base_sh * 3 + fsh1 * 5) >> 3;

                int s2_dx = (h11 - h01) >> 5;
                int s2_dy = (h01 - h00) >> 5;
                int fsh2 = ag_clamp(124 + ((-s2_dx * 3 - s2_dy * 2) >> 1), 28, 244);
                int sh2 = (base_sh * 3 + fsh2 * 5) >> 3;

                col1 = shade_biome_pixel(h_t1, sh1, sl, fl, ed, sea_h);
                col2 = shade_biome_pixel(h_t2, sh2, sl, fl, ed, sea_h);
            }

            clip_tri(x00, y00, x10, y10, x11, y11, col1, cx0, cy0, cx1, cy1);
            clip_tri(x00, y00, x11, y11, x01, y01, col2, cx0, cy0, cx1, cy1);

            /* Front-right geological diorama cutaway skirt (ix == MAP_N - 2) */
            if (ix == MAP_N - 2) {
                int bx0, by0, bx1, by1;
                iso_project_pt(&pr, ix + 1, iy - 1, 0, &bx0, &by0);
                iso_project_pt(&pr, ix + 1, iy,     0, &bx1, &by1);
                int py_bot0 = by0 + pr.skirt_px;
                int py_bot1 = by1 + pr.skirt_px;

                int bed_x0, bed_y0, bed_x1, bed_y1;
                iso_project_pt(&pr, ix + 1, iy - 1, ag_min(h10, sea_h), &bed_x0, &bed_y0);
                iso_project_pt(&pr, ix + 1, iy,     ag_min(h11, sea_h), &bed_x1, &bed_y1);

                /* Ocean water cutaway slice */
                if (h10 < sea_h || h11 < sea_h) {
                    clip_tri(x10, y10, x11, y11, bed_x1, bed_y1, 0x0b345eu, cx0, cy0, cx1, cy1);
                    clip_tri(x10, y10, bed_x1, bed_y1, bed_x0, bed_y0, 0x092c50u, cx0, cy0, cx1, cy1);
                }
                /* Bedrock strata cutaway slice */
                int sy_top0 = (h10 < sea_h) ? bed_y0 : y10;
                int sy_top1 = (h11 < sea_h) ? bed_y1 : y11;
                clip_tri(x10, sy_top0, x11, sy_top1, bx1, py_bot1, 0x262220u, cx0, cy0, cx1, cy1);
                clip_tri(x10, sy_top0, bx1, py_bot1, bx0, py_bot0, 0x201c1au, cx0, cy0, cx1, cy1);
            }

            /* Front-left geological diorama cutaway skirt (iy == MAP_N - 1) */
            if (iy == MAP_N - 1) {
                int bx0, by0, bx1, by1;
                iso_project_pt(&pr, ix,     iy, 0, &bx0, &by0);
                iso_project_pt(&pr, ix + 1, iy, 0, &bx1, &by1);
                int py_bot0 = by0 + pr.skirt_px;
                int py_bot1 = by1 + pr.skirt_px;

                int bed_x0, bed_y0, bed_x1, bed_y1;
                iso_project_pt(&pr, ix,     iy, ag_min(h01, sea_h), &bed_x0, &bed_y0);
                iso_project_pt(&pr, ix + 1, iy, ag_min(h11, sea_h), &bed_x1, &bed_y1);

                if (h01 < sea_h || h11 < sea_h) {
                    clip_tri(x01, y01, x11, y11, bed_x1, bed_y1, 0x12487cu, cx0, cy0, cx1, cy1);
                    clip_tri(x01, y01, bed_x1, bed_y1, bed_x0, bed_y0, 0x0e3d6bu, cx0, cy0, cx1, cy1);
                }
                int sy_top0 = (h01 < sea_h) ? bed_y0 : y01;
                int sy_top1 = (h11 < sea_h) ? bed_y1 : y11;
                clip_tri(x01, sy_top0, x11, sy_top1, bx1, py_bot1, 0x3b342eu, cx0, cy0, cx1, cy1);
                clip_tri(x01, sy_top0, bx1, py_bot1, bx0, py_bot0, 0x322c27u, cx0, cy0, cx1, cy1);
            }
        }
    }

    /* Clean subtle HUD overlay in top-left of 3D diorama */
    char badge[32];
    badge[0] = 0;
    str_append(badge, (int)sizeof(badge), "3D RELIEF  ROT ");
    str_append_int(badge, (int)sizeof(badge), (rot & 3) * 90);
    ag_rect_a(vx + 6, vy + 6, ag_slen(badge) * 6 + 10, 14, 0x0b0f17u, 180);
    ag_frame(vx + 6, vy + 6, ag_slen(badge) * 6 + 10, 14, AG_BORDER);
    ag_text(vx + 11, vy + 10, badge, AG_ACCENT);

    /* Peak altitude readout top-right */
    char pk[24];
    pk[0] = 0;
    str_append(pk, (int)sizeof(pk), "PEAK ");
    str_append_int(pk, (int)sizeof(pk), (ag_max(g_max_h - sea_h, 0) * 3800) / H_ONE);
    str_append(pk, (int)sizeof(pk), "m");
    int pw = ag_slen(pk) * 6 + 10;
    if (vw >= 220) {
        ag_rect_a(vx + vw - pw - 6, vy + 6, pw, 14, 0x0b0f17u, 180);
        ag_frame(vx + vw - pw - 6, vy + 6, pw, 14, AG_BORDER);
        ag_text(vx + vw - pw - 1, vy + 10, pk, AG_TEXT);
    }
}

/* Exact back-to-front click picking on the 3D Isometric Relief diorama */
static int pick_iso3d_cell(int mx, int my, int vx, int vy, int vw, int vh, int rot,
                           int *out_gx, int *out_gy) {
    IsoProj pr;
    compute_iso_proj(vx, vy, vw, vh, &pr);
    int sea_h = sea_height_q16();

    int found = 0;
    int best_gx = MAP_N / 2;
    int best_gy = MAP_N / 2;

    for (int iy = 0; iy < MAP_N; ++iy) {
        for (int ix = 0; ix < MAP_N; ++ix) {
            int gx, gy;
            iso_rot_grid(ix, iy, rot, &gx, &gy);
            int hv = g_world.h[gy * MAP_N + gx];
            int surf_h = (hv > sea_h) ? hv : sea_h;
            int sx, sy;
            iso_project_pt(&pr, ix, iy, surf_h, &sx, &sy);
            if (ag_abs(mx - sx) <= 4 && ag_abs(my - sy) <= 4) {
                /* Overwriting in painter's order naturally selects the front-most hit! */
                best_gx = gx;
                best_gy = gy;
                found = 1;
            }
        }
    }
    if (found) {
        *out_gx = best_gx;
        *out_gy = best_gy;
    }
    return found;
}

/* --- BMP Export Helper (handles VibeFS -VIBE_EEXIST cleanly) --- */

static long export_bmp_region(const char *explicit_path, int sx, int sy, int sw, int sh,
                              char *saved_path, int saved_cap) {
    if (explicit_path) {
        long rc = ag_save_bmp_region(explicit_path, sx, sy, sw, sh);
        if (rc >= 0 && saved_path) ag_scpy(saved_path, explicit_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/terrain.bmp";
    long rc = ag_save_bmp_region(base, sx, sy, sw, sh);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/terrain-");
            str_append_int(alt, (int)sizeof(alt), n);
            str_append(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, sx, sy, sw, sh);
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
    long rc = export_bmp_region((const char *)0, STAGE_X, STAGE_Y, STAGE_W, STAGE_H,
                                saved, (int)sizeof(saved));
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

/* --- Interactive Click Dispatch on Terrain Viewport --- */

static void handle_terrain_click(int mx, int my) {
    int gx = -1, gy = -1;
    if (g_view == VIEW_ISO) {
        if (!pick_iso3d_cell(mx, my, STAGE_X, STAGE_Y, STAGE_W, STAGE_H, g_iso_rot, &gx, &gy))
            return;
    } else {
        if (!ag_hit(mx, my, MAP2D_X, MAP2D_Y, MAP2D_SZ, MAP2D_SZ))
            return;
        gx = ((mx - MAP2D_X) * (MAP_N - 1)) / (MAP2D_SZ - 1);
        gy = ((my - MAP2D_Y) * (MAP_N - 1)) / (MAP2D_SZ - 1);
    }

    gx = ag_clamp(gx, 2, MAP_N - 3);
    gy = ag_clamp(gy, 2, MAP_N - 3);

    char msg[48];
    msg[0] = 0;
    if (g_click_tool == TOOL_PEAK) {
        raise_mountain_peak(gx, gy);
        str_append(msg, (int)sizeof(msg), "+PEAK @ (");
        str_append_int(msg, (int)sizeof(msg), gx);
        str_append(msg, (int)sizeof(msg), ",");
        str_append_int(msg, (int)sizeof(msg), gy);
        str_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, 1800u);
    } else {
        simulate_flood_at(gx, gy, FLOOD_DROPLETS);
        str_append(msg, (int)sizeof(msg), "FLOOD +1.5K @ (");
        str_append_int(msg, (int)sizeof(msg), gx);
        str_append(msg, (int)sizeof(msg), ",");
        str_append_int(msg, (int)sizeof(msg), gy);
        str_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, 2000u);
    }
}

/* --- Studio Chrome & Immediate-Mode Control Panel --- */

static void render_and_handle_ui(int clicked, int mx, int my) {
    int do_export = 0;

    ag_clear(AG_BG);

    /* Terrain viewport click */
    if (clicked && ag_hit(mx, my, STAGE_X, STAGE_Y, STAGE_W, STAGE_H)) {
        handle_terrain_click(mx, my);
    }

    /* Right Control Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 173 */

    /* Section 1: 4 View Modes (1..4) */
    ag_text(ix, 32, "VIEW MODE (1-4)", AG_MUTED);
    int vw_lbl = ag_slen(g_view_short[g_view]) * 6;
    ag_text(ix + iw - vw_lbl, 32, g_view_short[g_view], AG_ACCENT);

    for (int i = 0; i < NUM_VIEWS; ++i) {
        int bx = ix + (i & 1) * 89;
        int by = 42 + (i >> 1) * 20;
        if (ag_button(bx, by, 84, 17, g_view_btn[i],
                      g_view == i, AG_ACCENT, clicked, mx, my)) {
            g_view = i;
        }
    }

    ag_rect(ix, 83, iw, 1, AG_BORDER);

    /* Section 2: Hydraulic Engine Controls */
    ag_text(ix, 88, "HYDRAULIC SIM", AG_MUTED);
    char dcnt[16];
    dcnt[0] = 0;
    str_append_k(dcnt, (int)sizeof(dcnt), g_total_droplets);
    ag_text(ix + iw - ag_slen(dcnt) * 6, 88, dcnt, AG_ACCENT);

    if (ag_button(ix, 98, 84, 18, g_eroding ? "ERODE: ON" : "ERODE: OFF",
                  1, g_eroding ? AG_OK : AG_WARN, clicked, mx, my)) {
        g_eroding = !g_eroding;
    }
    if (ag_button(ix + 89, 98, 84, 18, "+5K RAIN (B)",
                  0, AG_ACCENT, clicked, mx, my)) {
        simulate_droplets(BURST_DROPLETS);
        set_toast("+5,000 RAINDROPS CARVED", 2000u);
    }

    if (ag_button(ix, 119, 84, 18, "NEW SEED (R)",
                  0, AG_ACCENT2, clicked, mx, my)) {
        generate_island(g_seed + 1u);
        char sm[32];
        sm[0] = 0;
        str_append(sm, (int)sizeof(sm), "NEW ISLAND SEED #");
        str_append_int(sm, (int)sizeof(sm), (long)g_seed);
        set_toast(sm, 2000u);
    }
    if (ag_button(ix + 89, 119, 84, 18, "ROT ISO (V)",
                  g_view == VIEW_ISO, AG_ACCENT, clicked, mx, my)) {
        g_view = VIEW_ISO;
        g_iso_rot = (g_iso_rot + 1) & 3;
    }

    ag_rect(ix, 141, iw, 1, AG_BORDER);

    /* Section 3: World Sliders */
    ag_text(ix, 146, "WORLD PARAMS", AG_MUTED);
    ag_text(ix + iw - 42, 146, "Q16 INT", AG_MUTED);

    if (ag_slider(ix, 156, iw, 17, "SEA LVL", &g_sea_level, 10, 70, clicked, mx, my)) {
        update_terrain_derived();
    }
    ag_slider(ix, 176, iw, 17, "EROSION", &g_erosion_strength, 10, 100, clicked, mx, my);

    ag_rect(ix, 197, iw, 1, AG_BORDER);

    /* Section 4: Terrain Click Brush */
    ag_text(ix, 202, "CLICK BRUSH (T)", AG_MUTED);
    ag_text(ix + iw - 30, 202, (g_click_tool == TOOL_PEAK) ? "PEAK" : "FLOOD",
            (g_click_tool == TOOL_PEAK) ? AG_WARN : AG_ACCENT);

    if (ag_button(ix, 212, 84, 18, "RAISE PEAK",
                  g_click_tool == TOOL_PEAK, AG_WARN, clicked, mx, my)) {
        g_click_tool = TOOL_PEAK;
    }
    if (ag_button(ix + 89, 212, 84, 18, "DROP FLOOD",
                  g_click_tool == TOOL_FLOOD, AG_ACCENT, clicked, mx, my)) {
        g_click_tool = TOOL_FLOOD;
    }

    ag_rect(ix, 234, iw, 1, AG_BORDER);

    /* Section 5: Live Telemetry Well */
    ag_panel(ix, 239, iw, 68, AG_WELL, AG_BORDER);
    char l1[36], l2[36], l3[36], l4[36], l5[36];
    l1[0] = 0; l2[0] = 0; l3[0] = 0; l4[0] = 0; l5[0] = 0;

    str_append(l1, (int)sizeof(l1), "SEED #");
    str_append_int(l1, (int)sizeof(l1), (long)g_seed);
    str_append(l1, (int)sizeof(l1), "  128x128");
    ag_text_clip(ix + 5, 244, iw - 10, l1, AG_TEXT);

    str_append(l2, (int)sizeof(l2), "DROPS: ");
    str_append_int(l2, (int)sizeof(l2), (long)g_total_droplets);
    ag_text_clip(ix + 5, 256, iw - 10, l2, AG_ACCENT);

    int sea_h = sea_height_q16();
    str_append(l3, (int)sizeof(l3), "PEAK ");
    str_append_int(l3, (int)sizeof(l3), (ag_max(g_max_h - sea_h, 0) * 3800) / H_ONE);
    str_append(l3, (int)sizeof(l3), "m  LAND ");
    str_append_int(l3, (int)sizeof(l3), g_land_pct);
    str_append(l3, (int)sizeof(l3), "%");
    ag_text_clip(ix + 5, 268, iw - 10, l3, AG_TEXT);

    str_append(l4, (int)sizeof(l4), "EROS:");
    str_append_k(l4, (int)sizeof(l4), (unsigned)(g_total_eroded >> 8));
    str_append(l4, (int)sizeof(l4), "  RIV:");
    str_append_int(l4, (int)sizeof(l4), g_river_cells);
    ag_text_clip(ix + 5, 280, iw - 10, l4, 0x7dd3fcu);

    long long drift = g_cur_mass_sum - g_init_mass_sum;
    if (drift < 0) drift = -drift;
    int mass_ok = (g_init_mass_sum > 0 && drift <= (g_init_mass_sum / 1000LL));
    str_append(l5, (int)sizeof(l5), "MASS:");
    str_append(l5, (int)sizeof(l5), mass_ok ? "CONSERVED" : "DRIFT");
    str_append(l5, (int)sizeof(l5), " ");
    str_append_int(l5, (int)sizeof(l5), g_frame_ms);
    str_append(l5, (int)sizeof(l5), "ms");
    ag_text_clip(ix + 5, 292, iw - 10, l5, mass_ok ? AG_OK : AG_WARN);

    /* Export BMP Button */
    if (ag_button(ix, 312, iw, 21, "EXPORT BMP (S)", 0, AG_OK, clicked, mx, my)) {
        do_export = 1;
    }

    /* Render Active Terrain Viewport */
    ag_panel(STAGE_X - 1, STAGE_Y - 1, STAGE_W + 2, STAGE_H + 2, AG_WELL, AG_BORDER2);
    if (g_view == VIEW_ISO) {
        render_iso3d_view(STAGE_X, STAGE_Y, STAGE_W, STAGE_H, g_iso_rot);
    } else {
        ag_frame(MAP2D_X - 1, MAP2D_Y - 1, MAP2D_SZ + 2, MAP2D_SZ + 2, AG_BORDER2);
        if (g_view == VIEW_BIOME) {
            render_map2d_biome(MAP2D_X, MAP2D_Y);
        } else if (g_view == VIEW_CONTOUR) {
            render_map2d_contour(MAP2D_X, MAP2D_Y);
        } else {
            render_map2d_delta(MAP2D_X, MAP2D_Y);
        }
        render_cartographic_strip(CART_X, CART_Y, CART_W, CART_H);
    }

    /* Export must run after stage is freshly drawn */
    if (do_export) {
        trigger_interactive_export();
    }

    /* Topbar & Statusbar */
    long now_ms = vibe_clock_ms();
    int show_toast = (g_toast[0] != 0 && now_ms >= 0 && (unsigned)now_ms < g_toast_until);

    char pill[40];
    pill[0] = 0;
    if (show_toast) {
        ag_scpy(pill, g_toast, (int)sizeof(pill));
    } else {
        str_append(pill, (int)sizeof(pill), g_view_short[g_view]);
        str_append(pill, (int)sizeof(pill), g_eroding ? " ERODE " : " PAUSE ");
        str_append_k(pill, (int)sizeof(pill), g_total_droplets);
    }
    ag_topbar("VIBETERRAIN", "Hydraulic Erosion & World Generator", pill);

    const char *left_stat = show_toast
        ? g_toast
        : "1-4:View Space:Erode B:+5K Rain R:Seed T:Brush V:Rot S:BMP Q:Quit";
    ag_statusbar(left_stat, g_view_name[g_view]);
}

/* --- CLI Help & Automated Self-Test --- */

static void print_usage(void) {
    vibe_print(
        "VibeTerrain - Real-Time Hydraulic Water Erosion & Landscape Studio (640x360)\n"
        "Usage: vibeterrain [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Generate a 128x128 island, simulate 2,000 hydraulic droplets,\n"
        "               verify sediment transport & elevation conservation bounds,\n"
        "               render Biome + 3D Isometric BMP (/home/user/vibeterrain-test.bmp),\n"
        "               and exit 0 on success\n"
        "\n"
        "Interactive Controls:\n"
        "  1-4          Switch view (1:Biome, 2:3D Iso, 3:Contour, 4:Erosion Delta)\n"
        "  Space        Toggle live hydraulic erosion On / Off\n"
        "  b            Unleash +5,000 raindrops burst\n"
        "  r            Generate new procedural mountain island seed\n"
        "  t / p / f    Toggle or select click brush (Raise Peak / Drop Flood)\n"
        "  v / [ / ]    Rotate 3D Isometric diorama camera 90 deg\n"
        "  - / =        Lower / Raise Sea Level\n"
        "  Click map    Raise mountain peak or drop 1,500-droplet water flood\n"
        "  s            Export 24-bit BMP (/home/user/terrain.bmp)\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_all_buffers(0) < 0) {
        vibe_print("vibeterrain: FAIL alloc\n");
        return 1;
    }

    g_sea_level = 34;
    g_erosion_strength = 65;
    g_view = VIEW_BIOME;
    g_iso_rot = 0;

    generate_island(1u);

    /* 1. Verify initial mountain relief and ocean/land balance */
    if ((g_max_h - g_min_h) < 30000 || g_land_pct < 15 || g_land_pct > 85) {
        vibe_print("vibeterrain: FAIL initial island relief\n");
        return 1;
    }

    long long mass_before = g_cur_mass_sum;

    /* 2. Simulate 2,000 hydraulic rain droplets */
    simulate_droplets(2000);

    if (g_total_droplets != 2000u) {
        vibe_print("vibeterrain: FAIL droplet count\n");
        return 1;
    }

    /* 3. Verify real non-zero sediment transport & valid elevation bounds */
    long long mass_after = 0;
    long long sum_abs_delta = 0;
    int eroded_cells = 0;
    int deposited_cells = 0;

    for (int i = 0; i < MAP_CELLS; ++i) {
        int hv = g_world.h[i];
        if (hv < 0 || hv > H_MAX) {
            vibe_print("vibeterrain: FAIL height bounds\n");
            return 1;
        }
        mass_after += (long long)hv;
        int d = hv - g_world.h_orig[i];
        if (d < 0) {
            ++eroded_cells;
            sum_abs_delta += (long long)(-d);
        } else if (d > 0) {
            ++deposited_cells;
            sum_abs_delta += (long long)d;
        }
    }

    if (g_total_eroded < 50000LL || g_total_deposited < 50000LL ||
        sum_abs_delta < 100000LL || eroded_cells < 150 || deposited_cells < 150) {
        vibe_print("vibeterrain: FAIL sediment transport\n");
        return 1;
    }

    if (g_river_cells < 40) {
        vibe_print("vibeterrain: FAIL river flow accumulation\n");
        return 1;
    }

    /* 4. Verify strict elevation conservation bounds (< 0.1% global drift) */
    long long mass_drift = mass_after - mass_before;
    if (mass_drift < 0) mass_drift = -mass_drift;
    if (mass_before <= 0 || mass_drift > (mass_before / 1000LL)) {
        vibe_print("vibeterrain: FAIL elevation conservation\n");
        return 1;
    }

    /* 5. Exercise all 4 views offscreen and render Biome + 3D Isometric showcase */
    g_view = VIEW_CONTOUR;
    render_and_handle_ui(0, 0, 0);
    g_view = VIEW_DELTA;
    render_and_handle_ui(0, 0, 0);

    /* Render side-by-side Biome (left) + 3D Isometric Relief (right) composite */
    ag_clear(AG_BG);
    ag_panel(6, 28, MAP2D_SZ + 4, MAP2D_SZ + 4, AG_WELL, AG_BORDER2);
    render_map2d_biome(8, 30);

    int iso_x = 8 + MAP2D_SZ + 8; /* 320 */
    int iso_w = AG_W - iso_x - 6; /* 314 */
    ag_panel(iso_x - 1, 28, iso_w + 2, MAP2D_SZ + 4, AG_WELL, AG_BORDER2);
    render_iso3d_view(iso_x, 30, iso_w, MAP2D_SZ, 0);

    ag_topbar("VIBETERRAIN", "Hydraulic Erosion Self-Test (2,000 Drops)", "BIOME + 3D ISO");
    ag_statusbar("2000 Droplets | Sediment Transport & Conservation OK", "Seed #1 128x128");

    /* Verify non-flat visual contrast in both Biome and Isometric panes */
    int biome_bright = 0, biome_dark = 0;
    for (int y = 0; y < MAP2D_SZ; y += 4) {
        for (int x = 0; x < MAP2D_SZ; x += 4) {
            unsigned px = ag_getpx(8 + x, 30 + y);
            int lum = (int)((px >> 16) & 255u) + (int)((px >> 8) & 255u) + (int)(px & 255u);
            if (lum >= 260) ++biome_bright;
            else if (lum <= 140) ++biome_dark;
        }
    }
    int iso_bright = 0, iso_dark = 0;
    for (int y = 0; y < MAP2D_SZ; y += 4) {
        for (int x = 0; x < iso_w; x += 4) {
            unsigned px = ag_getpx(iso_x + x, 30 + y);
            int lum = (int)((px >> 16) & 255u) + (int)((px >> 8) & 255u) + (int)(px & 255u);
            if (lum >= 240) ++iso_bright;
            else if (lum <= 110) ++iso_dark;
        }
    }
    if (biome_bright < 100 || biome_dark < 100 || iso_bright < 80 || iso_dark < 100) {
        vibe_print("vibeterrain: FAIL rendered contrast\n");
        return 1;
    }

    /* 6. Export Biome + Isometric 24-bit BMP snapshot */
    const char *out_path = "/home/user/vibeterrain-test.bmp";
    long rc = export_bmp_region(out_path, 0, 0, AG_W, AG_H, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibeterrain: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibeterrain: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibeterrain: OK\n");
    return 0;
}

/* --- Main Interactive Studio Loop --- */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibeterrain: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_all_buffers(1) < 0) {
        vibe_print("vibeterrain: unable to open 640x360 canvas\n");
        return 1;
    }

    /* Launch with fresh dramatic mountain island & live rain carving valleys */
    g_view = VIEW_BIOME;
    g_iso_rot = 0;
    g_eroding = 1;
    g_sea_level = 34;
    g_erosion_strength = 62;
    g_click_tool = TOOL_PEAK;
    generate_island(1u);
    simulate_droplets(300);

    int running = 1;
    int dirty = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;
        int do_key_export = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k >= '1' && k <= '4') {
                g_view = (int)(k - '1');
                dirty = 1;
            } else if (k == ' ') {
                g_eroding = !g_eroding;
                dirty = 1;
            } else if (k == 'b' || k == 'B') {
                simulate_droplets(BURST_DROPLETS);
                set_toast("+5,000 RAINDROPS CARVED", 2000u);
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                generate_island(g_seed + 1u);
                char sm[32];
                sm[0] = 0;
                str_append(sm, (int)sizeof(sm), "NEW ISLAND SEED #");
                str_append_int(sm, (int)sizeof(sm), (long)g_seed);
                set_toast(sm, 2000u);
                dirty = 1;
            } else if (k == 't' || k == 'T') {
                g_click_tool = (g_click_tool == TOOL_PEAK) ? TOOL_FLOOD : TOOL_PEAK;
                dirty = 1;
            } else if (k == 'p' || k == 'P') {
                g_click_tool = TOOL_PEAK;
                dirty = 1;
            } else if (k == 'f' || k == 'F') {
                g_click_tool = TOOL_FLOOD;
                dirty = 1;
            } else if (k == 'v' || k == 'V' || k == ']') {
                g_view = VIEW_ISO;
                g_iso_rot = (g_iso_rot + 1) & 3;
                dirty = 1;
            } else if (k == '[') {
                g_view = VIEW_ISO;
                g_iso_rot = (g_iso_rot + 3) & 3;
                dirty = 1;
            } else if (k == '-' || k == '_') {
                g_sea_level = ag_clamp(g_sea_level - 2, 10, 70);
                update_terrain_derived();
                dirty = 1;
            } else if (k == '=' || k == '+') {
                g_sea_level = ag_clamp(g_sea_level + 2, 10, 70);
                update_terrain_derived();
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                do_key_export = 1;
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

        /* Expire toast cleanly */
        long now = vibe_clock_ms();
        if (g_toast[0] != 0 && now >= 0 && (unsigned)now >= g_toast_until) {
            g_toast[0] = 0;
            dirty = 1;
        }

        long t0 = vibe_clock_ms();

        /* Step real-time hydraulic erosion when active */
        if (g_eroding) {
            simulate_droplets(FRAME_DROPLETS);
            dirty = 1;
        }

        if (dirty) {
            render_and_handle_ui(clicked, mx, my);
            if (do_key_export) {
                trigger_interactive_export();
                render_and_handle_ui(0, 0, 0);
            }
            long t1 = vibe_clock_ms();
            if (t0 >= 0 && t1 >= t0) g_frame_ms = (int)(t1 - t0);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        if (!g_eroding) {
            vibe_sleep(28u);
        } else {
            unsigned wait_ms = (g_frame_ms < 22) ? (unsigned)(24 - g_frame_ms) : 4u;
            vibe_sleep(wait_ms);
        }
    }

    return 0;
}
