/* VibeEM - Interactive 2D Electromagnetism & Particle Accelerator Lab (640x360)
 * Native x86-64 ELF64 graphical application for VibeOS.
 * Pure integer fixed-point electromagnetism laboratory:
 *   - Interactive 440x308 E&M Field Stage holding up to 12 point charges (+q / -q)
 *   - Real-time Equipotential Voltage Heatmap V(x,y) = sum(q_i / r_i) with
 *     perceptual dynamic compression & crisp glowing contour isolines + V=0 nodal line
 *   - RK2 Midpoint-integrated Electric Field Streamlines with directional chevrons
 *     and toggleable intensity-colored Vector Arrow Grid
 *   - Live Charged Particle Launcher (protons p+ & electrons e-) integrated via
 *     energy-conserving integer Boris Pusher for full Lorentz force F = q(E + v x B)
 *   - Adjustable out-of-plane Magnetic Field Bz (-100..+100 mT) with visual dot/cross
 *     field lattice producing circular cyclotrons, E x B drifts, and Penning traps
 *   - 5 Classic Physics Presets: Electric Dipole, Quadrupole Trap, Parallel Plate
 *     Capacitor, Cyclotron Magnetic Orbit, Point Charge Scatter (Rutherford)
 *   - 24-bit BMP snapshot export and automated --self-test physics verification.
 * Freestanding C99/C11, zero host libc, zero FPU/libm dependencies. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Studio Viewport & Panel Geometry (640x360) --- */
#define STAGE_X  6
#define STAGE_Y  29
#define STAGE_W  440
#define STAGE_H  308

#define STAGE_CX (STAGE_W / 2) /* 220 */
#define STAGE_CY (STAGE_H / 2) /* 154 */

#define PANEL_X  452
#define PANEL_Y  28
#define PANEL_W  183
#define PANEL_H  310

/* 2x2 subsampled potential grid (full-resolution bilinear + native isolines) */
#define VG_STEP  2
#define VG_W     (STAGE_W / VG_STEP + 1) /* 221 */
#define VG_H     (STAGE_H / VG_STEP + 1) /* 155 */

/* --- Physics & Simulation Constants --- */
#define MAX_CHARGES     12
#define MAX_PARTICLES   24
#define TRAIL_LEN       148
#define SL_MAX_STEPS    220

/* Fixed-point shifts */
#define Q8_ONE          256
#define Q12_ONE         4096
#define BORIS_SUBSTEPS  4
#define MAX_SPEED_Q12   (7 * Q12_ONE)

/* Charge magnitude defaults */
#define CHARGE_UNIT     100
#define PLATE_CHARGE    60
#define SCATTER_CHARGE  150

/* Stage & charge visual colors */
#define COL_POS_CORE    0xf43f5eu /* Coral-red +q */
#define COL_POS_RIM     0xffb4c0u
#define COL_NEG_CORE    0x06b6d4u /* Electric-cyan -q */
#define COL_NEG_RIM     0xa5f3fcu
#define COL_PROTON      0xfde047u /* Solar gold p+ */
#define COL_PROTON_HALO 0xf97316u
#define COL_ELECTRON    0x67e8f9u /* Plasma cyan e- */
#define COL_ELECTRON_H  0x818cf8u
#define COL_BZ_OUT      0xc084fcu /* Violet out-of-screen Bz (+) */
#define COL_BZ_IN       0x2dd4bfu /* Teal into-screen Bz (-) */

/* --- Presets & Click Tools --- */
#define PRESET_DIPOLE    0
#define PRESET_QUAD      1
#define PRESET_PLATES    2
#define PRESET_CYCLOTRON 3
#define PRESET_SCATTER   4
#define NUM_PRESETS      5

#define TOOL_ADD_POS     0
#define TOOL_ADD_NEG     1
#define TOOL_FIRE        2

/* --- Data Structures --- */
typedef struct {
    int x; /* stage-local pixel x (0..STAGE_W-1) */
    int y; /* stage-local pixel y (0..STAGE_H-1) */
    int q; /* signed charge magnitude (e.g. +100 / -100) */
} Charge;

typedef struct {
    int active;
    int q;          /* +1 proton, -1 electron */
    int x, y;       /* Q12 stage-local position */
    int vx, vy;     /* Q12 px/frame velocity */
    int age;
    int captured;   /* 1 when absorbed or out-of-bounds; trail fades out */
    int fade;       /* frames remaining in fade-out */
    short trail_x[TRAIL_LEN];
    short trail_y[TRAIL_LEN];
    int trail_head;
    int trail_count;
} Particle;

/* --- Dynamically Allocated Field Buffers --- */
static unsigned *g_stage_bg = (unsigned *)0; /* Cached 440x308 static field layer */
static int      *g_vgrid    = (int *)0;      /* Cached 221x155 potential samples */

/* Temporary RK2 streamline polyline buffer */
static short g_sl_x[SL_MAX_STEPS + 2];
static short g_sl_y[SL_MAX_STEPS + 2];

/* --- Simulation & UI State --- */
static Charge   g_charges[MAX_CHARGES];
static int      g_ncharges = 0;

static Particle g_particles[MAX_PARTICLES];
static int      g_fire_seq = 0;

static int      g_preset       = PRESET_DIPOLE;
static int      g_tool         = TOOL_ADD_POS;
static int      g_beam_q       = 1;     /* +1 proton, -1 electron */
static int      g_bz           = 0;     /* Magnetic field Bz in -100..+100 mT */
static int      g_show_lines   = 1;     /* RK2 electric field streamlines */
static int      g_show_grid    = 0;     /* Vector arrow lattice */
static int      g_show_equip   = 1;     /* Equipotential heatmap & isolines */
static int      g_paused       = 0;
static int      g_field_dirty  = 1;     /* Rebuild g_stage_bg when nonzero */
static unsigned g_frame        = 0;

/* Live field probe coordinates (stage-local pixels) */
static int      g_probe_x      = STAGE_CX;
static int      g_probe_y      = STAGE_CY;
static int      g_probe_hover  = 0;

/* Toast notification */
static char     g_toast[64];
static unsigned g_toast_until  = 0;

static const char *const g_preset_short[NUM_PRESETS] = {
    "DIPOLE", "QUAD", "PLATES", "CYCLO", "SCAT"
};
static const char *const g_preset_name[NUM_PRESETS] = {
    "Electric Dipole",
    "Quadrupole Trap",
    "Parallel Plate Capacitor",
    "Cyclotron Magnetic Orbit",
    "Point Charge Scatter"
};

/* --- Small String & Pure Integer Math Helpers --- */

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

