/* VibeFluid - Real-Time 2D Navier-Stokes Eulerian Fluid & Smoke Studio (640x360)
 * Native x86-64 ELF64 graphical application for VibeOS.
 * Pure integer fixed-point (Q12) Jos Stam Stable Fluids solver on an 88x62 grid,
 * smoothly 5x bilinear-upsampled into a 440x310 HDR-tonemapped studio viewport:
 *   - Semi-Lagrangian back-tracing velocity & RGB dye advection
 *   - Discrete divergence + iterative Jacobi pressure projection (incompressible flow)
 *   - Fedkiw-Stam-Jensen vorticity confinement & thermal buoyancy force
 *   - 4 live presets (Dual Opposing Jets, Thermal Smoke Plume, Vortex Ring, Clean Canvas)
 *   - 4 glowing palettes (Neon, Fire, Ocean, Rainbow), interactive swirl bursts,
 *     velocity arrow field overlay, and 24-bit BMP export.
 * Freestanding C99, zero host libc, zero FPU/libm dependencies. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Studio Viewport & Panel Geometry (640x360) --- */
#define GW       88
#define GH       62
#define N_CELLS  (GW * GH)   /* 5456 cells */
#define UP_SCALE 5

#define STAGE_X  6
#define STAGE_Y  28
#define STAGE_W  (GW * UP_SCALE) /* 440 */
#define STAGE_H  (GH * UP_SCALE) /* 310 */

#define PANEL_X  452
#define PANEL_Y  27
#define PANEL_W  183
#define PANEL_H  312

/* --- Q12 Fixed-Point Constants (1.0 = 4096) --- */
#define FP_SHIFT    12
#define FP_ONE      4096
#define FP_HALF     2048
#define VEL_MAX     (6 * FP_ONE)    /* 6.0 cells/step clamp */
#define DYE_MAX     (12 * FP_ONE)   /* 12.0 HDR density cap */

#define JACOBI_PASS1 14
#define JACOBI_PASS2 24

/* --- Presets & Palettes --- */
#define PRESET_JETS   0
#define PRESET_PLUME  1
#define PRESET_VORTEX 2
#define PRESET_CLEAN  3
#define NUM_PRESETS   4

#define PAL_NEON    0
#define PAL_FIRE    1
#define PAL_OCEAN   2
#define PAL_RAINBOW 3
#define NUM_PALS    4

/* --- Dynamically Allocated Navier-Stokes Fluid State --- */
typedef struct {
    int *u;
    int *v;
    int *u0;
    int *v0;
    int *p;
    int *div;
    int *curl;
    int *dr;
    int *dg;
    int *db;
    int *dr0;
    int *dg0;
    int *db0;
    unsigned char *cell_r;
    unsigned char *cell_g;
    unsigned char *cell_b;
    void *slab;
} FluidGrid;

static FluidGrid g_fluid;

/* Precomputed 5x cell-centered bilinear upsample lookup tables */
static unsigned short g_ux0[STAGE_W];
static unsigned short g_ux1[STAGE_W];
static unsigned char  g_uw0[STAGE_W];
static unsigned char  g_uw1[STAGE_W];

static unsigned short g_uy0[STAGE_H];
static unsigned short g_uy1[STAGE_H];
static unsigned char  g_vw0[STAGE_H];
static unsigned char  g_vw1[STAGE_H];

static int g_row_r[GW];
static int g_row_g[GW];
static int g_row_b[GW];

/* --- Application & Simulation Parameters --- */
static int g_preset = PRESET_JETS;
static int g_palette = PAL_NEON;
static int g_palette_locked = 0;

static int g_swirl = 54;       /* Vorticity confinement (0..100) */
static int g_decay = 24;       /* Dye dissipation rate (0..100) */
static int g_force = 65;       /* Emitter / burst strength (0..100) */
static int g_paused = 0;
static int g_show_vectors = 0;

static unsigned g_step = 0;
static int g_click_hue = 0;
static int g_click_spin = 1;
static int g_has_prev_click = 0;
static int g_prev_gx = 0;
static int g_prev_gy = 0;
static unsigned g_prev_click_ms = 0;
static int g_has_user_ink = 0;

/* Live telemetry */
static long long g_last_div_before = 0;
static long long g_last_div_after = 0;
static int g_div_red_pct = 0;
static int g_max_vel_q12 = 0;
static int g_ink_pct = 0;
static int g_step_ms = 0;

/* Toast notification */
static char g_toast[64];
static unsigned g_toast_until = 0;

static const char *const g_preset_btn[NUM_PRESETS] = {
    "1 JETS", "2 PLUME", "3 VORTEX", "4 CLEAN"
};
static const char *const g_preset_short[NUM_PRESETS] = {
    "JETS", "PLUME", "VORTEX", "CLEAN"
};
static const char *const g_preset_name[NUM_PRESETS] = {
    "Dual Opposing Jets",
    "Thermal Smoke Plume",
    "Vortex Ring Spinner",
    "Clean Canvas"
};
static const char *const g_pal_name[NUM_PALS] = {
    "NEON", "FIRE", "OCEAN", "RAINBOW"
};

/* --- Small String & Integer Math Helpers --- */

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

static void set_toast(const char *msg, unsigned duration_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    g_toast_until = (unsigned)now + duration_ms;
}

