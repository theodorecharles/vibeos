/* VibeCube - Interactive 3D Rubik's Cube Simulator, Speedcube Timer & Solver Studio
 * Native x86-64 ELF64 graphical application for VibeOS (640x360, pure integer math).
 * Zero host libc; uses art_gfx.h and vibe_util.h directly. */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * LAYOUT CONSTANTS & STUDIO PALETTE (640x360)
 * ========================================================================= */

#define VP_X        6
#define VP_Y        28
#define VP_W        378
#define VP_H        310
#define VP_CX       (VP_X + VP_W / 2)
#define VP_CY       (VP_Y + 132)

#define RP_X        389
#define RP_Y        28
#define RP_W        245
#define RP_H        310

/* 3D Fixed-point & Projection */
#define FP_SHIFT    10
#define FP_ONE      1024
#define CAM_DIST    7200
#define FOCAL_PX    276
#define FLOOR_Y     (-2240)

/* Cube & History Capacities */
#define HIST_MAX    1024
#define PLAN_MAX    1024
#define MAX_TILES   96

/* Face Indices (matched to move_id >> 1) */
enum {
    FACE_U = 0, /* Up    (+Y) White  */
    FACE_D = 1, /* Down  (-Y) Yellow */
    FACE_L = 2, /* Left  (-X) Orange */
    FACE_R = 3, /* Right (+X) Red    */
    FACE_F = 4, /* Front (+Z) Green  */
    FACE_B = 5  /* Back  (-Z) Blue   */
};

/* 12 Quarter-Turn Moves (mv ^ 1 == inverse, mv >> 1 == face) */
enum {
    MV_U  = 0,  MV_UP = 1,
    MV_D  = 2,  MV_DP = 3,
    MV_L  = 4,  MV_LP = 5,
    MV_R  = 6,  MV_RP = 7,
    MV_F  = 8,  MV_FP = 9,
    MV_B  = 10, MV_BP = 11,
    MV_COUNT = 12
};

enum {
    TIMER_IDLE     = 0,
    TIMER_ARMED    = 1,
    TIMER_RUNNING  = 2,
    TIMER_FINISHED = 3
};

/* Standard Western Speedcube Sticker Palette */
static const unsigned face_rgb[6] = {
    0xf4f7fcu, /* U: Pure White  */
    0xfacc15u, /* D: Rich Yellow */
    0xf97316u, /* L: Vivid Orange*/
    0xe11d48u, /* R: Crisp Red   */
    0x22c55eu, /* F: Emerald Grn */
    0x2563ebu  /* B: Cobalt Blue */
};

static const unsigned face_btn_accent[6] = {
    0xe2e8f0u, /* U */
    0xeab308u, /* D */
    0xf97316u, /* L */
    0xef4444u, /* R */
    0x22c55eu, /* F */
    0x3b82f6u  /* B */
};

static const char *const face_char_str[6] = { "U", "D", "L", "R", "F", "B" };

static const char *const move_names[MV_COUNT] = {
    "U", "U'", "D", "D'", "L", "L'", "R", "R'", "F", "F'", "B", "B'"
};

typedef struct {
    int x, y, z;
} Vec3i;

/* Exact right-handed 3D face basis: V_ax x U_ax == N */
static const Vec3i face_n[6] = {
    {  0,  1,  0 }, /* U: +Y */
    {  0, -1,  0 }, /* D: -Y */
    { -1,  0,  0 }, /* L: -X */
    {  1,  0,  0 }, /* R: +X */
    {  0,  0,  1 }, /* F: +Z */
    {  0,  0, -1 }  /* B: -Z */
};

static const Vec3i face_u[6] = {
    {  1,  0,  0 }, /* U: col -> +X */
    {  1,  0,  0 }, /* D: col -> +X */
    {  0,  0,  1 }, /* L: col -> +Z */
    {  0,  0, -1 }, /* R: col -> -Z */
    {  1,  0,  0 }, /* F: col -> +X */
    { -1,  0,  0 }  /* B: col -> -X */
};

static const Vec3i face_v[6] = {
    {  0,  0,  1 }, /* U: row -> +Z */
    {  0,  0, -1 }, /* D: row -> -Z */
    {  0, -1,  0 }, /* L: row -> -Y */
    {  0, -1,  0 }, /* R: row -> -Y */
    {  0, -1,  0 }, /* F: row -> -Y */
    {  0, -1,  0 }  /* B: row -> -Y */
};

/* =========================================================================
 * STRING, TIME & PRNG HELPERS (ZERO LIBC)
 * ========================================================================= */

static void str_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char buf[24];
    ag_int_str(buf, v);
    str_cat(dst, cap, buf);
}

static void fmt_time_ms(char *out, int cap, unsigned long ms) {
    if (cap < 8) {
        if (cap > 0) out[0] = 0;
        return;
    }
    unsigned long tenths = (ms / 100ul) % 10ul;
    unsigned long total_s = ms / 1000ul;
    unsigned long secs = total_s % 60ul;
    unsigned long mins = (total_s / 60ul) % 100ul;
    out[0] = (char)('0' + (mins / 10ul));
    out[1] = (char)('0' + (mins % 10ul));
    out[2] = ':';
    out[3] = (char)('0' + (secs / 10ul));
    out[4] = (char)('0' + (secs % 10ul));
    out[5] = '.';
    out[6] = (char)('0' + tenths);
    out[7] = 0;
}

static unsigned prng_state = 0x56435542u;

static unsigned prng_next(void) {
    unsigned x = prng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    prng_state = x ? x : 0x9e3779b9u;
    return prng_state;
}

/* =========================================================================
 * TRUE 54-STICKER 3x3x3 RUBIK'S CUBE PERMUTATION MODEL
 * ========================================================================= */

#define SI(f, i) ((f) * 9 + (i))

typedef struct {
    unsigned char s[54];
} CubeState;

static void cube_reset(CubeState *c) {
    for (int f = 0; f < 6; ++f) {
        for (int i = 0; i < 9; ++i) {
            c->s[SI(f, i)] = (unsigned char)f;
        }
    }
}

static int cube_is_solved(const CubeState *c) {
    for (int f = 0; f < 6; ++f) {
        unsigned char center = c->s[SI(f, 4)];
        for (int i = 0; i < 9; ++i) {
            if (c->s[SI(f, i)] != center) return 0;
        }
    }
    return 1;
}

static int cube_equal(const CubeState *a, const CubeState *b) {
    return vu_memcmp(a->s, b->s, 54u) == 0;
}

static int cube_count_aligned(const CubeState *c) {
    int n = 0;
    for (int f = 0; f < 6; ++f) {
        unsigned char center = c->s[SI(f, 4)];
        for (int i = 0; i < 9; ++i) {
            if (c->s[SI(f, i)] == center) ++n;
        }
    }
    return n;
}

static int cube_verify_counts(const CubeState *c) {
    int cnt[6] = { 0, 0, 0, 0, 0, 0 };
    for (int i = 0; i < 54; ++i) {
        if (c->s[i] >= 6) return 0;
        cnt[c->s[i]]++;
    }
    for (int f = 0; f < 6; ++f) {
        if (cnt[f] != 9) return 0;
    }
    return 1;
}

/* 4-cycle: a -> b -> c -> d -> a */
static void cycle4(unsigned char *s, int a, int b, int c, int d) {
    unsigned char tmp = s[d];
    s[d] = s[c];
    s[c] = s[b];
    s[b] = s[a];
    s[a] = tmp;
}

static void rot_face_cw(unsigned char *s, int f) {
    cycle4(s, SI(f, 0), SI(f, 2), SI(f, 8), SI(f, 6));
    cycle4(s, SI(f, 1), SI(f, 5), SI(f, 7), SI(f, 3));
}

