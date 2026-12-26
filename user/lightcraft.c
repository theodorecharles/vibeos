/* LightCraft — 2D Real-Time Raycast Lighting, Soft Shadows & Cinematic Studio
 * Native x86-64 ELF64 graphical application for VibeOS (640x360, pure integer math).
 * Zero host libc; uses art_gfx.h and vibe_util.h directly. */

#include "art_gfx.h"
#include "vibe_util.h"

/* Stage geometry: 220x154 internal render scaled 2x into 440x308 viewport */
#define RW 220
#define RH 154
#define RPIX (RW * RH)

#define STAGE_X 6
#define STAGE_Y 29
#define STAGE_W (RW * 2) /* 440 */
#define STAGE_H (RH * 2) /* 308 */

#define PANEL_X 452
#define PANEL_Y 28
#define PANEL_W 183
#define PANEL_H 310

#define MAX_LIGHTS 4
#define MAX_CIRCLES 12
#define MAX_POLYS 12
#define MAX_POLY_VERTS 4
#define NUM_PRESETS 4

#define MIN_RADIUS 40
#define MAX_RADIUS 220
#define SQRT_LUT_MAX (MAX_RADIUS * MAX_RADIUS) /* 48400 */
#define SOFT_LR 4

typedef struct {
    int cx, cy, r;
    int material; /* 0 = architectural stone, 1 = optical crystal */
} CircleObs;

typedef struct {
    int n; /* 3 or 4 vertices in screen-CW order */
    int vx[MAX_POLY_VERTS];
    int vy[MAX_POLY_VERTS];
    int minx, miny, maxx, maxy;
    int material; /* 0 = architectural wall, 1 = crystal prism */
} PolyObs;

typedef struct {
    const char *name;
    unsigned rgb;
    int cr, cg, cb;
    int x, y;
    int ox, oy;
    int orx, ory;
    int phase; /* degrees * 256 */
    int speed; /* phase units per second */
    int radius;
    int intensity;
    int on;
    int orbit;
} Light;

typedef struct {
    int ux, uy;
    int cr, dc;
    int obs_code;
} ActiveCircle;

typedef struct {
    int ax, ay;
    int bx, by;
    int cross_ab;
    int dA, dB;
    int max_pen;
    int obs_code;
} ActiveSeg;

typedef struct {
    unsigned short lit_r[RPIX];
    unsigned short lit_g[RPIX];
    unsigned short lit_b[RPIX];
    unsigned char base_r[RPIX];
    unsigned char base_g[RPIX];
    unsigned char base_b[RPIX];
    unsigned char obs_id[RPIX];    /* 0=floor, 1..N=circle, 100..=poly */
    unsigned char obs_bevel[RPIX]; /* 1=outer 2px lit rim */
    signed char obs_nx[RPIX];
    signed char obs_ny[RPIX];
    unsigned char sqrt_lut[SQRT_LUT_MAX + 1];
    unsigned short falloff_lut[257];
    unsigned char tone_lut[1024];
} StageMem;

static StageMem *sm = (StageMem *)0;

static Light lights[MAX_LIGHTS];
static CircleObs circles[MAX_CIRCLES];
static PolyObs polys[MAX_POLYS];
static int num_circles = 0;
static int num_polys = 0;

static int sel_light = 0;
static int cur_preset = 0;
static int ambient_lvl = 22;  /* 0..100 */
static int warmth = 0;        /* -50..50 */
static int exposure = 105;    /* 40..200 */
static int animate_on = 1;
static int soft_shadows = 1;

static char toast_msg[64];
static unsigned toast_until = 0;

static const char *const preset_names[NUM_PRESETS] = {
    "GALLERY", "COLUMNS", "MAZE", "PRISM"
};

/* --- Fixed-point & string helpers --- */

static int sin256_fp(int phase256) {
    int deg = (phase256 >> 8) % 360;
    if (deg < 0) deg += 360;
    int frac = phase256 & 255;
    int s0 = ag_sin256(deg);
    int s1 = ag_sin256(deg + 1);
    return s0 + (((s1 - s0) * frac) >> 8);
}

static int cos256_fp(int phase256) {
    return sin256_fp(phase256 + (90 << 8));
}

static void str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_append(dst, cap, tmp);
}

static void set_toast(const char *msg, unsigned dur_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    long now = vibe_clock_ms();
    toast_until = (now >= 0) ? ((unsigned)now + dur_ms) : dur_ms;
}

/* --- Precomputed LUTs (pure integer math) --- */

static void init_luts(void) {
    for (unsigned i = 0; i <= (unsigned)SQRT_LUT_MAX; ++i) {
        sm->sqrt_lut[i] = (unsigned char)ag_isqrt(i);
    }

    /* Smooth windowed inverse-square + warm bulb core falloff */
    for (int t = 0; t <= 256; ++t) {
        int u = 256 - t;
        int win = (u * u) >> 8; /* smooth 0 at boundary */
        int core = (256 * 20) / (20 + ((t * t) >> 3));
        int att = win + ((core * 140) >> 8);
        if (t == 256) att = 0;
        sm->falloff_lut[t] = (unsigned short)att;
    }

    /* Cinematic filmic tone curve with gentle sRGB-like lift and highlight rolloff */
    for (int x = 0; x < 1024; ++x) {
        int y_lin = (x * 300) / (x + 150);
        int y_gam = (int)ag_isqrt((unsigned)(y_lin * 255));
        int out = (y_lin * 3 + y_gam) >> 2;
        sm->tone_lut[x] = (unsigned char)ag_clamp(out, 0, 255);
    }
}

/* --- Geometry builders & obstacle queries --- */

static void add_circle(int cx, int cy, int r, int mat) {
    if (num_circles >= MAX_CIRCLES) return;
    circles[num_circles].cx = cx;
    circles[num_circles].cy = cy;
    circles[num_circles].r = r;
    circles[num_circles].material = mat;
    ++num_circles;
}

static void add_poly(int n, const int *vx, const int *vy, int mat) {
    if (num_polys >= MAX_POLYS || n < 3 || n > MAX_POLY_VERTS) return;
    PolyObs *p = &polys[num_polys];
    p->n = n;
    p->material = mat;
    for (int i = 0; i < n; ++i) {
        p->vx[i] = vx[i];
        p->vy[i] = vy[i];
    }
    /* Ensure screen-CW winding: cross(V1-V0, V2-V0) > 0 */
    int c = (p->vx[1] - p->vx[0]) * (p->vy[2] - p->vy[0]) -
            (p->vy[1] - p->vy[0]) * (p->vx[2] - p->vx[0]);
    if (c < 0) {
        for (int i = 0; i < n / 2; ++i) {
            int j = n - 1 - i;
            int tx = p->vx[i], ty = p->vy[i];
            p->vx[i] = p->vx[j]; p->vy[i] = p->vy[j];
            p->vx[j] = tx; p->vy[j] = ty;
        }
    }
    int mnx = p->vx[0], mxx = p->vx[0];
    int mny = p->vy[0], mxy = p->vy[0];
    for (int i = 1; i < n; ++i) {
        if (p->vx[i] < mnx) mnx = p->vx[i];
        if (p->vx[i] > mxx) mxx = p->vx[i];
        if (p->vy[i] < mny) mny = p->vy[i];
        if (p->vy[i] > mxy) mxy = p->vy[i];
    }
    p->minx = mnx; p->maxx = mxx;
    p->miny = mny; p->maxy = mxy;
    ++num_polys;
}