static void str_append_fixed1(char *dst, int cap, long tenths, int show_plus) {
    if (tenths < 0) {
        str_append(dst, cap, "-");
        tenths = -tenths;
    } else if (show_plus && tenths > 0) {
        str_append(dst, cap, "+");
    }
    str_append_int(dst, cap, tenths / 10);
    str_append(dst, cap, ".");
    str_append_int(dst, cap, tenths % 10);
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

static inline long long div_round_s64(long long num, long long den) {
    if (den <= 0) return 0;
    if (num >= 0) return (num + (den >> 1)) / den;
    return -(((-num) + (den >> 1)) / den);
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

/* --- Buffer Allocation (Supports Offscreen --self-test & Live Canvas) --- */

static int alloc_all_buffers(int open_canvas) {
    if (!g_stage_bg) {
        g_stage_bg = (unsigned *)vibe_alloc((unsigned)(STAGE_W * STAGE_H) * 4u);
        if (!g_stage_bg) return -VIBE_ENOMEM;
    }
    if (!g_vgrid) {
        g_vgrid = (int *)vibe_alloc((unsigned)(VG_W * VG_H) * (unsigned)sizeof(int));
        if (!g_vgrid) return -VIBE_ENOMEM;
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
    return 0;
}

/* --- Exact Electrostatic Potential V(x,y) & Electric Field E(x,y) --- */

/* Evaluate scalar potential V(x,y) = sum(q_i * 10000 / r_i) in mV (1000 = 1.0 V).
 * Input coordinates are Q8 stage-local pixels (1 px = 256).
 * Uses symmetric integer division so opposite equal charges cancel bit-for-bit! */
static int eval_potential_q8(int x_q8, int y_q8) {
    long long sum = 0;
    const long long eps2 = (long long)(4 * Q8_ONE) * (long long)(4 * Q8_ONE);
    for (int i = 0; i < g_ncharges; ++i) {
        long long dx = (long long)x_q8 - ((long long)g_charges[i].x << 8);
        long long dy = (long long)y_q8 - ((long long)g_charges[i].y << 8);
        unsigned long long r2 = (unsigned long long)(dx * dx + dy * dy + eps2);
        long long r_q8 = (long long)isqrt64(r2);
        if (r_q8 < 1) r_q8 = 1;
        sum += ((long long)g_charges[i].q * 2560000LL) / r_q8;
    }
    if (sum > 2000000000LL) sum = 2000000000LL;
    if (sum < -2000000000LL) sum = -2000000000LL;
    return (int)sum;
}

/* Fast 32-bit potential evaluation at integer stage pixel (px, py) for heatmap grid.
 * Uses Q4 (1 px = 16) so r^2 fits in 32-bit unsigned and matches eval_potential_q8
 * to within < 0.05% while preserving exact odd/even antisymmetry. */
static int eval_potential_px_fast(int px, int py) {
    int sum = 0;
    const unsigned eps2_q8 = (4u * 16u) * (4u * 16u); /* 4096 */
    for (int i = 0; i < g_ncharges; ++i) {
        int dx = (px - g_charges[i].x) << 4;
        int dy = (py - g_charges[i].y) << 4;
        unsigned r2 = (unsigned)(dx * dx + dy * dy) + eps2_q8;
        int r_q4 = (int)ag_isqrt(r2);
        if (r_q4 < 1) r_q4 = 1;
        sum += (g_charges[i].q * 160000) / r_q4;
    }
    return sum;
}

/* Evaluate electric field E(x,y) = sum(k * q_i * (r - r_i) / (r^2 + eps^2)^(3/2)).
 * Input coordinates are Q8 stage-local pixels.
 * Scale: E = 100000 * q * dx / r^3 -> for q=+100, |E| = 10,000,000 / r_px^2.
 * Consistent with E = -10 * grad(V). Guaranteed overflow-free and divide-by-zero-free. */
static void eval_efield_q8(int x_q8, int y_q8, int *ex_out, int *ey_out) {
    long long ex = 0;
    long long ey = 0;
    const long long eps2 = (long long)(6 * Q8_ONE) * (long long)(6 * Q8_ONE);
    for (int i = 0; i < g_ncharges; ++i) {
        long long dx = (long long)x_q8 - ((long long)g_charges[i].x << 8);
        long long dy = (long long)y_q8 - ((long long)g_charges[i].y << 8);
        long long r2 = dx * dx + dy * dy + eps2;
        long long r_q8 = (long long)isqrt64((unsigned long long)r2);
        long long r3_scaled = (r2 >> 8) * r_q8;
        if (r3_scaled < 1) r3_scaled = 1;
        long long qk = (long long)g_charges[i].q * 25600000LL;
        ex += (qk * dx) / r3_scaled;
        ey += (qk * dy) / r3_scaled;
    }
    if (ex > 200000000LL) ex = 200000000LL;
    if (ex < -200000000LL) ex = -200000000LL;
    if (ey > 200000000LL) ey = 200000000LL;
    if (ey < -200000000LL) ey = -200000000LL;
    *ex_out = (int)ex;
    *ey_out = (int)ey;
}

/* --- Charge Management --- */

static int add_charge(int x, int y, int q) {
    if (g_ncharges >= MAX_CHARGES) return 0;
    x = ag_clamp(x, 12, STAGE_W - 13);
    y = ag_clamp(y, 12, STAGE_H - 13);
    g_charges[g_ncharges].x = x;
    g_charges[g_ncharges].y = y;
    g_charges[g_ncharges].q = q;
    ++g_ncharges;
    g_field_dirty = 1;
    return 1;
}

static int find_charge_near(int x, int y, int radius) {
    int r2 = radius * radius;
    int best = -1;
    int best_d2 = r2 + 1;
    for (int i = 0; i < g_ncharges; ++i) {
        int dx = x - g_charges[i].x;
        int dy = y - g_charges[i].y;
        int d2 = dx * dx + dy * dy;
        if (d2 <= r2 && d2 < best_d2) {
            best = i;
            best_d2 = d2;
        }
    }
    return best;
}

static void remove_charge_at(int idx) {
    if (idx < 0 || idx >= g_ncharges) return;
    for (int i = idx; i + 1 < g_ncharges; ++i) {
        g_charges[i] = g_charges[i + 1];
    }
    --g_ncharges;
    g_field_dirty = 1;
}

static void clear_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        g_particles[i].active = 0;
        g_particles[i].captured = 0;
        g_particles[i].trail_count = 0;
        g_particles[i].trail_head = 0;
    }
}

static void clear_all(void) {
    g_ncharges = 0;
    clear_particles();
    g_field_dirty = 1;
}

/* --- Particle Launcher & Lorentz Force Boris Pusher --- */

static int spawn_particle(int x_px, int y_px, int vx_q12, int vy_q12, int q_sign) {
    int slot = -1;
    /* Prefer inactive slot; otherwise reuse oldest fading/active slot */
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (!g_particles[i].active) { slot = i; break; }
    }
    if (slot < 0) {
        int best_fade = 100000;
        for (int i = 0; i < MAX_PARTICLES; ++i) {
            if (g_particles[i].captured && g_particles[i].fade < best_fade) {
                best_fade = g_particles[i].fade;
                slot = i;
            }
        }
    }
    if (slot < 0) {
        int max_age = -1;
        for (int i = 0; i < MAX_PARTICLES; ++i) {
            if (g_particles[i].age > max_age) {
                max_age = g_particles[i].age;
                slot = i;
            }
        }
    }
    if (slot < 0) slot = 0;

    Particle *p = &g_particles[slot];
    p->active = 1;
    p->q = (q_sign >= 0) ? 1 : -1;
    p->x = x_px * Q12_ONE;
    p->y = y_px * Q12_ONE;
    p->vx = vx_q12;
    p->vy = vy_q12;
    p->age = 0;
    p->captured = 0;
    p->fade = 0;
    p->trail_head = 0;
    p->trail_count = 1;
    p->trail_x[0] = (short)x_px;
    p->trail_y[0] = (short)y_px;
    return slot;
}

/* Preset-aware particle launcher triggered by Space / FIRE button */
static void launch_preset_particle(int q_sign) {
    int seq = g_fire_seq++;
    if (g_preset == PRESET_DIPOLE) {
        int offsets[5] = { 0, -28, 28, -56, 56 };
        int ox = offsets[seq % 5];
        int from_top = (seq & 1) == 0;
        int sx = STAGE_CX + ox;
        int sy = from_top ? 34 : (STAGE_H - 34);
        int vy = from_top ? (10200) : (-10200);
        int vx = (q_sign > 0) ? 1600 : -1600;
        spawn_particle(sx, sy, vx, vy, q_sign);
    } else if (g_preset == PRESET_QUAD) {
        int ang = (seq * 47 + 25) % 360;
        int sx = STAGE_CX + (ag_cos256(ang) * 46) / 256;
        int sy = STAGE_CY + (ag_sin256(ang) * 40) / 256;
        /* Tangential velocity around center for Penning trap orbit */
        int vx = (-ag_sin256(ang) * 9400) / 256;
        int vy = (ag_cos256(ang) * 9400) / 256;
        spawn_particle(sx, sy, vx, vy, q_sign);
    } else if (g_preset == PRESET_PLATES) {
        int dy_tbl[5] = { 0, -18, 18, -32, 32 };
        int sy = STAGE_CY + dy_tbl[seq % 5];
        int spd = 12800 + ((seq % 3) * 1800);
        spawn_particle(32, sy, spd, 0, q_sign);
    } else if (g_preset == PRESET_CYCLOTRON) {
        int speeds[4] = { 10240, 13000, 7800, 11800 };
        int spd = speeds[seq % 4];
        int ang = (seq * 60) % 360;
        int vx = (ag_cos256(ang) * spd) / 256;
        int vy = (ag_sin256(ang) * spd) / 256;
        spawn_particle(STAGE_CX, STAGE_CY, vx, vy, q_sign);
    } else {
        /* PRESET_SCATTER: Rutherford scattering beam with varying impact parameter */
        int imp[6] = { -58, -34, -14, 16, 38, 62 };
        int sy = STAGE_CY + imp[seq % 6];
        spawn_particle(22, sy, 13800, 0, q_sign);
    }
}

/* Click-to-fire particle from user click point (lx, ly) on stage */
static void launch_click_particle(int lx, int ly, int q_sign) {
    int dx = STAGE_CX - lx;
    int dy = STAGE_CY - ly;
    unsigned d = ag_isqrt((unsigned)(dx * dx + dy * dy));
    int vx, vy;
    const int spd = 10800; /* ~2.64 px/frame */

    if (lx < 75) {
        /* Near left wall: fire horizontally across the chamber */
        vx = spd;
        vy = 0;
    } else if (d < 24u) {
        int ang = (g_fire_seq++ * 55) % 360;
        vx = (ag_cos256(ang) * spd) / 256;
        vy = (ag_sin256(ang) * spd) / 256;
    } else if (g_bz != 0 && g_ncharges == 0) {
        /* Pure magnetic field: launch tangentially so orbit stays centered */
        vx = (-dy * spd) / (int)d;
        vy = (dx * spd) / (int)d;
    } else {
        /* Aim inward with a slight 24-degree deflection for scenic curved arcs */
        int ix = (dx * spd) / (int)d;
        int iy = (dy * spd) / (int)d;
        /* Rotate by 24 deg: cos(24)=234/256, sin(24)=104/256 */
        vx = (ix * 234 - iy * 104) / 256;
        vy = (ix * 104 + iy * 234) / 256;
    }
    spawn_particle(lx, ly, vx, vy, q_sign);
}

/* Advance all active particles by 1 animation frame using 4-substep Boris Pusher:
 *   1) Half electric impulse:  v- = v_n + (dt/2) * (q/m) * E(x_n)
 *   2) Exact magnetic rotation: v+ = R(theta) * v-  (orthogonal, zero energy drift!)
 *   3) Half electric impulse:  v_{n+1} = v+ + (dt/2) * (q/m) * E(x_n)
 *   4) Position drift:         x_{n+1} = x_n + dt * v_{n+1}
 * Right-hand rule with screen +x right, +y down, +Bz OUT of screen (dot):
 *   F_B = q * (v x B) -> ax_B = -q * vy * Bz, ay_B = +q * vx * Bz
 *   (+q proton in Bz > 0 orbits clockwise; e- electron orbits counter-clockwise). */