static void cube_apply_face_cw(CubeState *c, int face) {
    unsigned char *s = c->s;
    rot_face_cw(s, face);
    switch (face) {
    case FACE_U:
        /* F[0,1,2] -> L[0,1,2] -> B[0,1,2] -> R[0,1,2] -> F[0,1,2] */
        cycle4(s, SI(FACE_F, 0), SI(FACE_L, 0), SI(FACE_B, 0), SI(FACE_R, 0));
        cycle4(s, SI(FACE_F, 1), SI(FACE_L, 1), SI(FACE_B, 1), SI(FACE_R, 1));
        cycle4(s, SI(FACE_F, 2), SI(FACE_L, 2), SI(FACE_B, 2), SI(FACE_R, 2));
        break;
    case FACE_D:
        /* F[6,7,8] -> R[6,7,8] -> B[6,7,8] -> L[6,7,8] -> F[6,7,8] */
        cycle4(s, SI(FACE_F, 6), SI(FACE_R, 6), SI(FACE_B, 6), SI(FACE_L, 6));
        cycle4(s, SI(FACE_F, 7), SI(FACE_R, 7), SI(FACE_B, 7), SI(FACE_L, 7));
        cycle4(s, SI(FACE_F, 8), SI(FACE_R, 8), SI(FACE_B, 8), SI(FACE_L, 8));
        break;
    case FACE_L:
        /* U[0,3,6] -> F[0,3,6] -> D[0,3,6] -> B[8,5,2] -> U[0,3,6] */
        cycle4(s, SI(FACE_U, 0), SI(FACE_F, 0), SI(FACE_D, 0), SI(FACE_B, 8));
        cycle4(s, SI(FACE_U, 3), SI(FACE_F, 3), SI(FACE_D, 3), SI(FACE_B, 5));
        cycle4(s, SI(FACE_U, 6), SI(FACE_F, 6), SI(FACE_D, 6), SI(FACE_B, 2));
        break;
    case FACE_R:
        /* F[2,5,8] -> U[2,5,8] -> B[6,3,0] -> D[2,5,8] -> F[2,5,8] */
        cycle4(s, SI(FACE_F, 2), SI(FACE_U, 2), SI(FACE_B, 6), SI(FACE_D, 2));
        cycle4(s, SI(FACE_F, 5), SI(FACE_U, 5), SI(FACE_B, 3), SI(FACE_D, 5));
        cycle4(s, SI(FACE_F, 8), SI(FACE_U, 8), SI(FACE_B, 0), SI(FACE_D, 8));
        break;
    case FACE_F:
        /* U[6,7,8] -> R[0,3,6] -> D[2,1,0] -> L[8,5,2] -> U[6,7,8] */
        cycle4(s, SI(FACE_U, 6), SI(FACE_R, 0), SI(FACE_D, 2), SI(FACE_L, 8));
        cycle4(s, SI(FACE_U, 7), SI(FACE_R, 3), SI(FACE_D, 1), SI(FACE_L, 5));
        cycle4(s, SI(FACE_U, 8), SI(FACE_R, 6), SI(FACE_D, 0), SI(FACE_L, 2));
        break;
    case FACE_B:
        /* U[0,1,2] -> L[6,3,0] -> D[8,7,6] -> R[2,5,8] -> U[0,1,2] */
        cycle4(s, SI(FACE_U, 0), SI(FACE_L, 6), SI(FACE_D, 8), SI(FACE_R, 2));
        cycle4(s, SI(FACE_U, 1), SI(FACE_L, 3), SI(FACE_D, 7), SI(FACE_R, 5));
        cycle4(s, SI(FACE_U, 2), SI(FACE_L, 0), SI(FACE_D, 6), SI(FACE_R, 8));
        break;
    default:
        break;
    }
}

static void cube_apply_move(CubeState *c, int mv) {
    if (mv < 0 || mv >= MV_COUNT) return;
    int face = mv >> 1;
    if (mv & 1) {
        /* Prime (CCW) == 3x CW */
        cube_apply_face_cw(c, face);
        cube_apply_face_cw(c, face);
        cube_apply_face_cw(c, face);
    } else {
        cube_apply_face_cw(c, face);
    }
}

static inline int move_inv(int mv) {
    return mv ^ 1;
}

/* =========================================================================
 * STUDIO STATE, HISTORY LOG, SCRAMBLER, TIMER & AUTO-SOLVER
 * ========================================================================= */

static CubeState cube;

/* Exact verbatim move history from last solved state */
static unsigned char hist_moves[HIST_MAX];
static int hist_len = 0;

/* Auto-solve inverse solution sequence */
static unsigned char solve_plan[PLAN_MAX];
static int solve_plan_len = 0;
static int solve_plan_idx = 0;
static int auto_solving = 0;

/* 3D Layer Turn Animation */
static int anim_active = 0;
static int anim_move = 0;
static int anim_mode = 0; /* 0 = manual push, 1 = undo pop, 2 = auto-solve */
static int anim_elapsed_ms = 0;
static int anim_duration_ms = 160;

/* Speedcube Timer & Stats */
static int timer_state = TIMER_IDLE;
static unsigned long timer_start_ms = 0;
static unsigned long timer_elapsed_ms = 0;
static unsigned long best_time_ms = 0;
static int user_moves = 0;
static int solved_celebrate = 0;
static int solved_was_auto = 0;
static int celebrate_ticks = 0;

/* Camera & UI Controls */
static int cam_yaw16   = 35 * 16;  /* degrees * 16 (default classic hero view: U/F/R) */
static int cam_pitch16 = 25 * 16;  /* degrees * 16 (+25 looks down at White U) */
static int auto_spin   = 0;
static int prime_mode  = 0;        /* Prime toggle for 2D net clicks & 1-6 keys */
static int last_exec_move = -1;

/* Status Toast */
static char toast_msg[72];
static unsigned long toast_until_ms = 0;
static unsigned long cur_clock_ms = 0;

static void set_toast(const char *msg, unsigned long dur_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    toast_until_ms = cur_clock_ms + dur_ms;
}

static void hist_push(int mv) {
    if (hist_len < HIST_MAX) {
        hist_moves[hist_len++] = (unsigned char)mv;
    } else {
        /* Keep stack bounded while preserving exact group state by simplifying */
        int tmp_len = 0;
        for (int i = 0; i < hist_len; ++i) {
            int m = (int)hist_moves[i];
            if (tmp_len > 0 && (int)hist_moves[tmp_len - 1] == move_inv(m)) {
                --tmp_len;
            } else {
                hist_moves[tmp_len++] = (unsigned char)m;
            }
        }
        hist_len = tmp_len;
        if (hist_len < HIST_MAX) {
            hist_moves[hist_len++] = (unsigned char)mv;
        }
    }
}

/* Build simplified inverse solution sequence from hist_moves[0..hist_len-1].
 * Cancels opposite pairs (X X' -> empty) and collapses 3 identical turns (X X X -> X'). */
static int build_inverse_plan(const unsigned char *h, int hlen, unsigned char *out, int cap) {
    int n = 0;
    for (int i = hlen - 1; i >= 0; --i) {
        int m = move_inv((int)h[i]);
        /* Append m and reduce runs on the same face */
        if (n > 0 && (out[n - 1] >> 1) == (m >> 1)) {
            /* Compute net quarter turns mod 4 on this face */
            int face = m >> 1;
            int q = (m & 1) ? 3 : 1;
            while (n > 0 && (out[n - 1] >> 1) == face) {
                q = (q + ((out[n - 1] & 1) ? 3 : 1)) & 3;
                --n;
            }
            if (q == 1 && n < cap) {
                out[n++] = (unsigned char)(face << 1);
            } else if (q == 2 && n + 1 < cap) {
                out[n++] = (unsigned char)(face << 1);
                out[n++] = (unsigned char)(face << 1);
            } else if (q == 3 && n < cap) {
                out[n++] = (unsigned char)((face << 1) | 1);
            }
        } else if (n < cap) {
            out[n++] = (unsigned char)m;
        }
    }
    return n;
}

static void finish_active_animation(void) {
    if (!anim_active) return;

    cube_apply_move(&cube, anim_move);
    last_exec_move = anim_move;

    if (anim_mode == 0) {
        /* Manual move */
        hist_push(anim_move);
        ++user_moves;
    } else if (anim_mode == 1) {
        /* Undo move (hist_moves already popped when undo was triggered) */
        if (user_moves > 0) --user_moves;
    } else if (anim_mode == 2) {
        /* Auto-solve step: pop if exact inverse of history top, else record */
        if (hist_len > 0 && anim_move == move_inv((int)hist_moves[hist_len - 1])) {
            --hist_len;
        } else {
            hist_push(anim_move);
        }
    }

    anim_active = 0;
    anim_elapsed_ms = 0;

    if (cube_is_solved(&cube)) {
        hist_len = 0;
        if (anim_mode == 2) {
            auto_solving = 0;
            solve_plan_len = 0;
            solve_plan_idx = 0;
            timer_state = TIMER_IDLE;
            solved_celebrate = 1;
            solved_was_auto = 1;
            celebrate_ticks = 0;
            set_toast("AUTO-SOLVE COMPLETE!", 3200ul);
        } else if (timer_state == TIMER_RUNNING) {
            timer_elapsed_ms = cur_clock_ms - timer_start_ms;
            timer_state = TIMER_FINISHED;
            solved_celebrate = 1;
            solved_was_auto = 0;
            celebrate_ticks = 0;
            if (best_time_ms == 0 || timer_elapsed_ms < best_time_ms) {
                best_time_ms = timer_elapsed_ms;
                set_toast("NEW PERSONAL BEST! CUBE SOLVED!", 3600ul);
            } else {
                set_toast("CUBE SOLVED!", 3200ul);
            }
        } else {
            solved_celebrate = 1;
            solved_was_auto = 0;
            celebrate_ticks = 0;
        }
    }
}

static void trigger_manual_move(int mv) {
    if (mv < 0 || mv >= MV_COUNT) return;
    if (auto_solving) {
        auto_solving = 0;
        solve_plan_len = 0;
        solve_plan_idx = 0;
    }
    if (anim_active) finish_active_animation();

    /* Start speedcube timer automatically on first manual move after scramble/reset */
    if (timer_state == TIMER_ARMED || timer_state == TIMER_IDLE || timer_state == TIMER_FINISHED) {
        if (timer_state != TIMER_ARMED) {
            user_moves = 0;
        }
        timer_start_ms = cur_clock_ms;
        timer_elapsed_ms = 0;
        timer_state = TIMER_RUNNING;
    }
    solved_celebrate = 0;

    anim_active = 1;
    anim_move = mv;
    anim_mode = 0;
    anim_elapsed_ms = 0;
    anim_duration_ms = 145;
}