static void add_rect_obs(int x, int y, int w, int h, int mat) {
    int vx[4] = { x, x + w, x + w, x };
    int vy[4] = { y, y, y + h, y + h };
    add_poly(4, vx, vy, mat);
}

static void add_tri_obs(int x0, int y0, int x1, int y1, int x2, int y2, int mat) {
    int vx[3] = { x0, x1, x2 };
    int vy[3] = { y0, y1, y2 };
    add_poly(3, vx, vy, mat);
}

static int point_in_poly(const PolyObs *p, int px, int py) {
    if (px < p->minx || px > p->maxx || py < p->miny || py > p->maxy) return 0;
    for (int i = 0; i < p->n; ++i) {
        int j = (i + 1 == p->n) ? 0 : (i + 1);
        int ex = p->vx[j] - p->vx[i];
        int ey = p->vy[j] - p->vy[i];
        int cross = ex * (py - p->vy[i]) - ey * (px - p->vx[i]);
        if (cross < 0) return 0;
    }
    return 1;
}

static void push_out_of_obstacles(int *px, int *py) {
    int x = ag_clamp(*px, 3, RW - 4);
    int y = ag_clamp(*py, 3, RH - 4);
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < num_circles; ++i) {
            int dx = x - circles[i].cx;
            int dy = y - circles[i].cy;
            int min_r = circles[i].r + 3;
            int d2 = dx * dx + dy * dy;
            if (d2 < min_r * min_r) {
                int d = (int)ag_isqrt((unsigned)d2);
                if (d == 0) { dx = 1; dy = 0; d = 1; }
                x = circles[i].cx + (dx * min_r) / d;
                y = circles[i].cy + (dy * min_r) / d;
            }
        }
        for (int i = 0; i < num_polys; ++i) {
            const PolyObs *p = &polys[i];
            if (x < p->minx - 2 || x > p->maxx + 2 ||
                y < p->miny - 2 || y > p->maxy + 2) continue;
            /* Find minimum inward distance to any edge (screen-CW -> inward cross >= 0) */
            int inside = 1;
            int best_dist = 1000000;
            int best_nx = 0, best_ny = 0;
            for (int e = 0; e < p->n; ++e) {
                int j = (e + 1 == p->n) ? 0 : (e + 1);
                int ex = p->vx[j] - p->vx[e];
                int ey = p->vy[j] - p->vy[e];
                int elen = (int)ag_isqrt((unsigned)(ex * ex + ey * ey));
                if (elen < 1) elen = 1;
                int cross = ex * (y - p->vy[e]) - ey * (x - p->vx[e]);
                /* signed inward distance in px; negative means outside */
                int dist = cross / elen;
                if (dist < -2) { inside = 0; break; }
                if (dist < best_dist) {
                    best_dist = dist;
                    /* Outward normal for screen-CW edge (ex, ey) is (ey, -ex) */
                    best_nx = (ey * 256) / elen;
                    best_ny = (-ex * 256) / elen;
                }
            }
            if (inside) {
                int push = best_dist + 3;
                if (push < 1) push = 1;
                x += (best_nx * push) >> 8;
                y += (best_ny * push) >> 8;
            }
        }
        x = ag_clamp(x, 3, RW - 4);
        y = ag_clamp(y, 3, RH - 4);
    }
    *px = x;
    *py = y;
}

/* Bake architectural stone floor grid, obstacle masks, and 3D bevel normals */
static void rebuild_stage_map(void) {
    for (int y = 0; y < RH; ++y) {
        for (int x = 0; x < RW; ++x) {
            int idx = y * RW + x;
            sm->obs_id[idx] = 0;
            sm->obs_bevel[idx] = 0;
            sm->obs_nx[idx] = 0;
            sm->obs_ny[idx] = 0;

            /* Architectural studio floor tile pattern (16x16 tiles) */
            int tx = x >> 4;
            int ty = y >> 4;
            int lx = x & 15;
            int ly = y & 15;
            unsigned h = (unsigned)(tx * 73856093u) ^ (unsigned)(ty * 19349663u);
            int jitter = (int)((h >> 8) & 15u) - 8;

            int br = 150 + jitter;
            int bg = 158 + jitter;
            int bb = 174 + jitter;

            if (lx == 0 || ly == 0) {
                /* Recessed tile grout */
                br = 92; bg = 98; bb = 112;
                if ((x & 31) == 0 && (y & 31) == 0) {
                    br = 132; bg = 144; bb = 166;
                }
            } else if (lx == 1 || ly == 1) {
                /* Subtle raised tile bevel */
                br += 12; bg += 12; bb += 14;
            } else if (lx == 15 || ly == 15) {
                br -= 10; bg -= 10; bb -= 10;
            }
            /* Subtle architectural frame border on stage perimeter */
            if (x == 0 || y == 0 || x == RW - 1 || y == RH - 1) {
                br = 84; bg = 96; bb = 118;
            }

            sm->base_r[idx] = (unsigned char)ag_clamp(br, 0, 255);
            sm->base_g[idx] = (unsigned char)ag_clamp(bg, 0, 255);
            sm->base_b[idx] = (unsigned char)ag_clamp(bb, 0, 255);
        }
    }

    /* Rasterize circular pillars with 2px lit curved rim bevel */
    for (int i = 0; i < num_circles; ++i) {
        const CircleObs *c = &circles[i];
        int x0 = ag_max(c->cx - c->r, 0);
        int x1 = ag_min(c->cx + c->r, RW - 1);
        int y0 = ag_max(c->cy - c->r, 0);
        int y1 = ag_min(c->cy + c->r, RH - 1);
        int r2 = c->r * c->r;
        int inner_r = ag_max(c->r - 2, 1);
        int inner_r2 = inner_r * inner_r;
        for (int y = y0; y <= y1; ++y) {
            int dy = y - c->cy;
            for (int x = x0; x <= x1; ++x) {
                int dx = x - c->cx;
                int d2 = dx * dx + dy * dy;
                if (d2 > r2) continue;
                int idx = y * RW + x;
                sm->obs_id[idx] = (unsigned char)(i + 1);
                if (d2 >= inner_r2) {
                    int d = (int)ag_isqrt((unsigned)d2);
                    if (d < 1) d = 1;
                    sm->obs_bevel[idx] = 1;
                    sm->obs_nx[idx] = (signed char)((dx * 127) / d);
                    sm->obs_ny[idx] = (signed char)((dy * 127) / d);
                    if (c->material == 1) {
                        sm->base_r[idx] = 175;
                        sm->base_g[idx] = 220;
                        sm->base_b[idx] = 250;
                    } else {
                        sm->base_r[idx] = 185;
                        sm->base_g[idx] = 195;
                        sm->base_b[idx] = 215;
                    }
                } else {
                    sm->obs_bevel[idx] = 0;
                    /* Sculpted dark pillar cap with subtle concentric shading */
                    int shade = (d2 * 16) / ag_max(inner_r2, 1);
                    if (c->material == 1) {
                        sm->base_r[idx] = (unsigned char)(38 + shade);
                        sm->base_g[idx] = (unsigned char)(62 + shade);
                        sm->base_b[idx] = (unsigned char)(92 + shade);
                    } else {
                        sm->base_r[idx] = (unsigned char)(32 + shade);
                        sm->base_g[idx] = (unsigned char)(38 + shade);
                        sm->base_b[idx] = (unsigned char)(52 + shade);
                    }
                }
            }
        }
    }

    /* Rasterize convex polygon walls & crystal prisms with 2px faceted bevel */
    for (int i = 0; i < num_polys; ++i) {
        const PolyObs *p = &polys[i];
        int x0 = ag_max(p->minx, 0);
        int x1 = ag_min(p->maxx, RW - 1);
        int y0 = ag_max(p->miny, 0);
        int y1 = ag_min(p->maxy, RH - 1);
        int elen[MAX_POLY_VERTS];
        int enx[MAX_POLY_VERTS];
        int eny[MAX_POLY_VERTS];
        for (int e = 0; e < p->n; ++e) {
            int j = (e + 1 == p->n) ? 0 : (e + 1);
            int ex = p->vx[j] - p->vx[e];
            int ey = p->vy[j] - p->vy[e];
            int len = (int)ag_isqrt((unsigned)(ex * ex + ey * ey));
            if (len < 1) len = 1;
            elen[e] = len;
            /* Outward normal for screen-CW edge */
            enx[e] = (ey * 127) / len;
            eny[e] = (-ex * 127) / len;
        }
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int inside = 1;
                int min_dist = 100000;
                int best_e = 0;
                for (int e = 0; e < p->n; ++e) {
                    int j = (e + 1 == p->n) ? 0 : (e + 1);
                    int ex = p->vx[j] - p->vx[e];
                    int ey = p->vy[j] - p->vy[e];
                    int cross = ex * (y - p->vy[e]) - ey * (x - p->vx[e]);
                    if (cross < 0) { inside = 0; break; }
                    int dist = cross / elen[e];
                    if (dist < min_dist) {
                        min_dist = dist;
                        best_e = e;
                    }
                }
                if (!inside) continue;
                int idx = y * RW + x;
                sm->obs_id[idx] = (unsigned char)(100 + i);
                if (min_dist <= 1) {
                    sm->obs_bevel[idx] = 1;
                    sm->obs_nx[idx] = (signed char)enx[best_e];
                    sm->obs_ny[idx] = (signed char)eny[best_e];
                    if (p->material == 1) {
                        sm->base_r[idx] = 190;
                        sm->base_g[idx] = 230;
                        sm->base_b[idx] = 255;
                    } else {
                        sm->base_r[idx] = 180;
                        sm->base_g[idx] = 192;
                        sm->base_b[idx] = 212;
                    }
                } else {
                    sm->obs_bevel[idx] = 0;
                    int facet = ((x + y) & 1) ? 4 : 0;
                    if (p->material == 1) {
                        /* Crystalline prism interior gradient */
                        int g = ag_clamp(min_dist * 2, 0, 28);
                        sm->base_r[idx] = (unsigned char)(34 + g);
                        sm->base_g[idx] = (unsigned char)(58 + g);
                        sm->base_b[idx] = (unsigned char)(90 + g);
                    } else {
                        sm->base_r[idx] = (unsigned char)(30 + facet);
                        sm->base_g[idx] = (unsigned char)(36 + facet);
                        sm->base_b[idx] = (unsigned char)(50 + facet);
                    }
                }
            }
        }
    }
}