static void step_particles(void) {
    const long long ONE_Q16 = 65536LL;

    for (int i = 0; i < MAX_PARTICLES; ++i) {
        Particle *p = &g_particles[i];
        if (!p->active) continue;

        if (p->captured) {
            if (p->fade > 0) --p->fade;
            if (p->fade <= 0) p->active = 0;
            continue;
        }

        /* Precompute exact Q20 orthogonal Boris rotation matrix for this particle */
        long long t_q16 = (long long)p->q * (long long)g_bz * 6LL;
        long long t2 = t_q16 * t_q16;
        long long one2 = ONE_Q16 * ONE_Q16;
        long long den = one2 + t2;
        long long cos_r = div_round_s64((one2 - t2) << 20, den);
        long long sin_r = div_round_s64((2LL * ONE_Q16 * t_q16) << 20, den);

        for (int sub = 0; sub < BORIS_SUBSTEPS; ++sub) {
            int ex = 0, ey = 0;
            if (g_ncharges > 0) {
                eval_efield_q8(p->x >> 4, p->y >> 4, &ex, &ey);
            }

            /* Half electric kick (full frame accel = q * E / 12 in Q12) */
            int dvx = (int)(((long long)p->q * (long long)ex) / 96LL);
            int dvy = (int)(((long long)p->q * (long long)ey) / 96LL);

            long long vmx = (long long)p->vx + dvx;
            long long vmy = (long long)p->vy + dvy;

            /* Exact magnetic rotation in Q20:
             * vx' = vx*cos - vy*sin; vy' = vx*sin + vy*cos */
            long long vpx, vpy;
            if (g_bz != 0) {
                vpx = (long long)div_round_pow2(vmx * cos_r - vmy * sin_r, 20);
                vpy = (long long)div_round_pow2(vmx * sin_r + vmy * cos_r, 20);
            } else {
                vpx = vmx;
                vpy = vmy;
            }

            /* Second half electric kick */
            long long nvx = vpx + dvx;
            long long nvy = vpy + dvy;

            /* Clamp speed to prevent numeric tunneling near singular cores */
            unsigned long long spd2 = (unsigned long long)(nvx * nvx + nvy * nvy);
            if (spd2 > (unsigned long long)MAX_SPEED_Q12 * (unsigned long long)MAX_SPEED_Q12) {
                long long spd = (long long)isqrt64(spd2);
                if (spd > 0) {
                    nvx = (nvx * MAX_SPEED_Q12) / spd;
                    nvy = (nvy * MAX_SPEED_Q12) / spd;
                }
            }

            p->vx = (int)nvx;
            p->vy = (int)nvy;

            /* Advance position by dt = 1/4 frame */
            p->x += div_round_pow2((long long)p->vx, 2);
            p->y += div_round_pow2((long long)p->vy, 2);

            /* Check capture by opposite-sign point charge */
            int px = p->x >> 12;
            int py = p->y >> 12;
            for (int c = 0; c < g_ncharges; ++c) {
                if ((p->q > 0 && g_charges[c].q < 0) ||
                    (p->q < 0 && g_charges[c].q > 0)) {
                    int dx = px - g_charges[c].x;
                    int dy = py - g_charges[c].y;
                    if (dx * dx + dy * dy <= 81) { /* within 9 px core */
                        p->x = g_charges[c].x * Q12_ONE;
                        p->y = g_charges[c].y * Q12_ONE;
                        p->captured = 1;
                        p->fade = 44;
                        break;
                    }
                }
            }
            if (p->captured) break;

            /* Check stage bounds with gentle margin */
            if (px < -24 || px > STAGE_W + 24 || py < -24 || py > STAGE_H + 24) {
                p->captured = 1;
                p->fade = 34;
                break;
            }
        }

        /* Append new position to circular trail buffer */
        p->trail_head = (p->trail_head + 1) % TRAIL_LEN;
        p->trail_x[p->trail_head] = (short)ag_clamp(p->x >> 12, -32, STAGE_W + 32);
        p->trail_y[p->trail_head] = (short)ag_clamp(p->y >> 12, -32, STAGE_H + 32);
        if (p->trail_count < TRAIL_LEN) ++p->trail_count;
        ++p->age;
    }
}

/* --- 5 Classic Electromagnetism Presets --- */

static void load_preset(int preset, int auto_launch) {
    if (preset < 0 || preset >= NUM_PRESETS) preset = PRESET_DIPOLE;
    g_preset = preset;
    clear_all();
    g_fire_seq = 0;

    if (preset == PRESET_DIPOLE) {
        /* Exact horizontal dipole symmetric about (220, 154) */
        add_charge(STAGE_CX - 80, STAGE_CY,  CHARGE_UNIT);
        add_charge(STAGE_CX + 80, STAGE_CY, -CHARGE_UNIT);
        g_bz = 0;
        g_show_equip = 1;
        g_show_lines = 1;
        if (auto_launch) {
            spawn_particle(STAGE_CX, 40, 2200, 9600, 1);
            spawn_particle(STAGE_CX, STAGE_H - 40, -2200, -9600, -1);
        }
    } else if (preset == PRESET_QUAD) {
        /* 4-pole alternating Quadrupole Trap with weak Penning Bz */
        add_charge(STAGE_CX - 74, STAGE_CY - 64,  CHARGE_UNIT);
        add_charge(STAGE_CX + 74, STAGE_CY - 64, -CHARGE_UNIT);
        add_charge(STAGE_CX + 74, STAGE_CY + 64,  CHARGE_UNIT);
        add_charge(STAGE_CX - 74, STAGE_CY + 64, -CHARGE_UNIT);
        g_bz = 35;
        g_show_equip = 1;
        g_show_lines = 1;
        if (auto_launch) {
            spawn_particle(STAGE_CX + 38, STAGE_CY, 0, 9200, 1);
            spawn_particle(STAGE_CX - 38, STAGE_CY, 0, -9200, -1);
        }
    } else if (preset == PRESET_PLATES) {
        /* Parallel Plate Capacitor (12 charges: 6 +q top, 6 -q bottom) */
        for (int i = 0; i < 6; ++i) {
            int cx = 120 + i * 40; /* 120, 160, 200, 240, 280, 320 -> exact symmetry around 220 */
            add_charge(cx, STAGE_CY - 70,  PLATE_CHARGE);
            add_charge(cx, STAGE_CY + 70, -PLATE_CHARGE);
        }
        g_bz = 0;
        g_show_equip = 1;
        g_show_lines = 1;
        if (auto_launch) {
            /* Dual cathode-ray beam splitting toward opposing plates */
            spawn_particle(28, STAGE_CY - 6, 13400, 0,  1);
            spawn_particle(28, STAGE_CY + 6, 13400, 0, -1);
        }
    } else if (preset == PRESET_CYCLOTRON) {
        /* Uniform Magnetic Field Cyclotron Chamber (Bz = +60 mT) */
        g_bz = 60;
        g_show_equip = 1;
        g_show_lines = 1;
        if (auto_launch) {
            /* Classic bubble-chamber counter-rotating proton/electron pair */
            spawn_particle(STAGE_CX, STAGE_CY, 10240, 0,  1);
            spawn_particle(STAGE_CX, STAGE_CY, 10240, 0, -1);
        }
    } else {
        /* PRESET_SCATTER: Rutherford Point Charge Scattering */
        add_charge(STAGE_CX + 20, STAGE_CY, SCATTER_CHARGE);
        g_bz = 0;
        g_show_equip = 1;
        g_show_lines = 1;
        if (auto_launch) {
            /* 5 incoming protons at distinct impact parameters */
            static const int ys[5] = { 92, 122, 144, 174, 212 };
            for (int i = 0; i < 5; ++i) {
                spawn_particle(20, ys[i], 13600, 0, 1);
            }
        }
    }
    g_field_dirty = 1;
}

/* --- Stage-Local Pixel Helpers (Writing to Cached g_stage_bg or Live ag_fb) --- */

