/* PhotoCraft - Native x86-64 Photo Editor & Color Grading Studio for VibeOS.
 * 640x360 software-rendered dark studio UI with 240x180 true-color non-destructive
 * image pipeline, live RGB histogram, 3x3 convolution filters, transforms,
 * split before/after comparison, and 24-bit BMP file I/O. */

#include "art_gfx.h"
#include "vibe_util.h"

#define IMG_W 240
#define IMG_H 180
#define IMG_PIX (IMG_W * IMG_H)

/* Color tone filters */
enum ColorFx {
    FX_NONE = 0,
    FX_GRAY = 1,
    FX_SEPIA = 2,
    FX_INVERT = 3
};

/* 3x3 spatial convolution filters */
enum SpatialFx {
    SP_NONE = 0,
    SP_BLUR = 1,
    SP_SHARPEN = 2,
    SP_EDGE = 3
};

/* Studio layout geometry (640x360) */
#define LEFT_W    136
#define RIGHT_X   468
#define RIGHT_W   (AG_W - RIGHT_X)
#define WORK_Y    24
#define WORK_H    (AG_H - 24 - 18)
#define CENTER_X  LEFT_W
#define CENTER_W  (RIGHT_X - LEFT_W)

/* Global editor state */
static unsigned *orig_buf = (unsigned *)0;
static unsigned *src_buf  = (unsigned *)0;
static unsigned *work_buf = (unsigned *)0;
static unsigned *proc_buf = (unsigned *)0;

static int img_w = IMG_W;
static int img_h = IMG_H;
static int rot_deg = 0;

/* Non-destructive adjustment sliders:
 * 0: Exposure (-100..100)
 * 1: Contrast (-100..100)
 * 2: Saturation (-100..100)
 * 3: Warmth (-100..100)
 * 4: Vignette (0..100) */
static int sliders[5] = { 0, 0, 0, 0, 0 };
static const char *const slider_names[5] = {
    "Exposure", "Contrast", "Saturate", "Warmth", "Vignette"
};
static const int slider_min[5] = { -100, -100, -100, -100, 0 };
static const int slider_max[5] = {  100,  100,  100,  100, 100 };

static int sel_slider = 0;
static int color_fx = FX_NONE;
static int spatial_fx = SP_NONE;
static int split_view = 0;
static int split_pos = 50; /* 5..95 percent across viewport */

/* Live RGB + luminance histogram & stats */
static unsigned hist_r[256];
static unsigned hist_g[256];
static unsigned hist_b[256];
static unsigned hist_l[256];
static int stat_r = 0, stat_g = 0, stat_b = 0, stat_l = 0, stat_clip = 0;

/* Source tracking and UI feedback */
static char source_label[64];
static char status_msg[96];
static char last_saved_path[64];
static char arg_open_path[64];
static int open_cycle = 0;

/* Bounded string builder helpers */
static void str_clear(char *dst, int cap) {
    if (cap > 0) dst[0] = 0;
}

static void str_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 1) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len < cap - 1) {
        dst[len++] = src[i++];
    }
    dst[len] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_cat(dst, cap, tmp);
}

static void str_cat_signed(char *dst, int cap, int v) {
    if (v > 0) str_cat(dst, cap, "+");
    str_cat_int(dst, cap, (long)v);
}

static void set_status(const char *msg) {
    ag_scpy(status_msg, msg, (int)sizeof(status_msg));
}

static void copy_pixels(unsigned *dst, const unsigned *src, int count) {
    for (int i = 0; i < count; ++i) dst[i] = src[i];
}

/* Deterministic integer hash and smooth 2D value noise (returns 0..255) */
static unsigned pc_hash(int x, int y) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u + 1442695041u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (h ^ (h >> 16)) & 255u;
}

static int pc_noise2d(int x16, int y16) {
    int xi = x16 >> 4;
    int yi = y16 >> 4;
    int xf = x16 & 15;
    int yf = y16 & 15;
    int v00 = (int)pc_hash(xi,     yi);
    int v10 = (int)pc_hash(xi + 1, yi);
    int v01 = (int)pc_hash(xi,     yi + 1);
    int v11 = (int)pc_hash(xi + 1, yi + 1);
    int top = v00 + (((v10 - v00) * xf) >> 4);
    int bot = v01 + (((v11 - v01) * xf) >> 4);
    return top + (((bot - top) * yf) >> 4);
}

static int pc_fbm(int x, int y) {
    int n1 = pc_noise2d(x, y);
    int n2 = pc_noise2d(x * 2 + 37, y * 2 + 19);
    int n3 = pc_noise2d(x * 4 + 91, y * 4 + 53);
    return (n1 * 4 + n2 * 2 + n3) / 7;
}

static int lerp_i(int a, int b, int t, int tmax) {
    if (tmax <= 0) return a;
    t = ag_clamp(t, 0, tmax);
    return a + ((b - a) * t) / tmax;
}

/* Generate a rich procedural photographic Sunset Over Alpine Mountains & Lake
 * demo image (240x180 true color) into dst. */