/* --- Stage Presets & Light Initialization --- */

static void set_light(int i, const char *name, unsigned rgb,
                      int x, int y, int orx, int ory, int phase_deg, int speed_dps,
                      int radius, int intensity, int on, int orbit) {
    Light *l = &lights[i];
    l->name = name;
    l->rgb = rgb;
    l->cr = (int)((rgb >> 16) & 255u);
    l->cg = (int)((rgb >> 8) & 255u);
    l->cb = (int)(rgb & 255u);
    l->ox = x;
    l->oy = y;
    l->orx = orx;
    l->ory = ory;
    l->phase = phase_deg << 8;
    l->speed = speed_dps << 8;
    l->radius = radius;
    l->intensity = intensity;
    l->on = on;
    l->orbit = orbit;
    /* Position starts cleanly at (x, y); adjust anchor so orbit begins smoothly here */
    l->x = x;
    l->y = y;
    push_out_of_obstacles(&l->x, &l->y);
    int off_x = (l->orx * cos256_fp(l->phase)) >> 8;
    int off_y = (l->ory * sin256_fp(l->phase)) >> 8;
    l->ox = l->x - off_x;
    l->oy = l->y - off_y;
}

static void load_preset(int preset) {
    cur_preset = ag_clamp(preset, 0, NUM_PRESETS - 1);
    num_circles = 0;
    num_polys = 0;

    if (cur_preset == 0) {
        /* GALLERY: Architectural museum partitions & sculpted marble pillars */
        add_rect_obs(48, 24, 11, 46, 0);
        add_rect_obs(161, 84, 11, 46, 0);
        add_rect_obs(92, 68, 36, 11, 0);
        add_rect_obs(90, 118, 42, 10, 0);
        add_circle(60, 112, 10, 0);
        add_circle(158, 40, 10, 0);
        add_circle(110, 32, 8, 0);
        rebuild_stage_map();

        set_light(0, "AMBER",   0xffa838u,  26,  46, 12, 22,   0,  34, 150, 155, 1, 1);
        set_light(1, "CYAN",    0x22d8ffu, 194, 108, 12, 22, 180, -30, 150, 150, 1, 1);
        set_light(2, "MAGENTA", 0xf43fffu, 128,  98, 20, 10,  90,  40, 130, 135, 1, 1);
        set_light(3, "EMERALD", 0x22e888u,  90,  50, 18, 10, 270, -26, 130, 130, 1, 0);
    } else if (cur_preset == 1) {
        /* COLUMNS: Classical colonnade cathedral throwing sweeping radial shadows */
        add_circle(48,  42, 10, 0);
        add_circle(110, 38, 11, 0);
        add_circle(172, 42, 10, 0);
        add_circle(48, 112, 10, 0);
        add_circle(110,116, 11, 0);
        add_circle(172,112, 10, 0);
        add_circle(79,  77,  9, 0);
        add_circle(141, 77,  9, 0);
        add_rect_obs(12,  58, 8, 38, 0);
        add_rect_obs(200, 58, 8, 38, 0);
        rebuild_stage_map();

        set_light(0, "AMBER",   0xffa838u, 110,  77, 15, 15,   0,  38, 165, 165, 1, 1);
        set_light(1, "CYAN",    0x22d8ffu,  32,  24, 12, 12,  90, -32, 145, 145, 1, 1);
        set_light(2, "MAGENTA", 0xf43fffu, 188, 130, 12, 12, 210,  36, 145, 140, 1, 1);
        set_light(3, "EMERALD", 0x22e888u, 188,  26, 12, 12, 310, -28, 135, 130, 1, 0);
    } else if (cur_preset == 2) {
        /* MAZE: Interlocking corridors, doorway apertures & deep shadow pockets */
        add_rect_obs(34,  22, 66,  9, 0);
        add_rect_obs(34,  22,  9, 54, 0);
        add_rect_obs(34, 102,  9, 32, 0);
        add_rect_obs(72,  54,  9, 60, 0);
        add_rect_obs(72, 106, 62,  9, 0);
        add_rect_obs(124, 24,  9, 58, 0);
        add_rect_obs(124, 24, 58,  9, 0);
        add_rect_obs(173, 56,  9, 76, 0);
        add_circle(154, 82, 8, 0);
        add_circle(102, 58, 7, 0);
        rebuild_stage_map();

        set_light(0, "AMBER",   0xffa838u,  56,  86, 10, 16,   0,  32, 145, 160, 1, 1);
        set_light(1, "CYAN",    0x22d8ffu, 152,  48, 12, 10, 120, -36, 145, 155, 1, 1);
        set_light(2, "MAGENTA", 0xf43fffu, 102,  86, 14, 10, 240,  40, 135, 145, 1, 1);
        set_light(3, "EMERALD", 0x22e888u, 198,  94, 10, 24,  60, -28, 140, 135, 1, 0);
    } else {
        /* PRISM: Optical chamber with faceted crystal triangles & lenses */
        add_tri_obs(110, 44, 136, 96, 84, 96, 1);
        add_tri_obs(36, 38, 62, 58, 40, 84, 1);
        add_tri_obs(184, 66, 180, 114, 158, 92, 1);
        add_rect_obs(86,  16, 48, 7, 0);
        add_rect_obs(86, 131, 48, 7, 0);
        add_circle(62, 116, 9, 1);
        add_circle(158, 38, 9, 1);
        add_circle(110,111, 6, 1);
        rebuild_stage_map();

        set_light(0, "AMBER",   0xffa838u, 110,  33, 24,  5,   0,  34, 155, 160, 1, 1);
        set_light(1, "CYAN",    0x22d8ffu,  72,  76, 10, 18, 110, -38, 150, 155, 1, 1);
        set_light(2, "MAGENTA", 0xf43fffu, 148,  76, 10, 18, 250,  38, 150, 155, 1, 1);
        set_light(3, "EMERALD", 0x22e888u, 110, 124, 24,  4, 180, -30, 140, 140, 1, 1);
    }
}