static void trigger_undo(void) {
    if (auto_solving) {
        auto_solving = 0;
        solve_plan_len = 0;
        solve_plan_idx = 0;
    }
    if (anim_active) finish_active_animation();
    if (hist_len <= 0) {
        set_toast("NOTHING TO UNDO", 1600ul);
        return;
    }
    int last_mv = (int)hist_moves[--hist_len];
    solved_celebrate = 0;

    anim_active = 1;
    anim_move = move_inv(last_mv);
    anim_mode = 1;
    anim_elapsed_ms = 0;
    anim_duration_ms = 135;
}

static void apply_scramble(int n_moves) {
    auto_solving = 0;
    solve_plan_len = 0;
    solve_plan_idx = 0;
    anim_active = 0;
    anim_elapsed_ms = 0;

    cube_reset(&cube);
    hist_len = 0;

    int prev_f = -1, prev2_f = -1;
    for (int i = 0; i < n_moves; ++i) {
        int f;
        for (;;) {
            f = (int)(prng_next() % 6u);
            if (f == prev_f) continue;
            /* Avoid commuting opposite-face redundancy (e.g. U D U') */
            if (prev_f >= 0 && prev_f == (f ^ 1) && f == prev2_f) continue;
            break;
        }
        int dir = (int)(prng_next() & 1u);
        int mv = (f << 1) | dir;
        cube_apply_move(&cube, mv);
        hist_push(mv);
        last_exec_move = mv;
        prev2_f = prev_f;
        prev_f = f;
    }

    user_moves = 0;
    timer_elapsed_ms = 0;
    timer_state = TIMER_ARMED;
    solved_celebrate = 0;
    solved_was_auto = 0;
    set_toast("SCRAMBLED (20 MOVES) - MAKE A TURN TO START TIMER", 2800ul);
}

static void trigger_reset(void) {
    auto_solving = 0;
    solve_plan_len = 0;
    solve_plan_idx = 0;
    anim_active = 0;
    anim_elapsed_ms = 0;

    cube_reset(&cube);
    hist_len = 0;
    user_moves = 0;
    last_exec_move = -1;
    timer_state = TIMER_IDLE;
    timer_elapsed_ms = 0;
    solved_celebrate = 0;
    solved_was_auto = 0;
    set_toast("CUBE RESET TO SOLVED STATE", 2000ul);
}

static void toggle_auto_solve(void) {
    if (auto_solving) {
        auto_solving = 0;
        set_toast("AUTO-SOLVE PAUSED", 1800ul);
        return;
    }
    if (anim_active) finish_active_animation();
    if (cube_is_solved(&cube) || hist_len <= 0) {
        solved_celebrate = 1;
        set_toast("CUBE IS ALREADY SOLVED!", 1800ul);
        return;
    }

    solve_plan_len = build_inverse_plan(hist_moves, hist_len, solve_plan, PLAN_MAX);
    solve_plan_idx = 0;
    if (solve_plan_len <= 0) {
        if (cube_is_solved(&cube)) {
            hist_len = 0;
            solved_celebrate = 1;
        }
        return;
    }

    auto_solving = 1;
    timer_state = TIMER_IDLE;
    solved_celebrate = 0;
    set_toast("ANIMATED AUTO-SOLVE ENGAGED", 2000ul);
}

static void step_animation(int dt_ms) {
    if (anim_active) {
        anim_elapsed_ms += dt_ms;
        if (anim_elapsed_ms >= anim_duration_ms) {
            finish_active_animation();
        }
    }

    if (auto_solving && !anim_active) {
        if (solve_plan_idx < solve_plan_len && !cube_is_solved(&cube)) {
            anim_active = 1;
            anim_move = (int)solve_plan[solve_plan_idx++];
            anim_mode = 2;
            anim_elapsed_ms = 0;
            anim_duration_ms = 140;
        } else {
            auto_solving = 0;
            if (cube_is_solved(&cube)) {
                hist_len = 0;
                solved_celebrate = 1;
                solved_was_auto = 1;
            }
        }
    }

    if (timer_state == TIMER_RUNNING) {
        timer_elapsed_ms = cur_clock_ms - timer_start_ms;
    }
    if (solved_celebrate) {
        celebrate_ticks += dt_ms;
        if (celebrate_ticks > 1000000) celebrate_ticks -= 1000000;
    }
}

/* =========================================================================
 * 3D INTEGER TRIG, VIEWPORT-CLIPPED RASTERIZER & SHADED CUBE RENDERER
 * ========================================================================= */

/* Smooth 1/16-degree sine & cosine in 1024 fixed-point via ag_sin256/ag_cos256 */
static int sin_fp(int deg16) {
    deg16 %= 5760;
    if (deg16 < 0) deg16 += 5760;
    int d = deg16 >> 4;
    int frac = deg16 & 15;
    int s0 = ag_sin256(d);
    int s1 = ag_sin256(d + 1);
    return (s0 * (16 - frac) + s1 * frac) >> 2;
}

static int cos_fp(int deg16) {
    deg16 %= 5760;
    if (deg16 < 0) deg16 += 5760;
    int d = deg16 >> 4;
    int frac = deg16 & 15;
    int c0 = ag_cos256(d);
    int c1 = ag_cos256(d + 1);
    return (c0 * (16 - frac) + c1 * frac) >> 2;
}

static inline void vp_px(int x, int y, unsigned rgb) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
    }
}

static inline void vp_px_a(int x, int y, unsigned rgb, int a) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void vp_line(int x0, int y0, int x1, int y1, unsigned rgb, int alpha) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (alpha >= 255) vp_px(x0, y0, rgb);
        else vp_px_a(x0, y0, rgb, alpha);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Scanline triangle strictly clipped to the 3D viewport rectangle */
static void vp_tri(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb, int alpha) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;

    int total_h = y2 - y0;
    int ymin = ag_max(y0, VP_Y);
    int ymax = ag_min(y2, VP_Y + VP_H - 1);
    int xmin_clip = VP_X;
    int xmax_clip = VP_X + VP_W - 1;
    rgb &= 0xffffffu;

    for (int y = ymin; y <= ymax; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, xmin_clip);
        int xb = ag_min(bx, xmax_clip);
        unsigned *row = ag_fb + y * AG_W;
        if (alpha >= 255) {
            for (int x = xa; x <= xb; ++x) row[x] = rgb;
        } else {
            for (int x = xa; x <= xb; ++x) row[x] = ag_blend(row[x], rgb, alpha);
        }
    }
}

static void vp_quad(const int sx[4], const int sy[4], unsigned rgb, int alpha) {
    vp_tri(sx[0], sy[0], sx[1], sy[1], sx[2], sy[2], rgb, alpha);
    vp_tri(sx[0], sy[0], sx[2], sy[2], sx[3], sy[3], rgb, alpha);
}

typedef struct {
    int bx[4], by[4]; /* Black beveled plastic frame corners */
    int sx[4], sy[4]; /* Colored inset sticker corners */
    int has_sticker;
    int sort_key;     /* BSP bucket + view-space depth (larger = farther) */
    unsigned frame_rgb;
    unsigned edge_rgb;
    unsigned sticker_rgb;
    unsigned hilite_rgb;
} RenderTile;

static RenderTile tile_list[MAX_TILES];

/* Rotate vector v around unit axis n by angle (cs, sn) in 1024 fixed-point:
 * v' = (n.v)*n + cs*(v - (n.v)*n) + sn*(v x n) */
static Vec3i rotate_around_axis(Vec3i v, Vec3i n, int cs, int sn) {
    int dot = v.x * n.x + v.y * n.y + v.z * n.z;
    int px = v.x - dot * n.x;
    int py = v.y - dot * n.y;
    int pz = v.z - dot * n.z;
    int cx = v.y * n.z - v.z * n.y;
    int cy = v.z * n.x - v.x * n.z;
    int cz = v.x * n.y - v.y * n.x;
    Vec3i out;
    out.x = dot * n.x + ((px * cs + cx * sn) >> FP_SHIFT);
    out.y = dot * n.y + ((py * cs + cy * sn) >> FP_SHIFT);
    out.z = dot * n.z + ((pz * cs + cz * sn) >> FP_SHIFT);
    return out;
}

typedef struct {
    int sy, cy;
    int sp, cp;
    Vec3i cam_w; /* Approximate camera world position for 1-plane BSP */
} CamXform;

static void build_cam_xform(CamXform *cam) {
    cam->sy = sin_fp(cam_yaw16);
    cam->cy = cos_fp(cam_yaw16);
    cam->sp = sin_fp(cam_pitch16);
    cam->cp = cos_fp(cam_pitch16);

    int wx = (cam->sy * cam->cp) >> FP_SHIFT;
    int wy = cam->sp;
    int wz = (cam->cy * cam->cp) >> FP_SHIFT;
    cam->cam_w.x = (wx * CAM_DIST) >> FP_SHIFT;
    cam->cam_w.y = (wy * CAM_DIST) >> FP_SHIFT;
    cam->cam_w.z = (wz * CAM_DIST) >> FP_SHIFT;
}

static inline Vec3i world_to_view(Vec3i w, const CamXform *cam) {
    int x1 = (w.x * cam->cy - w.z * cam->sy) >> FP_SHIFT;
    int z1 = (w.x * cam->sy + w.z * cam->cy) >> FP_SHIFT;
    int y1 = w.y;
    Vec3i v;
    v.x = x1;
    v.y = (y1 * cam->cp - z1 * cam->sp) >> FP_SHIFT;
    v.z = (y1 * cam->sp + z1 * cam->cp) >> FP_SHIFT;
    return v;
}