static void generate_demo_photo(unsigned *dst) {
    const int HY = 108;      /* horizon y */
    const int SUN_X = 154;   /* sun horizontal center */
    const int SUN_Y = 74;    /* sun vertical center */
    const int SUN_R = 12;    /* sun disc radius */

    int ridge_far[IMG_W];
    int ridge_far_macro[IMG_W];
    int ridge_mid[IMG_W];
    int ridge_near[IMG_W];

    /* 1. Compute three layered alpine mountain ridge silhouettes */
    for (int x = 0; x < IMG_W; ++x) {
        /* Far dramatic alpine peaks with a pass around the setting sun (x~152) */
        int p_left = 44 - ag_abs(x - 56) * 11 / 12;
        if (p_left < 0) p_left = 0;
        int p_left2 = 28 - ag_abs(x - 18) * 9 / 10;
        if (p_left2 < 0) p_left2 = 0;
        int p_midl = 32 - ag_abs(x - 102) * 10 / 11;
        if (p_midl < 0) p_midl = 0;
        int p_right = 46 - ag_abs(x - 208) * 11 / 10;
        if (p_right < 0) p_right = 0;
        int p_right2 = 22 - ag_abs(x - 178) * 9 / 10;
        if (p_right2 < 0) p_right2 = 0;

        int peak = p_left;
        if (p_left2 > peak) peak = p_left2;
        if (p_midl > peak) peak = p_midl;
        if (p_right > peak) peak = p_right;
        if (p_right2 > peak) peak = p_right2;

        ridge_far_macro[x] = 94 - peak;
        int crag = ((ag_sin256(x * 7) * 3) >> 8)
                 + ((ag_sin256(x * 17 + 40) * 2) >> 8)
                 + ((pc_noise2d(x * 6, 12) - 128) / 32);
        ridge_far[x] = ag_clamp(ridge_far_macro[x] + crag, 44, HY - 3);

        /* Mid range rolling dark-plum ridges */
        int m1 = 26 - ag_abs(x - 38) * 5 / 9;
        if (m1 < 0) m1 = 0;
        int m2 = 19 - ag_abs(x - 94) * 5 / 8;
        if (m2 < 0) m2 = 0;
        int m3 = 24 - ag_abs(x - 216) * 5 / 9;
        if (m3 < 0) m3 = 0;
        int mp = m1;
        if (m2 > mp) mp = m2;
        if (m3 > mp) mp = m3;
        int mcrag = ((ag_sin256(x * 9 + 110) * 3) >> 8)
                  + ((pc_noise2d(x * 7, 48) - 128) / 36);
        ridge_mid[x] = ag_clamp(104 - mp + mcrag, 70, HY);

        /* Near dark evergreen shoreline hills framing left and right */
        int n1 = (x < 96) ? ((96 - x) * 20) / 96 : 0;
        int n2 = (x > 168) ? ((x - 168) * 18) / 72 : 0;
        int np = n1 > n2 ? n1 : n2;
        int pine = 0;
        if (np > 2) {
            /* Serrated evergreen conifer silhouettes */
            int tree_cell = x % 7;
            int tree_id = x / 7;
            int th = 4 + (int)(pc_hash(tree_id, 77) % 6u);
            int dist_c = ag_abs(tree_cell - 3);
            pine = th - dist_c * 2;
            if (pine < 0) pine = 0;
        }
        ridge_near[x] = ag_clamp(HY - np - pine, 76, HY + 1);
    }

    /* 2. Render sky, sun, clouds, and mountain layers above the horizon */
    for (int y = 0; y < HY; ++y) {
        /* Multi-stop twilight-to-golden-sunset vertical sky gradient */
        int sr, sg, sb;
        if (y < 30) {
            sr = lerp_i(16,  56, y, 30);
            sg = lerp_i(24,  38, y, 30);
            sb = lerp_i(72, 104, y, 30);
        } else if (y < 60) {
            sr = lerp_i( 56, 158, y - 30, 30);
            sg = lerp_i( 38,  60, y - 30, 30);
            sb = lerp_i(104, 102, y - 30, 30);
        } else if (y < 86) {
            sr = lerp_i(158, 236, y - 60, 26);
            sg = lerp_i( 60, 122, y - 60, 26);
            sb = lerp_i(102,  66, y - 60, 26);
        } else {
            sr = lerp_i(236, 255, y - 86, HY - 86);
            sg = lerp_i(122, 206, y - 86, HY - 86);
            sb = lerp_i( 66, 118, y - 86, HY - 86);
        }

        for (int x = 0; x < IMG_W; ++x) {
            int r = sr, g = sg, b = sb;

            /* Atmospheric radial sun scatter & glowing solar disc */
            int dx = x - SUN_X;
            int dy = y - SUN_Y;
            int d2 = dx * dx + dy * dy;
            int dist = (d2 > 0) ? (int)ag_isqrt((unsigned)d2) : 0;

            /* Wide warm horizon glow */
            if (dist < 116) {
                int w = 116 - dist;
                int bloom = (w * w) / 140; /* 0..96 */
                r += (bloom * 9) / 10;
                g += (bloom * 6) / 10;
                b += (bloom * 2) / 10;
            }
            /* Tight golden solar corona */
            if (dist < 34) {
                int w = 34 - dist;
                int halo = (w * w) / 9; /* 0..128 */
                r += halo;
                g += (halo * 85) / 100;
                b += (halo * 45) / 100;
            }
            /* Crisp luminous sun disc with soft edge */
            if (dist <= SUN_R + 2) {
                int alpha = (dist <= SUN_R - 1) ? 255
                          : (SUN_R + 2 - dist) * 85;
                alpha = ag_clamp(alpha, 0, 255);
                r = r + (((255 - r) * alpha) >> 8);
                g = g + (((249 - g) * alpha) >> 8);
                b = b + (((222 - b) * alpha) >> 8);
            }

            /* Faint twilight stars in upper-left indigo sky */
            if (y < 42 && x < 126) {
                unsigned sh = pc_hash(x * 3 + 7, y * 5 + 13);
                if (sh == 254u || (sh == 253u && y < 22)) {
                    int st = (42 - y) * 3;
                    r += st; g += st; b += st + 14;
                }
            }

            /* Sunlit wispy high-altitude clouds */
            if (y >= 12 && y <= 76) {
                int band = 32 - ag_abs(y - 44);
                if (band > 0) {
                    int n = pc_fbm(x * 3 + 11, y * 10 + 5);
                    int dens = ((n - 126) * band) / 18;
                    if (dens > 0) {
                        dens = ag_clamp(dens, 0, 175);
                        /* Underside & sun-facing clouds glow warm peach/gold */
                        int sun_prox = ag_clamp(140 - ag_abs(x - SUN_X), 0, 140);
                        int under = ag_clamp((y - 24) * 3, 0, 150);
                        int lit = (sun_prox + under) / 2; /* 0..145 */
                        int cr = lerp_i(96, 255, lit, 145);
                        int cg = lerp_i(56, 188, lit, 145);
                        int cb = lerp_i(96, 126, lit, 145);
                        r = r + (((cr - r) * dens) >> 8);
                        g = g + (((cg - g) * dens) >> 8);
                        b = b + (((cb - b) * dens) >> 8);
                    }
                }
            }

            /* Far alpine mountain range with aerial haze & directional ridge lighting */
            if (y >= ridge_far[x]) {
                int depth = y - ridge_far[x];
                /* Use smooth macro slope + angled gully offset so facets look natural */
                int sx = ag_clamp(x + (x < SUN_X ? -(depth / 3) : (depth / 3)), 2, IMG_W - 3);
                int slope = ridge_far_macro[sx + 2] - ridge_far_macro[sx - 2];
                int sun_face = (x < SUN_X) ? slope : -slope;
                int tex = (pc_fbm(x * 7 + y * 2, y * 9) - 128) / 5;

                int mr, mg, mb;
                if (sun_face > 0) {
                    int k = ag_clamp(sun_face * 12 + tex + 20, 0, 100);
                    mr = lerp_i(86, 184, k, 100);
                    mg = lerp_i(64, 114, k, 100);
                    mb = lerp_i(102, 114, k, 100);
                } else {
                    int k = ag_clamp(-sun_face * 10 - tex + 15, 0, 100);
                    mr = lerp_i(64, 42, k, 100);
                    mg = lerp_i(54, 38, k, 100);
                    mb = lerp_i(96, 78, k, 100);
                }
                /* High snow-capped ridges catch warm sunset light */
                if (y < 72 && depth < 13 + (tex / 4)) {
                    int snow = ag_clamp((72 - y) * 6 - depth * 8, 0, 165);
                    int sw_r = sun_face >= 0 ? 248 : 176;
                    int sw_g = sun_face >= 0 ? 204 : 168;
                    int sw_b = sun_face >= 0 ? 196 : 204;
                    mr += ((sw_r - mr) * snow) >> 8;
                    mg += ((sw_g - mg) * snow) >> 8;
                    mb += ((sw_b - mb) * snow) >> 8;
                }
                /* Subtle valley mist near the horizon */
                int mist = ag_clamp((y - 76) * 3, 0, 96);
                mr += ((178 - mr) * mist) >> 8;
                mg += ((116 - mg) * mist) >> 8;
                mb += ((124 - mb) * mist) >> 8;
                r = mr; g = mg; b = mb;
            }

            /* Mid mountain range */
            if (y >= ridge_mid[x]) {
                int xl = x >= 3 ? x - 3 : 0;
                int xr = x < IMG_W - 3 ? x + 3 : IMG_W - 1;
                int slope = ridge_mid[xr] - ridge_mid[xl];
                int sun_face = (x < SUN_X) ? slope : -slope;
                int depth = y - ridge_mid[x];
                int tex = (pc_fbm(x * 9 + 7, y * 10 + 3) - 128) / 8;

                int mr = 42 + tex / 2;
                int mg = 38 + tex / 2;
                int mb = 68 + tex / 2;
                if (sun_face > 0) {
                    int rim = ag_clamp(sun_face * 6 - depth * 2, 0, 72);
                    mr += (rim * 11) / 10;
                    mg += (rim * 6) / 10;
                    mb += (rim * 2) / 10;
                }
                /* Warm sunset rim right along crest */
                if (depth <= 1 && ag_abs(x - SUN_X) < 110) {
                    mr += 36; mg += 18; mb += 4;
                }
                r = mr; g = mg; b = mb;
            }

            /* Near dark evergreen foothills & conifer treeline */
            if (y >= ridge_near[x]) {
                int depth = y - ridge_near[x];
                int tex = (pc_noise2d(x * 20, y * 20) - 128) / 16;
                r = 18 + tex;
                g = 30 + tex + (depth < 4 ? 8 : 0);
                b = 34 + tex;
                /* Faint golden sunset graze on upper tree tips */
                if (depth <= 1) { r += 26; g += 18; b += 4; }
            }

            /* Subtle photographic film micro-grain */
            int grain = ((int)(pc_hash(x, y) & 3u)) - 2;
            dst[y * IMG_W + x] = ag_rgb(r + grain, g + grain, b + grain);
        }
    }

    /* 3. Render reflective alpine lake with perspective wave ripples & sun glitter */
    for (int y = HY; y < IMG_H; ++y) {
        int dy = y - HY; /* 0..71 */
        for (int x = 0; x < IMG_W; ++x) {
            int nwave = pc_noise2d(x * 5, dy * 14 + 31) - 128;
            int phase = dy * 28 + x * 4 + (nwave >> 1);
            int wsin = ag_sin256(phase);
            int amp_x = 1 + dy / 10;
            int amp_y = 1 + dy / 18;

            int rx = ag_clamp(x + (wsin * amp_x) / 256, 0, IMG_W - 1);
            int ry = ag_clamp(HY - 1 - dy + (wsin * amp_y) / 256, 0, HY - 1);

            unsigned ref = dst[ry * IMG_W + rx];
            int rr = (int)((ref >> 16) & 255u);
            int rg = (int)((ref >> 8) & 255u);
            int rb = (int)(ref & 255u);

            /* Deep alpine water absorption + cooler foreground depth */
            int absorb = ag_clamp(58 + dy * 2, 58, 175);
            int wr = rr + (((14 - rr) * absorb) >> 8);
            int wg = rg + (((26 - rg) * absorb) >> 8);
            int wb = rb + (((48 - rb) * absorb) >> 8);

            /* Horizontal ripple shading bands */
            int rip = (wsin * (10 + dy / 5)) / 256;
            wr += rip / 2;
            wg += rip / 2;
            wb += rip;

            /* Shimmering golden sun reflection path on the lake */
            int cone_half = 8 + (dy * 24) / 72;
            int dx_sun = ag_abs(x - SUN_X);
            if (dx_sun < cone_half) {
                int center_w = ((cone_half - dx_sun) * 255) / cone_half;
                int crest = ag_sin256(dy * 42 + x * 11 + nwave);
                if (crest > 55) {
                    int spark = ((crest - 55) * center_w) / 210;
                    wr += (spark * 12) / 10;
                    wg += (spark * 95) / 100;
                    wb += (spark * 42) / 100;
                } else {
                    /* Soft warm sheen across the reflection corridor */
                    int sheen = center_w / 5;
                    wr += sheen;
                    wg += (sheen * 7) / 10;
                    wb += (sheen * 2) / 10;
                }
            }

            /* Crisp dark shoreline ripple line right at the water's edge */
            if (dy == 0) {
                wr = (wr * 2) / 3;
                wg = (wg * 2) / 3;
                wb = (wb * 2) / 3;
            }

            int grain = ((int)(pc_hash(x + 19, y + 7) & 3u)) - 2;
            dst[y * IMG_W + x] = ag_rgb(wr + grain, wg + grain, wb + grain);
        }
    }

    /* 4. Crisp silhouette sailboat on the lake (photographic focal point & sharp edges) */
    {
        int bx = 104, by = 126;
        /* Boat reflection underneath */
        for (int ry = 1; ry <= 14; ++ry) {
            int wy = by + ry;
            if (wy >= IMG_H) break;
            int sway = ag_sin256(ry * 48) / 96;
            int hw = 10 - (ry * 7) / 14;
            for (int rx = -hw; rx <= hw; ++rx) {
                int px = bx + rx + sway;
                if (px >= 0 && px < IMG_W) {
                    dst[wy * IMG_W + px] = ag_blend(dst[wy * IMG_W + px], 0x161b26u, 110);
                }
            }
        }
        /* Dark boat hull */
        for (int hy = 0; hy < 4; ++hy) {
            int half = 11 - hy * 2;
            for (int hx = -half; hx <= half; ++hx) {
                int px = bx + hx, py = by + hy;
                if (px >= 0 && px < IMG_W && py >= 0 && py < IMG_H) {
                    unsigned c = (hy == 0 && hx > 2) ? 0x56382cu : 0x141822u;
                    dst[py * IMG_W + px] = c;
                }
            }
        }
        /* Mast */
        for (int my = by - 22; my < by; ++my) {
            if (my >= 0 && my < IMG_H) dst[my * IMG_W + bx] = 0x1c202au;
        }
        /* Main sail (sun-facing right side catches warm orange light) */
        for (int sy = 0; sy < 19; ++sy) {
            int py = by - 21 + sy;
            int sw = (sy * 10) / 19;
            for (int sx = 1; sx <= sw; ++sx) {
                int px = bx + sx;
                if (px >= 0 && px < IMG_W && py >= 0 && py < IMG_H) {
                    int edge = (sx == sw) ? 1 : 0;
                    unsigned c = edge ? 0xffb870u : ag_rgb(48 + sx * 8, 36 + sx * 5, 44 + sx * 2);
                    dst[py * IMG_W + px] = c;
                }
            }
            /* Jib sail on left */
            int jw = (sy * 6) / 19;
            for (int sx = 1; sx <= jw; ++sx) {
                int px = bx - sx;
                if (px >= 0 && px < IMG_W && py >= 0 && py < IMG_H) {
                    dst[py * IMG_W + px] = 0x222534u;
                }
            }
        }
    }

    /* 5. Dark rocky foreground promontories framing bottom corners for depth */
    for (int x = 0; x < IMG_W; ++x) {
        int shore_y = IMG_H;
        if (x < 62) {
            int lift = ((62 - x) * (62 - x)) / 138;
            int bump = (pc_noise2d(x * 10, 99) - 128) / 30;
            shore_y = IMG_H - 4 - lift + bump;
        } else if (x > 188) {
            int d = x - 188;
            int lift = (d * d) / 120;
            int bump = (pc_noise2d(x * 10, 141) - 128) / 30;
            shore_y = IMG_H - 3 - lift + bump;
        }
        if (shore_y < IMG_H) {
            for (int y = ag_max(shore_y, HY + 12); y < IMG_H; ++y) {
                int depth = y - shore_y;
                int tex = (pc_noise2d(x * 22, y * 22) - 128) / 18;
                int r = 16 + tex, g = 20 + tex, b = 26 + tex;
                if (depth <= 1) { r += 44; g += 26; b += 12; }
                dst[y * IMG_W + x] = ag_rgb(r, g, b);
            }
        }
    }
}