/* --- 2D Raycast Lighting & Exact Analytic Soft/Hard Shadow Engine --- */

static void update_orbit_lights(int dt_ms) {
    if (!animate_on || dt_ms <= 0) return;
    for (int k = 0; k < MAX_LIGHTS; ++k) {
        Light *l = &lights[k];
        if (!l->on || !l->orbit) continue;
        l->phase += (l->speed * dt_ms) / 1000;
        const int wrap = 360 << 8;
        while (l->phase >= wrap) l->phase -= wrap;
        while (l->phase < 0) l->phase += wrap;
        int nx = l->ox + ((l->orx * cos256_fp(l->phase)) >> 8);
        int ny = l->oy + ((l->ory * sin256_fp(l->phase)) >> 8);
        push_out_of_obstacles(&nx, &ny);
        l->x = nx;
        l->y = ny;
    }
}

static void render_stage_lighting(void) {
    /* 1. Initialize HDR light accumulator with cool studio ambient */
    int amb_r = (ambient_lvl * 150) / 100;
    int amb_g = (ambient_lvl * 165) / 100;
    int amb_b = (ambient_lvl * 195) / 100;
    for (int i = 0; i < RPIX; ++i) {
        sm->lit_r[i] = (unsigned short)amb_r;
        sm->lit_g[i] = (unsigned short)amb_g;
        sm->lit_b[i] = (unsigned short)amb_b;
    }

    /* 2. Accumulate each active light source with exact analytic shadow casters */
    for (int k = 0; k < MAX_LIGHTS; ++k) {
        const Light *l = &lights[k];
        if (!l->on || l->intensity <= 0 || l->radius < 4) continue;

        int lx = l->x;
        int ly = l->y;
        int rad = ag_clamp(l->radius, MIN_RADIUS, MAX_RADIUS);
        int rad2 = rad * rad;

        /* Skip if light itself sits inside an opaque obstacle */
        if (sm->obs_id[ly * RW + lx] != 0) continue;

        /* Build per-light active caster lists (1 silhouette chord per convex poly!) */
        ActiveCircle ac[MAX_CIRCLES];
        ActiveSeg as[MAX_POLYS];
        int nac = 0, nas = 0;
        int light_occluded = 0;

        for (int i = 0; i < num_circles; ++i) {
            int ux = circles[i].cx - lx;
            int uy = circles[i].cy - ly;
            int dist2 = ux * ux + uy * uy;
            int dc = (int)ag_isqrt((unsigned)dist2);
            if (dc <= circles[i].r) { light_occluded = 1; break; }
            if (dc - circles[i].r >= rad) continue;
            ac[nac].ux = ux;
            ac[nac].uy = uy;
            ac[nac].cr = circles[i].r;
            ac[nac].dc = dc;
            ac[nac].obs_code = i + 1;
            ++nac;
        }
        if (light_occluded) continue;

        int max_pen_val = soft_shadows ? (SOFT_LR * rad) : 0;

        for (int i = 0; i < num_polys; ++i) {
            const PolyObs *p = &polys[i];
            if (p->maxx < lx - rad || p->minx > lx + rad ||
                p->maxy < ly - rad || p->miny > ly + rad) continue;
            if (point_in_poly(p, lx, ly)) { light_occluded = 1; break; }

            /* Extract exact silhouette vertices (min_i -> max_i in screen angle) */
            int min_i = 0, max_i = 0;
            for (int v = 1; v < p->n; ++v) {
                int vdx = p->vx[v] - lx, vdy = p->vy[v] - ly;
                int mnx = p->vx[min_i] - lx, mny = p->vy[min_i] - ly;
                int cmin = vdx * mny - vdy * mnx;
                if (cmin > 0 || (cmin == 0 && (vdx * vdx + vdy * vdy < mnx * mnx + mny * mny)))
                    min_i = v;
                int mxx = p->vx[max_i] - lx, mxy = p->vy[max_i] - ly;
                int cmax = mxx * vdy - mxy * vdx;
                if (cmax > 0 || (cmax == 0 && (vdx * vdx + vdy * vdy < mxx * mxx + mxy * mxy)))
                    max_i = v;
            }
            int ax = p->vx[min_i] - lx, ay = p->vy[min_i] - ly;
            int bx = p->vx[max_i] - lx, by = p->vy[max_i] - ly;
            int cross_ab = ax * by - ay * bx;
            if (cross_ab <= 0) continue;

            as[nas].ax = ax;
            as[nas].ay = ay;
            as[nas].bx = bx;
            as[nas].by = by;
            as[nas].cross_ab = cross_ab;
            as[nas].dA = (int)ag_isqrt((unsigned)(ax * ax + ay * ay));
            as[nas].dB = (int)ag_isqrt((unsigned)(bx * bx + by * by));
            as[nas].max_pen = max_pen_val;
            as[nas].obs_code = 100 + i;
            ++nas;
        }
        if (light_occluded) continue;

        /* Precompute light RGB scaled by intensity (nominal 100 -> 1.0) */
        int lr_col = (l->cr * l->intensity) / 100;
        int lg_col = (l->cg * l->intensity) / 100;
        int lb_col = (l->cb * l->intensity) / 100;

        /* Tight clamped bounding box for this light */
        int y0 = ag_max(ly - rad, 0);
        int y1 = ag_min(ly + rad, RH - 1);
        int x0 = ag_max(lx - rad, 0);
        int x1 = ag_min(lx + rad, RW - 1);

        /* Reciprocal for fast fixed-point t = (d * inv_rad) >> 8 */
        int inv_rad = (256 * 256) / rad;

        for (int py = y0; py <= y1; ++py) {
            int dy = py - ly;
            int dy2 = dy * dy;
            int row_off = py * RW;
            for (int px = x0; px <= x1; ++px) {
                int dx = px - lx;
                int d2 = dx * dx + dy2;
                if (d2 >= rad2) continue;

                int idx = row_off + px;
                int obs = (int)sm->obs_id[idx];
                int d = (int)sm->sqrt_lut[d2];
                int t = (d * inv_rad) >> 8;
                if (t > 256) t = 256;
                int att = (int)sm->falloff_lut[t];
                if (att <= 0) continue;

                if (obs != 0) {
                    if (sm->obs_bevel[idx]) {
                        /* Directional Lambertian rim lighting on 2px obstacle bevel */
                        int inv_d = (d > 0) ? d : 1;
                        int ndotl = (-(int)sm->obs_nx[idx] * dx - (int)sm->obs_ny[idx] * dy) / inv_d;
                        if (ndotl <= 0) continue;
                        /* Check shadow from OTHER obstacles (skip self) */
                        int vis = 256;
                        for (int c = 0; c < nac; ++c) {
                            if (ac[c].obs_code == obs) continue;
                            int dot = dx * ac[c].ux + dy * ac[c].uy;
                            if (dot <= 0 || dot >= d2) continue;
                            int crx = ag_abs(dx * ac[c].uy - dy * ac[c].ux);
                            if (crx < ac[c].cr * d) { vis = 0; break; }
                        }
                        if (vis > 0) {
                            for (int s = 0; s < nas; ++s) {
                                if (as[s].obs_code == obs) continue;
                                int cA = as[s].ax * dy - as[s].ay * dx;
                                if (cA < 0) continue;
                                int cB = dx * as[s].by - dy * as[s].bx;
                                if (cB < 0) continue;
                                if (cA + cB > as[s].cross_ab) { vis = 0; break; }
                            }
                        }
                        if (vis > 0) {
                            int w = (att * (48 + ((ndotl * 240) >> 7))) >> 8;
                            sm->lit_r[idx] = (unsigned short)(sm->lit_r[idx] + ((lr_col * w) >> 8));
                            sm->lit_g[idx] = (unsigned short)(sm->lit_g[idx] + ((lg_col * w) >> 8));
                            sm->lit_b[idx] = (unsigned short)(sm->lit_b[idx] + ((lb_col * w) >> 8));
                        }
                    } else {
                        /* Subtle atmospheric bounce light on dark pillar/wall roof caps */
                        int w = att >> 3;
                        if (w > 0) {
                            sm->lit_r[idx] = (unsigned short)(sm->lit_r[idx] + ((lr_col * w) >> 8));
                            sm->lit_g[idx] = (unsigned short)(sm->lit_g[idx] + ((lg_col * w) >> 8));
                            sm->lit_b[idx] = (unsigned short)(sm->lit_b[idx] + ((lb_col * w) >> 8));
                        }
                    }
                    continue;
                }

                /* Open floor pixel: evaluate exact raycast / soft-penumbra occlusion */
                int vis = 256;

                for (int c = 0; c < nac; ++c) {
                    const ActiveCircle *co = &ac[c];
                    int dot = dx * co->ux + dy * co->uy;
                    if (dot <= 0 || dot >= d2) continue;
                    int abs_cross = ag_abs(dx * co->uy - dy * co->ux);
                    int crd = co->cr * d;
                    if (!soft_shadows) {
                        if (abs_cross < crd) { vis = 0; break; }
                    } else {
                        int cpen = (d > co->dc) ? (SOFT_LR * (d - co->dc)) : 0;
                        if (abs_cross >= crd + cpen) continue;
                        if (abs_cross <= crd - cpen) { vis = 0; break; }
                        if (cpen > 0) {
                            int vc = ((abs_cross - (crd - cpen)) << 8) / (cpen << 1);
                            if (vc < vis) vis = vc;
                        }
                    }
                }

                if (vis > 0) {
                    for (int s = 0; s < nas; ++s) {
                        const ActiveSeg *sg = &as[s];
                        int cA = sg->ax * dy - sg->ay * dx;
                        if (cA < -sg->max_pen) continue;
                        int cB = dx * sg->by - dy * sg->bx;
                        if (cB < -sg->max_pen) continue;
                        if (cA + cB <= sg->cross_ab) continue;

                        if (!soft_shadows) {
                            if (cA >= 0 && cB >= 0) { vis = 0; break; }
                            continue;
                        }

                        int penA = (d > sg->dA) ? (SOFT_LR * (d - sg->dA)) : 0;
                        if (penA == 0) { if (cA < 0) continue; }
                        else if (cA <= -penA) continue;

                        int penB = (d > sg->dB) ? (SOFT_LR * (d - sg->dB)) : 0;
                        if (penB == 0) { if (cB < 0) continue; }
                        else if (cB <= -penB) continue;

                        if (cA >= penA && cB >= penB) { vis = 0; break; }

                        int vA = (cA >= penA || penA <= 0) ? 0
                                 : ((penA - cA) << 8) / (penA << 1);
                        int vB = (cB >= penB || penB <= 0) ? 0
                                 : ((penB - cB) << 8) / (penB << 1);
                        int vs = vA + vB;
                        if (vs > 256) vs = 256;
                        if (vs < vis) vis = vs;
                    }
                }

                if (vis <= 0) continue;
                int w = (att * vis) >> 8;
                if (w <= 0) continue;

                sm->lit_r[idx] = (unsigned short)(sm->lit_r[idx] + ((lr_col * w) >> 8));
                sm->lit_g[idx] = (unsigned short)(sm->lit_g[idx] + ((lg_col * w) >> 8));
                sm->lit_b[idx] = (unsigned short)(sm->lit_b[idx] + ((lb_col * w) >> 8));
            }
        }
    }
}