static int project_pt(Vec3i v, int *sx, int *sy, int *depth_out) {
    int depth = CAM_DIST - v.z;
    if (depth < 800) return 0;
    *sx = VP_CX + (v.x * FOCAL_PX) / depth;
    *sy = VP_CY - (v.y * FOCAL_PX) / depth;
    *depth_out = depth;
    return 1;
}

static void shade_tile(Vec3i vn, unsigned base_rgb, int has_sticker,
                       unsigned *frame_out, unsigned *edge_out,
                       unsigned *sticker_out, unsigned *hilite_out) {
    /* Studio key light (upper-left-front) + soft cool fill light (right-front) */
    const int lx = -430, ly = 640, lz = 670;
    const int fx =  620, fy = 260, fz = 740;
    /* Blinn-Phong halfway vector between L and camera (0, 0, 1024) */
    const int hx = -236, hy = 351, hz = 905;

    int ndotl = (vn.x * lx + vn.y * ly + vn.z * lz) >> FP_SHIFT;
    int diff = ndotl > 0 ? ndotl : 0;
    int ndotf = (vn.x * fx + vn.y * fy + vn.z * fz) >> FP_SHIFT;
    int fill = ndotf > 0 ? ndotf : 0;
    int amb = 520 + ((vn.y * 85) >> FP_SHIFT);
    int lit = amb + ((diff * 465) >> FP_SHIFT) + ((fill * 175) >> FP_SHIFT); /* ~450..1120 */

    int ndoth = (vn.x * hx + vn.y * hy + vn.z * hz) >> FP_SHIFT;
    int spec = 0;
    if (ndoth > 480) {
        int g = ag_min((ndoth - 480) >> 1, 256);
        int g2 = (g * g) >> 8;
        int g4 = (g2 * g2) >> 8;
        spec = (g4 * 82) >> 8;
    }

    /* Dark ABS plastic body frame */
    int fr = ((22 * lit) >> FP_SHIFT) + (spec >> 1);
    int fg = ((26 * lit) >> FP_SHIFT) + (spec >> 1);
    int fb = ((35 * lit) >> FP_SHIFT) + (spec >> 1);
    *frame_out = ag_rgb(fr, fg, fb);
    *edge_out  = ag_rgb(fr + 18, fg + 21, fb + 28);

    if (has_sticker) {
        int sr = (int)((base_rgb >> 16) & 255u);
        int sg = (int)((base_rgb >> 8) & 255u);
        int sb = (int)(base_rgb & 255u);
        int or_ = ((sr * lit) >> FP_SHIFT) + spec;
        int og_ = ((sg * lit) >> FP_SHIFT) + spec;
        int ob_ = ((sb * lit) >> FP_SHIFT) + spec;
        *sticker_out = ag_rgb(or_, og_, ob_);
        *hilite_out  = ag_rgb(or_ + 36, og_ + 36, ob_ + 36);
    } else {
        *sticker_out = *frame_out;
        *hilite_out  = *edge_out;
    }
}

static void draw_studio_backdrop(const CamXform *cam) {
    /* Horizon position responds gently to camera pitch */
    int horizon_y = VP_Y + 178 + (cam->sp * 38) / FP_ONE;
    horizon_y = ag_clamp(horizon_y, VP_Y + 90, VP_Y + VP_H - 42);

    /* Upper studio cyclorama gradient */
    int sky_h = horizon_y - VP_Y;
    ag_grad_v(VP_X, VP_Y, VP_W, sky_h, 0x0b101cu, 0x182338u);

    /* Glossy dark studio floor gradient */
    int flr_h = (VP_Y + VP_H) - horizon_y;
    ag_grad_v(VP_X, horizon_y, VP_W, flr_h, 0x131c2eu, 0x080c14u);
    ag_rect(VP_X, horizon_y, VP_W, 1, 0x263554u);

    /* Subtle 3D perspective studio grid on the reflective floor plane (y = FLOOR_Y) */
    for (int g = -4; g <= 4; ++g) {
        int coord = g * 1200;
        /* Lines parallel to Z */
        Vec3i a0 = { coord, FLOOR_Y, -4800 };
        Vec3i a1 = { coord, FLOOR_Y,  4800 };
        int x0, y0, d0, x1, y1, d1;
        if (project_pt(world_to_view(a0, cam), &x0, &y0, &d0) &&
            project_pt(world_to_view(a1, cam), &x1, &y1, &d1)) {
            vp_line(x0, y0, x1, y1, 0x22304cu, 72);
        }
        /* Lines parallel to X */
        Vec3i b0 = { -4800, FLOOR_Y, coord };
        Vec3i b1 = {  4800, FLOOR_Y, coord };
        if (project_pt(world_to_view(b0, cam), &x0, &y0, &d0) &&
            project_pt(world_to_view(b1, cam), &x1, &y1, &d1)) {
            vp_line(x0, y0, x1, y1, 0x22304cu, 72);
        }
    }
}

static void draw_floor_contact_shadow(const CamXform *cam) {
    /* Project origin onto floor plane y = FLOOR_Y */
    Vec3i flr_c = { 0, FLOOR_Y, 0 };
    int cx, cy, d;
    if (!project_pt(world_to_view(flr_c, cam), &cx, &cy, &d)) return;

    int rx = (1850 * FOCAL_PX) / d;
    int ry = ag_max((rx * ag_max(ag_abs(cam->sp), 220)) >> FP_SHIFT, 8);
    if (rx < 12) rx = 12;
    if (rx > 120) rx = 120;
    if (ry > 46) ry = 46;

    /* Soft concentric elliptical ambient occlusion shadow on the studio floor */
    for (int dy = -ry; dy <= ry; ++dy) {
        int py = cy + dy;
        if (py < VP_Y || py >= VP_Y + VP_H) continue;
        int ny2 = (dy * dy * 256) / (ry * ry + 1);
        if (ny2 >= 256) continue;
        int span = (rx * (int)ag_isqrt((unsigned)(256 - ny2))) >> 4;
        int x0 = ag_max(cx - span, VP_X);
        int x1 = ag_min(cx + span, VP_X + VP_W - 1);
        unsigned *row = ag_fb + py * AG_W;
        for (int px = x0; px <= x1; ++px) {
            int dx = px - cx;
            int r2 = ((dx * dx * 256) / (rx * rx + 1)) + ny2;
            if (r2 < 256) {
                int a = ((256 - r2) * 115) >> 8;
                row[px] = ag_blend(row[px], 0x04060bu, a);
            }
        }
    }
}

/* Emit one 3D tile (exterior cubie face or internal slice cap) into tile_list */
static void emit_tile(int *ntiles,
                      Vec3i center_w, Vec3i u_w, Vec3i v_w, Vec3i n_w,
                      int in_rot_slice, int rot_active, Vec3i rot_axis, int rcs, int rsn,
                      int has_sticker, unsigned base_rgb,
                      int is_refl, int bsp_rot_near, const CamXform *cam) {
    if (*ntiles >= MAX_TILES) return;

    const int frame_h = 512;   /* Full cubie face half-width (0.50 units) */
    const int stick_h = 408;   /* Colored sticker inset half-width (0.40 units) */
    const int stick_lift = 14; /* Tiny outward offset to accentuate bevel */

    Vec3i p_frame[4];
    Vec3i p_stick[4];
    static const int du[4] = { -1,  1,  1, -1 };
    static const int dv[4] = { -1, -1,  1,  1 };

    for (int k = 0; k < 4; ++k) {
        p_frame[k].x = center_w.x + du[k] * frame_h * u_w.x + dv[k] * frame_h * v_w.x;
        p_frame[k].y = center_w.y + du[k] * frame_h * u_w.y + dv[k] * frame_h * v_w.y;
        p_frame[k].z = center_w.z + du[k] * frame_h * u_w.z + dv[k] * frame_h * v_w.z;

        if (has_sticker) {
            p_stick[k].x = center_w.x + stick_lift * n_w.x + du[k] * stick_h * u_w.x + dv[k] * stick_h * v_w.x;
            p_stick[k].y = center_w.y + stick_lift * n_w.y + du[k] * stick_h * u_w.y + dv[k] * stick_h * v_w.y;
            p_stick[k].z = center_w.z + stick_lift * n_w.z + du[k] * stick_h * u_w.z + dv[k] * stick_h * v_w.z;
        }
    }

    Vec3i nw = { n_w.x * FP_ONE, n_w.y * FP_ONE, n_w.z * FP_ONE };
    if (rot_active && in_rot_slice) {
        for (int k = 0; k < 4; ++k) {
            p_frame[k] = rotate_around_axis(p_frame[k], rot_axis, rcs, rsn);
            if (has_sticker) {
                p_stick[k] = rotate_around_axis(p_stick[k], rot_axis, rcs, rsn);
            }
        }
        nw = rotate_around_axis(nw, rot_axis, rcs, rsn);
    }

    if (is_refl) {
        for (int k = 0; k < 4; ++k) {
            p_frame[k].y = 2 * FLOOR_Y - p_frame[k].y;
            if (has_sticker) p_stick[k].y = 2 * FLOOR_Y - p_stick[k].y;
        }
        nw.y = -nw.y;
    }

    RenderTile t;
    int depth_sum = 0;
    for (int k = 0; k < 4; ++k) {
        int d;
        if (!project_pt(world_to_view(p_frame[k], cam), &t.bx[k], &t.by[k], &d)) return;
        depth_sum += d;
        if (has_sticker) {
            int ds;
            if (!project_pt(world_to_view(p_stick[k], cam), &t.sx[k], &t.sy[k], &ds)) return;
        }
    }

    /* Exact perspective back-face culling via 2D signed screen area */
    int area2 = (t.bx[1] - t.bx[0]) * (t.by[2] - t.by[0]) -
                (t.by[1] - t.by[0]) * (t.bx[2] - t.bx[0]);
    if (is_refl) {
        if (area2 >= -1) return;
    } else {
        if (area2 <= 1) return;
    }

    Vec3i vn = world_to_view(nw, cam);
    shade_tile(vn, base_rgb, has_sticker,
               &t.frame_rgb, &t.edge_rgb, &t.sticker_rgb, &t.hilite_rgb);

    /* Exact 1-plane BSP bucket + painter's depth:
     * Larger sort_key is drawn FIRST (farther away). */
    int bucket = 0;
    if (rot_active) {
        int is_near_half = (in_rot_slice == bsp_rot_near);
        bucket = is_near_half ? 0 : 100000;
    }
    t.has_sticker = has_sticker;
    t.sort_key = bucket + (depth_sum >> 2);
    tile_list[(*ntiles)++] = t;
}