/* Compute 256-bin R/G/B/L histogram and live channel statistics from proc_buf */
static void compute_histogram(void) {
    for (int i = 0; i < 256; ++i) {
        hist_r[i] = 0;
        hist_g[i] = 0;
        hist_b[i] = 0;
        hist_l[i] = 0;
    }
    unsigned long sum_r = 0, sum_g = 0, sum_b = 0, sum_l = 0;
    unsigned clip_cnt = 0;
    int total = img_w * img_h;
    for (int i = 0; i < total; ++i) {
        unsigned px = proc_buf[i];
        unsigned r = (px >> 16) & 255u;
        unsigned g = (px >> 8) & 255u;
        unsigned b = px & 255u;
        unsigned l = (77u * r + 150u * g + 29u * b) >> 8;
        hist_r[r]++;
        hist_g[g]++;
        hist_b[b]++;
        hist_l[l]++;
        sum_r += r;
        sum_g += g;
        sum_b += b;
        sum_l += l;
        if (l <= 2u || l >= 253u) clip_cnt++;
    }
    if (total > 0) {
        stat_r = (int)(sum_r / (unsigned long)total);
        stat_g = (int)(sum_g / (unsigned long)total);
        stat_b = (int)(sum_b / (unsigned long)total);
        stat_l = (int)(sum_l / (unsigned long)total);
        stat_clip = (int)((clip_cnt * 100u) / (unsigned)total);
    }
}

/* Non-destructive image processing pipeline:
 * Stage 1: Exposure -> Warmth -> Contrast -> Saturation -> Color Filter -> Vignette
 * Stage 2: 3x3 Convolution (Box Blur / Sharpen / Sobel Edge Detect)
 * Stage 3: Live RGB Histogram update */
static void process_image(void) {
    int w = img_w;
    int h = img_h;
    int exp_v  = sliders[0];
    int con_v  = sliders[1];
    int sat_v  = sliders[2];
    int warm_v = sliders[3];
    int vig_v  = sliders[4];

    int exp_gain = 256 + (exp_v * 180) / 100;
    int exp_lift = (exp_v * 38) / 100;
    int con_f = (con_v >= 0) ? (256 + (con_v * 384) / 100)
                             : (256 + (con_v * 224) / 100);
    int sat_f = 256 + (sat_v * 256) / 100;
    int wr_off = (warm_v * 48) / 100;
    int wg_off = (warm_v * 12) / 100;
    int wb_off = -(warm_v * 52) / 100;

    /* Precompute squared normalized coordinates for fast vignette */
    int dx2[240];
    int dy2[240];
    if (vig_v > 0) {
        for (int x = 0; x < w; ++x) {
            int dx = ((x * 2 - w) * 256) / w;
            dx2[x] = dx * dx;
        }
        for (int y = 0; y < h; ++y) {
            int dy = ((y * 2 - h) * 256) / h;
            dy2[y] = dy * dy;
        }
    }

    unsigned *stage1_dst = (spatial_fx == SP_NONE) ? proc_buf : work_buf;

    /* Stage 1: Per-pixel color grading & tone filter */
    for (int y = 0; y < h; ++y) {
        const unsigned *srow = src_buf + y * w;
        unsigned *drow = stage1_dst + y * w;
        int y_d2 = vig_v > 0 ? dy2[y] : 0;
        for (int x = 0; x < w; ++x) {
            unsigned px = srow[x];
            int r = (int)((px >> 16) & 255u);
            int g = (int)((px >> 8) & 255u);
            int b = (int)(px & 255u);

            if (exp_v != 0) {
                r = ag_clamp(((r * exp_gain) >> 8) + exp_lift, 0, 255);
                g = ag_clamp(((g * exp_gain) >> 8) + exp_lift, 0, 255);
                b = ag_clamp(((b * exp_gain) >> 8) + exp_lift, 0, 255);
            }
            if (warm_v != 0) {
                r = ag_clamp(r + wr_off, 0, 255);
                g = ag_clamp(g + wg_off, 0, 255);
                b = ag_clamp(b + wb_off, 0, 255);
            }
            if (con_v != 0) {
                r = ag_clamp(128 + (((r - 128) * con_f) >> 8), 0, 255);
                g = ag_clamp(128 + (((g - 128) * con_f) >> 8), 0, 255);
                b = ag_clamp(128 + (((b - 128) * con_f) >> 8), 0, 255);
            }
            if (sat_v != 0) {
                int luma = (77 * r + 150 * g + 29 * b) >> 8;
                r = ag_clamp(luma + (((r - luma) * sat_f) >> 8), 0, 255);
                g = ag_clamp(luma + (((g - luma) * sat_f) >> 8), 0, 255);
                b = ag_clamp(luma + (((b - luma) * sat_f) >> 8), 0, 255);
            }

            if (color_fx == FX_GRAY) {
                int luma = (77 * r + 150 * g + 29 * b) >> 8;
                r = g = b = luma;
            } else if (color_fx == FX_SEPIA) {
                int sr = (101 * r + 197 * g + 48 * b) >> 8;
                int sg = ( 89 * r + 176 * g + 43 * b) >> 8;
                int sb = ( 70 * r + 137 * g + 34 * b) >> 8;
                r = ag_clamp(sr, 0, 255);
                g = ag_clamp(sg, 0, 255);
                b = ag_clamp(sb, 0, 255);
            } else if (color_fx == FX_INVERT) {
                r = 255 - r;
                g = 255 - g;
                b = 255 - b;
            }

            if (vig_v > 0) {
                int d2 = (dx2[x] + y_d2) >> 9; /* 0..256 */
                if (d2 > 36) {
                    int fall = d2 - 36; /* 1..220 */
                    int atten = (fall * vig_v * 235) / 22000;
                    if (atten > 235) atten = 235;
                    int sc = 256 - atten;
                    r = (r * sc) >> 8;
                    g = (g * sc) >> 8;
                    b = (b * sc) >> 8;
                }
            }

            drow[x] = ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
        }
    }

    /* Stage 2: 3x3 Spatial Convolution */
    if (spatial_fx == SP_BLUR) {
        for (int y = 0; y < h; ++y) {
            int ym = y > 0 ? y - 1 : 0;
            int yp = y < h - 1 ? y + 1 : h - 1;
            const unsigned *r0 = work_buf + ym * w;
            const unsigned *r1 = work_buf + y  * w;
            const unsigned *r2 = work_buf + yp * w;
            unsigned *dst = proc_buf + y * w;
            for (int x = 0; x < w; ++x) {
                int xm = x > 0 ? x - 1 : 0;
                int xp = x < w - 1 ? x + 1 : w - 1;
                unsigned p[9];
                p[0] = r0[xm]; p[1] = r0[x]; p[2] = r0[xp];
                p[3] = r1[xm]; p[4] = r1[x]; p[5] = r1[xp];
                p[6] = r2[xm]; p[7] = r2[x]; p[8] = r2[xp];
                int sr = 0, sg = 0, sb = 0;
                for (int k = 0; k < 9; ++k) {
                    sr += (int)((p[k] >> 16) & 255u);
                    sg += (int)((p[k] >> 8) & 255u);
                    sb += (int)(p[k] & 255u);
                }
                dst[x] = ag_rgb((sr + 4) / 9, (sg + 4) / 9, (sb + 4) / 9);
            }
        }
    } else if (spatial_fx == SP_SHARPEN) {
        for (int y = 0; y < h; ++y) {
            int ym = y > 0 ? y - 1 : 0;
            int yp = y < h - 1 ? y + 1 : h - 1;
            const unsigned *r0 = work_buf + ym * w;
            const unsigned *r1 = work_buf + y  * w;
            const unsigned *r2 = work_buf + yp * w;
            unsigned *dst = proc_buf + y * w;
            for (int x = 0; x < w; ++x) {
                int xm = x > 0 ? x - 1 : 0;
                int xp = x < w - 1 ? x + 1 : w - 1;
                unsigned c = r1[x], n = r0[x], s = r2[x], l = r1[xm], r = r1[xp];
                int nr = 5 * (int)((c >> 16) & 255u)
                       - (int)((n >> 16) & 255u) - (int)((s >> 16) & 255u)
                       - (int)((l >> 16) & 255u) - (int)((r >> 16) & 255u);
                int ng = 5 * (int)((c >> 8) & 255u)
                       - (int)((n >> 8) & 255u) - (int)((s >> 8) & 255u)
                       - (int)((l >> 8) & 255u) - (int)((r >> 8) & 255u);
                int nb = 5 * (int)(c & 255u)
                       - (int)(n & 255u) - (int)(s & 255u)
                       - (int)(l & 255u) - (int)(r & 255u);
                dst[x] = ag_rgb(nr, ng, nb);
            }
        }
    } else if (spatial_fx == SP_EDGE) {
        for (int y = 0; y < h; ++y) {
            int ym = y > 0 ? y - 1 : 0;
            int yp = y < h - 1 ? y + 1 : h - 1;
            const unsigned *r0 = work_buf + ym * w;
            const unsigned *r1 = work_buf + y  * w;
            const unsigned *r2 = work_buf + yp * w;
            unsigned *dst = proc_buf + y * w;
            for (int x = 0; x < w; ++x) {
                int xm = x > 0 ? x - 1 : 0;
                int xp = x < w - 1 ? x + 1 : w - 1;
                unsigned p00 = r0[xm], p01 = r0[x], p02 = r0[xp];
                unsigned p10 = r1[xm],              p12 = r1[xp];
                unsigned p20 = r2[xm], p21 = r2[x], p22 = r2[xp];
                int out_c[3];
                for (int ch = 0; ch < 3; ++ch) {
                    unsigned sh = (unsigned)(16 - ch * 8);
                    int a00 = (int)((p00 >> sh) & 255u);
                    int a01 = (int)((p01 >> sh) & 255u);
                    int a02 = (int)((p02 >> sh) & 255u);
                    int a10 = (int)((p10 >> sh) & 255u);
                    int a12 = (int)((p12 >> sh) & 255u);
                    int a20 = (int)((p20 >> sh) & 255u);
                    int a21 = (int)((p21 >> sh) & 255u);
                    int a22 = (int)((p22 >> sh) & 255u);
                    int gx = (-a00 + a02) + 2 * (-a10 + a12) + (-a20 + a22);
                    int gy = (-a00 - 2 * a01 - a02) + (a20 + 2 * a21 + a22);
                    unsigned m2 = (unsigned)(gx * gx + gy * gy);
                    int mag = m2 ? (int)ag_isqrt(m2) : 0;
                    out_c[ch] = ag_clamp(mag, 0, 255);
                }
                dst[x] = ag_rgb(out_c[0], out_c[1], out_c[2]);
            }
        }
    }

    /* Stage 3: Live RGB Histogram */
    compute_histogram();
}