/* Color grade (Warmth + Exposure), filmic tone map, and 2x scale directly into ag_fb */
static void blit_stage_2x(void) {
    int grade_r = (exposure * (256 + warmth * 2)) / 100;
    int grade_g = (exposure * (256 + (warmth >> 1))) / 100;
    int grade_b = (exposure * (256 - warmth * 2)) / 100;

    for (int y = 0; y < RH; ++y) {
        int src_row = y * RW;
        unsigned *dst0 = ag_fb + (STAGE_Y + y * 2) * AG_W + STAGE_X;
        unsigned *dst1 = dst0 + AG_W;
        for (int x = 0; x < RW; ++x) {
            int idx = src_row + x;
            int r = (((int)sm->lit_r[idx] * (int)sm->base_r[idx]) >> 8);
            int g = (((int)sm->lit_g[idx] * (int)sm->base_g[idx]) >> 8);
            int b = (((int)sm->lit_b[idx] * (int)sm->base_b[idx]) >> 8);

            r = (r * grade_r) >> 8;
            g = (g * grade_g) >> 8;
            b = (b * grade_b) >> 8;

            unsigned cr = sm->tone_lut[ag_clamp(r, 0, 1023)];
            unsigned cg = sm->tone_lut[ag_clamp(g, 0, 1023)];
            unsigned cb = sm->tone_lut[ag_clamp(b, 0, 1023)];
            unsigned px = (cr << 16) | (cg << 8) | cb;

            dst0[x * 2]     = px;
            dst0[x * 2 + 1] = px;
            dst1[x * 2]     = px;
            dst1[x * 2 + 1] = px;
        }
    }
}