static void render_cube_pass(const CamXform *cam, int is_refl) {
    int rot_active = anim_active;
    int rot_face = anim_move >> 1;
    Vec3i rot_axis = face_n[rot_face];
    int rcs = FP_ONE, rsn = 0;

    if (rot_active) {
        int dur = anim_duration_ms > 0 ? anim_duration_ms : 1;
        int t = ag_clamp((anim_elapsed_ms * 256) / dur, 0, 256);
        /* Smooth ease-in-out cubic: 3t^2 - 2t^3 in 0..256 */
        int ease = (t * t * (768 - 2 * t)) >> 16;
        int ang16 = (ease * 90 * 16) >> 8;
        if (anim_move & 1) ang16 = -ang16; /* Prime rotates counter-clockwise */
        rcs = cos_fp(ang16);
        rsn = sin_fp(ang16);
    }

    /* Determine which side of the separating slice plane (dot(P, rot_axis) = 512)
     * the camera lies on for exact BSP ordering during turns. */
    Vec3i cw = cam->cam_w;
    if (is_refl) cw.y = 2 * FLOOR_Y - cw.y;
    int cam_dot = cw.x * rot_axis.x + cw.y * rot_axis.y + cw.z * rot_axis.z;
    int bsp_rot_near = (cam_dot > 512) ? 1 : 0;

    int ntiles = 0;

    /* 1. Emit all 54 exterior cubie faces + colored stickers */
    for (int f = 0; f < 6; ++f) {
        Vec3i fn = face_n[f];
        Vec3i fu = face_u[f];
        Vec3i fv = face_v[f];
        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                int cx = fn.x + (c - 1) * fu.x + (r - 1) * fv.x;
                int cy = fn.y + (c - 1) * fu.y + (r - 1) * fv.y;
                int cz = fn.z + (c - 1) * fu.z + (r - 1) * fv.z;

                int in_rot = rot_active &&
                    (cx * rot_axis.x + cy * rot_axis.y + cz * rot_axis.z == 1);

                /* Sticker surface lies at 1.5 cubies outward along fn */
                Vec3i cent;
                cent.x = cx * FP_ONE + fn.x * 512;
                cent.y = cy * FP_ONE + fn.y * 512;
                cent.z = cz * FP_ONE + fn.z * 512;

                unsigned col = face_rgb[cube.s[SI(f, r * 3 + c)] % 6u];
                emit_tile(&ntiles, cent, fu, fv, fn,
                          in_rot, rot_active, rot_axis, rcs, rsn,
                          1, col, is_refl, bsp_rot_near, cam);
            }
        }
    }

    /* 2. During active slice turn, emit 18 solid dark-plastic internal slice cap tiles
     *    so the rotating slice and stationary core are 100% solid with zero gaps. */
    if (rot_active) {
        Vec3i au = face_u[rot_face];
        Vec3i av = face_v[rot_face];
        Vec3i an_neg = { -rot_axis.x, -rot_axis.y, -rot_axis.z };
        Vec3i av_neg = { -av.x, -av.y, -av.z };

        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                Vec3i cent;
                cent.x = rot_axis.x * 512 + (c - 1) * FP_ONE * au.x + (r - 1) * FP_ONE * av.x;
                cent.y = rot_axis.y * 512 + (c - 1) * FP_ONE * au.y + (r - 1) * FP_ONE * av.y;
                cent.z = rot_axis.z * 512 + (c - 1) * FP_ONE * au.z + (r - 1) * FP_ONE * av.z;

                /* Stationary core exposed face (+rot_axis) */
                emit_tile(&ntiles, cent, au, av, rot_axis,
                          0, 1, rot_axis, rcs, rsn,
                          0, 0x161b24u, is_refl, bsp_rot_near, cam);

                /* Rotating layer underside (-rot_axis) */
                emit_tile(&ntiles, cent, au, av_neg, an_neg,
                          1, 1, rot_axis, rcs, rsn,
                          0, 0x161b24u, is_refl, bsp_rot_near, cam);
            }
        }
    }

    /* Insertion sort far-to-near by sort_key (descending) */
    for (int i = 1; i < ntiles; ++i) {
        RenderTile key = tile_list[i];
        int j = i - 1;
        while (j >= 0 && tile_list[j].sort_key < key.sort_key) {
            tile_list[j + 1] = tile_list[j];
            --j;
        }
        tile_list[j + 1] = key;
    }

    /* Rasterize sorted tiles */
    int alpha = is_refl ? 62 : 255;
    for (int i = 0; i < ntiles; ++i) {
        const RenderTile *t = &tile_list[i];
        vp_quad(t->bx, t->by, t->frame_rgb, alpha);
        if (!is_refl) {
            /* Subtle dark plastic chamfer border */
            for (int e = 0; e < 4; ++e) {
                int ne = (e + 1) & 3;
                vp_line(t->bx[e], t->by[e], t->bx[ne], t->by[ne], 0x090c12u, 255);
            }
        }
        if (t->has_sticker) {
            vp_quad(t->sx, t->sy, t->sticker_rgb, is_refl ? 72 : 255);
            if (!is_refl) {
                /* Crisp beveled sticker rim: glossy top-left edge + subtle shadow edge */
                vp_line(t->sx[0], t->sy[0], t->sx[1], t->sy[1], t->hilite_rgb, 180);
                vp_line(t->sx[0], t->sy[0], t->sx[3], t->sy[3], t->hilite_rgb, 150);
                vp_line(t->sx[1], t->sy[1], t->sx[2], t->sy[2], 0x0b0f17u, 110);
                vp_line(t->sx[2], t->sy[2], t->sx[3], t->sy[3], 0x0b0f17u, 130);
            }
        }
    }
}

static void render_3d_viewport(void) {
    CamXform cam;
    build_cam_xform(&cam);

    draw_studio_backdrop(&cam);

    /* Render subtle floor reflection only when camera is above the floor plane */
    if (cam.cam_w.y > FLOOR_Y + 350) {
        render_cube_pass(&cam, 1);

        /* Soft vertical glossy-floor reflection fade toward foreground */
        int fade_y0 = VP_Y + 216;
        int fade_y1 = VP_Y + VP_H;
        int fade_h = fade_y1 - fade_y0;
        if (fade_h > 1) {
            for (int y = fade_y0; y < fade_y1; ++y) {
                int a = ((y - fade_y0) * 215) / (fade_h - 1);
                unsigned floor_c = ag_blend(0x111828u, 0x080c14u, a);
                ag_rect_a(VP_X, y, VP_W, 1, floor_c, a);
            }
        }
    }

    draw_floor_contact_shadow(&cam);
    render_cube_pass(&cam, 0);

    /* Crisp viewport frame */
    ag_frame(VP_X, VP_Y, VP_W, VP_H, AG_BORDER2);
}

/* =========================================================================
 * VIEWPORT HUD OVERLAYS (SPEEDCUBE TIMER, SOLVED! BANNER, CAMERA PILLS)
 * ========================================================================= */