/* Geometric transforms applied cleanly to src_buf */
static void transform_flip_h(void) {
    for (int y = 0; y < img_h; ++y) {
        unsigned *row = src_buf + y * img_w;
        for (int x = 0; x < img_w / 2; ++x) {
            unsigned t = row[x];
            row[x] = row[img_w - 1 - x];
            row[img_w - 1 - x] = t;
        }
    }
}

static void transform_flip_v(void) {
    for (int y = 0; y < img_h / 2; ++y) {
        unsigned *top = src_buf + y * img_w;
        unsigned *bot = src_buf + (img_h - 1 - y) * img_w;
        for (int x = 0; x < img_w; ++x) {
            unsigned t = top[x];
            top[x] = bot[x];
            bot[x] = t;
        }
    }
}

static void transform_rotate_90(void) {
    int ow = img_w, oh = img_h;
    int nw = oh, nh = ow;
    for (int oy = 0; oy < oh; ++oy) {
        for (int ox = 0; ox < ow; ++ox) {
            int nx = oh - 1 - oy;
            int ny = ox;
            work_buf[ny * nw + nx] = src_buf[oy * ow + ox];
        }
    }
    copy_pixels(src_buf, work_buf, IMG_PIX);
    img_w = nw;
    img_h = nh;
    rot_deg = (rot_deg + 90) % 360;
}

static void reset_all(void) {
    for (int i = 0; i < 5; ++i) sliders[i] = 0;
    color_fx = FX_NONE;
    spatial_fx = SP_NONE;
    img_w = IMG_W;
    img_h = IMG_H;
    rot_deg = 0;
    copy_pixels(src_buf, orig_buf, IMG_PIX);
}

static void load_demo_scene(void) {
    generate_demo_photo(orig_buf);
    ag_scpy(source_label, "Sunset Demo", (int)sizeof(source_label));
    reset_all();
}

/* Load a 24-bit BMP into orig_buf & src_buf */
static int try_load_bmp(const char *path) {
    long n = ag_load_bmp_24(path, work_buf, IMG_W, IMG_H);
    if (n < 54) return 0;
    copy_pixels(orig_buf, work_buf, IMG_PIX);
    img_w = IMG_W;
    img_h = IMG_H;
    rot_deg = 0;
    copy_pixels(src_buf, orig_buf, IMG_PIX);
    /* Show basename or path cleanly in top bar */
    const char *base = path;
    for (int i = 0; path[i]; ++i) {
        if (path[i] == '/' && path[i + 1]) base = path + i + 1;
    }
    ag_scpy(source_label, base, (int)sizeof(source_label));
    char msg[96];
    str_clear(msg, (int)sizeof(msg));
    str_cat(msg, (int)sizeof(msg), "Loaded ");
    str_cat(msg, (int)sizeof(msg), path);
    set_status(msg);
    return 1;
}

/* Interactive Open button: tries /home/user/artcraft.bmp, /home/user/photocraft.bmp,
 * last_saved_path, and argv[1] cleanly. */
static int action_open_bmp(void) {
    const char *cands[4];
    int count = 0;
    cands[count++] = "/home/user/artcraft.bmp";
    cands[count++] = "/home/user/photocraft.bmp";
    if (last_saved_path[0] && !ag_streq(last_saved_path, "/home/user/photocraft.bmp"))
        cands[count++] = last_saved_path;
    if (arg_open_path[0])
        cands[count++] = arg_open_path;

    for (int attempt = 0; attempt < count; ++attempt) {
        int idx = (open_cycle + attempt) % count;
        if (try_load_bmp(cands[idx])) {
            open_cycle = (idx + 1) % count;
            return 1;
        }
    }
    set_status("No BMP found in /home/user (save first)");
    return 0;
}

/* Render processed image offscreen into ag_fb[0..img_h-1][0..img_w-1] and save
 * via ag_save_bmp_region so exported BMP never contains split/UI overlays. */
static long save_bmp_exact(const char *path) {
    for (int y = 0; y < img_h; ++y) {
        unsigned *dst = ag_fb + y * AG_W;
        const unsigned *src = proc_buf + y * img_w;
        for (int x = 0; x < img_w; ++x) dst[x] = src[x] & 0xffffffu;
    }
    return ag_save_bmp_region(path, 0, 0, img_w, img_h);
}

/* Interactive Save: exports /home/user/photocraft.bmp (or numbered fallback if
 * /home/user/photocraft.bmp already exists, since VIBE_SAVE_FILE creates new files). */
static void action_save_bmp(void) {
    char path[64];
    ag_scpy(path, "/home/user/photocraft.bmp", (int)sizeof(path));
    long rc = save_bmp_exact(path);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            str_clear(path, (int)sizeof(path));
            str_cat(path, (int)sizeof(path), "/home/user/photocraft-");
            str_cat_int(path, (int)sizeof(path), n);
            str_cat(path, (int)sizeof(path), ".bmp");
            rc = save_bmp_exact(path);
            if (rc >= 0 || rc != -VIBE_EEXIST) break;
        }
    }
    if (rc >= 54) {
        ag_scpy(last_saved_path, path, (int)sizeof(last_saved_path));
        char msg[96];
        str_clear(msg, (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), "Saved ");
        str_cat(msg, (int)sizeof(msg), path);
        str_cat(msg, (int)sizeof(msg), " (");
        str_cat_int(msg, (int)sizeof(msg), rc);
        str_cat(msg, (int)sizeof(msg), " B)");
        set_status(msg);
    } else {
        set_status("Save failed (check /home/user space)");
    }
}

/* Custom studio grading slider widget with bipolar center-zero indicator & focus ring.
 * Returns: 0 = unchanged, 1 = selection changed only, 2 = value changed. */
static int pc_slider(int x, int y, int w, int h, int idx, int clicked, int mx, int my) {
    int vmin = slider_min[idx];
    int vmax = slider_max[idx];
    int selected = (sel_slider == idx);
    int res = 0;

    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        if (sel_slider != idx) {
            sel_slider = idx;
            selected = 1;
            res = 1;
        }
        int track = ag_max(w - 6, 1);
        int rel = ag_clamp(mx - (x + 3), 0, track);
        int nv = vmin + (rel * (vmax - vmin)) / track;
        /* Gentle snap to 0 within +/-3 for bipolar sliders */
        if (vmin < 0 && ag_abs(nv) <= 3) nv = 0;
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != sliders[idx]) {
            sliders[idx] = nv;
            res = 2;
        }
    }

    int v = ag_clamp(sliders[idx], vmin, vmax);
    int inner_w = w - 4;
    int tx = x + 2 + ((v - vmin) * inner_w) / (vmax - vmin);

    unsigned border = selected ? AG_ACCENT : AG_BORDER;
    ag_panel(x, y, w, h, AG_WELL, border);
    if (selected) ag_rect(x + 1, y + 1, 2, h - 2, AG_ACCENT);

    if (vmin < 0 && vmax > 0) {
        int mid_x = x + 2 + ((0 - vmin) * inner_w) / (vmax - vmin);
        unsigned fill_c;
        if (idx == 3) {
            fill_c = (v >= 0) ? AG_WARN : AG_ACCENT;
        } else {
            fill_c = (v >= 0) ? AG_ACCENT : 0x6366f1u;
        }
        unsigned fill_bg = ag_blend(AG_WELL, fill_c, 110);
        if (tx > mid_x) ag_rect(mid_x, y + 2, tx - mid_x, h - 4, fill_bg);
        else if (tx < mid_x) ag_rect(tx, y + 2, mid_x - tx, h - 4, fill_bg);
        /* Center zero tick */
        ag_rect(mid_x, y + 2, 1, h - 4, AG_BORDER2);
    } else {
        int pw = tx - (x + 2);
        if (pw > 0) ag_rect(x + 2, y + 2, pw, h - 4, ag_blend(AG_WELL, AG_ACCENT2, 115));
    }

    /* Crisp thumb indicator */
    int thumb_x = ag_clamp(tx - 1, x + 2, x + w - 5);
    ag_rect(thumb_x, y + 2, 3, h - 4, selected ? 0xffffffu : AG_ACCENT);

    /* Label and signed numeric readout */
    ag_text(x + 6, y + (h - 7) / 2, slider_names[idx], selected ? 0xffffffu : AG_TEXT);
    char num[16];
    str_clear(num, (int)sizeof(num));
    if (vmin < 0) str_cat_signed(num, (int)sizeof(num), v);
    else str_cat_int(num, (int)sizeof(num), v);
    int nw = ag_slen(num) * 6;
    ag_text(x + w - nw - 4, y + (h - 7) / 2, num, v == 0 ? AG_MUTED : 0xffffffu);

    return res;
}