static inline int div_round_pow2(long long v, int sh) {
    long long half = 1LL << (sh - 1);
    if (v >= 0) return (int)((v + half) >> sh);
    return -(int)(((-v) + half) >> sh);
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

/* --- Palette Evaluation (Q12 RGB in 0..FP_ONE) --- */

static void palette_color_q12(int pal, int deg, int *or_, int *og_, int *ob_) {
    /* 4 key color stops per curated palette (0, 90, 180, 270 deg) */
    static const short stops[3][4][3] = {
        /* PAL_NEON: Electric Cyan -> Electric Violet -> Hot Magenta -> Acid Teal */
        {
            {  160, 3820, 4096 },
            { 2100,  360, 4096 },
            { 4096,  240, 2980 },
            {  280, 4096, 2380 }
        },
        /* PAL_FIRE: Molten Gold -> Blazing Orange -> Deep Crimson -> Solar Amber */
        {
            { 4096, 2240,  140 },
            { 4096,  920,   45 },
            { 3600,  220,   80 },
            { 4096, 3260,  460 }
        },
        /* PAL_OCEAN: Bioluminescent Aqua -> Cerulean -> Deep Indigo -> Seafoam */
        {
            {  140, 3920, 3420 },
            {  220, 2150, 4096 },
            {  540,  860, 4096 },
            {  420, 3820, 2280 }
        }
    };

    deg %= 360;
    if (deg < 0) deg += 360;

    if (pal == PAL_RAINBOW) {
        unsigned rgb = ag_hsv(deg, 240, 255);
        *or_ = (int)((rgb >> 16) & 255u) * 16;
        *og_ = (int)((rgb >> 8) & 255u) * 16;
        *ob_ = (int)(rgb & 255u) * 16;
        return;
    }

    if (pal < 0 || pal > 2) pal = PAL_NEON;
    int seg = deg / 90;
    int rem = deg - seg * 90; /* 0..89 */
    int next = (seg + 1) & 3;
    int inv = 90 - rem;

    *or_ = (stops[pal][seg][0] * inv + stops[pal][next][0] * rem) / 90;
    *og_ = (stops[pal][seg][1] * inv + stops[pal][next][1] * rem) / 90;
    *ob_ = (stops[pal][seg][2] * inv + stops[pal][next][2] * rem) / 90;
}

static unsigned palette_rgb24(int pal, int deg) {
    int r, g, b;
    palette_color_q12(pal, deg, &r, &g, &b);
    return ag_rgb(r >> 4, g >> 4, b >> 4);
}

/* --- Upsampling Table & Buffer Allocation --- */

static void init_upsample_tables(void) {
    /* Map each screen pixel center inside 5x cell blocks to exact 5-step
     * cell-centered bilinear weights (uw0 + uw1 == 5). */
    for (int sx = 0; sx < STAGE_W; ++sx) {
        int gx = sx / UP_SCALE;
        int dx = sx - gx * UP_SCALE; /* 0,1,2,3,4; cell center is dx=2 */
        int i0, i1, w0, w1;
        if (dx < 2) {
            i0 = gx - 1;
            i1 = gx;
            w0 = 2 - dx; /* dx=0 -> 2/5 prev, 3/5 cur; dx=1 -> 1/5 prev, 4/5 cur */
            w1 = 3 + dx;
        } else {
            i0 = gx;
            i1 = gx + 1;
            w0 = 7 - dx; /* dx=2 -> 5/5 cur; dx=3 -> 4/5 cur, 1/5 next; dx=4 -> 3/5, 2/5 */
            w1 = dx - 2;
        }
        if (i0 < 0) i0 = 0;
        if (i1 >= GW) i1 = GW - 1;
        g_ux0[sx] = (unsigned short)i0;
        g_ux1[sx] = (unsigned short)i1;
        g_uw0[sx] = (unsigned char)w0;
        g_uw1[sx] = (unsigned char)w1;
    }

    for (int sy = 0; sy < STAGE_H; ++sy) {
        int gy = sy / UP_SCALE;
        int dy = sy - gy * UP_SCALE;
        int j0, j1, w0, w1;
        if (dy < 2) {
            j0 = gy - 1;
            j1 = gy;
            w0 = 2 - dy;
            w1 = 3 + dy;
        } else {
            j0 = gy;
            j1 = gy + 1;
            w0 = 7 - dy;
            w1 = dy - 2;
        }
        if (j0 < 0) j0 = 0;
        if (j1 >= GH) j1 = GH - 1;
        g_uy0[sy] = (unsigned short)j0;
        g_uy1[sy] = (unsigned short)j1;
        g_vw0[sy] = (unsigned char)w0;
        g_vw1[sy] = (unsigned char)w1;
    }
}

static int alloc_all_buffers(int open_canvas) {
    if (!g_fluid.slab) {
        unsigned int_bytes = (unsigned)(13 * N_CELLS) * (unsigned)sizeof(int);
        unsigned rgb_bytes = (unsigned)(3 * N_CELLS);
        unsigned total = int_bytes + rgb_bytes + 64u;
        unsigned char *mem = (unsigned char *)vibe_alloc(total);
        if (!mem) return -VIBE_ENOMEM;

        g_fluid.slab = mem;
        int *ip = (int *)mem;
        g_fluid.u    = ip + 0 * N_CELLS;
        g_fluid.v    = ip + 1 * N_CELLS;
        g_fluid.u0   = ip + 2 * N_CELLS;
        g_fluid.v0   = ip + 3 * N_CELLS;
        g_fluid.p    = ip + 4 * N_CELLS;
        g_fluid.div  = ip + 5 * N_CELLS;
        g_fluid.curl = ip + 6 * N_CELLS;
        g_fluid.dr   = ip + 7 * N_CELLS;
        g_fluid.dg   = ip + 8 * N_CELLS;
        g_fluid.db   = ip + 9 * N_CELLS;
        g_fluid.dr0  = ip + 10 * N_CELLS;
        g_fluid.dg0  = ip + 11 * N_CELLS;
        g_fluid.db0  = ip + 12 * N_CELLS;

        unsigned char *cp = mem + int_bytes;
        g_fluid.cell_r = cp + 0 * N_CELLS;
        g_fluid.cell_g = cp + 1 * N_CELLS;
        g_fluid.cell_b = cp + 2 * N_CELLS;
    }

    init_upsample_tables();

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

static void fluid_clear(void) {
    unsigned bytes = (unsigned)N_CELLS * (unsigned)sizeof(int);
    vu_memset(g_fluid.u,    0, bytes);
    vu_memset(g_fluid.v,    0, bytes);
    vu_memset(g_fluid.u0,   0, bytes);
    vu_memset(g_fluid.v0,   0, bytes);
    vu_memset(g_fluid.p,    0, bytes);
    vu_memset(g_fluid.div,  0, bytes);
    vu_memset(g_fluid.curl, 0, bytes);
    vu_memset(g_fluid.dr,   0, bytes);
    vu_memset(g_fluid.dg,   0, bytes);
    vu_memset(g_fluid.db,   0, bytes);
    vu_memset(g_fluid.dr0,  0, bytes);
    vu_memset(g_fluid.dg0,  0, bytes);
    vu_memset(g_fluid.db0,  0, bytes);
    g_step = 0;
    g_last_div_before = 0;
    g_last_div_after = 0;
    g_div_red_pct = 0;
    g_max_vel_q12 = 0;
    g_ink_pct = 0;
    g_has_prev_click = 0;
    g_has_user_ink = 0;
}

/* --- Navier-Stokes Stable Fluids Core (Pure Fixed-Point Q12) --- */

/* Boundary conditions:
 * b == 0: Neumann zero-gradient (scalar dye, pressure)
 * b == 1: Horizontal velocity u (reflect on left/right walls, slip on top/bottom)
 * b == 2: Vertical velocity v   (reflect on top/bottom walls, slip on left/right) */
static void set_bnd(int b, int *x) {
    for (int i = 1; i < GW - 1; ++i) {
        x[i]                      = (b == 2) ? -x[GW + i] : x[GW + i];
        x[(GH - 1) * GW + i]      = (b == 2) ? -x[(GH - 2) * GW + i] : x[(GH - 2) * GW + i];
    }
    for (int j = 1; j < GH - 1; ++j) {
        int row = j * GW;
        x[row]                    = (b == 1) ? -x[row + 1] : x[row + 1];
        x[row + GW - 1]           = (b == 1) ? -x[row + GW - 2] : x[row + GW - 2];
    }
    x[0]                          = (x[1] + x[GW]) / 2;
    x[GW - 1]                     = (x[GW - 2] + x[2 * GW - 1]) / 2;
    x[(GH - 1) * GW]              = (x[(GH - 2) * GW] + x[(GH - 1) * GW + 1]) / 2;
    x[GH * GW - 1]                = (x[GH * GW - 2] + x[(GH - 1) * GW - 1]) / 2;
}

/* Compute discrete L1 norm of velocity divergence over all interior cells */
static long long compute_divergence_l1(const int *u, const int *v) {
    long long sum = 0;
    for (int j = 1; j < GH - 1; ++j) {
        int row = j * GW;
        for (int i = 1; i < GW - 1; ++i) {
            int idx = row + i;
            int d = ((u[idx + 1] - u[idx - 1]) + (v[idx + GW] - v[idx - GW])) / 2;
            sum += (long long)(d < 0 ? -d : d);
        }
    }
    return sum;
}

/* Iterative Red-Black Over-Relaxed Jacobi pressure projection (Q16 internal):
 * solves Laplacian(p) = -div(u,v) with omega = 27/16 (1.6875) for rapid
 * divergence elimination and crisp incompressible vortex formation. */
static void project_velocity(int *u, int *v, int iters,
                             long long *div_in_out, long long *div_out_out) {
    int *div = g_fluid.div;
    int *p = g_fluid.p;
    long long d_in = 0;

    for (int j = 1; j < GH - 1; ++j) {
        int row = j * GW;
        for (int i = 1; i < GW - 1; ++i) {
            int idx = row + i;
            int d = -((u[idx + 1] - u[idx - 1]) + (v[idx + GW] - v[idx - GW])) / 2;
            div[idx] = d << 4; /* Q16 internal precision avoids integer leak */
            p[idx] = 0;
            d_in += (long long)(d < 0 ? -d : d);
        }
    }
    set_bnd(0, div);
    set_bnd(0, p);

    for (int k = 0; k < iters; ++k) {
        for (int color = 0; color < 2; ++color) {
            for (int j = 1; j < GH - 1; ++j) {
                int row = j * GW;
                int i0 = 1 + ((j + color) & 1);
                for (int i = i0; i < GW - 1; i += 2) {
                    int idx = row + i;
                    long long rhs = (long long)div[idx] + p[idx - 1] + p[idx + 1] +
                                    p[idx - GW] + p[idx + GW];
                    int pj = div_round_pow2(rhs, 2);
                    p[idx] += (int)(((long long)(pj - p[idx]) * 27LL) >> 4);
                }
            }
            set_bnd(0, p);
        }
    }

    /* Subtract pressure gradient to enforce div(u, v) -> 0 */
    for (int j = 1; j < GH - 1; ++j) {
        int row = j * GW;
        for (int i = 1; i < GW - 1; ++i) {
            int idx = row + i;
            int gx = div_round_pow2((long long)(p[idx + 1] - p[idx - 1]), 5);
            int gy = div_round_pow2((long long)(p[idx + GW] - p[idx - GW]), 5);
            u[idx] = ag_clamp(u[idx] - gx, -VEL_MAX, VEL_MAX);
            v[idx] = ag_clamp(v[idx] - gy, -VEL_MAX, VEL_MAX);
        }
    }
    set_bnd(1, u);
    set_bnd(2, v);

    if (div_in_out) *div_in_out = d_in;
    if (div_out_out) *div_out_out = compute_divergence_l1(u, v);
}

/* Fedkiw-Stam-Jensen Vorticity Confinement: amplifies fine swirling eddies */
static void apply_vorticity_confinement(int *u, int *v, int strength) {
    if (strength <= 0) return;
    int *curl = g_fluid.curl;

    for (int j = 1; j < GH - 1; ++j) {
        int row = j * GW;
        for (int i = 1; i < GW - 1; ++i) {
            int idx = row + i;
            curl[idx] = ((v[idx + 1] - v[idx - 1]) - (u[idx + GW] - u[idx - GW])) / 2;
        }
    }
    set_bnd(0, curl);

    for (int j = 2; j < GH - 2; ++j) {
        int row = j * GW;
        for (int i = 2; i < GW - 2; ++i) {
            int idx = row + i;
            int w = curl[idx];
            if (w == 0) continue;

            int dw_dx = (ag_abs(curl[idx + 1]) - ag_abs(curl[idx - 1])) / 2;
            int dw_dy = (ag_abs(curl[idx + GW]) - ag_abs(curl[idx - GW])) / 2;
            unsigned long long mag2 = (unsigned long long)((long long)dw_dx * dw_dx +
                                                           (long long)dw_dy * dw_dy);
            if (mag2 < 64ULL) continue;
            long long mag = (long long)isqrt64(mag2);
            if (mag < 8LL) continue;

            long long nx = ((long long)dw_dx * FP_ONE) / mag;
            long long ny = ((long long)dw_dy * FP_ONE) / mag;

            /* Screen coords (x right, y down): curl > 0 is clockwise swirl;
             * N points toward vortex core, so F = eps * (+ny * w, -nx * w). */
            long long eps = (long long)strength * 3LL;
            int fx = div_round_pow2(ny * (long long)w * eps, FP_SHIFT + 10);
            int fy = div_round_pow2(-nx * (long long)w * eps, FP_SHIFT + 10);

            fx = ag_clamp(fx, -1280, 1280);
            fy = ag_clamp(fy, -1280, 1280);

            u[idx] = ag_clamp(u[idx] + fx, -VEL_MAX, VEL_MAX);
            v[idx] = ag_clamp(v[idx] + fy, -VEL_MAX, VEL_MAX);
        }
    }
    set_bnd(1, u);
    set_bnd(2, v);
}

/* Thermal buoyancy: warm dense dye rises upward (negative y in screen space) */
static void apply_buoyancy(int *v, int coeff) {
    if (coeff <= 0) return;
    const int *dr = g_fluid.dr;
    const int *dg = g_fluid.dg;
    const int *db = g_fluid.db;

    for (int j = 1; j < GH - 1; ++j) {
        int row = j * GW;
        for (int i = 1; i < GW - 1; ++i) {
            int idx = row + i;
            int heat = (dr[idx] + dg[idx] + db[idx]) / 3;
            if (heat > 32) {
                int lift = (int)(((long long)heat * (long long)coeff) >> 10);
                if (lift > 640) lift = 640;
                v[idx] = ag_clamp(v[idx] - lift, -VEL_MAX, VEL_MAX);
            }
        }
    }
    set_bnd(2, v);
}

/* Semi-Lagrangian back-tracing advection for velocity (signed, gentle viscous drag) */
static void advect_velocity(int *dst_u, int *dst_v, const int *src_u, const int *src_v) {
    const int xmin = FP_HALF;
    const int xmax = ((GW - 2) << FP_SHIFT) + FP_HALF;
    const int ymin = FP_HALF;
    const int ymax = ((GH - 2) << FP_SHIFT) + FP_HALF;
    const long long drag = 4076; /* ~0.995 viscous retention per step */

    for (int j = 1; j < GH - 1; ++j) {
        int row = j * GW;
        int y_base = j << FP_SHIFT;
        for (int i = 1; i < GW - 1; ++i) {
            int idx = row + i;
            int x = (i << FP_SHIFT) - src_u[idx];
            int y = y_base - src_v[idx];

            if (x < xmin) x = xmin;
            else if (x > xmax) x = xmax;
            if (y < ymin) y = ymin;
            else if (y > ymax) y = ymax;

            int i0 = x >> FP_SHIFT;
            int j0 = y >> FP_SHIFT;
            int fx = x & (FP_ONE - 1);
            int fy = y & (FP_ONE - 1);
            int ix = FP_ONE - fx;
            int iy = FP_ONE - fy;

            int r0 = j0 * GW + i0;
            int r1 = r0 + GW;

            long long tu = (long long)ix * src_u[r0] + (long long)fx * src_u[r0 + 1];
            long long bu = (long long)ix * src_u[r1] + (long long)fx * src_u[r1 + 1];
            int nu = div_round_pow2((long long)iy * tu + (long long)fy * bu, FP_SHIFT * 2);

            long long tv = (long long)ix * src_v[r0] + (long long)fx * src_v[r0 + 1];
            long long bv = (long long)ix * src_v[r1] + (long long)fx * src_v[r1 + 1];
            int nv = div_round_pow2((long long)iy * tv + (long long)fy * bv, FP_SHIFT * 2);

            dst_u[idx] = ag_clamp(div_round_pow2((long long)nu * drag, FP_SHIFT), -VEL_MAX, VEL_MAX);
            dst_v[idx] = ag_clamp(div_round_pow2((long long)nv * drag, FP_SHIFT), -VEL_MAX, VEL_MAX);
        }
    }
    set_bnd(1, dst_u);
    set_bnd(2, dst_v);
}

/* Semi-Lagrangian back-tracing advection for all 3 RGB dye channels simultaneously */
static void advect_dye_rgb(int *dr, int *dg, int *db,
                           const int *sr, const int *sg, const int *sb,
                           const int *u, const int *v, int decay_slider) {
    const int xmin = FP_HALF;
    const int xmax = ((GW - 2) << FP_SHIFT) + FP_HALF;
    const int ymin = FP_HALF;
    const int ymax = ((GH - 2) << FP_SHIFT) + FP_HALF;
    /* keep in [3894..4094] (0.951..0.9995 retention per step) */
    const long long keep = (long long)(FP_ONE - 2 - decay_slider * 2);

    for (int j = 1; j < GH - 1; ++j) {
        int row = j * GW;
        int y_base = j << FP_SHIFT;
        for (int i = 1; i < GW - 1; ++i) {
            int idx = row + i;
            int x = (i << FP_SHIFT) - u[idx];
            int y = y_base - v[idx];

            if (x < xmin) x = xmin;
            else if (x > xmax) x = xmax;
            if (y < ymin) y = ymin;
            else if (y > ymax) y = ymax;

            int i0 = x >> FP_SHIFT;
            int j0 = y >> FP_SHIFT;
            int fx = x & (FP_ONE - 1);
            int fy = y & (FP_ONE - 1);
            int ix = FP_ONE - fx;
            int iy = FP_ONE - fy;

            int r0 = j0 * GW + i0;
            int r1 = r0 + GW;

            long long tr = (long long)ix * sr[r0] + (long long)fx * sr[r0 + 1];
            long long br = (long long)ix * sr[r1] + (long long)fx * sr[r1 + 1];
            long long vr = ((long long)iy * tr + (long long)fy * br) >> (FP_SHIFT * 2);

            long long tg = (long long)ix * sg[r0] + (long long)fx * sg[r0 + 1];
            long long bg = (long long)ix * sg[r1] + (long long)fx * sg[r1 + 1];
            long long vg = ((long long)iy * tg + (long long)fy * bg) >> (FP_SHIFT * 2);

            long long tb = (long long)ix * sb[r0] + (long long)fx * sb[r0 + 1];
            long long bb = (long long)ix * sb[r1] + (long long)fx * sb[r1 + 1];
            long long vb = ((long long)iy * tb + (long long)fy * bb) >> (FP_SHIFT * 2);

            dr[idx] = (int)((vr * keep) >> FP_SHIFT);
            dg[idx] = (int)((vg * keep) >> FP_SHIFT);
            db[idx] = (int)((vb * keep) >> FP_SHIFT);
        }
    }
    set_bnd(0, dr);
    set_bnd(0, dg);
    set_bnd(0, db);
}

/* Smooth C1 quartic Gaussian-like impulse splat for emitters and user clicks */
static void splat_impulse(int cx, int cy, int radius,
                          int vx, int vy, int swirl_q12,
                          int r, int g, int b) {
    if (radius < 1) radius = 1;
    int r2 = radius * radius;
    long long r4 = (long long)r2 * (long long)r2;

    int x0 = ag_max(1, cx - radius);
    int x1 = ag_min(GW - 2, cx + radius);
    int y0 = ag_max(1, cy - radius);
    int y1 = ag_min(GH - 2, cy + radius);

    for (int y = y0; y <= y1; ++y) {
        int dy = y - cy;
        int row = y * GW;
        for (int x = x0; x <= x1; ++x) {
            int dx = x - cx;
            int d2 = dx * dx + dy * dy;
            if (d2 >= r2) continue;

            long long w1 = (long long)(r2 - d2);
            long long w = (w1 * w1 * (long long)FP_ONE) / r4; /* 0..4096 */
            int idx = row + x;

            int du = (int)(((long long)vx * w) >> FP_SHIFT);
            int dv = (int)(((long long)vy * w) >> FP_SHIFT);

            if (swirl_q12 != 0) {
                /* Smooth tangential swirl (-dy, +dx) peaking inside the splat */
                du += (int)(((long long)(-dy) * (long long)swirl_q12 * w) /
                            ((long long)radius * (long long)FP_ONE));
                dv += (int)(((long long)(+dx) * (long long)swirl_q12 * w) /
                            ((long long)radius * (long long)FP_ONE));
            }

            g_fluid.u[idx] = ag_clamp(g_fluid.u[idx] + du, -VEL_MAX, VEL_MAX);
            g_fluid.v[idx] = ag_clamp(g_fluid.v[idx] + dv, -VEL_MAX, VEL_MAX);

            int nr = g_fluid.dr[idx] + (int)(((long long)r * w) >> FP_SHIFT);
            int ng = g_fluid.dg[idx] + (int)(((long long)g * w) >> FP_SHIFT);
            int nb = g_fluid.db[idx] + (int)(((long long)b * w) >> FP_SHIFT);
            g_fluid.dr[idx] = ag_clamp(nr, 0, DYE_MAX);
            g_fluid.dg[idx] = ag_clamp(ng, 0, DYE_MAX);
            g_fluid.db[idx] = ag_clamp(nb, 0, DYE_MAX);
        }
    }
}

/* Inject interactive glowing swirling burst at grid cell (gx, gy) */
static void inject_user_burst(int gx, int gy, int use_stroke) {
    int eff_force = ag_max(g_force, 40);
    int r, g, b;
    palette_color_q12(g_palette, g_click_hue, &r, &g, &b);
    g_click_hue = (g_click_hue + 53) % 360;

    int vx = 0, vy = 0;
    long now = vibe_clock_ms();
    unsigned now_u = (now > 0) ? (unsigned)now : 0u;

    if (use_stroke && g_has_prev_click && (now_u - g_prev_click_ms) < 1600u) {
        int sdx = gx - g_prev_gx;
        int sdy = gy - g_prev_gy;
        int dist2 = sdx * sdx + sdy * sdy;
        if (dist2 >= 4 && dist2 <= 900) {
            int dist = (int)ag_isqrt((unsigned)dist2);
            if (dist < 1) dist = 1;
            vx = (sdx * eff_force * 120) / dist;
            vy = (sdy * eff_force * 120) / dist;
        }
    }

    if (vx == 0 && vy == 0) {
        /* Launch each fresh click as an energetic curving vortex comet */
        int ang = (g_click_hue * 3) % 360;
        vx = (ag_cos256(ang) * eff_force * 135) / 256;
        vy = (ag_sin256(ang) * eff_force * 135) / 256;
    }

    int swirl = g_click_spin * (eff_force * 150);
    g_click_spin = -g_click_spin;

    /* Bright core + secondary harmonic ring dye */
    splat_impulse(gx, gy, 7, vx, vy, swirl,
                  (r * 28) / 10, (g * 28) / 10, (b * 28) / 10);

    int r2, g2, b2;
    palette_color_q12(g_palette, g_click_hue + 40, &r2, &g2, &b2);
    splat_impulse(gx, gy, 4, vx / 2, vy / 2, swirl / 2,
                  (r2 * 14) / 10, (g2 * 14) / 10, (b2 * 14) / 10);

    g_prev_gx = gx;
    g_prev_gy = gy;
    g_prev_click_ms = now_u;
    g_has_prev_click = 1;
    g_has_user_ink = 1;
}

/* Apply continuous emitters for the active preset */
static void apply_preset_emitters(void) {
    if (g_force <= 0 || g_preset == PRESET_CLEAN) return;

    int t = (int)(g_step & 0x3fffu);

    if (g_preset == PRESET_JETS) {
        /* Dual Opposing Jets: Cyan vs Magenta colliding into Kelvin-Helmholtz swirls */
        int jvel = g_force * 142;
        int s1 = ag_sin256((t * 9) % 360);
        int s2 = ag_sin256((t * 11 + 135) % 360);
        int y1 = (GH / 2) + (s1 * 3) / 256;
        int y2 = (GH / 2) + (s2 * 3) / 256;
        int vy1 = (s1 * jvel) / 1500;
        int vy2 = (s2 * jvel) / 1500;

        int hue_base = (g_palette == PAL_RAINBOW) ? ((t * 2) % 360) : 0;
        int ra, ga, ba, rb, gb, bb;
        palette_color_q12(g_palette, hue_base, &ra, &ga, &ba);
        palette_color_q12(g_palette, hue_base + 180, &rb, &gb, &bb);

        int dye_mul = 58 + (g_force * 7) / 10; /* ~103% at force=65 for crisp saturation */
        splat_impulse(9, y1, 5, +jvel, vy1, +jvel / 6,
                      (ra * dye_mul) / 100, (ga * dye_mul) / 100, (ba * dye_mul) / 100);
        splat_impulse(GW - 10, y2, 5, -jvel, vy2, -jvel / 6,
                      (rb * dye_mul) / 100, (gb * dye_mul) / 100, (bb * dye_mul) / 100);
    } else if (g_preset == PRESET_PLUME) {
        /* Thermal Smoke Plume: buoyant rising column with natural swaying curls */
        int sway = ag_sin256((t * 8) % 360) + ag_sin256((t * 19 + 70) % 360) / 2;
        int cx = (GW / 2) + (sway * 4) / 384;
        int vx = (sway * g_force * 20) / 384;
        int vy = -(g_force * 96);

        int h_core = (g_palette == PAL_RAINBOW) ? ((t * 3) % 360)
                                                : ((ag_sin256((t * 4) % 360) * 35) / 256);
        int h_edge = h_core + 145;
        int r1, g1, b1, r2, g2, b2;
        palette_color_q12(g_palette, h_core, &r1, &g1, &b1);
        palette_color_q12(g_palette, h_edge, &r2, &g2, &b2);

        int dye_mul = 56 + (g_force * 7) / 10;
        splat_impulse(cx, GH - 8, 6, vx, vy, (sway * g_force * 10) / 256,
                      (r2 * dye_mul) / 145, (g2 * dye_mul) / 145, (b2 * dye_mul) / 145);
        splat_impulse(cx, GH - 7, 4, vx / 2, (vy * 5) / 4, 0,
                      (r1 * dye_mul) / 105, (g1 * dye_mul) / 105, (b1 * dye_mul) / 105);
    } else if (g_preset == PRESET_VORTEX) {
        /* Vortex Ring Spinner: 3 orbiting tangential nozzles weaving a fluid galaxy */
        int base_ang = (t * 5) % 360;
        int rad_pulse = ag_sin256((t * 6) % 360);
        int rx_orb = 18 + (rad_pulse * 3) / 256;
        int ry_orb = 15 + (rad_pulse * 2) / 256;
        int dye_mul = 54 + (g_force * 6) / 10;

        for (int k = 0; k < 3; ++k) {
            int ang = (base_ang + k * 120) % 360;
            int ca = ag_cos256(ang);
            int sa = ag_sin256(ang);
            int gx = (GW / 2) + (ca * rx_orb) / 256;
            int gy = (GH / 2) + (sa * ry_orb) / 256;

            /* Tangential + subtle inward spiral velocity */
            int vx = ((-sa * 5 - ca * 2) * g_force * 15) / 256;
            int vy = ((+ca * 5 - sa * 2) * g_force * 15) / 256;

            int hue = (g_palette == PAL_RAINBOW) ? ((ang + t * 2) % 360) : (k * 120);
            int r, g, b;
            palette_color_q12(g_palette, hue, &r, &g, &b);

            splat_impulse(gx, gy, 4, vx, vy, g_force * 26,
                          (r * dye_mul) / 100, (g * dye_mul) / 100, (b * dye_mul) / 100);
        }
    }
}

/* Execute one complete 2D incompressible Navier-Stokes simulation step */
static void fluid_step(void) {
    long t0 = vibe_clock_ms();

    /* 1. Continuous preset emitters */
    apply_preset_emitters();

    /* 2. Thermal buoyancy force */
    int buoy = 0;
    if (g_preset == PRESET_PLUME) {
        buoy = 46;
    } else if (g_preset == PRESET_CLEAN) {
        buoy = (g_palette == PAL_FIRE) ? 10 : 3;
    } else if (g_preset == PRESET_JETS) {
        buoy = 1;
    }
    if (buoy > 0) {
        apply_buoyancy(g_fluid.v, buoy);
    }

    /* 3. Vorticity confinement (enhances fine swirling eddies) */
    if (g_swirl > 0) {
        apply_vorticity_confinement(g_fluid.u, g_fluid.v, g_swirl);
    }

    /* 4. Projection Pass 1: enforce incompressibility before velocity advection */
    long long d1_in = 0, d1_out = 0;
    project_velocity(g_fluid.u, g_fluid.v, JACOBI_PASS1, &d1_in, &d1_out);

    /* 5. Velocity self-advection via Semi-Lagrangian back-tracing */
    int *tmp;
    tmp = g_fluid.u0; g_fluid.u0 = g_fluid.u; g_fluid.u = tmp;
    tmp = g_fluid.v0; g_fluid.v0 = g_fluid.v; g_fluid.v = tmp;
    advect_velocity(g_fluid.u, g_fluid.v, g_fluid.u0, g_fluid.v0);

    /* 6. Projection Pass 2: final Jacobi pressure projection for div-free flow */
    long long d2_in = 0, d2_out = 0;
    project_velocity(g_fluid.u, g_fluid.v, JACOBI_PASS2, &d2_in, &d2_out);

    /* 7. RGB dye advection along incompressible velocity field + dissipation */
    tmp = g_fluid.dr0; g_fluid.dr0 = g_fluid.dr; g_fluid.dr = tmp;
    tmp = g_fluid.dg0; g_fluid.dg0 = g_fluid.dg; g_fluid.dg = tmp;
    tmp = g_fluid.db0; g_fluid.db0 = g_fluid.db; g_fluid.db = tmp;
    advect_dye_rgb(g_fluid.dr, g_fluid.dg, g_fluid.db,
                   g_fluid.dr0, g_fluid.dg0, g_fluid.db0,
                   g_fluid.u, g_fluid.v, g_decay);

    /* 8. Update diagnostics & telemetry */
    long long div_peak = (d1_in > d2_in) ? d1_in : d2_in;
    g_last_div_before = div_peak;
    g_last_div_after = d2_out;
    if (div_peak > 0) {
        long long red = ((div_peak - d2_out) * 100LL) / div_peak;
        if (red < 0) red = 0;
        if (red > 99) red = 99;
        g_div_red_pct = (int)red;
    } else {
        g_div_red_pct = 0;
    }

    int vmax = 0;
    int ink_cells = 0;
    for (int j = 1; j < GH - 1; j += 2) {
        int row = j * GW;
        for (int i = 1; i < GW - 1; i += 2) {
            int idx = row + i;
            int spd = ag_abs(g_fluid.u[idx]) + ag_abs(g_fluid.v[idx]);
            if (spd > vmax) vmax = spd;
            if ((g_fluid.dr[idx] + g_fluid.dg[idx] + g_fluid.db[idx]) > 420) {
                ++ink_cells;
            }
        }
    }
    g_max_vel_q12 = vmax;
    g_ink_pct = ag_clamp((ink_cells * 100) / ((GW / 2) * (GH / 2)), 0, 100);
    ++g_step;

    long t1 = vibe_clock_ms();
    if (t0 >= 0 && t1 >= t0) g_step_ms = (int)(t1 - t0);
}

/* --- HDR Tone-Mapping, 5x Bilinear Upsampling & Vector Field Overlay --- */

static void render_fluid_viewport(void) {
    const int *dr = g_fluid.dr;
    const int *dg = g_fluid.dg;
    const int *db = g_fluid.db;
    const int *u  = g_fluid.u;
    const int *v  = g_fluid.v;
    unsigned char *cr = g_fluid.cell_r;
    unsigned char *cg = g_fluid.cell_g;
    unsigned char *cb = g_fluid.cell_b;

    /* Pass 1: HDR filmic tone-mapping + luminous bloom + dark fluid abyss on 88x62 */
    for (int idx = 0; idx < N_CELLS; ++idx) {
        int r = dr[idx];
        int g = dg[idx];
        int b = db[idx];
        if (r < 0) r = 0;
        if (g < 0) g = 0;
        if (b < 0) b = 0;

        /* Subtle kinetic silk sheen where fluid swirls rapidly */
        int spd = (ag_abs(u[idx]) + ag_abs(v[idx])) >> 8;
        if (spd > 14) spd = 14;

        /* Gentle incandescent core bloom only at superposed high-energy collisions */
        int energy = (r + g + b) / 3;
        if (energy > 5800) {
            int bloom = (energy - 5800) >> 4;
            r += bloom;
            g += bloom;
            b += bloom;
        }

        /* Chroma-preserving filmic HDR shoulder: jewel-toned saturation & lush wisps */
        int tr = (r * 270) / (r + 1850);
        int tg = (g * 270) / (g + 1850);
        int tb = (b * 270) / (b + 1850);

        /* Blend over deep obsidian-indigo fluid tank background */
        int out_r = 6 + (spd >> 2) + tr;
        int out_g = 9 + (spd >> 1) + tg;
        int out_b = 17 + spd + tb;

        cr[idx] = (unsigned char)(out_r > 255 ? 255 : out_r);
        cg[idx] = (unsigned char)(out_g > 255 ? 255 : out_g);
        cb[idx] = (unsigned char)(out_b > 255 ? 255 : out_b);
    }

    /* Pass 2: Separable 5x cell-centered bilinear upsample into 440x310 viewport.
     * Exact division by 25 via ((sum * 1311) >> 15) — bit-exact on 0..255! */
    for (int sy = 0; sy < STAGE_H; ++sy) {
        int y0 = (int)g_uy0[sy] * GW;
        int y1 = (int)g_uy1[sy] * GW;
        int w0 = (int)g_vw0[sy];
        int w1 = (int)g_vw1[sy];

        const unsigned char *r0 = cr + y0, *r1 = cr + y1;
        const unsigned char *g0 = cg + y0, *g1 = cg + y1;
        const unsigned char *b0 = cb + y0, *b1 = cb + y1;

        for (int gx = 0; gx < GW; ++gx) {
            g_row_r[gx] = w0 * (int)r0[gx] + w1 * (int)r1[gx];
            g_row_g[gx] = w0 * (int)g0[gx] + w1 * (int)g1[gx];
            g_row_b[gx] = w0 * (int)b0[gx] + w1 * (int)b1[gx];
        }

        unsigned *dst = ag_fb + (STAGE_Y + sy) * AG_W + STAGE_X;
        for (int sx = 0; sx < STAGE_W; ++sx) {
            int x0 = (int)g_ux0[sx];
            int x1 = (int)g_ux1[sx];
            int hw0 = (int)g_uw0[sx];
            int hw1 = (int)g_uw1[sx];

            unsigned pr = (unsigned)(((hw0 * g_row_r[x0] + hw1 * g_row_r[x1]) * 1311) >> 15);
            unsigned pg = (unsigned)(((hw0 * g_row_g[x0] + hw1 * g_row_g[x1]) * 1311) >> 15);
            unsigned pb = (unsigned)(((hw0 * g_row_b[x0] + hw1 * g_row_b[x1]) * 1311) >> 15);
            dst[sx] = (pr << 16) | (pg << 8) | pb;
        }
    }

    /* Clean Canvas hint before first user ink burst */
    if (g_preset == PRESET_CLEAN && !g_has_user_ink && g_ink_pct == 0) {
        const char *hint = "CLICK ANYWHERE TO INJECT SWIRLING INK";
        int hw = ag_slen(hint) * 6;
        ag_text(STAGE_X + (STAGE_W - hw) / 2, STAGE_Y + STAGE_H / 2 - 4, hint, AG_MUTED);
    }
}

static void stage_px(int x, int y, unsigned rgb) {
    if (x >= STAGE_X && x < STAGE_X + STAGE_W &&
        y >= STAGE_Y && y < STAGE_Y + STAGE_H) {
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
    }
}

static void stage_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        stage_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void render_velocity_arrows(void) {
    if (!g_show_vectors) return;

    for (int gy = 2; gy < GH - 1; gy += 4) {
        int sy = STAGE_Y + gy * UP_SCALE + 2;
        int row = gy * GW;
        for (int gx = 2; gx < GW - 1; gx += 4) {
            int sx = STAGE_X + gx * UP_SCALE + 2;
            int ux = g_fluid.u[row + gx];
            int vy = g_fluid.v[row + gx];
            unsigned long long mag2 = (unsigned long long)((long long)ux * ux + (long long)vy * vy);
            int mag = (int)isqrt64(mag2);

            if (mag < 64) {
                stage_px(sx, sy, 0x3b4c6bu);
                continue;
            }

            /* Scale arrow length cleanly to 3..15 px */
            int len = (mag * 13) / FP_ONE;
            if (len < 3) len = 3;
            if (len > 15) len = 15;

            int dx = (int)(((long long)ux * (long long)len) / (long long)mag);
            int dy = (int)(((long long)vy * (long long)len) / (long long)mag);
            int ex = sx + dx;
            int ey = sy + dy;

            /* Color-code velocity magnitude: cyan -> lemon -> hot white-coral */
            unsigned col;
            if (mag < 1600) col = 0x7dd3fcu;
            else if (mag < 4200) col = 0xfef08au;
            else col = 0xffc4b8u;

            stage_line(sx, sy, ex, ey, col);

            /* Crisp 2-wing arrowhead */
            if (len >= 5) {
                int bx = ex - (dx * 3) / len;
                int by = ey - (dy * 3) / len;
                int px = (-dy * 2) / len;
                int py = (dx * 2) / len;
                stage_line(ex, ey, bx + px, by + py, col);
                stage_line(ex, ey, bx - px, by - py, col);
            }
        }
    }
}

/* --- Preset Switching & BMP Export --- */

static void select_preset(int idx, int warmup_steps) {
    if (idx < 0 || idx >= NUM_PRESETS) idx = PRESET_JETS;
    g_preset = idx;
    if (!g_palette_locked) {
        if (idx == PRESET_JETS) g_palette = PAL_NEON;
        else if (idx == PRESET_PLUME) g_palette = PAL_FIRE;
        else if (idx == PRESET_VORTEX) g_palette = PAL_RAINBOW;
        else g_palette = PAL_RAINBOW;
    }
    fluid_clear();
    for (int i = 0; i < warmup_steps; ++i) {
        fluid_step();
    }
}

static long export_viewport_bmp(const char *explicit_path, char *saved_path, int saved_cap) {
    if (explicit_path) {
        long rc = ag_save_bmp_region(explicit_path, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
        if (rc >= 0 && saved_path) ag_scpy(saved_path, explicit_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/vibefluid.bmp";
    long rc = ag_save_bmp_region(base, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/vibefluid-");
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
        str_append(msg, (int)sizeof(msg), "BMP ERR (");
        str_append_int(msg, (int)sizeof(msg), rc);
        str_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, 3200u);
    }
}

/* --- Studio Chrome & Immediate-Mode Control Panel --- */

static void render_and_handle_ui(int clicked, int mx, int my) {
    int do_export = 0;

    ag_clear(AG_BG);

    /* Viewport click: inject glowing swirling velocity + dye burst */
    if (clicked && ag_hit(mx, my, STAGE_X, STAGE_Y, STAGE_W, STAGE_H)) {
        int gx = ag_clamp((mx - STAGE_X) / UP_SCALE, 2, GW - 3);
        int gy = ag_clamp((my - STAGE_Y) / UP_SCALE, 2, GH - 3);
        inject_user_burst(gx, gy, 1);
    }

    /* Right Control Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 171 */

    /* Section 1: Presets (1..4) */
    ag_text(ix, 32, "PRESETS (1-4)", AG_MUTED);
    int st_w = ag_slen(g_preset_short[g_preset]) * 6;
    ag_text(ix + iw - st_w, 32, g_preset_short[g_preset], AG_ACCENT);

    for (int i = 0; i < NUM_PRESETS; ++i) {
        int bx = ix + (i & 1) * 88;
        int by = 42 + (i >> 1) * 20;
        if (ag_button(bx, by, 83, 17, g_preset_btn[i],
                      g_preset == i, AG_ACCENT, clicked, mx, my)) {
            select_preset(i, (i == PRESET_CLEAN) ? 0 : 8);
        }
    }

    ag_rect(ix, 82, iw, 1, AG_BORDER);

    /* Section 2: Color Palettes */
    ag_text(ix, 86, "PALETTE (P)", AG_MUTED);
    for (int s = 0; s < 4; ++s) {
        unsigned swc = palette_rgb24(g_palette, s * 90);
        int sx = ix + iw - 35 + s * 9;
        ag_rect(sx, 86, 7, 7, swc);
        ag_frame(sx, 86, 7, 7, AG_BORDER);
    }

    static const unsigned pal_accent[NUM_PALS] = {
        0x38bdf8u, 0xf97316u, 0x14b8a6u, 0xc084fcu
    };
    for (int p = 0; p < NUM_PALS; ++p) {
        int bx = ix + (p & 1) * 88;
        int by = 96 + (p >> 1) * 20;
        if (ag_button(bx, by, 83, 17, g_pal_name[p],
                      g_palette == p, pal_accent[p], clicked, mx, my)) {
            g_palette = p;
            g_palette_locked = 1;
        }
    }

    ag_rect(ix, 136, iw, 1, AG_BORDER);

    /* Section 3: Simulation Physics Sliders */
    ag_text(ix, 140, "FLUID PARAMS", AG_MUTED);
    ag_text(ix + iw - 42, 140, "NS Q12", AG_MUTED);

    ag_slider(ix, 150, iw, 17, "SWIRL", &g_swirl, 0, 100, clicked, mx, my);
    ag_slider(ix, 170, iw, 17, "DECAY", &g_decay, 0, 100, clicked, mx, my);
    ag_slider(ix, 190, iw, 17, "FORCE", &g_force, 0, 100, clicked, mx, my);

    ag_rect(ix, 210, iw, 1, AG_BORDER);

    /* Section 4: Playback, Vector Overlay & Canvas Tools */
    ag_text(ix, 214, "CONTROLS", AG_MUTED);
    ag_text(ix + iw - 54, 214, "CLK:SWIRL", AG_MUTED);

    if (ag_button(ix, 224, 83, 18, g_paused ? "PAUSED" : "RUNNING",
                  1, g_paused ? AG_WARN : AG_OK, clicked, mx, my)) {
        g_paused = !g_paused;
    }
    if (ag_button(ix + 88, 224, 83, 18, "ARROWS (V)",
                  g_show_vectors, AG_ACCENT, clicked, mx, my)) {
        g_show_vectors = !g_show_vectors;
    }

    if (ag_button(ix, 245, 83, 18, "CLEAR (C)", 0, AG_DANGER, clicked, mx, my)) {
        fluid_clear();
    }
    if (ag_button(ix + 88, 245, 83, 18, "BURST (B)", 0, AG_ACCENT2, clicked, mx, my)) {
        int ang = (g_click_hue * 2) % 360;
        int bx = (GW / 2) + (ag_cos256(ang) * 10) / 256;
        int by = (GH / 2) + (ag_sin256(ang) * 8) / 256;
        inject_user_burst(bx, by, 0);
    }

    /* Section 5: Real-Time Solver Telemetry Well */
    ag_panel(ix, 267, iw, 40, AG_WELL, AG_BORDER);
    char l1[36], l2[36], l3[36];
    l1[0] = 0; l2[0] = 0; l3[0] = 0;

    str_append(l1, (int)sizeof(l1), "GRID 88x62  #");
    str_append_int(l1, (int)sizeof(l1), (long)g_step);
    ag_text_clip(ix + 5, 272, iw - 10, l1, AG_TEXT);

    int v_tenths = (g_max_vel_q12 * 10) / FP_ONE;
    str_append(l2, (int)sizeof(l2), "DIV -");
    str_append_int(l2, (int)sizeof(l2), g_div_red_pct);
    str_append(l2, (int)sizeof(l2), "%  V:");
    str_append_int(l2, (int)sizeof(l2), v_tenths / 10);
    str_append(l2, (int)sizeof(l2), ".");
    str_append_int(l2, (int)sizeof(l2), v_tenths % 10);
    ag_text_clip(ix + 5, 283, iw - 10, l2, AG_ACCENT);

    str_append(l3, (int)sizeof(l3), "INK ");
    str_append_int(l3, (int)sizeof(l3), g_ink_pct);
    str_append(l3, (int)sizeof(l3), "%   ");
    str_append_int(l3, (int)sizeof(l3), g_step_ms);
    str_append(l3, (int)sizeof(l3), "ms/f");
    ag_text_clip(ix + 5, 294, iw - 10, l3, AG_MUTED);

    /* Export BMP Button */
    if (ag_button(ix, 311, iw, 21, "EXPORT BMP (S)", 0, AG_OK, clicked, mx, my)) {
        do_export = 1;
    }

    /* Render 5x Bilinear Upsampled Fluid Viewport & Frame */
    ag_frame(STAGE_X - 1, STAGE_Y - 1, STAGE_W + 2, STAGE_H + 2, AG_BORDER2);
    render_fluid_viewport();
    render_velocity_arrows();

    /* Export must run after viewport is freshly drawn */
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
        str_append(pill, (int)sizeof(pill), g_preset_short[g_preset]);
        str_append(pill, (int)sizeof(pill), g_paused ? " PAUSE " : " LIVE ");
        str_append(pill, (int)sizeof(pill), g_pal_name[g_palette]);
    }
    ag_topbar("VIBEFLUID", "2D Navier-Stokes Studio", pill);

    const char *left_stat = show_toast
        ? g_toast
        : "1-4:Preset P:Pal Space:Pause V:Vec C:Clr B:Burst S:BMP Q:Quit";
    ag_statusbar(left_stat, g_preset_name[g_preset]);
}

/* --- CLI Help & Automated Self-Test --- */

static void print_usage(void) {
    vibe_print(
        "VibeFluid - Real-Time 2D Navier-Stokes Fluid & Smoke Studio (640x360)\n"
        "Usage: vibefluid [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Step 20 Navier-Stokes iterations on Dual Opposing Jets,\n"
        "               verify divergence reduction & dye transport, export\n"
        "               /home/user/vibefluid-test.bmp, and exit 0 on success\n"
        "\n"
        "Interactive Controls:\n"
        "  1-4          Switch preset (Dual Jets, Smoke Plume, Vortex Ring, Clean Canvas)\n"
        "  p            Cycle palette (Neon, Fire, Ocean, Rainbow)\n"
        "  Click stage  Inject glowing swirling velocity + dye burst\n"
        "  Space        Pause / Resume simulation\n"
        "  v            Toggle velocity arrow vector field overlay\n"
        "  c            Clear velocity & dye fields\n"
        "  b            Inject central swirling burst\n"
        "  r            Reset current preset & default parameters\n"
        "  s            Export 24-bit BMP (/home/user/vibefluid.bmp)\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_all_buffers(0) < 0) {
        vibe_print("vibefluid: FAIL alloc\n");
        return 1;
    }

    /* Configure Dual Opposing Jets cleanly from step 0 */
    g_preset = PRESET_JETS;
    g_palette = PAL_NEON;
    g_palette_locked = 0;
    g_swirl = 54;
    g_decay = 24;
    g_force = 65;
    g_paused = 0;
    g_show_vectors = 0;
    fluid_clear();

    /* Step 20 full Navier-Stokes iterations and measure divergence reduction */
    long long sum_div_before = 0;
    long long sum_div_after = 0;
    int max_curl_abs = 0;

    for (int iter = 0; iter < 20; ++iter) {
        fluid_step();
        sum_div_before += g_last_div_before;
        sum_div_after += g_last_div_after;

        for (int j = 1; j < GH - 1; ++j) {
            int row = j * GW;
            for (int i = 1; i < GW - 1; ++i) {
                int c = ag_abs(g_fluid.curl[row + i]);
                if (c > max_curl_abs) max_curl_abs = c;
            }
        }
    }

    /* 1. Verify non-zero divergence was generated and Jacobi projection reduced it */
    if (sum_div_before <= 0 || sum_div_after >= (sum_div_before / 2)) {
        vibe_print("vibefluid: FAIL divergence reduction\n");
        return 1;
    }

    /* 2. Verify vorticity / swirl dynamics developed */
    if (max_curl_abs < 200) {
        vibe_print("vibefluid: FAIL vorticity\n");
        return 1;
    }

    /* 3. Verify real RGB dye transport far from the nozzles (x = 9 and x = 78) */
    long long mid_left_cyan = 0;
    long long mid_right_magenta = 0;
    for (int j = 10; j < GH - 10; ++j) {
        int row = j * GW;
        for (int i = 20; i <= 44; ++i) {
            mid_left_cyan += (long long)g_fluid.dg[row + i] + (long long)g_fluid.db[row + i];
        }
        for (int i = 44; i <= 67; ++i) {
            mid_right_magenta += (long long)g_fluid.dr[row + i] + (long long)g_fluid.db[row + i];
        }
    }
    if (mid_left_cyan < 20000LL || mid_right_magenta < 20000LL) {
        vibe_print("vibefluid: FAIL dye transport\n");
        return 1;
    }

    /* 4. Render 640x360 studio frame + 5x bilinear viewport offscreen */
    render_and_handle_ui(0, 0, 0);

    /* Verify non-flat rendered fluid viewport with bright dye & dark tank contrast */
    int bright_px = 0, dark_px = 0;
    for (int y = 0; y < STAGE_H; y += 2) {
        for (int x = 0; x < STAGE_W; x += 2) {
            unsigned px = ag_getpx(STAGE_X + x, STAGE_Y + y);
            int lum = (int)((px >> 16) & 255u) +
                      (int)((px >> 8) & 255u) +
                      (int)(px & 255u);
            if (lum >= 260) ++bright_px;
            else if (lum <= 70) ++dark_px;
        }
    }
    if (bright_px < 400 || dark_px < 400) {
        vibe_print("vibefluid: FAIL viewport contrast\n");
        return 1;
    }

    /* 5. Export verified 24-bit BMP snapshot */
    const char *out_path = "/home/user/vibefluid-test.bmp";
    long rc = export_viewport_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibefluid: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibefluid: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibefluid: OK\n");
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
        vibe_print("vibefluid: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_all_buffers(1) < 0) {
        vibe_print("vibefluid: unable to open 640x360 canvas\n");
        return 1;
    }

    /* Launch directly into live Dual Opposing Jets with a brief warm-up */
    g_swirl = 54;
    g_decay = 24;
    g_force = 65;
    g_paused = 0;
    g_show_vectors = 0;
    g_palette_locked = 0;
    select_preset(PRESET_JETS, 10);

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
                int p = (int)(k - '1');
                select_preset(p, (p == PRESET_CLEAN) ? 0 : 8);
                dirty = 1;
            } else if (k == ' ') {
                g_paused = !g_paused;
                dirty = 1;
            } else if (k == 'v' || k == 'V') {
                g_show_vectors = !g_show_vectors;
                dirty = 1;
            } else if (k == 'c' || k == 'C') {
                fluid_clear();
                dirty = 1;
            } else if (k == 'p' || k == 'P') {
                g_palette = (g_palette + 1) % NUM_PALS;
                g_palette_locked = 1;
                dirty = 1;
            } else if (k == 'b' || k == 'B') {
                int ang = (g_click_hue * 2) % 360;
                int bx = (GW / 2) + (ag_cos256(ang) * 10) / 256;
                int by = (GH / 2) + (ag_sin256(ang) * 8) / 256;
                inject_user_burst(bx, by, 0);
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                g_swirl = 54;
                g_decay = 24;
                g_force = 65;
                g_palette_locked = 0;
                select_preset(g_preset, (g_preset == PRESET_CLEAN) ? 0 : 8);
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

        /* Advance Navier-Stokes simulation when running */
        if (!g_paused) {
            fluid_step();
            dirty = 1;
        }

        if (dirty) {
            render_and_handle_ui(clicked, mx, my);
            if (do_key_export) {
                trigger_interactive_export();
                render_and_handle_ui(0, 0, 0);
            }
            if (ag_present() < 0) break;
            dirty = 0;
        }

        if (g_paused) {
            vibe_sleep(28u);
        } else {
            unsigned wait_ms = (g_step_ms < 18) ? (unsigned)(20 - g_step_ms) : 4u;
            vibe_sleep(wait_ms);
        }
    }

    return 0;
}