static void draw_viewport_overlays(int clicked, int mx, int my) {
    /* 1. Speedcube Timer & Move Counter HUD (top-left of viewport) */
    int hx = VP_X + 7;
    int hy = VP_Y + 7;
    unsigned t_accent = AG_ACCENT;
    const char *t_label = "SPEEDCUBE TIMER";
    if (timer_state == TIMER_ARMED) {
        t_accent = AG_WARN;
        t_label = "READY - TURN TO START";
    } else if (timer_state == TIMER_RUNNING) {
        t_accent = AG_OK;
        t_label = "TIMING LIVE";
    } else if (timer_state == TIMER_FINISHED) {
        t_accent = AG_OK;
        t_label = "SOLVE COMPLETE";
    } else if (auto_solving) {
        t_accent = AG_ACCENT2;
        t_label = "AUTO-SOLVING";
    }

    ag_rect_a(hx, hy, 146, 36, 0x090e18u, 205);
    ag_frame(hx, hy, 146, 36, t_accent);
    ag_rect(hx + 1, hy + 1, 3, 34, t_accent);

    ag_text_clip(hx + 8, hy + 4, 134, t_label, t_accent);

    char tstr[16];
    fmt_time_ms(tstr, (int)sizeof(tstr), timer_elapsed_ms);
    ag_text_s(hx + 8, hy + 16, tstr, AG_TEXT, 2);

    /* 2. Move Counter & Active Move Pill (top-right of viewport) */
    int mx_box = VP_X + VP_W - 114;
    ag_rect_a(mx_box, hy, 107, 36, 0x090e18u, 205);
    ag_frame(mx_box, hy, 107, 36, AG_BORDER2);

    char mv_line[24];
    mv_line[0] = 0;
    str_cat(mv_line, (int)sizeof(mv_line), "MOVES: ");
    str_cat_int(mv_line, (int)sizeof(mv_line), user_moves);
    ag_text_clip(mx_box + 7, hy + 5, 96, mv_line, AG_TEXT);

    char sub_line[24];
    sub_line[0] = 0;
    if (auto_solving) {
        str_cat(sub_line, (int)sizeof(sub_line), "STEP ");
        str_cat_int(sub_line, (int)sizeof(sub_line), solve_plan_idx);
        str_cat(sub_line, (int)sizeof(sub_line), "/");
        str_cat_int(sub_line, (int)sizeof(sub_line), solve_plan_len);
        ag_text_clip(mx_box + 7, hy + 19, 96, sub_line, AG_ACCENT2);
    } else if (anim_active) {
        str_cat(sub_line, (int)sizeof(sub_line), "TURN: ");
        str_cat(sub_line, (int)sizeof(sub_line), move_names[anim_move]);
        ag_text_clip(mx_box + 7, hy + 19, 96, sub_line, AG_ACCENT);
    } else if (last_exec_move >= 0) {
        str_cat(sub_line, (int)sizeof(sub_line), "LAST: ");
        str_cat(sub_line, (int)sizeof(sub_line), move_names[last_exec_move]);
        ag_text_clip(mx_box + 7, hy + 19, 96, sub_line, AG_MUTED);
    } else {
        ag_text_clip(mx_box + 7, hy + 19, 96, "54/54 READY", AG_OK);
    }

    /* 3. SOLVED! Celebration Banner */
    if (solved_celebrate && cube_is_solved(&cube) && !anim_active) {
        int bw = 228, bh = 36;
        int bx = VP_X + (VP_W - bw) / 2;
        int by = VP_Y + VP_H - 64;
        int pulse = (ag_sin256((celebrate_ticks >> 2) % 360) + 256) >> 3; /* 0..64 */
        unsigned glow_bg = ag_blend(0x0c2418u, AG_OK, 40 + pulse);
        unsigned glow_bd = ag_blend(AG_OK, 0xffffffu, pulse * 2);

        ag_rect_a(bx, by, bw, bh, glow_bg, 225);
        ag_frame(bx, by, bw, bh, glow_bd);
        ag_frame(bx + 1, by + 1, bw - 2, bh - 2, AG_OK);

        /* Animated sparkle stars on both sides of banner */
        int star_y = by + 14 + (ag_sin256((celebrate_ticks >> 1) % 360) >> 6);
        ag_fill_circle(bx + 14, star_y, 3, 0xfacc15u);
        ag_fill_circle(bx + bw - 15, star_y, 3, 0xfacc15u);

        ag_text_s(bx + 72, by + 5, "SOLVED!", 0xffffffu, 2);

        char det[48];
        det[0] = 0;
        if (solved_was_auto) {
            str_cat(det, (int)sizeof(det), "AUTO-SOLVER COMPLETE - PRESS X TO SCRAMBLE");
        } else if (timer_elapsed_ms > 0) {
            str_cat(det, (int)sizeof(det), "TIME ");
            str_cat(det, (int)sizeof(det), tstr);
            str_cat(det, (int)sizeof(det), "   MOVES: ");
            str_cat_int(det, (int)sizeof(det), user_moves);
        } else {
            str_cat(det, (int)sizeof(det), "ALL 6 FACES ALIGNED (54/54)");
        }
        int dw = ag_slen(det) * 6;
        ag_text_clip(bx + ag_max((bw - dw) / 2, 6), by + 23, bw - 12, det, 0xdcfce7u);
    }

    /* 4. Bottom Viewport Camera Quick Controls */
    int cy = VP_Y + VP_H - 22;
    int hit_cam_btn = 0;

    if (ag_button(VP_X + 7, cy, 42, 16, "ISO", 0, AG_ACCENT, clicked, mx, my)) {
        cam_yaw16 = 35 * 16;
        cam_pitch16 = 25 * 16;
        auto_spin = 0;
        hit_cam_btn = 1;
    }
    if (ag_button(VP_X + 52, cy, 44, 16, "FLIP", 0, AG_ACCENT, clicked, mx, my)) {
        cam_yaw16 = (cam_yaw16 + 180 * 16) % 5760;
        cam_pitch16 = -cam_pitch16;
        hit_cam_btn = 1;
    }
    if (ag_button(VP_X + 99, cy, 50, 16, auto_spin ? "SPIN*" : "SPIN",
                  auto_spin, AG_OK, clicked, mx, my)) {
        auto_spin = !auto_spin;
        hit_cam_btn = 1;
    }

    ag_text(VP_X + VP_W - 156, cy + 5, "CLICK VIEW / WASD ORBIT", AG_MUTED);

    /* Clicking anywhere else inside the 3D viewport orbits the camera smoothly */
    if (clicked && !hit_cam_btn && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
        int dx = mx - VP_CX;
        int dy = my - (VP_Y + VP_H / 2);
        auto_spin = 0;
        cam_yaw16 = (cam_yaw16 + (dx * 28 * 16) / (VP_W / 2)) % 5760;
        if (cam_yaw16 < 0) cam_yaw16 += 5760;
        cam_pitch16 = ag_clamp(cam_pitch16 - (dy * 22 * 16) / (VP_H / 2), -78 * 16, 78 * 16);
    }
}

/* =========================================================================
 * 2D UNFOLDED NET MINIMAP & RIGHT STUDIO CONTROL PANEL
 * ========================================================================= */

/* Draw a single 3x3 face in the 2D Net Minimap (returns 1 if clicked) */
static int draw_net_face(int x, int y, int f, int clicked, int mx, int my) {
    const int cell = 8;
    const int step = 9;
    const int fsz = step * 3 + 1; /* 28x28 */

    int is_anim_face = anim_active && ((anim_move >> 1) == f);
    ag_rect(x, y, fsz, fsz, 0x070a10u);
    ag_frame(x - 1, y - 1, fsz + 2, fsz + 2, is_anim_face ? AG_ACCENT : AG_BORDER);

    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            unsigned rgb = face_rgb[cube.s[SI(f, r * 3 + c)] % 6u];
            int px = x + 1 + c * step;
            int py = y + 1 + r * step;
            ag_rect(px, py, cell, cell, rgb);
            /* Tiny gloss accent in top-left pixel of each sticker */
            ag_px(px, py, ag_blend(rgb, 0xffffffu, 85));
        }
    }

    /* Crisp face letter embossed on the center sticker */
    unsigned center_rgb = face_rgb[cube.s[SI(f, 4)] % 6u];
    unsigned lbl_col = (center_rgb == face_rgb[FACE_U] || center_rgb == face_rgb[FACE_D])
                           ? 0x10141du
                           : 0xffffffu;
    ag_char(x + 1 + step + 2, y + 1 + step + 1, face_char_str[f][0], lbl_col, 1);

    return clicked && ag_hit(mx, my, x, y, fsz, fsz);
}