/* Render bilinear-scaled (or 1:1) photo into center viewport with optional split view */
static void render_viewport_photo(int vx, int vy, int vw, int vh) {
    int w = img_w;
    int h = img_h;
    int split_px = split_view ? (vw * split_pos) / 100 : -1;

    /* Outer studio photo mat border */
    ag_frame(vx - 2, vy - 2, vw + 4, vh + 4, AG_BORDER);
    ag_frame(vx - 1, vy - 1, vw + 2, vh + 2, 0x05070bu);

    if (w == vw && h == vh) {
        /* Exact 1:1 native pixel blit (used for 180x240 portrait) */
        for (int py = 0; py < vh; ++py) {
            unsigned *dst = ag_fb + (vy + py) * AG_W + vx;
            const unsigned *s_src = src_buf + py * w;
            const unsigned *s_proc = proc_buf + py * w;
            for (int px = 0; px < vw; ++px) {
                dst[px] = (px < split_px) ? s_src[px] : s_proc[px];
            }
        }
    } else {
        /* Smooth integer bilinear scaling for crisp 240x180 -> 320x240 display */
        int sx_i[320];
        int sx_f[320];
        for (int px = 0; px < vw; ++px) {
            int fp = (px * (w - 1) * 256) / (vw - 1);
            sx_i[px] = fp >> 8;
            sx_f[px] = fp & 255;
        }
        for (int py = 0; py < vh; ++py) {
            int yfp = (py * (h - 1) * 256) / (vh - 1);
            int yi0 = yfp >> 8;
            int yf  = yfp & 255;
            int yi1 = yi0 + 1 < h ? yi0 + 1 : h - 1;
            int iyf = 256 - yf;
            unsigned *dst = ag_fb + (vy + py) * AG_W + vx;

            for (int px = 0; px < vw; ++px) {
                const unsigned *buf = (px < split_px) ? src_buf : proc_buf;
                int xi0 = sx_i[px];
                int xf  = sx_f[px];
                int xi1 = xi0 + 1 < w ? xi0 + 1 : w - 1;
                int ixf = 256 - xf;

                unsigned p00 = buf[yi0 * w + xi0];
                unsigned p10 = buf[yi0 * w + xi1];
                unsigned p01 = buf[yi1 * w + xi0];
                unsigned p11 = buf[yi1 * w + xi1];

                int r0 = (((int)((p00 >> 16) & 255u) * ixf) + ((int)((p10 >> 16) & 255u) * xf)) >> 8;
                int g0 = (((int)((p00 >> 8)  & 255u) * ixf) + ((int)((p10 >> 8)  & 255u) * xf)) >> 8;
                int b0 = (((int)( p00        & 255u) * ixf) + ((int)( p10        & 255u) * xf)) >> 8;

                int r1 = (((int)((p01 >> 16) & 255u) * ixf) + ((int)((p11 >> 16) & 255u) * xf)) >> 8;
                int g1 = (((int)((p01 >> 8)  & 255u) * ixf) + ((int)((p11 >> 8)  & 255u) * xf)) >> 8;
                int b1 = (((int)( p01        & 255u) * ixf) + ((int)( p11        & 255u) * xf)) >> 8;

                int r = (r0 * iyf + r1 * yf) >> 8;
                int g = (g0 * iyf + g1 * yf) >> 8;
                int b = (b0 * iyf + b1 * yf) >> 8;
                dst[px] = ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
            }
        }
    }

    /* Split Before/After divider overlay */
    if (split_view) {
        int sx = vx + split_px;
        ag_rect(sx - 1, vy, 1, vh, 0x0b0f17u);
        ag_rect(sx,     vy, 1, vh, 0xffffffu);
        ag_rect(sx + 1, vy, 1, vh, AG_ACCENT);
        /* Center handle knob */
        int cy = vy + vh / 2;
        ag_fill_circle(sx, cy, 6, AG_PANEL);
        ag_circle(sx, cy, 6, 0xffffffu);
        ag_px(sx - 2, cy, 0xffffffu);
        ag_px(sx - 1, cy - 1, 0xffffffu);
        ag_px(sx - 1, cy + 1, 0xffffffu);
        ag_px(sx + 2, cy, 0xffffffu);
        ag_px(sx + 1, cy - 1, 0xffffffu);
        ag_px(sx + 1, cy + 1, 0xffffffu);

        if (split_px >= 48) {
            ag_rect_a(vx + 5, vy + 5, 42, 13, 0x0b0f17u, 190);
            ag_frame(vx + 5, vy + 5, 42, 13, AG_BORDER2);
            ag_text(vx + 8, vy + 8, "BEFORE", AG_TEXT);
        }
        if (vw - split_px >= 44) {
            ag_rect_a(vx + vw - 42, vy + 5, 37, 13, 0x0b0f17u, 190);
            ag_frame(vx + vw - 42, vy + 5, 37, 13, AG_ACCENT);
            ag_text(vx + vw - 39, vy + 8, "AFTER", AG_ACCENT);
        }
    }
}

/* Render live additive RGB + Luminance histogram in the right sidebar */
static void render_histogram(int hx, int hy, int hw, int hh) {
    ag_panel(hx, hy, hw, hh, AG_WELL, AG_BORDER);

    int px0 = hx + 2;
    int py0 = hy + 2;
    int pw = hw - 4; /* 156 */
    int ph = hh - 4; /* 88 */
    if (pw <= 0 || ph <= 0) return;

    /* Subtle quarter-tone & mid-height reference gridlines */
    ag_rect(px0 + pw / 4,     py0, 1, ph, 0x161d2bu);
    ag_rect(px0 + pw / 2,     py0, 1, ph, 0x1c2538u);
    ag_rect(px0 + (pw * 3)/4, py0, 1, ph, 0x161d2bu);
    ag_rect(px0, py0 + ph / 2, pw, 1, 0x141b28u);

    /* Pool 256 bins into pw columns */
    unsigned col_r[160], col_g[160], col_b[160], col_l[160];
    unsigned peak = 1u;
    unsigned full_peak = 1u;
    for (int i = 0; i < pw; ++i) {
        int b0 = (i * 256) / pw;
        int b1 = ((i + 1) * 256) / pw;
        if (b1 <= b0) b1 = b0 + 1;
        unsigned sr = 0, sg = 0, sb = 0, sl = 0;
        for (int b = b0; b < b1; ++b) {
            sr += hist_r[b];
            sg += hist_g[b];
            sb += hist_b[b];
            sl += hist_l[b];
        }
        unsigned span = (unsigned)(b1 - b0);
        col_r[i] = sr / span;
        col_g[i] = sg / span;
        col_b[i] = sb / span;
        col_l[i] = sl / span;

        unsigned m = col_r[i];
        if (col_g[i] > m) m = col_g[i];
        if (col_b[i] > m) m = col_b[i];
        if (m > full_peak) full_peak = m;
        /* Ignore extreme 0/255 clipping bins when picking peak so midtones stay readable */
        if (i >= 3 && i < pw - 3 && m > peak) peak = m;
    }
    if (peak < 8u) peak = full_peak;
    if (peak == 0u) peak = 1u;

    int prev_r = 0, prev_g = 0, prev_b = 0;
    for (int i = 0; i < pw; ++i) {
        int hr = (int)((col_r[i] * (unsigned)(ph - 2)) / peak);
        int hg = (int)((col_g[i] * (unsigned)(ph - 2)) / peak);
        int hb = (int)((col_b[i] * (unsigned)(ph - 2)) / peak);
        int hl = (int)((col_l[i] * (unsigned)(ph - 2)) / peak);
        hr = ag_clamp(hr, 0, ph - 1);
        hg = ag_clamp(hg, 0, ph - 1);
        hb = ag_clamp(hb, 0, ph - 1);
        hl = ag_clamp(hl, 0, ph - 1);

        int hmax = hr;
        if (hg > hmax) hmax = hg;
        if (hb > hmax) hmax = hb;
        if (hl > hmax) hmax = hl;

        int x = px0 + i;
        for (int j = 0; j < hmax; ++j) {
            int y = py0 + ph - 1 - j;
            unsigned base = ag_fb[y * AG_W + x];
            int rr = (int)((base >> 16) & 255u);
            int gg = (int)((base >> 8) & 255u);
            int bb = (int)(base & 255u);
            if (j < hl) { rr += 18; gg += 22; bb += 30; }
            if (j < hr) { rr += 165; gg += 20; bb += 20; }
            if (j < hg) { rr += 20; gg += 155; bb += 36; }
            if (j < hb) { rr += 26; gg += 74; bb += 195; }
            ag_fb[y * AG_W + x] = ag_rgb(rr, gg, bb);
        }

        /* Crisp top curve outlines for R, G, B channels */
        if (i == 0) { prev_r = hr; prev_g = hg; prev_b = hb; }
        int yr0 = py0 + ph - 1 - ag_max(hr, prev_r);
        int yr1 = py0 + ph - 1 - ag_min(hr, prev_r);
        for (int y = yr0; y <= yr1; ++y) ag_px(x, y, 0xf87171u);

        int yg0 = py0 + ph - 1 - ag_max(hg, prev_g);
        int yg1 = py0 + ph - 1 - ag_min(hg, prev_g);
        for (int y = yg0; y <= yg1; ++y) ag_px(x, y, 0x4ade80u);

        int yb0 = py0 + ph - 1 - ag_max(hb, prev_b);
        int yb1 = py0 + ph - 1 - ag_min(hb, prev_b);
        for (int y = yb0; y <= yb1; ++y) ag_px(x, y, 0x60a5fau);

        prev_r = hr; prev_g = hg; prev_b = hb;
    }

    /* Live mean R/G/B/Luma & clip readout right below histogram */
    int sy = hy + hh + 5;
    ag_text(hx + 1, sy, "AVG", AG_MUTED);
    ag_text(hx + 24, sy, "R", 0xf87171u);
    ag_text_int(hx + 31, sy, stat_r, AG_TEXT);
    ag_text(hx + 56, sy, "G", 0x4ade80u);
    ag_text_int(hx + 63, sy, stat_g, AG_TEXT);
    ag_text(hx + 88, sy, "B", 0x60a5fau);
    ag_text_int(hx + 95, sy, stat_b, AG_TEXT);
    ag_text(hx + 120, sy, "L", AG_TEXT);
    ag_text_int(hx + 127, sy, stat_l, AG_ACCENT);

    int sy2 = sy + 12;
    ag_text(hx + 1, sy2, "CLIP", AG_MUTED);
    char cbuf[16];
    str_clear(cbuf, (int)sizeof(cbuf));
    str_cat_int(cbuf, (int)sizeof(cbuf), stat_clip);
    str_cat(cbuf, (int)sizeof(cbuf), "%");
    ag_text(hx + 29, sy2, cbuf, stat_clip > 15 ? AG_WARN : AG_OK);

    /* Legend tags on right side of row 2 */
    ag_rect(hx + 72, sy2 + 1, 5, 5, 0xf87171u);
    ag_text(hx + 79, sy2, "R", AG_MUTED);
    ag_rect(hx + 92, sy2 + 1, 5, 5, 0x4ade80u);
    ag_text(hx + 99, sy2, "G", AG_MUTED);
    ag_rect(hx + 112, sy2 + 1, 5, 5, 0x60a5fau);
    ag_text(hx + 119, sy2, "B", AG_MUTED);
    ag_rect(hx + 132, sy2 + 1, 5, 5, AG_TEXT);
    ag_text(hx + 139, sy2, "L", AG_MUTED);
}