static inline void bg_px_a(int x, int y, unsigned rgb, int a) {
    if ((unsigned)x < (unsigned)STAGE_W && (unsigned)y < (unsigned)STAGE_H) {
        unsigned *p = &g_stage_bg[y * STAGE_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void bg_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        bg_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static inline void live_stage_px_a(int x, int y, unsigned rgb, int a) {
    if ((unsigned)x < (unsigned)STAGE_W && (unsigned)y < (unsigned)STAGE_H) {
        unsigned *p = &ag_fb[(STAGE_Y + y) * AG_W + (STAGE_X + x)];
        *p = ag_blend(*p, rgb, a);
    }
}

static void live_stage_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        live_stage_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void live_stage_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) { live_stage_px_a(cx, cy, rgb, a); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        live_stage_px_a(cx + x, cy + y, rgb, a);
        live_stage_px_a(cx + y, cy + x, rgb, a);
        live_stage_px_a(cx - y, cy + x, rgb, a);
        live_stage_px_a(cx - x, cy + y, rgb, a);
        live_stage_px_a(cx - x, cy - y, rgb, a);
        live_stage_px_a(cx - y, cy - x, rgb, a);
        live_stage_px_a(cx + y, cy - x, rgb, a);
        live_stage_px_a(cx + x, cy - y, rgb, a);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void live_stage_fill_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) { live_stage_px_a(cx, cy, rgb, a); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)STAGE_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, STAGE_W - 1);
        unsigned *row = ag_fb + (STAGE_Y + y) * AG_W + STAGE_X;
        if (a >= 255) {
            for (int x = x0; x <= x1; ++x) row[x] = rgb & 0xffffffu;
        } else {
            for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

/* --- Equipotential Voltage Heatmap & Glowing Isolines --- */

#define ISO_STEP 88

static inline int compress_potential(int v) {
    int av = v < 0 ? -v : v;
    int u = (int)(((long long)av * 1024LL) / (long long)(av + 18000));
    return v < 0 ? -u : u;
}

static inline int iso_band(int u) {
    if (u >= 0) return u / ISO_STEP;
    return -((-u) / ISO_STEP) - 1;
}

/* Map compressed potential u in [-1024, +1024] to rich scientific RGB24 */
static inline unsigned potential_color(int u) {
    int r, g, b;
    if (u >= 0) {
        /* 0 -> deep navy (9,14,24), 384 -> ruby (112,24,48),
         * 768 -> coral-red (234,62,86), 1024 -> warm salmon-peach (255,192,158) */
        if (u < 384) {
            r = 9  + ((103 * u) / 384);
            g = 14 + ((10  * u) / 384);
            b = 24 + ((24  * u) / 384);
        } else if (u < 768) {
            int t = u - 384;
            r = 112 + ((122 * t) / 384);
            g = 24  + ((38  * t) / 384);
            b = 48  + ((38  * t) / 384);
        } else {
            int t = u - 768;
            if (t > 256) t = 256;
            r = 234 + ((21  * t) >> 8);
            g = 62  + ((130 * t) >> 8);
            b = 86  + ((72  * t) >> 8);
        }
    } else {
        int au = -u;
        /* 0 -> deep navy (9,14,24), 384 -> abyssal teal (12,56,96),
         * 768 -> electric cyan (18,184,236), 1024 -> glacial aqua (176,248,255) */
        if (au < 384) {
            r = 9  + ((3  * au) / 384);
            g = 14 + ((42 * au) / 384);
            b = 24 + ((72 * au) / 384);
        } else if (au < 768) {
            int t = au - 384;
            r = 12 + ((6   * t) / 384);
            g = 56 + ((128 * t) / 384);
            b = 96 + ((140 * t) / 384);
        } else {
            int t = au - 768;
            if (t > 256) t = 256;
            r = 18  + ((158 * t) >> 8);
            g = 184 + ((64  * t) >> 8);
            b = 236 + ((19  * t) >> 8);
        }
    }
    return ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
}

static void render_dark_lab_grid(void) {
    for (int y = 0; y < STAGE_H; ++y) {
        unsigned *row = g_stage_bg + y * STAGE_W;
        int major_y = (y == STAGE_CY);
        int minor_y = ((y - STAGE_CY) % 22 == 0);
        for (int x = 0; x < STAGE_W; ++x) {
            unsigned col = 0x090e18u;
            if (major_y || x == STAGE_CX) {
                col = 0x1a253au;
            } else if (minor_y || ((x - STAGE_CX) % 22 == 0)) {
                col = 0x111928u;
            }
            row[x] = col;
        }
    }
}

static void render_equipotential_layer(void) {
    if (!g_show_equip || g_ncharges == 0) {
        render_dark_lab_grid();
        return;
    }

    /* Pass 1: Sample scalar potential V(x,y) on the 221x155 2x2 grid */
    for (int gy = 0; gy < VG_H; ++gy) {
        int py = gy * VG_STEP;
        int *vrow = g_vgrid + gy * VG_W;
        for (int gx = 0; gx < VG_W; ++gx) {
            vrow[gx] = eval_potential_px_fast(gx * VG_STEP, py);
        }
    }

    /* Pass 2: Full-resolution 440x308 heatmap + glowing 1px equipotential contour rings */
    int u_cur[STAGE_W + 1];
    int u_nxt[STAGE_W + 1];

    /* Compute compressed potential for row 0 */
    {
        const int *r0 = g_vgrid;
        for (int x = 0; x < STAGE_W; ++x) {
            int gx = x >> 1;
            int v = (x & 1) ? ((r0[gx] + r0[gx + 1]) / 2) : r0[gx];
            u_cur[x] = compress_potential(v);
        }
        u_cur[STAGE_W] = u_cur[STAGE_W - 1];
    }

    for (int y = 0; y < STAGE_H; ++y) {
        /* Compute compressed potential for row y + 1 */
        int ny = (y + 1 < STAGE_H) ? (y + 1) : (STAGE_H - 1);
        int ngy = ny >> 1;
        const int *nr0 = g_vgrid + ngy * VG_W;
        const int *nr1 = g_vgrid + (ngy + 1) * VG_W;
        int nodd = ny & 1;

        for (int x = 0; x < STAGE_W; ++x) {
            int gx = x >> 1;
            int v;
            if (!nodd) {
                v = (x & 1) ? ((nr0[gx] + nr0[gx + 1]) / 2) : nr0[gx];
            } else {
                if (x & 1) {
                    v = (nr0[gx] + nr0[gx + 1] + nr1[gx] + nr1[gx + 1]) / 4;
                } else {
                    v = (nr0[gx] + nr1[gx]) / 2;
                }
            }
            u_nxt[x] = compress_potential(v);
        }
        u_nxt[STAGE_W] = u_nxt[STAGE_W - 1];

        unsigned *dst = g_stage_bg + y * STAGE_W;
        for (int x = 0; x < STAGE_W; ++x) {
            int uc = u_cur[x];
            int ur = u_cur[x + 1];
            int ud = u_nxt[x];

            unsigned col = potential_color(uc);

            /* Subtle coordinate hairlines on major axes */
            if (x == STAGE_CX || y == STAGE_CY) {
                col = ag_blend(col, 0x334155u, 32);
            }

            /* Detect V = 0 nodal equipotential line */
            int zero_cross = ((uc > 0 && ur <= 0) || (uc <= 0 && ur > 0) ||
                              (uc > 0 && ud <= 0) || (uc <= 0 && ud > 0));
            if (zero_cross) {
                col = ag_blend(col, 0xc7d2feu, 165);
            } else {
                int bc = iso_band(uc);
                int br = iso_band(ur);
                int bd = iso_band(ud);
                if (bc != br || bc != bd) {
                    unsigned iso_col = (uc >= 0) ? 0xffd0c8u : 0xb8f6ffu;
                    col = ag_blend(col, iso_col, 145);
                } else {
                    /* Soft anti-aliased luminance halo hugging each contour */
                    int au = uc < 0 ? -uc : uc;
                    int rem = au % ISO_STEP;
                    if (au > 16 && (rem <= 5 || rem >= ISO_STEP - 5)) {
                        unsigned glow_col = (uc >= 0) ? 0xffa8b8u : 0x7dd3fcu;
                        col = ag_blend(col, glow_col, 34);
                    }
                }
            }
            dst[x] = col;
        }

        /* Swap row buffers */
        for (int x = 0; x <= STAGE_W; ++x) u_cur[x] = u_nxt[x];
    }
}

/* --- RK2 Midpoint Electric Field Streamlines --- */

/* Trace a single RK2 streamline from (sx_q8, sy_q8) in direction dir (+1 or -1).
 * Returns number of polyline vertices stored in g_sl_x/g_sl_y.
 * Sets *hit_charge_sign to +1 if terminated on +q, -1 if on -q, 0 if escaped/stopped. */
static int trace_streamline_rk2(int sx_q8, int sy_q8, int dir, int *hit_charge_sign) {
    const int ds_q8 = 3 * Q8_ONE; /* 3.0 px arc step */
    const int margin = 84;        /* allow outer dipole lobes to curve back in */

    int x = sx_q8;
    int y = sy_q8;
    int n = 0;
    g_sl_x[n] = (short)(x >> 8);
    g_sl_y[n] = (short)(y >> 8);
    ++n;
    *hit_charge_sign = 0;

    for (int step = 0; step < SL_MAX_STEPS; ++step) {
        int ex1, ey1;
        eval_efield_q8(x, y, &ex1, &ey1);
        unsigned long long m1_2 = (unsigned long long)((long long)ex1 * ex1 + (long long)ey1 * ey1);
        long long m1 = (long long)isqrt64(m1_2);
        if (m1 < 6) break;

        int ux1 = (int)(((long long)dir * (long long)ex1 * ds_q8) / m1);
        int uy1 = (int)(((long long)dir * (long long)ey1 * ds_q8) / m1);

        /* RK2 midpoint evaluation */
        int mx = x + (ux1 >> 1);
        int my = y + (uy1 >> 1);
        int ex2, ey2;
        eval_efield_q8(mx, my, &ex2, &ey2);
        unsigned long long m2_2 = (unsigned long long)((long long)ex2 * ex2 + (long long)ey2 * ey2);
        long long m2 = (long long)isqrt64(m2_2);
        if (m2 < 6) break;

        int dx = (int)(((long long)dir * (long long)ex2 * ds_q8) / m2);
        int dy = (int)(((long long)dir * (long long)ey2 * ds_q8) / m2);

        x += dx;
        y += dy;

        int px = x >> 8;
        int py = y >> 8;
        g_sl_x[n] = (short)px;
        g_sl_y[n] = (short)py;
        ++n;

        /* Terminate cleanly on reaching a point charge core */
        int hit = 0;
        for (int c = 0; c < g_ncharges; ++c) {
            int cdx = px - g_charges[c].x;
            int cdy = py - g_charges[c].y;
            if (cdx * cdx + cdy * cdy <= 49) { /* 7 px radius */
                if (step >= 2) {
                    g_sl_x[n - 1] = (short)g_charges[c].x;
                    g_sl_y[n - 1] = (short)g_charges[c].y;
                    *hit_charge_sign = (g_charges[c].q >= 0) ? 1 : -1;
                    hit = 1;
                    break;
                }
            }
        }
        if (hit) break;

        /* Stop if far outside visible stage */
        if (px < -margin || px > STAGE_W + margin ||
            py < -margin || py > STAGE_H + margin) {
            break;
        }
    }
    return n;
}

static void draw_streamline_polyline(int n, int dir) {
    if (n < 2) return;
    unsigned line_col = g_show_equip ? 0xf8fafcu : 0xbae6fdu;
    int line_alpha = g_show_equip ? 155 : 195;
    unsigned chev_col = 0xfef08au;

    for (int i = 0; i + 1 < n; ++i) {
        int x0 = (int)g_sl_x[i];
        int y0 = (int)g_sl_y[i];
        int x1 = (int)g_sl_x[i + 1];
        int y1 = (int)g_sl_y[i + 1];

        /* Skip completely offscreen segments quickly */
        if ((x0 < -8 && x1 < -8) || (x0 > STAGE_W + 8 && x1 > STAGE_W + 8) ||
            (y0 < -8 && y1 < -8) || (y0 > STAGE_H + 8 && y1 > STAGE_H + 8)) {
            continue;
        }

        bg_line_a(x0, y0, x1, y1, line_col, line_alpha);

        /* Periodic directional chevron pointing strictly along +E (+q -> -q) */
        if (i >= 10 && (i % 18) == 12 && i + 2 < n) {
            int tx = (dir > 0) ? (x1 - x0) : (x0 - x1);
            int ty = (dir > 0) ? (y1 - y0) : (y0 - y1);
            int mag = (int)ag_isqrt((unsigned)(tx * tx + ty * ty));
            if (mag >= 2) {
                int cx = (x0 + x1) >> 1;
                int cy = (y0 + y1) >> 1;
                /* Compact chevron wings pointing backward from tip along -E */
                int bx = cx - (tx * 3) / mag;
                int by = cy - (ty * 3) / mag;
                int px = (-ty * 2) / mag;
                int py = (tx * 2) / mag;
                bg_line_a(cx, cy, bx + px, by + py, chev_col, 225);
                bg_line_a(cx, cy, bx - px, by - py, chev_col, 225);
            }
        }
    }
}

static void render_streamlines_layer(void) {
    if (!g_show_lines || g_ncharges == 0) return;

    int pos_count = 0;
    for (int i = 0; i < g_ncharges; ++i) {
        if (g_charges[i].q > 0) ++pos_count;
    }

    int seeds_per_q = (g_ncharges <= 2) ? 16 : ((g_ncharges <= 4) ? 12 : 8);
    const int seed_r_q8 = 9 * Q8_ONE;

    /* Pass 1: Forward RK2 streamlines emerging from every +q charge */
    for (int i = 0; i < g_ncharges; ++i) {
        if (g_charges[i].q <= 0) continue;
        int cx_q8 = g_charges[i].x << 8;
        int cy_q8 = g_charges[i].y << 8;
        for (int s = 0; s < seeds_per_q; ++s) {
            int deg = (s * 360) / seeds_per_q;
            int sx_q8 = cx_q8 + (ag_cos256(deg) * seed_r_q8) / 256;
            int sy_q8 = cy_q8 + (ag_sin256(deg) * seed_r_q8) / 256;
            int hit_sign = 0;
            int n = trace_streamline_rk2(sx_q8, sy_q8, 1, &hit_sign);
            draw_streamline_polyline(n, 1);
        }
    }

    /* Pass 2: Backward RK2 streamlines from every -q charge.
     * Draw if there are no +q charges OR if the backward streamline comes
     * from infinity/outer lobe rather than duplicating a +q -> -q connection. */
    for (int i = 0; i < g_ncharges; ++i) {
        if (g_charges[i].q >= 0) continue;
        int cx_q8 = g_charges[i].x << 8;
        int cy_q8 = g_charges[i].y << 8;
        for (int s = 0; s < seeds_per_q; ++s) {
            int deg = (s * 360) / seeds_per_q;
            int sx_q8 = cx_q8 + (ag_cos256(deg) * seed_r_q8) / 256;
            int sy_q8 = cy_q8 + (ag_sin256(deg) * seed_r_q8) / 256;
            int hit_sign = 0;
            int n = trace_streamline_rk2(sx_q8, sy_q8, -1, &hit_sign);
            if (pos_count == 0 || hit_sign != 1) {
                draw_streamline_polyline(n, -1);
            }
        }
    }
}

/* --- Vector Arrow Lattice Overlay --- */

static void render_vector_grid_layer(void) {
    if (!g_show_grid || g_ncharges == 0) return;

    const int step = 22;
    for (int sy = 11; sy < STAGE_H - 6; sy += step) {
        for (int sx = 11; sx < STAGE_W - 6; sx += step) {
            /* Keep charge cores uncluttered */
            if (find_charge_near(sx, sy, 12) >= 0) continue;

            int ex, ey;
            eval_efield_q8(sx << 8, sy << 8, &ex, &ey);
            unsigned long long mag2 = (unsigned long long)((long long)ex * ex + (long long)ey * ey);
            long long mag = (long long)isqrt64(mag2);
            if (mag < 12) {
                bg_px_a(sx, sy, 0x475569u, 150);
                continue;
            }

            /* Compress field strength smoothly to arrow length 6..15 px */
            int len = 6 + (int)((mag * 9LL) / (mag + 3000LL));
            if (len > 15) len = 15;

            int dx = (int)(((long long)ex * len) / mag);
            int dy = (int)(((long long)ey * len) / mag);
            int x0 = sx - (dx >> 1);
            int y0 = sy - (dy >> 1);
            int x1 = x0 + dx;
            int y1 = y0 + dy;

            /* Color-code arrow by electric field intensity */
            unsigned col;
            int alpha;
            if (mag < 600) {
                col = 0x94a3b8u;
                alpha = 170;
            } else if (mag < 3200) {
                col = 0x7dd3fcu;
                alpha = 215;
            } else if (mag < 12000) {
                col = 0xfef08au;
                alpha = 235;
            } else {
                col = 0xffffffu;
                alpha = 245;
            }

            bg_line_a(x0, y0, x1, y1, col, alpha);

            /* 2-wing arrowhead */
            if (len >= 6) {
                int bx = x1 - (dx * 4) / len;
                int by = y1 - (dy * 4) / len;
                int px = (-dy * 2) / len;
                int py = (dx * 2) / len;
                bg_line_a(x1, y1, bx + px, by + py, col, alpha);
                bg_line_a(x1, y1, bx - px, by - py, col, alpha);
            }
        }
    }
}

static void rebuild_static_field_cache(void) {
    render_equipotential_layer();
    render_streamlines_layer();
    render_vector_grid_layer();
    g_field_dirty = 0;
}

/* --- Dynamic Stage Rendering (Cached Field + Bz Lattice + Charges + Particles) --- */

static void blit_stage_bg(void) {
    for (int y = 0; y < STAGE_H; ++y) {
        const unsigned *src = g_stage_bg + y * STAGE_W;
        unsigned *dst = ag_fb + (STAGE_Y + y) * AG_W + STAGE_X;
        for (int x = 0; x < STAGE_W; ++x) dst[x] = src[x];
    }
}

static void render_magnetic_bz_overlay(void) {
    if (g_bz == 0) return;
    int abs_b = ag_abs(g_bz);
    int alpha = 45 + (abs_b * 115) / 100;
    unsigned col = (g_bz > 0) ? COL_BZ_OUT : COL_BZ_IN;

    for (int y = 22; y < STAGE_H - 12; y += 44) {
        for (int x = 22; x < STAGE_W - 12; x += 44) {
            if (find_charge_near(x, y, 16) >= 0) continue;
            live_stage_circle_a(x, y, 4, col, alpha);
            if (g_bz > 0) {
                /* Out-of-screen Bz: bright center dot (⊙) */
                live_stage_px_a(x, y, 0xffffffu, ag_min(alpha + 70, 240));
                live_stage_px_a(x + 1, y, col, alpha);
                live_stage_px_a(x - 1, y, col, alpha);
                live_stage_px_a(x, y + 1, col, alpha);
                live_stage_px_a(x, y - 1, col, alpha);
            } else {
                /* Into-screen Bz: diagonal cross (⊗) */
                live_stage_line_a(x - 2, y - 2, x + 2, y + 2, col, ag_min(alpha + 50, 235));
                live_stage_line_a(x - 2, y + 2, x + 2, y - 2, col, ag_min(alpha + 50, 235));
            }
        }
    }
}

static void render_charges(void) {
    for (int i = 0; i < g_ncharges; ++i) {
        int cx = g_charges[i].x;
        int cy = g_charges[i].y;
        int pos = g_charges[i].q >= 0;
        unsigned core = pos ? COL_POS_CORE : COL_NEG_CORE;
        unsigned rim  = pos ? COL_POS_RIM  : COL_NEG_RIM;

        /* Layered radial aura + specular 3D charge orb */
        live_stage_fill_circle_a(cx, cy, 12, core, 40);
        live_stage_fill_circle_a(cx, cy, 9, core, 85);
        live_stage_fill_circle_a(cx, cy, 7, core, 255);
        live_stage_circle_a(cx, cy, 7, rim, 230);
        live_stage_px_a(cx - 2, cy - 3, 0xffffffu, 190);
        live_stage_px_a(cx - 3, cy - 2, 0xffffffu, 130);

        /* Crisp white '+' or '-' symbol */
        live_stage_line_a(cx - 3, cy, cx + 3, cy, 0xffffffu, 255);
        if (pos) {
            live_stage_line_a(cx, cy - 3, cx, cy + 3, 0xffffffu, 255);
        }
    }
}

static void render_particles(void) {
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        const Particle *p = &g_particles[i];
        if (!p->active || p->trail_count < 1) continue;

        int is_pos = p->q > 0;
        unsigned head_col = is_pos ? COL_PROTON : COL_ELECTRON;
        unsigned halo_col = is_pos ? COL_PROTON_HALO : COL_ELECTRON_H;
        unsigned tail_col = is_pos ? 0xbe123cu : 0x4f46e5u;
        int fade_scale = p->captured ? ((p->fade * 255) / 44) : 255;
        if (fade_scale < 0) fade_scale = 0;
        if (fade_scale > 255) fade_scale = 255;

        /* Draw luminous tapered comet trail oldest -> newest */
        int cnt = p->trail_count;
        int start_idx = (p->trail_head - cnt + 1 + TRAIL_LEN * 2) % TRAIL_LEN;
        for (int k = 0; k + 1 < cnt; ++k) {
            int i0 = (start_idx + k) % TRAIL_LEN;
            int i1 = (start_idx + k + 1) % TRAIL_LEN;
            int x0 = (int)p->trail_x[i0];
            int y0 = (int)p->trail_y[i0];
            int x1 = (int)p->trail_x[i1];
            int y1 = (int)p->trail_y[i1];

            int frac = (cnt > 1) ? ((k * 255) / (cnt - 1)) : 255;
            unsigned seg_col = ag_blend(tail_col, head_col, frac);
            int a = (((65 + (frac * 185) / 255) * fade_scale) >> 8);
            if (a > 6) {
                live_stage_line_a(x0, y0, x1, y1, seg_col, a);
                /* Warm luminous glow along newest third of comet trail */
                if (frac > 165) {
                    int ga = (a * 3) >> 3;
                    live_stage_px_a(x1 + 1, y1, halo_col, ga);
                    live_stage_px_a(x1 - 1, y1, halo_col, ga);
                    live_stage_px_a(x1, y1 + 1, halo_col, ga);
                    live_stage_px_a(x1, y1 - 1, halo_col, ga);
                }
            }
        }

        /* Draw bright particle head when still flying */
        if (!p->captured) {
            int hx = p->x >> 12;
            int hy = p->y >> 12;
            live_stage_fill_circle_a(hx, hy, 5, halo_col, 75);
            live_stage_fill_circle_a(hx, hy, 3, head_col, 240);
            live_stage_px_a(hx, hy, 0xffffffu, 255);
            live_stage_px_a(hx - 1, hy - 1, 0xffffffu, 200);
        }
    }
}

static void render_stage_overlays(void) {
    /* Subtle scientific reticle at live probe position when hovering stage */
    if (g_probe_hover) {
        int px = g_probe_x;
        int py = g_probe_y;
        live_stage_line_a(px - 6, py, px - 2, py, 0xe2e8f0u, 150);
        live_stage_line_a(px + 2, py, px + 6, py, 0xe2e8f0u, 150);
        live_stage_line_a(px, py - 6, px, py - 2, 0xe2e8f0u, 150);
        live_stage_line_a(px, py + 2, px, py + 6, 0xe2e8f0u, 150);
    }

    /* Stage legend pill in top-left of stage when Bz != 0 */
    if (g_bz != 0) {
        char btag[24];
        btag[0] = 0;
        str_append(btag, (int)sizeof(btag), "Bz=");
        if (g_bz > 0) str_append(btag, (int)sizeof(btag), "+");
        str_append_int(btag, (int)sizeof(btag), g_bz);
        str_append(btag, (int)sizeof(btag), g_bz > 0 ? " OUT(.)" : " IN(x)");
        int bw = ag_slen(btag) * 6 + 8;
        ag_rect_a(STAGE_X + 6, STAGE_Y + 6, bw, 13, 0x0b0f17u, 195);
        ag_frame(STAGE_X + 6, STAGE_Y + 6, bw, 13, g_bz > 0 ? COL_BZ_OUT : COL_BZ_IN);
        ag_text(STAGE_X + 10, STAGE_Y + 9, btag, g_bz > 0 ? COL_BZ_OUT : COL_BZ_IN);
    }

    /* Empty chamber hint */
    int active_ptcl = 0;
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (g_particles[i].active) ++active_ptcl;
    }
    if (g_ncharges == 0 && active_ptcl == 0 && g_bz == 0) {
        const char *hint = "CLICK STAGE TO PLACE +q/-q  OR  PRESS 1-5 FOR PRESETS";
        int hw = ag_slen(hint) * 6;
        ag_text(STAGE_X + (STAGE_W - hw) / 2, STAGE_Y + STAGE_H / 2 - 4, hint, AG_MUTED);
    }
}