static int render_studio_ui(int clicked, int mx, int my, int draw_overlays) {
    int want_export = 0;

    ag_clear(AG_BG);

    /* Render 3D Perspective Cube Viewport */
    render_3d_viewport();
    if (draw_overlays) {
        draw_viewport_overlays(clicked, mx, my);
    }

    /* Right Control Studio Panel */
    ag_panel(RP_X, RP_Y, RP_W, RP_H, AG_PANEL, AG_BORDER);
    int px = RP_X + 7;
    int pw = RP_W - 14;

    /* ---- Section 1: Unfolded 2D Net Minimap + Live Telemetry ---- */
    ag_text(px, RP_Y + 5, "2D NET MINIMAP (CLICK FACE)", AG_MUTED);

    int net_x = px + 3;
    int net_y = RP_Y + 17;
    int face_stride = 30;
    /* Standard cross net:
     *       [U]
     * [L] [F] [R] [B]
     *       [D]         */
    int clicked_net_face = -1;
    if (draw_net_face(net_x + face_stride,     net_y,                   FACE_U, clicked, mx, my)) clicked_net_face = FACE_U;
    if (draw_net_face(net_x,                   net_y + face_stride,     FACE_L, clicked, mx, my)) clicked_net_face = FACE_L;
    if (draw_net_face(net_x + face_stride,     net_y + face_stride,     FACE_F, clicked, mx, my)) clicked_net_face = FACE_F;
    if (draw_net_face(net_x + face_stride * 2, net_y + face_stride,     FACE_R, clicked, mx, my)) clicked_net_face = FACE_R;
    if (draw_net_face(net_x + face_stride * 3, net_y + face_stride,     FACE_B, clicked, mx, my)) clicked_net_face = FACE_B;
    if (draw_net_face(net_x + face_stride,     net_y + face_stride * 2, FACE_D, clicked, mx, my)) clicked_net_face = FACE_D;

    if (clicked_net_face >= 0) {
        trigger_manual_move((clicked_net_face << 1) | (prime_mode ? 1 : 0));
    }

    /* Compact Telemetry Box beside the upper/lower wings of the 2D Net */
    int tx = net_x + face_stride * 2 + 6;
    int ty = net_y;
    ag_panel(tx, ty, 102, 27, AG_WELL, AG_BORDER);
    int aligned = cube_count_aligned(&cube);
    char align_buf[20];
    align_buf[0] = 0;
    str_cat_int(align_buf, (int)sizeof(align_buf), aligned);
    str_cat(align_buf, (int)sizeof(align_buf), "/54 MATCH");
    ag_text(tx + 5, ty + 4, cube_is_solved(&cube) ? "STATE: SOLVED" : "STATE: ACTIVE",
            cube_is_solved(&cube) ? AG_OK : AG_WARN);
    ag_text(tx + 5, ty + 15, align_buf, AG_ACCENT);

    int ty2 = net_y + face_stride * 2;
    ag_panel(tx, ty2, 102, 27, AG_WELL, AG_BORDER);
    ag_text(tx + 5, ty2 + 4, "BEST TIME", AG_MUTED);
    if (best_time_ms > 0) {
        char bstr[16];
        fmt_time_ms(bstr, (int)sizeof(bstr), best_time_ms);
        ag_text(tx + 5, ty2 + 15, bstr, AG_OK);
    } else {
        ag_text(tx + 5, ty2 + 15, "--:--.-", AG_TEXT);
    }

    ag_rect(px, RP_Y + 111, pw, 1, AG_BORDER);

    /* ---- Section 2: Clickable U/D/L/R/F/B + Prime (') Face Turns ---- */
    ag_text(px, RP_Y + 117, "FACE TURNS (1-6)", AG_MUTED);
    if (ag_button(RP_X + RP_W - 76, RP_Y + 114, 69, 14,
                  prime_mode ? "PRIME ' ON" : "PRIME '",
                  prime_mode, AG_WARN, clicked, mx, my)) {
        prime_mode = !prime_mode;
    }

    for (int f = 0; f < 6; ++f) {
        int bx = px + f * 39;
        int bw = 36;
        /* Row 1: Clockwise U D L R F B */
        int mv_cw = f << 1;
        int act_cw = anim_active && anim_move == mv_cw;
        if (ag_button(bx, RP_Y + 132, bw, 20, move_names[mv_cw],
                      act_cw, face_btn_accent[f], clicked, mx, my)) {
            trigger_manual_move(mv_cw);
        }
        /* Color pip on left edge of each button */
        ag_rect(bx + 2, RP_Y + 135, 3, 14, face_rgb[f]);

        /* Row 2: Counter-Clockwise U' D' L' R' F' B' */
        int mv_ccw = mv_cw | 1;
        int act_ccw = anim_active && anim_move == mv_ccw;
        if (ag_button(bx, RP_Y + 156, bw, 20, move_names[mv_ccw],
                      act_ccw, face_btn_accent[f], clicked, mx, my)) {
            trigger_manual_move(mv_ccw);
        }
        ag_rect(bx + 2, RP_Y + 159, 3, 14, face_rgb[f]);
    }

    ag_rect(px, RP_Y + 181, pw, 1, AG_BORDER);

    /* ---- Section 3: Studio Actions (Scramble, Auto-Solve, Undo, Reset, BMP) ---- */
    if (ag_button(px, RP_Y + 186, 113, 21, "SCRAMBLE (X)",
                  0, AG_WARN, clicked, mx, my)) {
        apply_scramble(20);
    }
    if (ag_button(px + 118, RP_Y + 186, 113, 21,
                  auto_solving ? "PAUSE (SPC)" : "SOLVE (SPC)",
                  auto_solving, auto_solving ? AG_ACCENT2 : AG_OK, clicked, mx, my)) {
        toggle_auto_solve();
    }

    if (ag_button(px, RP_Y + 211, 74, 21, "UNDO (Z)",
                  0, AG_ACCENT, clicked, mx, my)) {
        trigger_undo();
    }
    if (ag_button(px + 78, RP_Y + 211, 74, 21, "RESET (R)",
                  0, AG_DANGER, clicked, mx, my)) {
        trigger_reset();
    }
    if (ag_button(px + 156, RP_Y + 211, 75, 21, "BMP (S)",
                  0, AG_ACCENT2, clicked, mx, my)) {
        want_export = 1;
    }

    ag_rect(px, RP_Y + 237, pw, 1, AG_BORDER);

    /* ---- Section 4: Exact Move History Log ---- */
    char hhdr[36];
    hhdr[0] = 0;
    str_cat(hhdr, (int)sizeof(hhdr), "MOVE HISTORY (");
    str_cat_int(hhdr, (int)sizeof(hhdr), hist_len);
    str_cat(hhdr, (int)sizeof(hhdr), ")");
    ag_text(px, RP_Y + 242, hhdr, AG_MUTED);
    if (auto_solving) {
        ag_text(RP_X + RP_W - 60, RP_Y + 242, "INVERTING", AG_ACCENT2);
    }

    int hy = RP_Y + 253;
    int hh = 51;
    ag_panel(px, hy, pw, hh, AG_WELL, AG_BORDER);

    if (hist_len == 0) {
        ag_text(px + 6, hy + 8, "No moves yet.", AG_MUTED);
        ag_text(px + 6, hy + 20, "Click faces or press X to scramble.", AG_MUTED);
    } else {
        /* Render the last ~40 moves cleanly wrapped across 4 lines */
        int show_count = hist_len > 40 ? 40 : hist_len;
        int start_idx = hist_len - show_count;
        int cx = px + 6;
        int cy = hy + 6;
        int max_x = px + pw - 6;

        if (start_idx > 0) {
            ag_text(cx, cy, "..", AG_MUTED);
            cx += 16;
        }
        for (int i = start_idx; i < hist_len; ++i) {
            const char *tok = move_names[hist_moves[i]];
            int tw = ag_slen(tok) * 6 + 5;
            if (cx + tw > max_x) {
                cx = px + 6;
                cy += 11;
                if (cy + 8 > hy + hh) break;
            }
            unsigned col = (i == hist_len - 1) ? AG_ACCENT : AG_TEXT;
            ag_text(cx, cy, tok, col);
            cx += tw;
        }
    }

    /* Top Chrome Bar */
    const char *badge = "SOLVED";
    if (auto_solving) badge = "SOLVING";
    else if (timer_state == TIMER_RUNNING) badge = "TIMING";
    else if (!cube_is_solved(&cube)) badge = "SCRAMBLED";
    ag_topbar("VIBECUBE", "3D RUBIK'S CUBE & SOLVER STUDIO", badge);

    /* Bottom Status Bar */
    int show_toast = (toast_msg[0] != 0) && (cur_clock_ms < toast_until_ms);
    const char *lstat = show_toast
        ? toast_msg
        : "WASD/Click:Orbit  1-6/':Turns  X:Scramble  Z:Undo  Space:Solve  R:Reset  S:BMP  Q:Quit";

    char rstat[32];
    rstat[0] = 0;
    str_cat(rstat, (int)sizeof(rstat), "Y:");
    str_cat_int(rstat, (int)sizeof(rstat), (cam_yaw16 >> 4) % 360);
    str_cat(rstat, (int)sizeof(rstat), " P:");
    str_cat_int(rstat, (int)sizeof(rstat), cam_pitch16 / 16);
    ag_statusbar(lstat, rstat);

    return want_export;
}

/* =========================================================================
 * BMP EXPORT, OFFSCREEN ALLOCATION & CLI MODES (--help, --self-test)
 * ========================================================================= */

static void export_interactive_bmp(void) {
    render_studio_ui(0, 0, 0, 1);

    char path[64];
    ag_scpy(path, "/home/user/vibecube.bmp", (int)sizeof(path));
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            path[0] = 0;
            str_cat(path, (int)sizeof(path), "/home/user/vibecube-");
            str_cat_int(path, (int)sizeof(path), n);
            str_cat(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc != -VIBE_EEXIST) break;
        }
    }

    if (rc >= 54) {
        char msg[72];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "SAVED ");
        str_cat(msg, (int)sizeof(msg), path);
        set_toast(msg, 2800ul);
    } else {
        set_toast("BMP EXPORT FAILED", 2400ul);
    }
}