/* Stage-clipped primitives for crisp 1x emitter halos & selection reticle */
static void stage_px_a(int x, int y, unsigned rgb, int a) {
    if (x >= STAGE_X && x < STAGE_X + STAGE_W &&
        y >= STAGE_Y && y < STAGE_Y + STAGE_H) {
        ag_px_a(x, y, rgb, a);
    }
}

static void stage_px(int x, int y, unsigned rgb) {
    if (x >= STAGE_X && x < STAGE_X + STAGE_W &&
        y >= STAGE_Y && y < STAGE_Y + STAGE_H) {
        ag_px(x, y, rgb);
    }
}

static void stage_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        stage_px_a(cx + x, cy + y, rgb, a); stage_px_a(cx + y, cy + x, rgb, a);
        stage_px_a(cx - y, cy + x, rgb, a); stage_px_a(cx - x, cy + y, rgb, a);
        stage_px_a(cx - x, cy - y, rgb, a); stage_px_a(cx - y, cy - x, rgb, a);
        stage_px_a(cx + y, cy - x, rgb, a); stage_px_a(cx + x, cy - y, rgb, a);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void stage_fill_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < STAGE_Y || y >= STAGE_Y + STAGE_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, STAGE_X);
        int x1 = ag_min(cx + dx, STAGE_X + STAGE_W - 1);
        for (int x = x0; x <= x1; ++x) ag_px_a(x, y, rgb, a);
    }
}

static void draw_light_emitters(int draw_reticle) {
    /* Selected light's subtle dashed radius ring preview */
    if (draw_reticle) {
        const Light *sl = &lights[sel_light];
        int sx = STAGE_X + sl->x * 2 + 1;
        int sy = STAGE_Y + sl->y * 2 + 1;
        int sr = sl->radius * 2;
        unsigned ring_col = sl->on ? sl->rgb : AG_MUTED;
        for (int deg = 0; deg < 360; ++deg) {
            if ((deg % 6) >= 3) continue;
            int rx = sx + ((sr * ag_cos256(deg)) >> 8);
            int ry = sy + ((sr * ag_sin256(deg)) >> 8);
            stage_px_a(rx, ry, ring_col, 72);
        }
    }

    /* Draw all 4 light emitter bulbs at crisp 1x viewport resolution */
    for (int i = 0; i < MAX_LIGHTS; ++i) {
        const Light *l = &lights[i];
        int vx = STAGE_X + l->x * 2 + 1;
        int vy = STAGE_Y + l->y * 2 + 1;

        if (l->on) {
            stage_fill_circle_a(vx, vy, 10, l->rgb, 42);
            stage_fill_circle_a(vx, vy, 6, l->rgb, 110);
            stage_fill_circle_a(vx, vy, 3, ag_blend(l->rgb, 0xffffffu, 195), 255);
            stage_px(vx, vy, 0xffffffu);
            stage_circle_a(vx, vy, 5, 0xffffffu, 140);
        } else {
            stage_fill_circle_a(vx, vy, 4, AG_WELL, 220);
            stage_circle_a(vx, vy, 4, l->rgb, 130);
        }

        /* Selection corner reticle brackets */
        if (draw_reticle && i == sel_light) {
            unsigned rc = 0xffffffu;
            for (int t = 0; t < 4; ++t) {
                stage_px(vx - 9 + t, vy - 9, rc); stage_px(vx - 9, vy - 9 + t, rc);
                stage_px(vx + 9 - t, vy - 9, rc); stage_px(vx + 9, vy - 9 + t, rc);
                stage_px(vx - 9 + t, vy + 9, rc); stage_px(vx - 9, vy + 9 - t, rc);
                stage_px(vx + 9 - t, vy + 9, rc); stage_px(vx + 9, vy + 9 - t, rc);
            }
        }

        /* Small emitter number badge ("1".."4") */
        if (draw_reticle) {
            int tx = vx + 7;
            int ty = vy - 10;
            if (tx > STAGE_X + STAGE_W - 8) tx = vx - 12;
            if (ty < STAGE_Y + 2) ty = vy + 6;
            ag_char(tx + 1, ty + 1, (char)('1' + i), 0x05080eu, 1);
            ag_char(tx, ty, (char)('1' + i), l->on ? 0xffffffu : AG_MUTED, 1);
        }
    }
}

/* --- BMP Export --- */