/* --- Custom Bipolar Bz Slider (-100..+100) --- */

static int bipolar_bz_slider(int x, int y, int w, int h, int *val,
                             int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h)) {
        int inner = ag_max(w - 4, 1);
        int rel = ag_clamp(mx - (x + 2), 0, inner);
        int nv = -100 + (rel * 200) / inner;
        if (nv >= -4 && nv <= 4) nv = 0; /* crisp center detent at Bz=0 */
        nv = ag_clamp(nv, -100, 100);
        if (nv != *val) { *val = nv; changed = 1; }
    }

    int v = ag_clamp(*val, -100, 100);
    int inner = w - 4;
    int mid_x = x + 2 + inner / 2;
    int thumb_x = x + 2 + ((v + 100) * inner) / 200;

    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    /* Center zero hairline */
    ag_rect(mid_x, y + 2, 1, h - 4, AG_BORDER2);

    /* Bipolar fill from zero center */
    if (v > 0 && thumb_x > mid_x) {
        ag_rect(mid_x + 1, y + 2, thumb_x - mid_x, h - 4,
                ag_blend(AG_PANEL2, COL_BZ_OUT, 150));
    } else if (v < 0 && thumb_x < mid_x) {
        ag_rect(thumb_x, y + 2, mid_x - thumb_x, h - 4,
                ag_blend(AG_PANEL2, COL_BZ_IN, 150));
    }

    unsigned knob_col = (v > 0) ? COL_BZ_OUT : ((v < 0) ? COL_BZ_IN : AG_ACCENT);
    ag_rect(ag_clamp(thumb_x - 1, x + 2, x + w - 5), y + 1, 3, h - 2, knob_col);

    ag_text(x + 5, y + (h - 7) / 2, "Bz", AG_TEXT);

    char num[16];
    num[0] = 0;
    if (v > 0) str_append(num, (int)sizeof(num), "+");
    str_append_int(num, (int)sizeof(num), v);
    int nw = ag_slen(num) * 6;
    ag_text(x + w - nw - 4, y + (h - 7) / 2, num, AG_TEXT);
    return changed;
}