/* Build active badge & filter pipeline summary strings */
static void build_pipeline_summary(char *out, int cap) {
    str_clear(out, cap);
    int any = 0;
    static const char *const short_names[5] = { "Exp", "Con", "Sat", "Wrm", "Vig" };
    for (int i = 0; i < 5; ++i) {
        if (sliders[i] != 0) {
            if (any) str_cat(out, cap, " ");
            str_cat(out, cap, short_names[i]);
            str_cat_signed(out, cap, sliders[i]);
            any = 1;
        }
    }
    if (color_fx != FX_NONE) {
        if (any) str_cat(out, cap, " ");
        if (color_fx == FX_GRAY) str_cat(out, cap, "Gray");
        else if (color_fx == FX_SEPIA) str_cat(out, cap, "Sepia");
        else if (color_fx == FX_INVERT) str_cat(out, cap, "Invert");
        any = 1;
    }
    if (spatial_fx != SP_NONE) {
        if (any) str_cat(out, cap, " ");
        if (spatial_fx == SP_BLUR) str_cat(out, cap, "Blur3x3");
        else if (spatial_fx == SP_SHARPEN) str_cat(out, cap, "Sharpen3x3");
        else if (spatial_fx == SP_EDGE) str_cat(out, cap, "Sobel");
        any = 1;
    }
    if (!any) str_cat(out, cap, "Original (ungraded)");
}

/* Draw complete 640x360 studio interface and handle mouse click hit-testing.
 * Sets *dirty_out if image reprocessing is needed, *redraw_out if UI changed,
 * and *need_save_out if Save was clicked. */