static int init_buffers(int open_canvas) {
    if (open_canvas) {
        return ag_init();
    }
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "VibeCube - 3D Rubik's Cube Simulator, Speedcube Timer & Solver Studio (640x360)\n"
        "Usage: vibecube [--help | --self-test]\n"
        "  --help       Print this usage guide\n"
        "  --self-test  Verify 54-sticker Rubik's group identities (R*4, U*4, (R U R' U')*6,\n"
        "               (R U)*105, 20-move Scramble + Solve), render 3D studio offscreen,\n"
        "               export /home/user/vibecube-test.bmp, and exit 0 on success\n"
        "\n"
        "Interactive Controls:\n"
        "  W / A / S(Shift) / D  Orbit 3D camera (also I/J/K/L or click 3D viewport)\n"
        "  Click U..B / U'..B'   Apply quarter-turn face rotations (or click 2D Net faces)\n"
        "  1-6 / '               Keyboard face turns (U D L R F B) & Prime (') toggle\n"
        "  x                     Scramble cube (20 non-redundant moves) & arm timer\n"
        "  z                     Undo last move\n"
        "  Space                 Start / Pause animated Auto-Solve\n"
        "  r                     Reset cube to solved state & clear timer\n"
        "  c / t                 Reset camera / Toggle smooth auto-spin\n"
        "  s                     Export 24-bit BMP snapshot (/home/user/vibecube.bmp)\n"
        "  q / Esc               Quit cleanly\n"
    );
}

static int run_self_test(void) {
    CubeState id, test;
    cube_reset(&id);

    /* 1. Verify R*4 == identity and U*4 == identity (and every single move M*4 & M*M') */
    for (int mv = 0; mv < MV_COUNT; ++mv) {
        cube_reset(&test);
        for (int k = 1; k <= 4; ++k) {
            cube_apply_move(&test, mv);
            if (!cube_verify_counts(&test)) {
                vibe_print("vibecube: FAIL sticker count invariant\n");
                return 1;
            }
            if (k < 4 && cube_equal(&test, &id)) {
                vibe_print("vibecube: FAIL premature identity on quarter turn\n");
                return 1;
            }
        }
        if (!cube_equal(&test, &id)) {
            vibe_print("vibecube: FAIL M*4 != identity\n");
            return 1;
        }
        /* Check M followed by M' == identity */
        cube_apply_move(&test, mv);
        cube_apply_move(&test, move_inv(mv));
        if (!cube_equal(&test, &id)) {
            vibe_print("vibecube: FAIL M*M' != identity\n");
            return 1;
        }
    }

    /* 2. Verify Sexy Move 6-cycle identity: (R U R' U') * 6 == identity */
    cube_reset(&test);
    for (int rep = 1; rep <= 6; ++rep) {
        cube_apply_move(&test, MV_R);
        cube_apply_move(&test, MV_U);
        cube_apply_move(&test, MV_RP);
        cube_apply_move(&test, MV_UP);
        if (rep < 6 && cube_equal(&test, &id)) {
            vibe_print("vibecube: FAIL sexy-move premature identity\n");
            return 1;
        }
    }
    if (!cube_equal(&test, &id)) {
        vibe_print("vibecube: FAIL (R U R' U')*6 != identity\n");
        return 1;
    }

    /* 3. Verify classic Rubik's Cube group order: (R U)^105 == identity */
    cube_reset(&test);
    for (int rep = 1; rep <= 105; ++rep) {
        cube_apply_move(&test, MV_R);
        cube_apply_move(&test, MV_U);
        if (rep < 105 && cube_equal(&test, &id)) {
            vibe_print("vibecube: FAIL (R U) order < 105\n");
            return 1;
        }
    }
    if (!cube_equal(&test, &id)) {
        vibe_print("vibecube: FAIL (R U)*105 != identity\n");
        return 1;
    }

    /* 4. Verify 20-move Scramble + Inverse Solver returns to 100% solved state */
    prng_state = 0x13572468u;
    apply_scramble(20);
    if (cube_is_solved(&cube) || !cube_verify_counts(&cube) || hist_len != 20) {
        vibe_print("vibecube: FAIL scramble\n");
        return 1;
    }

    /* Allocate offscreen framebuffer and render scrambled showcase for BMP export */
    if (init_buffers(0) < 0) {
        vibe_print("vibecube: FAIL alloc\n");
        return 1;
    }
    cam_yaw16 = 35 * 16;
    cam_pitch16 = 25 * 16;
    anim_active = 0;
    render_studio_ui(0, 0, 0, 1);

    /* Verify non-trivial colorful rendering inside 3D viewport */
    int colored_px = 0;
    for (int y = VP_Y + 40; y < VP_Y + VP_H - 40; y += 3) {
        for (int x = VP_X + 60; x < VP_X + VP_W - 60; x += 3) {
            unsigned c = ag_getpx(x, y);
            int r = (int)((c >> 16) & 255u);
            int g = (int)((c >> 8) & 255u);
            int b = (int)(c & 255u);
            if (r > 120 || g > 120 || b > 140) ++colored_px;
        }
    }
    if (colored_px < 200) {
        vibe_print("vibecube: FAIL 3D render check\n");
        return 1;
    }

    /* Save /home/user/vibecube-test.bmp */
    const char *out_path = "/home/user/vibecube-test.bmp";
    long rc = ag_save_bmp_region(out_path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibecube: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibecube: FAIL save bmp\n");
        return 1;
    }

    /* Step inverse solver all the way back to 100% solved state */
    unsigned char plan[PLAN_MAX];
    int plen = build_inverse_plan(hist_moves, hist_len, plan, PLAN_MAX);
    if (plen <= 0) {
        vibe_print("vibecube: FAIL solver plan empty\n");
        return 1;
    }
    for (int i = 0; i < plen; ++i) {
        cube_apply_move(&cube, (int)plan[i]);
    }
    if (!cube_is_solved(&cube) || !cube_equal(&cube, &id)) {
        vibe_print("vibecube: FAIL scramble + solve != solved\n");
        return 1;
    }

    /* Exercise mid-turn 3D animated slice render path offscreen as well */
    anim_active = 1;
    anim_move = MV_R;
    anim_elapsed_ms = 75;
    anim_duration_ms = 150;
    render_studio_ui(0, 0, 0, 1);
    anim_active = 0;

    vibe_print("vibecube: OK\n");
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
        vibe_print("vibecube: unknown option\n");
        print_usage();
        return 1;
    }

    if (init_buffers(1) < 0) {
        vibe_print("vibecube: unable to open 640x360 canvas\n");
        return 1;
    }

    long clk0 = vibe_clock_ms();
    if (clk0 < 0) clk0 = 0;
    cur_clock_ms = (unsigned long)clk0;
    prng_state ^= (unsigned)cur_clock_ms * 2654435761u + 0x9e3779b9u;

    cube_reset(&cube);
    set_toast("PRESS X TO SCRAMBLE OR CLICK ANY FACE TURN", 3200ul);

    int running = 1;
    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;
        int want_export_key = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k == 'w' || k == 'W' || k == 'i' || k == 'I') {
                auto_spin = 0;
                cam_pitch16 = ag_clamp(cam_pitch16 + 10 * 16, -78 * 16, 78 * 16);
            } else if (k == 'S' || k == 'k' || k == 'K') {
                auto_spin = 0;
                cam_pitch16 = ag_clamp(cam_pitch16 - 10 * 16, -78 * 16, 78 * 16);
            } else if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
                auto_spin = 0;
                cam_yaw16 = (cam_yaw16 - 12 * 16 + 5760) % 5760;
            } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                auto_spin = 0;
                cam_yaw16 = (cam_yaw16 + 12 * 16) % 5760;
            } else if (k == 'x' || k == 'X') {
                apply_scramble(20);
            } else if (k == 'z' || k == 'Z') {
                trigger_undo();
            } else if (k == ' ') {
                toggle_auto_solve();
            } else if (k == 'r' || k == 'R') {
                trigger_reset();
            } else if (k == 's') {
                want_export_key = 1;
            } else if (k == '\'') {
                prime_mode = !prime_mode;
            } else if (k == 'c' || k == 'C') {
                cam_yaw16 = 35 * 16;
                cam_pitch16 = 25 * 16;
                auto_spin = 0;
            } else if (k == 't' || k == 'T') {
                auto_spin = !auto_spin;
            } else if (k >= '1' && k <= '6') {
                int f = (int)(k - '1');
                trigger_manual_move((f << 1) | (prime_mode ? 1 : 0));
            } else if (k == 'u') {
                trigger_manual_move(MV_U);
            } else if (k == 'U') {
                trigger_manual_move(MV_UP);
            } else if (k == 'f') {
                trigger_manual_move(MV_F);
            } else if (k == 'F') {
                trigger_manual_move(MV_FP);
            } else if (k == 'b') {
                trigger_manual_move(MV_B);
            } else if (k == 'B') {
                trigger_manual_move(MV_BP);
            }
        }
        if (!running) break;

        /* Poll mouse click */
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            mx = (int)rx;
            my = (int)ry;
            clicked = 1;
        }

        /* Advance clock, turn animation, auto-solver & optional orbit */
        long now = vibe_clock_ms();
        unsigned long now_u = now >= 0 ? (unsigned long)now : (cur_clock_ms + 16ul);
        int dt = (int)(now_u - cur_clock_ms);
        cur_clock_ms = now_u;
        if (dt < 1 || dt > 120) dt = 16;

        if (auto_spin) {
            cam_yaw16 = (cam_yaw16 + (dt * 2) / 5) % 5760;
        }

        step_animation(dt);

        int want_export_btn = render_studio_ui(clicked, mx, my, 1);
        if (want_export_key || want_export_btn) {
            export_interactive_bmp();
            render_studio_ui(0, 0, 0, 1);
        }

        if (ag_present() < 0) break;
        vibe_sleep(16u);
    }

    return 0;
}