/* --- BMP Export --- */

static long export_stage_bmp(const char *explicit_path, char *saved_path, int saved_cap) {
    if (explicit_path) {
        long rc = ag_save_bmp_region(explicit_path, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
        if (rc >= 0 && saved_path) ag_scpy(saved_path, explicit_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/vibeem.bmp";
    long rc = ag_save_bmp_region(base, STAGE_X, STAGE_Y, STAGE_W, STAGE_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/vibeem-");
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
        set_toast(msg, 3200u);
    } else {
        str_append(msg, (int)sizeof(msg), "BMP ERR (");
        str_append_int(msg, (int)sizeof(msg), rc);
        str_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, 3200u);
    }
}

/* --- Studio Chrome, Controls & Telemetry --- */

static void render_and_handle_ui(int clicked, int mx, int my, int force_export) {
    int do_export = force_export;

    ag_clear(AG_BG);

    /* Stage interaction: place +q / -q, remove clicked charge, or launch test particle */
    if (clicked && ag_hit(mx, my, STAGE_X, STAGE_Y, STAGE_W, STAGE_H)) {
        int lx = mx - STAGE_X;
        int ly = my - STAGE_Y;
        g_probe_x = lx;
        g_probe_y = ly;

        if (g_tool == TOOL_FIRE) {
            launch_click_particle(lx, ly, g_beam_q);
        } else {
            int hit = find_charge_near(lx, ly, 11);
            if (hit >= 0) {
                remove_charge_at(hit);
                set_toast("CHARGE REMOVED", 1400u);
            } else if (g_ncharges < MAX_CHARGES) {
                int qval = (g_tool == TOOL_ADD_POS) ? CHARGE_UNIT : -CHARGE_UNIT;
                add_charge(lx, ly, qval);
            } else {
                set_toast("MAX 12 CHARGES REACHED", 2000u);
            }
        }
    }

    /* Right Control Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;  /* 458 */
    int iw = PANEL_W - 12; /* 171 */

    /* Section 1: 5 Physics Presets (1..5) */
    ag_text(ix, 32, "PRESETS (1-5)", AG_MUTED);
    int psw = ag_slen(g_preset_short[g_preset]) * 6;
    ag_text(ix + iw - psw, 32, g_preset_short[g_preset], AG_ACCENT);

    if (ag_button(ix,       42, 55, 16, "1:DIPOLE", g_preset == PRESET_DIPOLE,    AG_ACCENT, clicked, mx, my))
        load_preset(PRESET_DIPOLE, 1);
    if (ag_button(ix + 58,  42, 55, 16, "2:QUAD",   g_preset == PRESET_QUAD,      AG_ACCENT, clicked, mx, my))
        load_preset(PRESET_QUAD, 1);
    if (ag_button(ix + 116, 42, 55, 16, "3:PLATES", g_preset == PRESET_PLATES,    AG_ACCENT, clicked, mx, my))
        load_preset(PRESET_PLATES, 1);

    if (ag_button(ix,       60, 84, 16, "4:CYCLOTRON", g_preset == PRESET_CYCLOTRON, COL_BZ_OUT, clicked, mx, my))
        load_preset(PRESET_CYCLOTRON, 1);
    if (ag_button(ix + 87,  60, 84, 16, "5:SCATTER",   g_preset == PRESET_SCATTER,   COL_POS_CORE, clicked, mx, my))
        load_preset(PRESET_SCATTER, 1);

    ag_rect(ix, 79, iw, 1, AG_BORDER);

    /* Section 2: Click Tool & Test Particle Beam */
    ag_text(ix, 83, "CLICK TOOL", AG_MUTED);
    char qcnt[16];
    qcnt[0] = 0;
    str_append(qcnt, (int)sizeof(qcnt), "Q:");
    str_append_int(qcnt, (int)sizeof(qcnt), g_ncharges);
    str_append(qcnt, (int)sizeof(qcnt), "/12");
    ag_text(ix + iw - ag_slen(qcnt) * 6, 83, qcnt, AG_TEXT);

    if (ag_button(ix,       93, 55, 17, "+q ADD", g_tool == TOOL_ADD_POS, COL_POS_CORE, clicked, mx, my))
        g_tool = TOOL_ADD_POS;
    if (ag_button(ix + 58,  93, 55, 17, "-q ADD", g_tool == TOOL_ADD_NEG, COL_NEG_CORE, clicked, mx, my))
        g_tool = TOOL_ADD_NEG;
    if (ag_button(ix + 116, 93, 55, 17, "FIRE",   g_tool == TOOL_FIRE,    AG_WARN,      clicked, mx, my))
        g_tool = TOOL_FIRE;

    if (ag_button(ix, 113, 84, 16, g_beam_q > 0 ? "BEAM: p+" : "BEAM: e-",
                  1, g_beam_q > 0 ? COL_PROTON_HALO : COL_ELECTRON, clicked, mx, my)) {
        g_beam_q = -g_beam_q;
    }
    if (ag_button(ix + 87, 113, 84, 16, "FIRE (SPC)", 0, AG_WARN, clicked, mx, my)) {
        launch_preset_particle(g_beam_q);
    }

    ag_rect(ix, 132, iw, 1, AG_BORDER);

    /* Section 3: Magnetic Field Bz Slider (-100..+100) */
    ag_text(ix, 136, "MAGNETIC Bz", AG_MUTED);
    const char *bz_dir = (g_bz > 0) ? "OUT (.)" : ((g_bz < 0) ? "IN (x)" : "ZERO");
    unsigned bz_col = (g_bz > 0) ? COL_BZ_OUT : ((g_bz < 0) ? COL_BZ_IN : AG_MUTED);
    ag_text(ix + iw - ag_slen(bz_dir) * 6, 136, bz_dir, bz_col);

    bipolar_bz_slider(ix, 146, iw, 17, &g_bz, clicked, mx, my);

    ag_rect(ix, 166, iw, 1, AG_BORDER);

    /* Section 4: Field Visualization Layer Toggles & Actions */
    ag_text(ix, 170, "FIELD LAYERS", AG_MUTED);
    ag_text(ix + iw - 54, 170, "L / G / E", AG_MUTED);

    if (ag_button(ix,       180, 55, 16, "LINES", g_show_lines, AG_ACCENT, clicked, mx, my)) {
        g_show_lines = !g_show_lines;
        g_field_dirty = 1;
    }
    if (ag_button(ix + 58,  180, 55, 16, "GRID",  g_show_grid,  AG_ACCENT, clicked, mx, my)) {
        g_show_grid = !g_show_grid;
        g_field_dirty = 1;
    }
    if (ag_button(ix + 116, 180, 55, 16, "EQUIP", g_show_equip, AG_ACCENT2, clicked, mx, my)) {
        g_show_equip = !g_show_equip;
        g_field_dirty = 1;
    }

    if (ag_button(ix,       199, 55, 16, g_paused ? "PAUSED" : "RUN",
                  1, g_paused ? AG_WARN : AG_OK, clicked, mx, my)) {
        g_paused = !g_paused;
    }
    if (ag_button(ix + 58,  199, 55, 16, "CLEAR", 0, AG_DANGER, clicked, mx, my)) {
        clear_all();
        set_toast("STAGE CLEARED", 1500u);
    }
    if (ag_button(ix + 116, 199, 55, 16, "TRAIL", 0, AG_MUTED, clicked, mx, my)) {
        clear_particles();
    }

    ag_rect(ix, 218, iw, 1, AG_BORDER);

    /* Section 5: Live Physics Probe & Telemetry Well */
    ag_panel(ix, 222, iw, 87, AG_WELL, AG_BORDER);

    int pos_q = 0, neg_q = 0, active_p = 0;
    for (int i = 0; i < g_ncharges; ++i) {
        if (g_charges[i].q > 0) ++pos_q;
        else if (g_charges[i].q < 0) ++neg_q;
    }
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        if (g_particles[i].active && !g_particles[i].captured) ++active_p;
    }

    int pv = eval_potential_q8(g_probe_x << 8, g_probe_y << 8);
    int pex = 0, pey = 0;
    eval_efield_q8(g_probe_x << 8, g_probe_y << 8, &pex, &pey);
    int pemag = (int)isqrt64((unsigned long long)((long long)pex * pex + (long long)pey * pey));

    char ln[36];

    /* Line 1: Charge & particle summary */
    ln[0] = 0;
    str_append(ln, (int)sizeof(ln), "+q:");
    str_append_int(ln, (int)sizeof(ln), pos_q);
    str_append(ln, (int)sizeof(ln), " -q:");
    str_append_int(ln, (int)sizeof(ln), neg_q);
    str_append(ln, (int)sizeof(ln), "  PTCL:");
    str_append_int(ln, (int)sizeof(ln), active_p);
    ag_text_clip(ix + 5, 227, iw - 10, ln, AG_TEXT);

    /* Line 2: Probe position */
    ln[0] = 0;
    str_append(ln, (int)sizeof(ln), "PROBE (");
    str_append_int(ln, (int)sizeof(ln), g_probe_x - STAGE_CX);
    str_append(ln, (int)sizeof(ln), ",");
    str_append_int(ln, (int)sizeof(ln), STAGE_CY - g_probe_y);
    str_append(ln, (int)sizeof(ln), ")");
    ag_text_clip(ix + 5, 238, iw - 10, ln, AG_MUTED);

    /* Line 3: Potential V (in Volts) */
    ln[0] = 0;
    str_append(ln, (int)sizeof(ln), "V = ");
    str_append_fixed1(ln, (int)sizeof(ln), (long)(pv / 100), 1);
    str_append(ln, (int)sizeof(ln), " V");
    ag_text_clip(ix + 5, 249, iw - 10, ln,
                 pv > 0 ? COL_POS_RIM : (pv < 0 ? COL_NEG_RIM : AG_TEXT));

    /* Line 4: Field magnitude |E| */
    ln[0] = 0;
    str_append(ln, (int)sizeof(ln), "|E| = ");
    str_append_fixed1(ln, (int)sizeof(ln), (long)(pemag / 100), 0);
    str_append(ln, (int)sizeof(ln), " V/m");
    ag_text_clip(ix + 5, 260, iw - 10, ln, AG_ACCENT);

    /* Line 5: Components Ex, Ey (physics y-up sign for Ey) */
    ln[0] = 0;
    str_append(ln, (int)sizeof(ln), "Ex:");
    str_append_fixed1(ln, (int)sizeof(ln), (long)(pex / 100), 1);
    str_append(ln, (int)sizeof(ln), " Ey:");
    str_append_fixed1(ln, (int)sizeof(ln), (long)((-pey) / 100), 1);
    ag_text_clip(ix + 5, 271, iw - 10, ln, AG_MUTED);

    /* Line 6: Lorentz law tag */
    ag_text_clip(ix + 5, 282, iw - 10, "F = q(E + v x B)", 0xa5b4fcu);

    /* Line 7: Voltage Heatmap Legend Bar (-V .. 0 .. +V) */
    ag_text(ix + 5, 296, "-V", COL_NEG_RIM);
    int bar_x = ix + 22;
    int bar_w = iw - 44;
    for (int k = 0; k < bar_w; ++k) {
        int u = -960 + (k * 1920) / ag_max(bar_w - 1, 1);
        ag_rect(bar_x + k, 296, 1, 7, potential_color(u));
    }
    ag_frame(bar_x, 296, bar_w, 7, AG_BORDER);
    ag_rect(bar_x + bar_w / 2, 296, 1, 7, 0xc7d2feu);
    ag_text(ix + iw - 18, 296, "+V", COL_POS_RIM);

    /* Export BMP Button */
    if (ag_button(ix, 313, iw, 20, "EXPORT BMP (S)", 0, AG_OK, clicked, mx, my)) {
        do_export = 1;
    }

    /* Rebuild static E&M field cache if charges or toggles changed */
    if (g_field_dirty) {
        rebuild_static_field_cache();
    }

    /* Render 440x308 E&M Field Stage */
    ag_frame(STAGE_X - 1, STAGE_Y - 1, STAGE_W + 2, STAGE_H + 2, AG_BORDER2);
    blit_stage_bg();
    render_magnetic_bz_overlay();
    render_particles();
    render_charges();
    render_stage_overlays();

    /* Export after stage is freshly drawn */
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
        str_append(pill, (int)sizeof(pill), " Bz:");
        if (g_bz > 0) str_append(pill, (int)sizeof(pill), "+");
        str_append_int(pill, (int)sizeof(pill), g_bz);
    }
    ag_topbar("VIBEEM", "2D Electromagnetism Lab", pill);

    const char *left_stat = show_toast
        ? g_toast
        : "1-5:Preset Spc:Fire B:p+/e- [ ]:Bz L/G/E:View C:Clr S:BMP Q:Quit";
    ag_statusbar(left_stat, g_preset_name[g_preset]);
}