static void draw_and_interact(int clicked, int mx, int my,
                              int *dirty_out, int *redraw_out, int *need_save_out) {
    int dirty = 0;
    int redraw = 0;
    *need_save_out = 0;

    ag_clear(AG_BG);

    /* Top studio bar */
    char sub[80];
    str_clear(sub, (int)sizeof(sub));
    str_cat_int(sub, (int)sizeof(sub), img_w);
    str_cat(sub, (int)sizeof(sub), "x");
    str_cat_int(sub, (int)sizeof(sub), img_h);
    str_cat(sub, (int)sizeof(sub), " ");
    str_cat(sub, (int)sizeof(sub), source_label);
    if (rot_deg != 0) {
        str_cat(sub, (int)sizeof(sub), " [");
        str_cat_int(sub, (int)sizeof(sub), rot_deg);
        str_cat(sub, (int)sizeof(sub), "d]");
    }

    char badge[32];
    if (split_view) ag_scpy(badge, "SPLIT VIEW", (int)sizeof(badge));
    else if (color_fx == FX_SEPIA && spatial_fx == SP_SHARPEN) ag_scpy(badge, "SEPIA+SHARP", (int)sizeof(badge));
    else if (spatial_fx == SP_EDGE) ag_scpy(badge, "SOBEL EDGE", (int)sizeof(badge));
    else if (color_fx == FX_GRAY) ag_scpy(badge, "MONOCHROME", (int)sizeof(badge));
    else if (color_fx == FX_SEPIA) ag_scpy(badge, "SEPIA TONE", (int)sizeof(badge));
    else if (color_fx == FX_INVERT) ag_scpy(badge, "INVERTED", (int)sizeof(badge));
    else if (spatial_fx == SP_BLUR) ag_scpy(badge, "BOX BLUR", (int)sizeof(badge));
    else if (spatial_fx == SP_SHARPEN) ag_scpy(badge, "SHARPEN", (int)sizeof(badge));
    else ag_scpy(badge, "COLOR STUDIO", (int)sizeof(badge));

    ag_topbar("PHOTOCRAFT", sub, badge);

    /* ---------------- LEFT PANEL: File, Filters, Transforms, Compare ---------------- */
    ag_rect(0, WORK_Y, LEFT_W, WORK_H, AG_PANEL);
    ag_rect(LEFT_W - 1, WORK_Y, 1, WORK_H, AG_BORDER);

    ag_text(6, 29, "FILE & SOURCE", AG_ACCENT);
    if (ag_button(6, 39, 60, 18, "Open(o)", 0, AG_ACCENT, clicked, mx, my)) {
        if (action_open_bmp()) dirty = 1;
        redraw = 1;
    }
    if (ag_button(70, 39, 60, 18, "Save(s)", 0, AG_OK, clicked, mx, my)) {
        *need_save_out = 1;
    }
    if (ag_button(6, 60, 60, 17, "Demo(d)", 0, AG_ACCENT, clicked, mx, my)) {
        load_demo_scene();
        set_status("Generated Sunset Demo photo");
        dirty = 1;
    }
    if (ag_button(70, 60, 60, 17, "Reset(r)", 0, AG_DANGER, clicked, mx, my)) {
        reset_all();
        set_status("Reset all adjustments & transforms");
        dirty = 1;
    }

    ag_rect(6, 82, LEFT_W - 13, 1, AG_BORDER);
    ag_text(6, 86, "COLOR FILTERS", AG_ACCENT);
    if (ag_button(6, 97, 60, 20, "Original", color_fx == FX_NONE, AG_ACCENT, clicked, mx, my)) {
        color_fx = FX_NONE;
        set_status("Color filter: Original");
        dirty = 1;
    }
    if (ag_button(70, 97, 60, 20, "Gray(g)", color_fx == FX_GRAY, AG_ACCENT, clicked, mx, my)) {
        color_fx = (color_fx == FX_GRAY) ? FX_NONE : FX_GRAY;
        set_status(color_fx == FX_GRAY ? "Filter: Grayscale" : "Color filter: Original");
        dirty = 1;
    }
    if (ag_button(6, 121, 60, 20, "Sepia(p)", color_fx == FX_SEPIA, AG_WARN, clicked, mx, my)) {
        color_fx = (color_fx == FX_SEPIA) ? FX_NONE : FX_SEPIA;
        set_status(color_fx == FX_SEPIA ? "Filter: Sepia Tone" : "Color filter: Original");
        dirty = 1;
    }
    if (ag_button(70, 121, 60, 20, "Invert(i)", color_fx == FX_INVERT, AG_ACCENT2, clicked, mx, my)) {
        color_fx = (color_fx == FX_INVERT) ? FX_NONE : FX_INVERT;
        set_status(color_fx == FX_INVERT ? "Filter: Invert Colors" : "Color filter: Original");
        dirty = 1;
    }

    ag_rect(6, 146, LEFT_W - 13, 1, AG_BORDER);
    ag_text(6, 151, "3x3 CONVOLUTION", AG_ACCENT2);
    if (ag_button(6, 162, 60, 20, "None", spatial_fx == SP_NONE, AG_ACCENT2, clicked, mx, my)) {
        spatial_fx = SP_NONE;
        set_status("Spatial filter: None");
        dirty = 1;
    }
    if (ag_button(70, 162, 60, 20, "Blur(u)", spatial_fx == SP_BLUR, AG_ACCENT2, clicked, mx, my)) {
        spatial_fx = (spatial_fx == SP_BLUR) ? SP_NONE : SP_BLUR;
        set_status(spatial_fx == SP_BLUR ? "Filter: 3x3 Box Blur" : "Spatial filter: None");
        dirty = 1;
    }
    if (ag_button(6, 186, 60, 20, "Sharp(k)", spatial_fx == SP_SHARPEN, AG_ACCENT2, clicked, mx, my)) {
        spatial_fx = (spatial_fx == SP_SHARPEN) ? SP_NONE : SP_SHARPEN;
        set_status(spatial_fx == SP_SHARPEN ? "Filter: 3x3 Sharpen" : "Spatial filter: None");
        dirty = 1;
    }
    if (ag_button(70, 186, 60, 20, "Edge(e)", spatial_fx == SP_EDGE, AG_ACCENT2, clicked, mx, my)) {
        spatial_fx = (spatial_fx == SP_EDGE) ? SP_NONE : SP_EDGE;
        set_status(spatial_fx == SP_EDGE ? "Filter: Sobel Edge Detect" : "Spatial filter: None");
        dirty = 1;
    }

    ag_rect(6, 211, LEFT_W - 13, 1, AG_BORDER);
    ag_text(6, 216, "TRANSFORMS", AG_OK);
    if (ag_button(6, 227, 60, 20, "FlipH(h)", 0, AG_OK, clicked, mx, my)) {
        transform_flip_h();
        set_status("Transform: Flip Horizontal");
        dirty = 1;
    }
    if (ag_button(70, 227, 60, 20, "FlipV(v)", 0, AG_OK, clicked, mx, my)) {
        transform_flip_v();
        set_status("Transform: Flip Vertical");
        dirty = 1;
    }
    if (ag_button(6, 251, 124, 20, "Rotate 90 CW (t)", 0, AG_OK, clicked, mx, my)) {
        transform_rotate_90();
        set_status("Transform: Rotate 90 CW");
        dirty = 1;
    }

    ag_rect(6, 276, LEFT_W - 13, 1, AG_BORDER);
    ag_text(6, 281, "COMPARISON", AG_WARN);
    if (ag_button(6, 292, 124, 20, "Before/After (b)", split_view, AG_WARN, clicked, mx, my)) {
        split_view = !split_view;
        set_status(split_view ? "Split Before/After ON (click photo to move)" : "Split Before/After OFF");
        redraw = 1;
    }
    ag_text_clip(6, 318, LEFT_W - 12,
                 split_view ? "Click img or [ ]" : "1-5 sel  -/+ adj", AG_MUTED);
    ag_text_clip(6, 329, LEFT_W - 12, "0 zero   q quit", AG_MUTED);

    /* ---------------- CENTER PANEL: Photo Viewport & Quick Presets ---------------- */
    ag_rect(CENTER_X, WORK_Y, CENTER_W, WORK_H, AG_WELL);

    /* Top pipeline summary inside center well */
    char pipe_str[96];
    build_pipeline_summary(pipe_str, (int)sizeof(pipe_str));
    ag_rect(CENTER_X, WORK_Y, CENTER_W, 18, 0x0f1520u);
    ag_rect(CENTER_X, WORK_Y + 18, CENTER_W, 1, AG_BORDER);
    ag_text_clip(CENTER_X + 6, WORK_Y + 6, CENTER_W - 12, pipe_str, AG_MUTED);

    /* Compute photo viewport dimensions (320x240 landscape, 180x240 portrait) */
    int vw = (img_w >= img_h) ? 320 : 180;
    int vh = 240;
    int vx = CENTER_X + (CENTER_W - vw) / 2;
    int vy = WORK_Y + 28; /* y = 52 .. 291 */

    if (clicked && ag_hit(mx, my, vx, vy, vw, vh)) {
        if (split_view) {
            int np = ((mx - vx) * 100) / vw;
            split_pos = ag_clamp(np, 5, 95);
            redraw = 1;
        } else {
            /* Eyedropper pixel sampler in normal view */
            int ix = ag_clamp(((mx - vx) * img_w) / vw, 0, img_w - 1);
            int iy = ag_clamp(((my - vy) * img_h) / vh, 0, img_h - 1);
            unsigned px = proc_buf[iy * img_w + ix];
            char msg[96];
            str_clear(msg, (int)sizeof(msg));
            str_cat(msg, (int)sizeof(msg), "Sample (");
            str_cat_int(msg, (int)sizeof(msg), ix);
            str_cat(msg, (int)sizeof(msg), ",");
            str_cat_int(msg, (int)sizeof(msg), iy);
            str_cat(msg, (int)sizeof(msg), ") RGB(");
            str_cat_int(msg, (int)sizeof(msg), (long)((px >> 16) & 255u));
            str_cat(msg, (int)sizeof(msg), ",");
            str_cat_int(msg, (int)sizeof(msg), (long)((px >> 8) & 255u));
            str_cat(msg, (int)sizeof(msg), ",");
            str_cat_int(msg, (int)sizeof(msg), (long)(px & 255u));
            str_cat(msg, (int)sizeof(msg), ")");
            set_status(msg);
            redraw = 1;
        }
    }

    render_viewport_photo(vx, vy, vw, vh);

    /* Bottom studio quick-grade presets strip inside center well */
    int py = WORK_Y + WORK_H - 28; /* y = 314 */
    ag_text(CENTER_X + 7, py - 10, "LOOK PRESETS", AG_MUTED);
    if (ag_button(CENTER_X + 6, py, 76, 19, "Vivid", 0, AG_ACCENT, clicked, mx, my)) {
        sliders[0] = 6; sliders[1] = 22; sliders[2] = 38; sliders[3] = 10; sliders[4] = 18;
        color_fx = FX_NONE; spatial_fx = SP_SHARPEN;
        set_status("Preset: Vivid Landscape");
        dirty = 1;
    }
    if (ag_button(CENTER_X + 87, py, 76, 19, "Golden", 0, AG_WARN, clicked, mx, my)) {
        sliders[0] = 10; sliders[1] = 18; sliders[2] = 24; sliders[3] = 48; sliders[4] = 28;
        color_fx = FX_NONE; spatial_fx = SP_NONE;
        set_status("Preset: Golden Hour");
        dirty = 1;
    }
    if (ag_button(CENTER_X + 168, py, 76, 19, "Noir", 0, AG_TEXT, clicked, mx, my)) {
        sliders[0] = -4; sliders[1] = 42; sliders[2] = 0; sliders[3] = 0; sliders[4] = 52;
        color_fx = FX_GRAY; spatial_fx = SP_SHARPEN;
        set_status("Preset: High-Contrast Noir");
        dirty = 1;
    }
    if (ag_button(CENTER_X + 249, py, 76, 19, "Vintage", 0, AG_ACCENT2, clicked, mx, my)) {
        sliders[0] = 4; sliders[1] = 16; sliders[2] = -20; sliders[3] = 24; sliders[4] = 40;
        color_fx = FX_SEPIA; spatial_fx = SP_NONE;
        set_status("Preset: Vintage Sepia");
        dirty = 1;
    }

    /* ---------------- RIGHT PANEL: Color Grading Sliders & Live RGB Histogram ---------------- */
    ag_rect(RIGHT_X, WORK_Y, RIGHT_W, WORK_H, AG_PANEL);
    ag_rect(RIGHT_X, WORK_Y, 1, WORK_H, AG_BORDER);

    ag_text(RIGHT_X + 6, 29, "COLOR GRADING", AG_ACCENT);
    ag_text(RIGHT_X + 114, 29, "Tab/-/+", AG_MUTED);

    for (int i = 0; i < 5; ++i) {
        int sres = pc_slider(RIGHT_X + 6, 41 + i * 25, 160, 21, i, clicked, mx, my);
        if (sres > 0) {
            char msg[96];
            str_clear(msg, (int)sizeof(msg));
            str_cat(msg, (int)sizeof(msg), slider_names[i]);
            str_cat(msg, (int)sizeof(msg), ": ");
            if (slider_min[i] < 0) str_cat_signed(msg, (int)sizeof(msg), sliders[i]);
            else str_cat_int(msg, (int)sizeof(msg), sliders[i]);
            set_status(msg);
            redraw = 1;
            if (sres == 2) dirty = 1;
        }
    }

    /* Fine nudge buttons for currently selected slider */
    if (ag_button(RIGHT_X + 6, 168, 50, 17, "-5", 0, AG_ACCENT, clicked, mx, my)) {
        sliders[sel_slider] = ag_clamp(sliders[sel_slider] - 5,
                                       slider_min[sel_slider], slider_max[sel_slider]);
        char msg[64];
        str_clear(msg, (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), slider_names[sel_slider]);
        str_cat(msg, (int)sizeof(msg), ": ");
        if (slider_min[sel_slider] < 0) str_cat_signed(msg, (int)sizeof(msg), sliders[sel_slider]);
        else str_cat_int(msg, (int)sizeof(msg), sliders[sel_slider]);
        set_status(msg);
        dirty = 1;
    }
    if (ag_button(RIGHT_X + 61, 168, 50, 17, "Zero", 0, AG_MUTED, clicked, mx, my)) {
        sliders[sel_slider] = 0;
        char msg[64];
        str_clear(msg, (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), "Zeroed ");
        str_cat(msg, (int)sizeof(msg), slider_names[sel_slider]);
        set_status(msg);
        dirty = 1;
    }
    if (ag_button(RIGHT_X + 116, 168, 50, 17, "+5", 0, AG_ACCENT, clicked, mx, my)) {
        sliders[sel_slider] = ag_clamp(sliders[sel_slider] + 5,
                                       slider_min[sel_slider], slider_max[sel_slider]);
        char msg[64];
        str_clear(msg, (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), slider_names[sel_slider]);
        str_cat(msg, (int)sizeof(msg), ": ");
        if (slider_min[sel_slider] < 0) str_cat_signed(msg, (int)sizeof(msg), sliders[sel_slider]);
        else str_cat_int(msg, (int)sizeof(msg), sliders[sel_slider]);
        set_status(msg);
        dirty = 1;
    }

    ag_rect(RIGHT_X + 6, 190, RIGHT_W - 12, 1, AG_BORDER);
    ag_text(RIGHT_X + 6, 195, "LIVE RGB HISTOGRAM", AG_TEXT);
    render_histogram(RIGHT_X + 6, 206, 160, 102);

    /* Bottom status bar */
    char r_hint[40];
    str_clear(r_hint, (int)sizeof(r_hint));
    str_cat(r_hint, (int)sizeof(r_hint), slider_names[sel_slider]);
    str_cat(r_hint, (int)sizeof(r_hint), " | q/Esc:Quit");
    ag_statusbar(status_msg, r_hint);

    *dirty_out = dirty;
    *redraw_out = redraw || dirty;
}

/* Handle a single ASCII key event. Returns:
 *  0: no change, 1: state changed (needs reprocess/redraw),
 *  2: save requested, -1: quit requested */