static long export_stage_bmp(const char *fixed_path, char *saved_path, int saved_cap) {
    /* Render clean lit stage with glowing bulbs (no dashed selection reticle) */
    render_stage_lighting();
    blit_stage_2x();
    draw_light_emitters(0);

    if (fixed_path) {
        long rc = ag_save_bmp_region(fixed_path, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
        if (saved_path) ag_scpy(saved_path, fixed_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/lightcraft.bmp";
    long rc = ag_save_bmp_region(base, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/lightcraft-");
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
    long rc = export_stage_bmp((const char *)0, saved, (int)sizeof(saved));
    char msg[64];
    msg[0] = 0;
    if (rc >= 0) {
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), saved);
        set_toast(msg, 3200);
    } else {
        str_append(msg, (int)sizeof(msg), "EXPORT FAILED (");
        str_append_int(msg, (int)sizeof(msg), rc);
        str_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, 3200);
    }
}

/* --- Studio Chrome & Interactive UI Frame --- */

static int render_and_handle_ui(int clicked, int mx, int my, int draw_reticle) {
    int changed = 0;

    ag_clear(AG_BG);

    /* Count active lights for topbar summary */
    int active_cnt = 0;
    for (int i = 0; i < MAX_LIGHTS; ++i) active_cnt += lights[i].on ? 1 : 0;

    long now_ms = vibe_clock_ms();
    int show_toast = (toast_msg[0] != 0 && now_ms >= 0 &&
                      (int)((unsigned)now_ms - toast_until) < 0);

    char pill[40];
    pill[0] = 0;
    if (show_toast) {
        ag_scpy(pill, toast_msg, (int)sizeof(pill));
    } else {
        str_append(pill, (int)sizeof(pill), preset_names[cur_preset]);
        str_append(pill, (int)sizeof(pill), " ");
        str_append_int(pill, (int)sizeof(pill), active_cnt);
        str_append(pill, (int)sizeof(pill), "/4 ON");
    }
    ag_topbar("LIGHTCRAFT", "2D Raycast Studio", pill);

    /* Stage click: move selected light immediately to clicked stage location */
    if (clicked && ag_hit(mx, my, STAGE_X, STAGE_Y, STAGE_W, STAGE_H)) {
        Light *sl = &lights[sel_light];
        int sx = ag_clamp((mx - STAGE_X) >> 1, 3, RW - 4);
        int sy = ag_clamp((my - STAGE_Y) >> 1, 3, RH - 4);
        push_out_of_obstacles(&sx, &sy);
        sl->x = sx;
        sl->y = sy;
        /* Re-anchor orbit around new click location so animation resumes seamlessly */
        int off_x = (sl->orx * cos256_fp(sl->phase)) >> 8;
        int off_y = (sl->ory * sin256_fp(sl->phase)) >> 8;
        sl->ox = sl->x - off_x;
        sl->oy = sl->y - off_y;
        changed = 1;
    }

    /* Right Control Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 171 */
    Light *sl = &lights[sel_light];

    /* Section 1: Lights 1..4 */
    ag_text(ix, 34, "LIGHTS", AG_MUTED);
    int name_w = ag_slen(sl->name) * 6;
    ag_text(ix + iw - name_w, 34, sl->name, sl->rgb);

    for (int i = 0; i < MAX_LIGHTS; ++i) {
        int bx = ix + i * 43;
        int by = 45;
        int bw = 40;
        int bh = 20;
        int is_sel = (i == sel_light);
        char lbl[2] = { (char)('1' + i), 0 };
        if (ag_button(bx, by, bw, bh, lbl, is_sel, lights[i].rgb, clicked, mx, my)) {
            sel_light = i;
            sl = &lights[sel_light];
            changed = 1;
        }
        /* Color LED indicator dot on each light selector */
        unsigned led = lights[i].on ? lights[i].rgb : AG_WELL;
        ag_rect(bx + 5, by + 8, 5, 5, led);
        ag_frame(bx + 5, by + 8, 5, 5, lights[i].on ? 0xffffffu : AG_BORDER);
    }

    /* Per-light On/Off and Orbit toggles */
    if (ag_button(ix, 68, 83, 18, sl->on ? "LIGHT ON" : "LIGHT OFF",
                  sl->on, sl->rgb, clicked, mx, my)) {
        sl->on = !sl->on;
        changed = 1;
    }
    if (ag_button(ix + 88, 68, 83, 18, sl->orbit ? "ORBIT ON" : "ORBIT OFF",
                  sl->orbit, AG_ACCENT, clicked, mx, my)) {
        sl->orbit = !sl->orbit;
        if (sl->orbit) {
            int off_x = (sl->orx * cos256_fp(sl->phase)) >> 8;
            int off_y = (sl->ory * sin256_fp(sl->phase)) >> 8;
            sl->ox = sl->x - off_x;
            sl->oy = sl->y - off_y;
        }
        changed = 1;
    }

    /* Light Radius, Intensity & Stage Ambient sliders */
    if (ag_slider(ix, 90, iw, 18, "RADIUS", &sl->radius, MIN_RADIUS, MAX_RADIUS,
                  clicked, mx, my)) changed = 1;
    if (ag_slider(ix, 111, iw, 18, "INTENS", &sl->intensity, 0, 200,
                  clicked, mx, my)) changed = 1;
    if (ag_slider(ix, 132, iw, 18, "AMBIENT", &ambient_lvl, 0, 100,
                  clicked, mx, my)) changed = 1;

    /* Divider */
    ag_rect(ix, 154, iw, 1, AG_BORDER);

    /* Section 2: Wall Presets */
    ag_text(ix, 159, "WALL PRESET", AG_MUTED);
    for (int p = 0; p < NUM_PRESETS; ++p) {
        int bx = ix + (p & 1) * 88;
        int by = 170 + (p >> 1) * 21;
        if (ag_button(bx, by, 83, 18, preset_names[p],
                      cur_preset == p, AG_ACCENT2, clicked, mx, my)) {
            load_preset(p);
            sl = &lights[sel_light];
            changed = 1;
        }
    }

    /* Divider */
    ag_rect(ix, 213, iw, 1, AG_BORDER);

    /* Section 3: Cinematic Color Grade */
    ag_text(ix, 218, "COLOR GRADE", AG_MUTED);
    if (ag_slider(ix, 229, iw, 18, "WARMTH", &warmth, -50, 50,
                  clicked, mx, my)) changed = 1;
    if (ag_slider(ix, 250, iw, 18, "EXPOSR", &exposure, 40, 200,
                  clicked, mx, my)) changed = 1;

    /* Divider */
    ag_rect(ix, 272, iw, 1, AG_BORDER);

    /* Section 4: Playback, Shadow Mode & Export */
    if (ag_button(ix, 277, 83, 18, animate_on ? "ANIM ON" : "ANIM OFF",
                  animate_on, AG_OK, clicked, mx, my)) {
        animate_on = !animate_on;
        changed = 1;
    }
    if (ag_button(ix + 88, 277, 83, 18, soft_shadows ? "SOFT SH" : "HARD SH",
                  soft_shadows, AG_ACCENT, clicked, mx, my)) {
        soft_shadows = !soft_shadows;
        changed = 1;
    }

    int do_export = 0;
    if (ag_button(ix, 298, 110, 18, "EXPORT BMP", 0, AG_OK, clicked, mx, my)) {
        do_export = 1;
    }
    if (ag_button(ix + 115, 298, 56, 18, "RESET", 0, AG_WARN, clicked, mx, my)) {
        ambient_lvl = 22;
        warmth = 0;
        exposure = 105;
        soft_shadows = 1;
        load_preset(cur_preset);
        sl = &lights[sel_light];
        changed = 1;
    }

    ag_text(ix + 28, 321, "CLICK STAGE TO MOVE", AG_MUTED);

    /* Render 2D raycast lighting stage & scale 2x into 440x308 viewport */
    ag_frame(STAGE_X - 1, STAGE_Y - 1, STAGE_W + 2, STAGE_H + 2, AG_BORDER2);
    if (do_export) {
        trigger_interactive_export();
        now_ms = vibe_clock_ms();
        show_toast = (toast_msg[0] != 0 && now_ms >= 0 &&
                      (int)((unsigned)now_ms - toast_until) < 0);
        if (show_toast) {
            ag_topbar("LIGHTCRAFT", "2D Raycast Studio", toast_msg);
        }
        draw_light_emitters(draw_reticle);
        changed = 1;
    } else {
        render_stage_lighting();
        blit_stage_2x();
        draw_light_emitters(draw_reticle);
    }

    /* Status bar */
    char right_stat[32];
    right_stat[0] = 0;
    str_append(right_stat, (int)sizeof(right_stat), "L");
    str_append_int(right_stat, (int)sizeof(right_stat), sel_light + 1);
    str_append(right_stat, (int)sizeof(right_stat), "(");
    str_append_int(right_stat, (int)sizeof(right_stat), sl->x);
    str_append(right_stat, (int)sizeof(right_stat), ",");
    str_append_int(right_stat, (int)sizeof(right_stat), sl->y);
    str_append(right_stat, (int)sizeof(right_stat), ") ");
    str_append(right_stat, (int)sizeof(right_stat), soft_shadows ? "SOFT" : "HARD");

    const char *left_stat = show_toast
        ? toast_msg
        : "1-4:Light Click:Move Space:Anim T:On O:Orbit P:Preset S:BMP Q/Esc:Quit";
    ag_statusbar(left_stat, right_stat);

    return changed;
}

/* --- Allocation, CLI & Entrypoint --- */

static int alloc_stage_buffers(int open_canvas) {
    if (!sm) {
        sm = (StageMem *)vibe_alloc((unsigned)sizeof(StageMem));
        if (!sm) return -VIBE_ENOMEM;
    }
    if (open_canvas) {
        int rc = ag_init();
        if (rc < 0) return rc;
    } else {
        if (!ag_fb) {
            ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
            if (!ag_fb) return -VIBE_ENOMEM;
        }
        if (!ag_io_scratch) {
            ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
            if (!ag_io_scratch) return -VIBE_ENOMEM;
        }
    }
    init_luts();
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "LightCraft - 2D Real-Time Raycast Lighting & Shadow Studio (640x360)\n"
        "Usage: lightcraft [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Render multi-light raycast stage offscreen, export\n"
        "               /home/user/lightcraft-test.bmp, and exit 0 on success\n"
        "\n"
        "Interactive Controls:\n"
        "  Click stage  Move selected light source in real time\n"
        "  1-4          Select Light 1..4 (Amber, Cyan, Magenta, Emerald)\n"
        "  t / o        Toggle selected light On/Off / Orbit animation\n"
        "  Space        Toggle global Animate Lights\n"
        "  p            Cycle Wall Preset (Gallery, Columns, Maze, Prism)\n"
        "  f            Toggle Soft Penumbra / Crisp Hard Shadows\n"
        "  [ / ]        Decrease / Increase light radius\n"
        "  - / =        Decrease / Increase light intensity\n"
        "  i/j/k/l      Nudge selected light position\n"
        "  s            Export lit stage as 24-bit BMP (/home/user/lightcraft.bmp)\n"
        "  r            Reset preset & color grade\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_stage_buffers(0) < 0) {
        vibe_print("lightcraft: FAIL alloc\n");
        return 1;
    }

    /* Verify all 4 architectural presets build & render without error */
    for (int p = NUM_PRESETS - 1; p >= 0; --p) {
        load_preset(p);
        render_stage_lighting();
        blit_stage_2x();
    }
    /* Step orbit briefly and re-render default Gallery stage for test export */
    update_orbit_lights(40);
    render_and_handle_ui(0, 0, 0, 1);

    /* Verify real illumination contrast (both bright lit & shadowed regions exist) */
    int bright_cnt = 0, dark_cnt = 0;
    for (int y = 0; y < STAGE_H; y += 2) {
        for (int x = 0; x < STAGE_W; x += 2) {
            unsigned px = ag_getpx(STAGE_X + x, STAGE_Y + y);
            int lum = (int)((px >> 16) & 255u) + (int)((px >> 8) & 255u) + (int)(px & 255u);
            if (lum >= 360) ++bright_cnt;
            if (lum <= 140) ++dark_cnt;
        }
    }
    if (bright_cnt < 200 || dark_cnt < 200) {
        vibe_print("lightcraft: FAIL render contrast\n");
        return 1;
    }

    const char *out_path = "/home/user/lightcraft-test.bmp";
    long rc = export_stage_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        /* Allow idempotent re-runs when valid BMP already exists */
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("lightcraft: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("lightcraft: FAIL save bmp\n");
        return 1;
    }

    vibe_print("lightcraft: OK\n");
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
        vibe_print("lightcraft: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_stage_buffers(1) < 0) {
        vibe_print("lightcraft: unable to open 640x360 canvas\n");
        return 1;
    }

    load_preset(0);

    long last_ms = vibe_clock_ms();
    if (last_ms < 0) last_ms = 0;

    int running = 1;
    int dirty = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            Light *sl = &lights[sel_light];
            if (k >= '1' && k <= '4') {
                sel_light = (int)(k - '1');
                dirty = 1;
            } else if (k == ' ') {
                animate_on = !animate_on;
                dirty = 1;
            } else if (k == 't' || k == 'T') {
                sl->on = !sl->on;
                dirty = 1;
            } else if (k == 'o' || k == 'O') {
                sl->orbit = !sl->orbit;
                if (sl->orbit) {
                    int off_x = (sl->orx * cos256_fp(sl->phase)) >> 8;
                    int off_y = (sl->ory * sin256_fp(sl->phase)) >> 8;
                    sl->ox = sl->x - off_x;
                    sl->oy = sl->y - off_y;
                }
                dirty = 1;
            } else if (k == 'p' || k == 'P') {
                load_preset((cur_preset + 1) % NUM_PRESETS);
                dirty = 1;
            } else if (k == 'f' || k == 'F') {
                soft_shadows = !soft_shadows;
                dirty = 1;
            } else if (k == '[') {
                sl->radius = ag_clamp(sl->radius - 10, MIN_RADIUS, MAX_RADIUS);
                dirty = 1;
            } else if (k == ']') {
                sl->radius = ag_clamp(sl->radius + 10, MIN_RADIUS, MAX_RADIUS);
                dirty = 1;
            } else if (k == '-') {
                sl->intensity = ag_clamp(sl->intensity - 12, 0, 200);
                dirty = 1;
            } else if (k == '=' || k == '+') {
                sl->intensity = ag_clamp(sl->intensity + 12, 0, 200);
                dirty = 1;
            } else if (k == 'i' || k == 'I' || k == 'k' || k == 'K' ||
                       k == 'j' || k == 'J' || k == 'l' || k == 'L') {
                int nx = sl->x, ny = sl->y;
                if (k == 'i' || k == 'I') ny -= 6;
                if (k == 'k' || k == 'K') ny += 6;
                if (k == 'j' || k == 'J') nx -= 6;
                if (k == 'l' || k == 'L') nx += 6;
                push_out_of_obstacles(&nx, &ny);
                sl->x = nx;
                sl->y = ny;
                int off_x = (sl->orx * cos256_fp(sl->phase)) >> 8;
                int off_y = (sl->ory * sin256_fp(sl->phase)) >> 8;
                sl->ox = sl->x - off_x;
                sl->oy = sl->y - off_y;
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                trigger_interactive_export();
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                ambient_lvl = 22;
                warmth = 0;
                exposure = 105;
                soft_shadows = 1;
                load_preset(cur_preset);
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

        /* Advance animated orbiting lights */
        long now = vibe_clock_ms();
        if (now < 0) now = last_ms + 33;
        int dt = (int)(now - last_ms);
        last_ms = now;
        if (dt < 0 || dt > 80) dt = 33;

        int any_orbiting = 0;
        if (animate_on) {
            for (int i = 0; i < MAX_LIGHTS; ++i) {
                if (lights[i].on && lights[i].orbit) { any_orbiting = 1; break; }
            }
        }
        if (any_orbiting) {
            update_orbit_lights(dt);
            dirty = 1;
        }

        /* Expire status toast cleanly */
        if (toast_msg[0] != 0 && (int)((unsigned)now - toast_until) >= 0) {
            toast_msg[0] = 0;
            dirty = 1;
        }

        if (dirty) {
            render_and_handle_ui(clicked, mx, my, 1);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(any_orbiting ? 16u : 25u);
    }

    return 0;
}