/* --- CLI Help & Automated Physics Self-Test --- */

static void print_usage(void) {
    vibe_print(
        "VibeEM - Interactive 2D Electromagnetism & Particle Accelerator Lab (640x360)\n"
        "Usage: vibeem [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Verify dipole potential antisymmetry V(mid)==0, E-field direction\n"
        "               (+q -> -q), and cyclotron Lorentz curvature under Bz != 0,\n"
        "               export /home/user/vibeem-test.bmp, and exit 0 on success\n"
        "\n"
        "Interactive Controls:\n"
        "  1-5          Presets: Dipole, Quadrupole, Parallel Plates, Cyclotron, Scatter\n"
        "  Click stage  Place +q/-q (click charge to remove) or launch particle in FIRE mode\n"
        "  Space        Launch glowing test proton/electron through E + Bz fields\n"
        "  b            Toggle test particle beam polarity (proton p+ / electron e-)\n"
        "  a / z / f    Select click tool: +q ADD / -q ADD / FIRE\n"
        "  [ / ] / 0    Adjust magnetic field Bz (-100..+100 mT) or zero Bz\n"
        "  l / g / e    Toggle Streamlines / Vector Arrow Grid / Equipotential Heatmap\n"
        "  p            Pause / Resume particle motion\n"
        "  c / t / r    Clear all / Clear trails / Reset current preset\n"
        "  s            Export 24-bit BMP (/home/user/vibeem.bmp)\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (alloc_all_buffers(0) < 0) {
        vibe_print("vibeem: FAIL alloc\n");
        return 1;
    }

    /* 1. Verify exact Dipole potential antisymmetry: V(mid) == 0 & V(-x) == -V(+x) */
    load_preset(PRESET_DIPOLE, 0);
    int v_mid = eval_potential_q8(STAGE_CX << 8, STAGE_CY << 8);
    int v_top = eval_potential_q8(STAGE_CX << 8, 70 << 8);
    int v_bot = eval_potential_q8(STAGE_CX << 8, (STAGE_H - 70) << 8);
    int v_pos = eval_potential_q8((STAGE_CX - 40) << 8, STAGE_CY << 8);
    int v_neg = eval_potential_q8((STAGE_CX + 40) << 8, STAGE_CY << 8);
    if (v_mid != 0 || v_top != 0 || v_bot != 0 ||
        v_pos <= 0 || v_neg >= 0 || (v_pos + v_neg) != 0) {
        vibe_print("vibeem: FAIL dipole potential antisymmetry\n");
        return 1;
    }

    /* 2. Verify Electric Field direction strictly from +q (left) toward -q (right) */
    int ex_mid = 0, ey_mid = 0;
    eval_efield_q8(STAGE_CX << 8, STAGE_CY << 8, &ex_mid, &ey_mid);
    if (ex_mid <= 1000 || ey_mid != 0) {
        vibe_print("vibeem: FAIL dipole E-field direction\n");
        return 1;
    }
    /* Verify free proton at dipole midpoint accelerates toward -q (rightward) */
    int p_e = spawn_particle(STAGE_CX, STAGE_CY, 0, 0, 1);
    for (int f = 0; f < 10; ++f) step_particles();
    if (!g_particles[p_e].active ||
        g_particles[p_e].x <= STAGE_CX * Q12_ONE ||
        g_particles[p_e].vx <= 0) {
        vibe_print("vibeem: FAIL E-field acceleration\n");
        return 1;
    }

    /* 3. Verify Quadrupole center null & Parallel Plate uniform downward E-field */
    load_preset(PRESET_QUAD, 0);
    int qv = eval_potential_q8(STAGE_CX << 8, STAGE_CY << 8);
    int qex = 0, qey = 0;
    eval_efield_q8(STAGE_CX << 8, STAGE_CY << 8, &qex, &qey);
    if (qv != 0 || qex != 0 || qey != 0) {
        vibe_print("vibeem: FAIL quadrupole saddle null\n");
        return 1;
    }

    load_preset(PRESET_PLATES, 0);
    int cp_v = eval_potential_q8(STAGE_CX << 8, STAGE_CY << 8);
    int cp_ex = 0, cp_ey = 0;
    eval_efield_q8(STAGE_CX << 8, STAGE_CY << 8, &cp_ex, &cp_ey);
    if (g_ncharges != 12 || cp_v != 0 || cp_ex != 0 || cp_ey <= 1000) {
        vibe_print("vibeem: FAIL capacitor field\n");
        return 1;
    }

    /* 4. Verify Cyclotron magnetic orbit curvature & energy conservation under Bz != 0 */
    load_preset(PRESET_CYCLOTRON, 0); /* n_charges == 0, g_bz == +60 */
    const int v0 = 10240;             /* +2.5 px/frame rightward */
    int ip = spawn_particle(STAGE_CX, STAGE_CY - 50, v0, 0,  1); /* proton */
    int ie = spawn_particle(STAGE_CX, STAGE_CY + 50, v0, 0, -1); /* electron */
    long long v2_init = (long long)v0 * (long long)v0;

    /* Step ~quarter orbit (36 frames): +q must curve DOWN (clockwise), e- must curve UP (CCW) */
    for (int f = 0; f < 36; ++f) step_particles();

    if (!g_particles[ip].active || g_particles[ip].captured ||
        !g_particles[ie].active || g_particles[ie].captured) {
        vibe_print("vibeem: FAIL cyclotron particle lost\n");
        return 1;
    }
    if (g_particles[ip].vy <= 2000 || g_particles[ip].y <= (STAGE_CY - 20) * Q12_ONE) {
        vibe_print("vibeem: FAIL proton cyclotron curvature\n");
        return 1;
    }
    if (g_particles[ie].vy >= -2000 || g_particles[ie].y >= (STAGE_CY + 20) * Q12_ONE) {
        vibe_print("vibeem: FAIL electron cyclotron curvature\n");
        return 1;
    }

    /* Verify Boris magnetic rotation preserves kinetic energy within 1% */
    long long v2_p = (long long)g_particles[ip].vx * g_particles[ip].vx +
                     (long long)g_particles[ip].vy * g_particles[ip].vy;
    long long v2_e = (long long)g_particles[ie].vx * g_particles[ie].vx +
                     (long long)g_particles[ie].vy * g_particles[ie].vy;
    long long diff_p = v2_p > v2_init ? (v2_p - v2_init) : (v2_init - v2_p);
    long long diff_e = v2_e > v2_init ? (v2_e - v2_init) : (v2_init - v2_e);
    if (diff_p * 100 > v2_init || diff_e * 100 > v2_init) {
        vibe_print("vibeem: FAIL cyclotron energy conservation\n");
        return 1;
    }

    /* 5. Render iconic Dipole + Lorentz trails offscreen and verify color contrast */
    load_preset(PRESET_DIPOLE, 1);
    g_bz = 20;
    g_show_equip = 1;
    g_show_lines = 1;
    g_show_grid = 0;
    for (int f = 0; f < 32; ++f) step_particles();
    render_and_handle_ui(0, 0, 0, 0);

    int warm_px = 0, cool_px = 0, bright_px = 0;
    for (int y = 0; y < STAGE_H; y += 2) {
        for (int x = 0; x < STAGE_W; x += 2) {
            unsigned px = ag_getpx(STAGE_X + x, STAGE_Y + y);
            int r = (int)((px >> 16) & 255u);
            int g = (int)((px >> 8) & 255u);
            int b = (int)(px & 255u);
            if (r > b + 60 && r > 120) ++warm_px;
            if (b > r + 60 && b > 120) ++cool_px;
            if (r + g + b > 520) ++bright_px;
        }
    }
    if (warm_px < 500 || cool_px < 500 || bright_px < 100) {
        vibe_print("vibeem: FAIL stage render contrast\n");
        return 1;
    }

    /* 6. Export verified 24-bit BMP snapshot */
    const char *out_path = "/home/user/vibeem-test.bmp";
    long rc = export_stage_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibeem: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibeem: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibeem: OK\n");
    return 0;
}