static int handle_key(int k, int *dirty_out) {
    *dirty_out = 0;
    if (k == 'q' || k == 'Q' || k == 27) return -1;

    if (k >= '1' && k <= '5') {
        sel_slider = k - '1';
        char msg[64];
        str_clear(msg, (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), "Selected slider: ");
        str_cat(msg, (int)sizeof(msg), slider_names[sel_slider]);
        set_status(msg);
        return 1;
    }
    if (k == '\t') {
        sel_slider = (sel_slider + 1) % 5;
        char msg[64];
        str_clear(msg, (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), "Selected slider: ");
        str_cat(msg, (int)sizeof(msg), slider_names[sel_slider]);
        set_status(msg);
        return 1;
    }
    if (k == '-' || k == '_' || k == '=' || k == '+') {
        int step = (k == '_' || k == '+') ? 10 : 5;
        int delta = (k == '-' || k == '_') ? -step : step;
        int nv = ag_clamp(sliders[sel_slider] + delta,
                          slider_min[sel_slider], slider_max[sel_slider]);
        sliders[sel_slider] = nv;
        char msg[64];
        str_clear(msg, (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), slider_names[sel_slider]);
        str_cat(msg, (int)sizeof(msg), ": ");
        if (slider_min[sel_slider] < 0) str_cat_signed(msg, (int)sizeof(msg), nv);
        else str_cat_int(msg, (int)sizeof(msg), nv);
        set_status(msg);
        *dirty_out = 1;
        return 1;
    }
    if (k == '0') {
        sliders[sel_slider] = 0;
        char msg[64];
        str_clear(msg, (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), "Zeroed ");
        str_cat(msg, (int)sizeof(msg), slider_names[sel_slider]);
        set_status(msg);
        *dirty_out = 1;
        return 1;
    }
    if (k == 'r' || k == 'R') {
        reset_all();
        set_status("Reset all adjustments & transforms");
        *dirty_out = 1;
        return 1;
    }
    if (k == 'g' || k == 'G') {
        color_fx = (color_fx == FX_GRAY) ? FX_NONE : FX_GRAY;
        set_status(color_fx == FX_GRAY ? "Filter: Grayscale" : "Color filter: Original");
        *dirty_out = 1;
        return 1;
    }
    if (k == 'p' || k == 'P') {
        color_fx = (color_fx == FX_SEPIA) ? FX_NONE : FX_SEPIA;
        set_status(color_fx == FX_SEPIA ? "Filter: Sepia Tone" : "Color filter: Original");
        *dirty_out = 1;
        return 1;
    }
    if (k == 'i' || k == 'I') {
        color_fx = (color_fx == FX_INVERT) ? FX_NONE : FX_INVERT;
        set_status(color_fx == FX_INVERT ? "Filter: Invert Colors" : "Color filter: Original");
        *dirty_out = 1;
        return 1;
    }
    if (k == 'u' || k == 'U') {
        spatial_fx = (spatial_fx == SP_BLUR) ? SP_NONE : SP_BLUR;
        set_status(spatial_fx == SP_BLUR ? "Filter: 3x3 Box Blur" : "Spatial filter: None");
        *dirty_out = 1;
        return 1;
    }
    if (k == 'k' || k == 'K') {
        spatial_fx = (spatial_fx == SP_SHARPEN) ? SP_NONE : SP_SHARPEN;
        set_status(spatial_fx == SP_SHARPEN ? "Filter: 3x3 Sharpen" : "Spatial filter: None");
        *dirty_out = 1;
        return 1;
    }
    if (k == 'e' || k == 'E') {
        spatial_fx = (spatial_fx == SP_EDGE) ? SP_NONE : SP_EDGE;
        set_status(spatial_fx == SP_EDGE ? "Filter: Sobel Edge Detect" : "Spatial filter: None");
        *dirty_out = 1;
        return 1;
    }
    if (k == 'h' || k == 'H') {
        transform_flip_h();
        set_status("Transform: Flip Horizontal");
        *dirty_out = 1;
        return 1;
    }
    if (k == 'v' || k == 'V') {
        transform_flip_v();
        set_status("Transform: Flip Vertical");
        *dirty_out = 1;
        return 1;
    }
    if (k == 't' || k == 'T') {
        transform_rotate_90();
        set_status("Transform: Rotate 90 CW");
        *dirty_out = 1;
        return 1;
    }
    if (k == 'b' || k == 'B') {
        split_view = !split_view;
        set_status(split_view ? "Split Before/After ON (click photo or [ ])"
                              : "Split Before/After OFF");
        return 1;
    }
    if (k == '[' || k == ']') {
        split_view = 1;
        split_pos = ag_clamp(split_pos + (k == '[' ? -10 : 10), 5, 95);
        return 1;
    }
    if (k == 's' || k == 'S') {
        return 2;
    }
    if (k == 'o' || k == 'O') {
        if (action_open_bmp()) *dirty_out = 1;
        return 1;
    }
    if (k == 'd' || k == 'D') {
        load_demo_scene();
        set_status("Generated Sunset Demo photo");
        *dirty_out = 1;
        return 1;
    }
    return 0;
}

static int alloc_image_buffers(void) {
    unsigned bytes = (unsigned)IMG_PIX * 4u;
    orig_buf = (unsigned *)vibe_alloc(bytes);
    src_buf  = (unsigned *)vibe_alloc(bytes);
    work_buf = (unsigned *)vibe_alloc(bytes);
    proc_buf = (unsigned *)vibe_alloc(bytes);
    if (!orig_buf || !src_buf || !work_buf || !proc_buf) return -VIBE_ENOMEM;
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "PhotoCraft - VibeOS Photo Editor & Color Grading Studio (640x360)\n"
        "Usage:\n"
        "  photocraft [image.bmp]   Launch studio (loads BMP or Sunset Demo)\n"
        "  photocraft --self-test   Run headless pipeline test & export BMP\n"
        "  photocraft --help        Show this help message\n"
        "\n"
        "Controls:\n"
        "  1-5 / Tab  Select slider (Exposure, Contrast, Saturate, Warmth, Vignette)\n"
        "  -/+ or _/+ Adjust selected slider (-5/+5 or -10/+10), 0 zeroes slider\n"
        "  g / p / i  Toggle Grayscale / Sepia / Invert color filter\n"
        "  u / k / e  Toggle 3x3 Box Blur / 3x3 Sharpen / Sobel Edge Detect\n"
        "  h / v / t  Flip Horizontal / Flip Vertical / Rotate 90 CW\n"
        "  b / [ ]    Toggle Split Before/After view & move split divider\n"
        "  o / s / d  Open BMP / Save BMP (/home/user/photocraft.bmp) / Demo photo\n"
        "  r / q/Esc  Reset all / Quit\n"
    );
}

/* Headless CLI self-test:
 * Generates Sunset demo photo, applies Contrast + Sepia + Sharpen,
 * saves /home/user/photocraft-test.bmp, verifies output, prints "photocraft: OK". */
static int run_self_test(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) { vibe_print("photocraft: alloc fb failed\n"); return 1; }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) { vibe_print("photocraft: alloc scratch failed\n"); return 1; }
    }
    if (alloc_image_buffers() < 0) {
        vibe_print("photocraft: alloc image buffers failed\n");
        return 1;
    }

    load_demo_scene();
    sliders[1] = 35;         /* Contrast +35 */
    color_fx = FX_SEPIA;     /* Sepia tone */
    spatial_fx = SP_SHARPEN; /* 3x3 Sharpen */
    process_image();

    /* Sanity check: verify pixels changed and histogram covers entire image */
    int diffs = 0;
    for (int i = 0; i < IMG_PIX; ++i) {
        if (proc_buf[i] != src_buf[i]) ++diffs;
    }
    unsigned hsum = 0;
    for (int i = 0; i < 256; ++i) hsum += hist_l[i];
    if (diffs < IMG_PIX / 2 || hsum != (unsigned)IMG_PIX) {
        vibe_print("photocraft: pipeline verification failed\n");
        return 1;
    }

    const char *test_path = "/home/user/photocraft-test.bmp";
    long rc = save_bmp_exact(test_path);
    if (rc < 54 && rc != -VIBE_EEXIST) {
        vibe_print("photocraft: save failed\n");
        return 1;
    }
    /* Verify the saved BMP is readable and valid 24-bit BMP */
    if (ag_load_bmp_24(test_path, work_buf, IMG_W, IMG_H) < 54) {
        vibe_print("photocraft: BMP readback failed\n");
        return 1;
    }

    vibe_print("photocraft: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc >= 2) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
    }

    if (ag_init() < 0) {
        vibe_print("photocraft: canvas init failed\n");
        return 1;
    }
    if (alloc_image_buffers() < 0) {
        vibe_print("photocraft: out of memory\n");
        return 1;
    }

    last_saved_path[0] = 0;
    arg_open_path[0] = 0;
    load_demo_scene();
    set_status("Ready - click sliders/filters or press 1-5, -/+, b, s, o");

    if (argc >= 2 && argv[1][0] && argv[1][0] != '-') {
        ag_scpy(arg_open_path, argv[1], (int)sizeof(arg_open_path));
        if (!try_load_bmp(argv[1])) {
            set_status("Could not load BMP arg; showing Sunset Demo");
        }
    }

    int dirty = 1;
    int need_redraw = 1;

    for (;;) {
        if (dirty) {
            process_image();
            dirty = 0;
            need_redraw = 1;
        }

        if (need_redraw) {
            int d_ign = 0, r_ign = 0, save_req = 0;
            draw_and_interact(0, -1, -1, &d_ign, &r_ign, &save_req);
            if (ag_present() < 0) break;
            need_redraw = 0;
        }

        /* Drain keyboard input */
        int quit = 0;
        int want_save = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            int k_dirty = 0;
            int res = handle_key((int)k, &k_dirty);
            if (res < 0) { quit = 1; break; }
            if (res == 2) want_save = 1;
            if (res == 1) need_redraw = 1;
            if (k_dirty) dirty = 1;
        }
        if (quit) break;

        /* Drain mouse click input */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            int c_dirty = 0, c_redraw = 0, save_req = 0;
            draw_and_interact(1, mx, my, &c_dirty, &c_redraw, &save_req);
            if (c_dirty) dirty = 1;
            if (c_redraw) need_redraw = 1;
            if (save_req) want_save = 1;
        }
        if (quit) break;

        if (want_save) {
            if (dirty) {
                process_image();
                dirty = 0;
            }
            action_save_bmp();
            need_redraw = 1;
        }

        if (!dirty && !need_redraw) {
            vibe_sleep(16);
        }
    }

    return 0;
}