/* --- Main Interactive Laboratory Loop --- */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibeem: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_all_buffers(1) < 0) {
        vibe_print("vibeem: unable to open 640x360 canvas\n");
        return 1;
    }

    /* Launch directly into live Electric Dipole with active test particles */
    g_tool = TOOL_ADD_POS;
    g_beam_q = 1;
    g_paused = 0;
    load_preset(PRESET_DIPOLE, 1);

    int running = 1;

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
            if (k >= '1' && k <= '5') {
                load_preset((int)(k - '1'), 1);
            } else if (k == ' ') {
                launch_preset_particle(g_beam_q);
            } else if (k == 'b' || k == 'B') {
                g_beam_q = -g_beam_q;
            } else if (k == 'a' || k == 'A') {
                g_tool = TOOL_ADD_POS;
            } else if (k == 'z' || k == 'Z') {
                g_tool = TOOL_ADD_NEG;
            } else if (k == 'f' || k == 'F') {
                g_tool = TOOL_FIRE;
            } else if (k == '[' || k == '-') {
                g_bz = ag_clamp(g_bz - 10, -100, 100);
            } else if (k == ']' || k == '=' || k == '+') {
                g_bz = ag_clamp(g_bz + 10, -100, 100);
            } else if (k == '0') {
                g_bz = 0;
            } else if (k == 'l' || k == 'L') {
                g_show_lines = !g_show_lines;
                g_field_dirty = 1;
            } else if (k == 'g' || k == 'G') {
                g_show_grid = !g_show_grid;
                g_field_dirty = 1;
            } else if (k == 'e' || k == 'E') {
                g_show_equip = !g_show_equip;
                g_field_dirty = 1;
            } else if (k == 'p' || k == 'P') {
                g_paused = !g_paused;
            } else if (k == 'c' || k == 'C') {
                clear_all();
                set_toast("STAGE CLEARED", 1500u);
            } else if (k == 't' || k == 'T') {
                clear_particles();
            } else if (k == 'r' || k == 'R') {
                load_preset(g_preset, 1);
            } else if (k == 's' || k == 'S') {
                do_key_export = 1;
            }
        }
        if (!running) break;

        /* Poll mouse click and live cursor for stage field probe */
        long clk = vibe_click();
        if (clk < 0) break;

        long cur_x = vibe_mouse_x();
        long cur_y = vibe_mouse_y();
        if (cur_x >= 0 && cur_y >= 0) {
            if (ag_hit((int)cur_x, (int)cur_y, STAGE_X, STAGE_Y, STAGE_W, STAGE_H)) {
                g_probe_x = (int)cur_x - STAGE_X;
                g_probe_y = (int)cur_y - STAGE_Y;
                g_probe_hover = 1;
            } else {
                g_probe_hover = 0;
            }
        }

        if (clk > 0) {
            if (cur_x < 0 || cur_y < 0) break;
            mx = (int)cur_x;
            my = (int)cur_y;
            clicked = 1;
        }

        /* Expire toast cleanly */
        long now = vibe_clock_ms();
        if (g_toast[0] != 0 && now >= 0 && (unsigned)now >= g_toast_until) {
            g_toast[0] = 0;
        }

        /* Advance Lorentz particle trajectories when running */
        if (!g_paused) {
            step_particles();
            ++g_frame;
        }

        /* Render frame & handle panel clicks */
        render_and_handle_ui(clicked, mx, my, do_key_export);
        if (ag_present() < 0) break;

        vibe_sleep(g_paused ? 28u : 18u);
    }

    return 0;
}
