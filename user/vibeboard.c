/* VibeBoard — Native x86-64 3-in-1 Classic Strategy Board Game Studio
 * for VibeOS (640x360 framebuffer via art_gfx.h & vibe_util.h).
 *
 * Games:
 *   1. Othello / Reversi (8x8)  — 4-ply Mobility + Corner-Weighted Alpha-Beta AI
 *   2. Connect Four      (7x6)  — 5-ply Alpha-Beta AI w/ Win/Block & Center Bias
 *   3. Checkers/Draughts (8x8)  — 5-ply Alpha-Beta AI w/ Forced-Capture & Chains
 *
 * Freestanding C99/C11, zero host libc, pure integer arithmetic. */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 *  Studio Layout Geometry & Color Palette (640 x 360)
 * ========================================================================= */

#define FRAME_X   14
#define FRAME_Y   30
#define FRAME_W   324
#define FRAME_H   306

#define BOARD8_SQ 34
#define BOARD8_PX (BOARD8_SQ * 8) /* 272 x 272 */
#define BOARD8_X  40
#define BOARD8_Y  47

#define C4_COLS   7
#define C4_ROWS   6
#define C4_PITCH  40
#define C4_RX     36
#define C4_RY     82
#define C4_RW     (C4_COLS * C4_PITCH) /* 280 */
#define C4_RH     (C4_ROWS * C4_PITCH) /* 240 */

#define SIDE_X    346
#define SIDE_Y    28
#define SIDE_W    286
#define SIDE_H    310

/* Studio Accent Palette */
#define C_BG_TOP        0x111724u
#define C_BG_BOT        0x1a243au
#define C_GOLD          0xf59e0bu
#define C_GOLD_HI       0xfef08au
#define C_GOLD_DK       0x92400eu
#define C_EMERALD       0x10b981u
#define C_EMERALD_SQ1   0x12704au
#define C_EMERALD_SQ2   0x0e5e3du
#define C_EMERALD_LINE  0x083b26u
#define C_WALNUT_HI     0x6e4328u
#define C_WALNUT_MID    0x4e2d1au
#define C_WALNUT_DK     0x2d180du
#define C_COBALT_HI     0x3b82f6u
#define C_COBALT_MID    0x1d4ed8u
#define C_COBALT_DK     0x172554u
#define C_MAPLE_SQ      0xe4c598u
#define C_MAPLE_GRAIN   0xd8b686u
#define C_WOOD_SQ       0x7c492cu
#define C_WOOD_GRAIN    0x6e3e23u
#define C_CRIMSON       0xdc2626u
#define C_CRIMSON_HI    0xfca5a5u
#define C_CRIMSON_DK    0x7f1d1du
#define C_CK_RED        0xc81e3au
#define C_CK_RED_DK     0x7f1125u
#define C_CK_RED_HI     0xfda4afu
#define C_IVORY         0xf4eddcu
#define C_IVORY_DK      0xa89b84u
#define C_IVORY_RING    0xd8ccb5u

enum {
    GAME_OTHELLO  = 0,
    GAME_CONNECT4 = 1,
    GAME_CHECKERS = 2
};

enum {
    MODE_VS_AI = 0,
    MODE_2P    = 1
};

enum {
    DIFF_EASY   = 0,
    DIFF_NORMAL = 1,
    DIFF_HARD   = 2
};

enum {
    RES_PLAYING = 0,
    RES_P1_WIN  = 1,
    RES_P2_WIN  = 2,
    RES_DRAW    = 3
};

#define INF_SCORE 1000000

/* =========================================================================
 *  Common String, PRNG, Audio, Stats & BMP Utilities
 * ========================================================================= */

static vu_u64 g_rng = 0x9e3779b97f4a7c15ull;
static int g_sound_on = 1;
static int g_headless = 0;

static vu_u32 rng_next(void) {
    vu_u64 x = g_rng;
    if (x == 0) x = 0x2545f4914f6cdd1dull;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    g_rng = x;
    return (vu_u32)((x * 0x2545f4914f6cdd1dull) >> 32);
}

static void str_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 1) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len + i < cap - 1) {
        dst[len + i] = src[i];
        ++i;
    }
    dst[len + i] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_cat(dst, cap, num);
}

static void str_cat_ch(char *dst, int cap, char ch) {
    int len = ag_slen(dst);
    if (len < cap - 1) {
        dst[len] = ch;
        dst[len + 1] = 0;
    }
}

static void sfx_tone(unsigned freq, unsigned vol, unsigned ms) {
    if (!g_sound_on || g_headless) return;
    (void)vibe_audio_synth(0u, 0u, 1u, freq, vol, ms);
}

static void sfx_move(void)    { sfx_tone(520u, 28u, 32u); }
static void sfx_capture(void) { sfx_tone(720u, 34u, 52u); }
static void sfx_drop(void)    { sfx_tone(260u, 32u, 42u); }
static void sfx_win(void)     { sfx_tone(880u, 42u, 110u); }
static void sfx_err(void)     { sfx_tone(180u, 25u, 40u); }

/* ---- Persistent Win/Loss Stats (/home/user/vibeboard.stats) ---- */

typedef struct {
    int oth_w, oth_l, oth_d, oth_2p;
    int c4_w,  c4_l,  c4_d,  c4_2p;
    int ck_w,  ck_l,  ck_d,  ck_2p;
} BoardStats;

static BoardStats g_stats;
static int g_stats_dirty = 0;

static void stats_reset(BoardStats *st) {
    vu_memset(st, 0, sizeof(*st));
}

static int stats_serialize(const BoardStats *st, char *buf, int cap) {
    if (cap < 64) return 0;
    buf[0] = 0;
    str_cat(buf, cap, "VIBEBOARD 1\n");
    str_cat(buf, cap, "oth_w=");  str_cat_int(buf, cap, st->oth_w);  str_cat(buf, cap, "\n");
    str_cat(buf, cap, "oth_l=");  str_cat_int(buf, cap, st->oth_l);  str_cat(buf, cap, "\n");
    str_cat(buf, cap, "oth_d=");  str_cat_int(buf, cap, st->oth_d);  str_cat(buf, cap, "\n");
    str_cat(buf, cap, "oth_2p="); str_cat_int(buf, cap, st->oth_2p); str_cat(buf, cap, "\n");
    str_cat(buf, cap, "c4_w=");   str_cat_int(buf, cap, st->c4_w);   str_cat(buf, cap, "\n");
    str_cat(buf, cap, "c4_l=");   str_cat_int(buf, cap, st->c4_l);   str_cat(buf, cap, "\n");
    str_cat(buf, cap, "c4_d=");   str_cat_int(buf, cap, st->c4_d);   str_cat(buf, cap, "\n");
    str_cat(buf, cap, "c4_2p=");  str_cat_int(buf, cap, st->c4_2p);  str_cat(buf, cap, "\n");
    str_cat(buf, cap, "ck_w=");   str_cat_int(buf, cap, st->ck_w);   str_cat(buf, cap, "\n");
    str_cat(buf, cap, "ck_l=");   str_cat_int(buf, cap, st->ck_l);   str_cat(buf, cap, "\n");
    str_cat(buf, cap, "ck_d=");   str_cat_int(buf, cap, st->ck_d);   str_cat(buf, cap, "\n");
    str_cat(buf, cap, "ck_2p=");  str_cat_int(buf, cap, st->ck_2p);  str_cat(buf, cap, "\n");
    return ag_slen(buf);
}

static int stats_parse(const char *txt, int len, BoardStats *out) {
    BoardStats tmp;
    stats_reset(&tmp);
    int pos = 0;
    int got_hdr = 0;
    while (pos < len) {
        char line[64];
        int n = 0;
        while (pos < len && txt[pos] != '\n' && txt[pos] != '\r') {
            if (n < (int)sizeof(line) - 1) line[n++] = txt[pos];
            ++pos;
        }
        line[n] = 0;
        while (pos < len && (txt[pos] == '\n' || txt[pos] == '\r')) ++pos;
        if (n == 0) continue;
        if (!got_hdr) {
            if (vu_strncmp(line, "VIBEBOARD ", 10) != 0) return 0;
            got_hdr = 1;
            continue;
        }
        int eq = -1;
        for (int i = 0; i < n; ++i) {
            if (line[i] == '=') { eq = i; break; }
        }
        if (eq <= 0) continue;
        line[eq] = 0;
        vu_i64 v = 0;
        if (!vu_parse_i64(line + eq + 1, &v)) continue;
        int iv = ag_clamp((int)v, 0, 1000000);
        if (ag_streq(line, "oth_w"))       tmp.oth_w = iv;
        else if (ag_streq(line, "oth_l"))  tmp.oth_l = iv;
        else if (ag_streq(line, "oth_d"))  tmp.oth_d = iv;
        else if (ag_streq(line, "oth_2p")) tmp.oth_2p = iv;
        else if (ag_streq(line, "c4_w"))   tmp.c4_w = iv;
        else if (ag_streq(line, "c4_l"))   tmp.c4_l = iv;
        else if (ag_streq(line, "c4_d"))   tmp.c4_d = iv;
        else if (ag_streq(line, "c4_2p"))  tmp.c4_2p = iv;
        else if (ag_streq(line, "ck_w"))   tmp.ck_w = iv;
        else if (ag_streq(line, "ck_l"))   tmp.ck_l = iv;
        else if (ag_streq(line, "ck_d"))   tmp.ck_d = iv;
        else if (ag_streq(line, "ck_2p"))  tmp.ck_2p = iv;
    }
    if (!got_hdr) return 0;
    vu_memcpy(out, &tmp, sizeof(tmp));
    return 1;
}

static void build_numbered_path(char *out, int cap, const char *base,
                                const char *ext, int idx) {
    out[0] = 0;
    str_cat(out, cap, base);
    if (idx > 1) {
        str_cat(out, cap, "-");
        str_cat_int(out, cap, idx);
    }
    str_cat(out, cap, ext);
}

static void stats_load_disk(void) {
    stats_reset(&g_stats);
    char buf[512];
    for (int idx = 1; idx <= 32; ++idx) {
        char path[64];
        build_numbered_path(path, (int)sizeof(path), "/home/user/vibeboard", ".stats", idx);
        long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1));
        if (n <= 0) {
            if (idx == 1) continue;
            break;
        }
        buf[n] = 0;
        stats_parse(buf, (int)n, &g_stats);
    }
}

static int stats_save_disk(char *out_path, int out_cap) {
    char buf[512];
    int len = stats_serialize(&g_stats, buf, (int)sizeof(buf));
    if (len <= 0) return -VIBE_EINVAL;
    for (int idx = 1; idx <= 32; ++idx) {
        char path[64];
        build_numbered_path(path, (int)sizeof(path), "/home/user/vibeboard", ".stats", idx);
        long rc = vibe_save_file(path, buf, (unsigned)len);
        if (rc >= 0) {
            g_stats_dirty = 0;
            if (out_path) ag_scpy(out_path, path, out_cap);
            return 0;
        }
        if (rc != -VIBE_EEXIST) return (int)rc;
    }
    return -VIBE_EEXIST;
}

static void stats_record_result(int game, int mode, int res) {
    if (res == RES_PLAYING) return;
    if (mode == MODE_2P) {
        if (game == GAME_OTHELLO) ++g_stats.oth_2p;
        else if (game == GAME_CONNECT4) ++g_stats.c4_2p;
        else ++g_stats.ck_2p;
    } else {
        int *pw = (game == GAME_OTHELLO) ? &g_stats.oth_w
                : ((game == GAME_CONNECT4) ? &g_stats.c4_w : &g_stats.ck_w);
        int *pl = (game == GAME_OTHELLO) ? &g_stats.oth_l
                : ((game == GAME_CONNECT4) ? &g_stats.c4_l : &g_stats.ck_l);
        int *pd = (game == GAME_OTHELLO) ? &g_stats.oth_d
                : ((game == GAME_CONNECT4) ? &g_stats.c4_d : &g_stats.ck_d);
        if (res == RES_P1_WIN) ++(*pw);
        else if (res == RES_P2_WIN) ++(*pl);
        else if (res == RES_DRAW) ++(*pd);
    }
    g_stats_dirty = 1;
}

static long export_studio_bmp(char *out_path, int out_cap) {
    for (int idx = 1; idx <= 32; ++idx) {
        char path[64];
        build_numbered_path(path, (int)sizeof(path), "/home/user/vibeboard", ".bmp", idx);
        long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            if (out_path) ag_scpy(out_path, path, out_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* ---- Toast & App-Wide State ---- */

static int g_active_game = GAME_OTHELLO;
static int g_mode = MODE_VS_AI;
static int g_diff = DIFF_NORMAL;
static int g_want_quit = 0;
static int g_want_bmp = 0;
static int g_anim_tick = 0;
static char g_toast[96];
static int g_toast_timer = 0;

static void set_toast(const char *msg, int frames) {
    ag_scpy(g_toast, msg ? msg : "", (int)sizeof(g_toast));
    g_toast_timer = frames;
}

/* =========================================================================
 *  Graphics Primitives for Glossy Board Discs, Shadows & Crowns
 * ========================================================================= */

static void draw_filled_ellipse_x(int cx, int cy, int rx, int ry, unsigned rgb) {
    if (ry <= 0) return;
    if (rx <= 0) {
        ag_rect(cx, cy - ry, 1, ry * 2 + 1, rgb);
        return;
    }
    int ry2 = ry * ry;
    for (int dy = -ry; dy <= ry; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)AG_H) continue;
        unsigned rem = (unsigned)(ry2 - dy * dy);
        int dx = (int)((ag_isqrt(rem * 256u) * (unsigned)rx) / ((unsigned)ry * 16u));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) row[x] = rgb & 0xffffffu;
    }
}

static void draw_circle_alpha(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)AG_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
    }
}

/* Glossy shaded Othello disc (black=1, white=2), supports horizontal squeeze for flip */
static void draw_othello_disc(int cx, int cy, int r, int side, int scale_x_256) {
    int rx = (r * scale_x_256) >> 8;
    if (rx < 1) rx = 1;

    /* Drop shadow */
    if (scale_x_256 >= 200) {
        draw_circle_alpha(cx + 1, cy + 2, r, 0x000000u, 95);
    }

    unsigned outer, body, hi, glint, rim;
    if (side == 1) {
        outer = 0x0b0f18u;
        body  = 0x1e293bu;
        hi    = 0x475569u;
        glint = 0xcbd5e1u;
        rim   = 0x334155u;
    } else {
        outer = 0x94a3b8u;
        body  = 0xeef2f7u;
        hi    = 0xffffffu;
        glint = 0xffffffu;
        rim   = 0xcbd5e1u;
    }

    if (scale_x_256 >= 245) {
        ag_fill_circle(cx, cy, r, outer);
        ag_fill_circle(cx, cy - 1, r - 1, rim);
        ag_fill_circle(cx, cy - 1, r - 2, body);
        if (r >= 9) {
            ag_fill_circle(cx - r / 3, cy - r / 3 - 1, r / 3, hi);
            ag_fill_circle(cx - r / 3 - 1, cy - r / 3 - 1, ag_max(1, r / 6), glint);
            /* Subtle bottom crescent shade */
            ag_circle(cx, cy, r, outer);
        }
    } else {
        /* 3D coin-flip squeezed ellipse + metallic edge thickness */
        draw_filled_ellipse_x(cx + 1, cy, rx, r, side == 1 ? 0x94a3b8u : 0x1e293bu);
        draw_filled_ellipse_x(cx, cy, rx, r, outer);
        if (rx > 2) draw_filled_ellipse_x(cx, cy - 1, rx - 1, r - 1, body);
        if (rx > 4) draw_filled_ellipse_x(cx - rx / 3, cy - r / 3, ag_max(1, rx / 3), r / 3, hi);
    }
}

/* Glossy Connect Four coin disc (red=1, gold=2) clipped inside optional bounds */
static void draw_c4_disc(int cx, int cy, int r, int side) {
    unsigned rim, body, inner, groove, hi, glint;
    if (side == 1) {
        rim    = C_CRIMSON_DK;
        body   = C_CRIMSON;
        inner  = 0xb91c1cu;
        groove = 0x991b1bu;
        hi     = 0xf87171u;
        glint  = 0xfee2e2u;
    } else {
        rim    = C_GOLD_DK;
        body   = C_GOLD;
        inner  = 0xd97706u;
        groove = 0xb45309u;
        hi     = 0xfde047u;
        glint  = 0xfefce8u;
    }
    ag_fill_circle(cx, cy, r, rim);
    ag_fill_circle(cx, cy, r - 1, body);
    if (r >= 10) {
        ag_circle(cx, cy, r - 4, groove);
        ag_fill_circle(cx, cy, r - 5, inner);
        ag_fill_circle(cx - 2, cy - 2, r - 6, body);
        ag_fill_circle(cx - r / 3, cy - r / 3, ag_max(2, r / 4), hi);
        ag_fill_circle(cx - r / 3 - 1, cy - r / 3 - 1, ag_max(1, r / 7), glint);
    }
}

/* 3D layered Checkers piece with concentric ridges & gold King crown */
static void draw_checker_piece(int cx, int cy, int r, int side, int is_king) {
    unsigned base, face, ridge_dk, ridge_hi, glint;
    if (side == 1) {
        base     = C_CK_RED_DK;
        face     = C_CK_RED;
        ridge_dk = 0x99162cu;
        ridge_hi = 0xe14964u;
        glint    = C_CK_RED_HI;
    } else {
        base     = C_IVORY_DK;
        face     = C_IVORY;
        ridge_dk = C_IVORY_RING;
        ridge_hi = 0xffffffu;
        glint    = 0xffffffu;
    }

    /* Ground drop shadow + thick 3D wooden disc rim */
    draw_circle_alpha(cx + 1, cy + 3, r, 0x000000u, 110);
    ag_fill_circle(cx, cy + 2, r, base);
    ag_fill_circle(cx, cy, r, is_king ? C_GOLD : base);
    ag_fill_circle(cx, cy, r - 1, face);

    if (r >= 10) {
        /* Concentric machined ridges */
        ag_circle(cx, cy, r - 3, ridge_dk);
        ag_circle(cx, cy, r - 4, ridge_hi);
        ag_circle(cx, cy, r - 6, ridge_dk);
        ag_fill_circle(cx - r / 3, cy - r / 3, 2, glint);
    }

    if (is_king && r >= 9) {
        /* Crisp handcrafted golden 3-point crown emblem */
        int kx = cx - 7, ky = cy - 4;
        /* Dark backing outline for instant contrast on both Crimson and Ivory */
        ag_rect(kx + 1, ky + 6, 13, 4, 0x5c2d0cu);
        ag_tri(kx + 1, ky + 6, kx + 2, ky, kx + 6, ky + 6, 0x5c2d0cu);
        ag_tri(kx + 4, ky + 6, kx + 7, ky - 1, kx + 10, ky + 6, 0x5c2d0cu);
        ag_tri(kx + 8, ky + 6, kx + 12, ky, kx + 13, ky + 6, 0x5c2d0cu);

        /* Bright gold crown body */
        ag_rect(kx + 2, ky + 6, 11, 3, C_GOLD);
        ag_tri(kx + 2, ky + 6, kx + 3, ky + 1, kx + 6, ky + 6, C_GOLD);
        ag_tri(kx + 5, ky + 6, kx + 7, ky, kx + 9, ky + 6, C_GOLD);
        ag_tri(kx + 8, ky + 6, kx + 11, ky + 1, kx + 12, ky + 6, C_GOLD);

        /* Specular jewel tips & band glint */
        ag_px(kx + 3, ky + 1, C_GOLD_HI);
        ag_px(kx + 7, ky,     C_GOLD_HI);
        ag_px(kx + 11, ky + 1, C_GOLD_HI);
        ag_rect(kx + 3, ky + 7, 9, 1, C_GOLD_HI);
    }
}

/* =========================================================================
 *  GAME 1: OTHELLO / REVERSI (8x8) — 4-Ply Mobility & Corner Alpha-Beta AI
 * ========================================================================= */

#define OTH_HIST_MAX 66

typedef struct {
    vu_u8 cells[8][8]; /* 0=empty, 1=Black, 2=White */
    vu_u8 turn;        /* 1 or 2 */
    vu_u8 result;      /* RES_* */
    vu_u8 last_passed; /* 0, 1, or 2 */
    signed char last_r, last_c;
    int ply;
} OthelloState;

static OthelloState g_oth;
static OthelloState g_oth_hist[OTH_HIST_MAX];
static int g_oth_hist_n = 0;

/* Visual animation / UI state for Othello */
static int g_oth_cur_r = 2, g_oth_cur_c = 3;
static int g_oth_hint_r = -1, g_oth_hint_c = -1;
static vu_u8 g_oth_flip_mask[8][8];
static vu_u8 g_oth_flip_old[8][8];
static int g_oth_flip_timer = 0;
static int g_oth_ai_pending = 0;
static int g_oth_ai_nodes = 0;

static const int OTH_DR[8] = { -1, -1, -1,  0, 0,  1, 1, 1 };
static const int OTH_DC[8] = { -1,  0,  1, -1, 1, -1, 0, 1 };

static const int OTH_WEIGHTS[8][8] = {
    { 120, -25,  20,   5,   5,  20, -25, 120 },
    { -25, -45,  -5,  -5,  -5,  -5, -45, -25 },
    {  20,  -5,  15,   3,   3,  15,  -5,  20 },
    {   5,  -5,   3,   3,   3,   3,  -5,   5 },
    {   5,  -5,   3,   3,   3,   3,  -5,   5 },
    {  20,  -5,  15,   3,   3,  15,  -5,  20 },
    { -25, -45,  -5,  -5,  -5,  -5, -45, -25 },
    { 120, -25,  20,   5,   5,  20, -25, 120 }
};

static int oth_flips_for(const vu_u8 b[8][8], int r, int c, int side) {
    if (b[r][c] != 0) return 0;
    int opp = 3 - side;
    int total = 0;
    for (int d = 0; d < 8; ++d) {
        int dr = OTH_DR[d], dc = OTH_DC[d];
        int nr = r + dr, nc = c + dc;
        int cnt = 0;
        while ((unsigned)nr < 8u && (unsigned)nc < 8u && b[nr][nc] == opp) {
            ++cnt;
            nr += dr;
            nc += dc;
        }
        if (cnt > 0 && (unsigned)nr < 8u && (unsigned)nc < 8u && b[nr][nc] == side) {
            total += cnt;
        }
    }
    return total;
}

static int oth_gen_moves(const vu_u8 b[8][8], int side, int mr[64], int mc[64]) {
    int n = 0;
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            if (b[r][c] == 0 && oth_flips_for(b, r, c, side) > 0) {
                mr[n] = r;
                mc[n] = c;
                ++n;
            }
        }
    }
    return n;
}

static int oth_count_moves(const vu_u8 b[8][8], int side) {
    int n = 0;
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            if (b[r][c] == 0 && oth_flips_for(b, r, c, side) > 0) ++n;
        }
    }
    return n;
}

static void oth_count_discs(const vu_u8 b[8][8], int *black_out, int *white_out) {
    int bk = 0, wh = 0;
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            if (b[r][c] == 1) ++bk;
            else if (b[r][c] == 2) ++wh;
        }
    }
    if (black_out) *black_out = bk;
    if (white_out) *white_out = wh;
}

static int oth_apply_raw(vu_u8 b[8][8], int r, int c, int side,
                         vu_u8 flip_mask[8][8]) {
    if (b[r][c] != 0) return 0;
    int opp = 3 - side;
    int flipped = 0;
    if (flip_mask) vu_memset(flip_mask, 0, 64);
    for (int d = 0; d < 8; ++d) {
        int dr = OTH_DR[d], dc = OTH_DC[d];
        int nr = r + dr, nc = c + dc;
        int cnt = 0;
        while ((unsigned)nr < 8u && (unsigned)nc < 8u && b[nr][nc] == opp) {
            ++cnt;
            nr += dr;
            nc += dc;
        }
        if (cnt > 0 && (unsigned)nr < 8u && (unsigned)nc < 8u && b[nr][nc] == side) {
            int fr = r + dr, fc = c + dc;
            for (int k = 0; k < cnt; ++k) {
                b[fr][fc] = (vu_u8)side;
                if (flip_mask) flip_mask[fr][fc] = 1;
                fr += dr;
                fc += dc;
            }
            flipped += cnt;
        }
    }
    if (flipped > 0) b[r][c] = (vu_u8)side;
    return flipped;
}

static void oth_new_game(void) {
    vu_memset(&g_oth, 0, sizeof(g_oth));
    g_oth.cells[3][3] = 2;
    g_oth.cells[3][4] = 1;
    g_oth.cells[4][3] = 1;
    g_oth.cells[4][4] = 2;
    g_oth.turn = 1;
    g_oth.result = RES_PLAYING;
    g_oth.last_r = -1;
    g_oth.last_c = -1;
    g_oth_hist_n = 0;
    g_oth_cur_r = 2;
    g_oth_cur_c = 3;
    g_oth_hint_r = -1;
    g_oth_hint_c = -1;
    vu_memset(g_oth_flip_mask, 0, sizeof(g_oth_flip_mask));
    g_oth_flip_timer = 0;
    g_oth_ai_pending = 0;
    g_oth_ai_nodes = 0;
}

static int oth_play_move(int r, int c, int record_stats) {
    if (g_oth.result != RES_PLAYING) return 0;
    if ((unsigned)r >= 8u || (unsigned)c >= 8u) return 0;
    if (oth_flips_for(g_oth.cells, r, c, g_oth.turn) <= 0) return 0;

    if (g_oth_hist_n < OTH_HIST_MAX) {
        vu_memcpy(&g_oth_hist[g_oth_hist_n++], &g_oth, sizeof(OthelloState));
    }

    vu_memcpy(g_oth_flip_old, g_oth.cells, 64);
    int side = g_oth.turn;
    int opp = 3 - side;
    oth_apply_raw(g_oth.cells, r, c, side, g_oth_flip_mask);
    g_oth_flip_timer = 12;
    g_oth.last_r = (signed char)r;
    g_oth.last_c = (signed char)c;
    g_oth.last_passed = 0;
    ++g_oth.ply;
    g_oth_hint_r = -1;
    g_oth_hint_c = -1;

    int opp_m = oth_count_moves(g_oth.cells, opp);
    if (opp_m > 0) {
        g_oth.turn = (vu_u8)opp;
        sfx_move();
    } else {
        int my_m = oth_count_moves(g_oth.cells, side);
        if (my_m > 0) {
            /* Auto-pass opponent! */
            g_oth.turn = (vu_u8)side;
            g_oth.last_passed = (vu_u8)opp;
            set_toast(opp == 1 ? "Black has no legal moves - AUTO-PASS!"
                               : "White has no legal moves - AUTO-PASS!", 140);
            sfx_capture();
        } else {
            /* Neither side can move: game over */
            int bk = 0, wh = 0;
            oth_count_discs(g_oth.cells, &bk, &wh);
            if (bk > wh) g_oth.result = RES_P1_WIN;
            else if (wh > bk) g_oth.result = RES_P2_WIN;
            else g_oth.result = RES_DRAW;
            if (record_stats) {
                stats_record_result(GAME_OTHELLO, g_mode, g_oth.result);
                if (!g_headless) stats_save_disk((char *)0, 0);
            }
            sfx_win();
        }
    }

    if (g_oth.result == RES_PLAYING && g_mode == MODE_VS_AI && g_oth.turn == 2) {
        g_oth_ai_pending = 1;
    } else {
        g_oth_ai_pending = 0;
    }
    return 1;
}

static int oth_undo(void) {
    if (g_oth_hist_n <= 0) return 0;
    g_oth_ai_pending = 0;
    g_oth_flip_timer = 0;
    g_oth_hint_r = -1;
    g_oth_hint_c = -1;

    if (g_mode == MODE_VS_AI) {
        /* Rewind to the most recent human (Black) turn */
        int popped = 0;
        while (g_oth_hist_n > 0) {
            vu_memcpy(&g_oth, &g_oth_hist[--g_oth_hist_n], sizeof(OthelloState));
            popped = 1;
            if (g_oth.turn == 1) break;
        }
        return popped;
    }
    vu_memcpy(&g_oth, &g_oth_hist[--g_oth_hist_n], sizeof(OthelloState));
    return 1;
}

/* Othello Evaluation: Corner control, Dynamic X/C stability, Mobility, Frontier, Endgame parity */
static int oth_eval(const vu_u8 b[8][8], int side) {
    int opp = 3 - side;
    int my_d = 0, opp_d = 0;
    int my_pos = 0, opp_pos = 0;
    int my_front = 0, opp_front = 0;

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            int v = b[r][c];
            if (!v) continue;
            int w = OTH_WEIGHTS[r][c];
            /* Neutralize X/C penalty when the adjacent corner is already owned by same side */
            if ((r <= 1 && c <= 1) && !(r == 0 && c == 0) && b[0][0] == v) w = 18;
            else if ((r <= 1 && c >= 6) && !(r == 0 && c == 7) && b[0][7] == v) w = 18;
            else if ((r >= 6 && c <= 1) && !(r == 7 && c == 0) && b[7][0] == v) w = 18;
            else if ((r >= 6 && c >= 6) && !(r == 7 && c == 7) && b[7][7] == v) w = 18;

            int is_front = 0;
            for (int d = 0; d < 8; ++d) {
                int nr = r + OTH_DR[d], nc = c + OTH_DC[d];
                if ((unsigned)nr < 8u && (unsigned)nc < 8u && b[nr][nc] == 0) {
                    is_front = 1;
                    break;
                }
            }
            if (v == side) {
                ++my_d;
                my_pos += w;
                my_front += is_front;
            } else {
                ++opp_d;
                opp_pos += w;
                opp_front += is_front;
            }
        }
    }

    int total = my_d + opp_d;
    int my_mob = oth_count_moves(b, side);
    int opp_mob = oth_count_moves(b, opp);
    if (my_mob == 0 && opp_mob == 0) {
        int diff = my_d - opp_d;
        if (diff > 0) return 50000 + diff * 100;
        if (diff < 0) return -50000 + diff * 100;
        return 0;
    }

    int corners = 0;
    static const int cr[4] = { 0, 0, 7, 7 };
    static const int cc[4] = { 0, 7, 0, 7 };
    for (int i = 0; i < 4; ++i) {
        if (b[cr[i]][cc[i]] == side) corners += 85;
        else if (b[cr[i]][cc[i]] == opp) corners -= 85;
    }

    int mob_score = (my_mob - opp_mob) * (total < 48 ? 16 : 10);
    int front_score = (opp_front - my_front) * 6;
    int disc_score = (total >= 50) ? ((my_d - opp_d) * 14) : ((my_d - opp_d) * 1);

    return (my_pos - opp_pos) + corners + mob_score + front_score + disc_score;
}

static void oth_order_moves(int mr[64], int mc[64], int n) {
    for (int i = 1; i < n; ++i) {
        int kr = mr[i], kc = mc[i];
        int kw = OTH_WEIGHTS[kr][kc];
        int j = i - 1;
        while (j >= 0 && OTH_WEIGHTS[mr[j]][mc[j]] < kw) {
            mr[j + 1] = mr[j];
            mc[j + 1] = mc[j];
            --j;
        }
        mr[j + 1] = kr;
        mc[j + 1] = kc;
    }
}

static int oth_alphabeta(const vu_u8 b[8][8], int side, int depth,
                         int alpha, int beta, int *nodes) {
    ++(*nodes);
    if (depth <= 0) return oth_eval(b, side);

    int mr[64], mc[64];
    int n = oth_gen_moves(b, side, mr, mc);
    if (n == 0) {
        int opp = 3 - side;
        if (oth_count_moves(b, opp) == 0) {
            int bk = 0, wh = 0;
            oth_count_discs(b, &bk, &wh);
            int diff = (side == 1) ? (bk - wh) : (wh - bk);
            if (diff > 0) return 50000 + diff * 100 + depth;
            if (diff < 0) return -50000 + diff * 100 - depth;
            return 0;
        }
        return -oth_alphabeta(b, opp, depth - 1, -beta, -alpha, nodes);
    }

    oth_order_moves(mr, mc, n);

    int best = -INF_SCORE;
    vu_u8 child[8][8];
    for (int i = 0; i < n; ++i) {
        vu_memcpy(child, b, 64);
        oth_apply_raw(child, mr[i], mc[i], side, (vu_u8 (*)[8])0);
        int sc = -oth_alphabeta(child, 3 - side, depth - 1, -beta, -alpha, nodes);
        if (sc > best) best = sc;
        if (sc > alpha) alpha = sc;
        if (alpha >= beta) break;
    }
    return best;
}

static int oth_find_best_move(const vu_u8 b[8][8], int side, int depth,
                              int *out_r, int *out_c, int *out_nodes) {
    int mr[64], mc[64];
    int n = oth_gen_moves(b, side, mr, mc);
    if (n == 0) return 0;
    oth_order_moves(mr, mc, n);

    int nodes = 0;
    int best_sc = -INF_SCORE;
    int br = mr[0], bc = mc[0];
    int alpha = -INF_SCORE, beta = INF_SCORE;
    vu_u8 child[8][8];

    for (int i = 0; i < n; ++i) {
        vu_memcpy(child, b, 64);
        oth_apply_raw(child, mr[i], mc[i], side, (vu_u8 (*)[8])0);
        int sc = -oth_alphabeta(child, 3 - side, depth - 1, -beta, -alpha, &nodes);
        if (sc > best_sc) {
            best_sc = sc;
            br = mr[i];
            bc = mc[i];
        }
        if (sc > alpha) alpha = sc;
    }

    *out_r = br;
    *out_c = bc;
    if (out_nodes) *out_nodes = nodes;
    return 1;
}

static int oth_ai_depth_for_diff(void) {
    if (g_diff == DIFF_EASY) return 2;
    if (g_diff == DIFF_HARD) return 5;
    return 4; /* Required 4-ply Alpha-Beta default */
}

/* =========================================================================
 *  GAME 2: CONNECT FOUR (7x6) — 5-Ply Alpha-Beta AI w/ Win/Block & Center
 * ========================================================================= */

#define C4_HIST_MAX 44

typedef struct {
    vu_u8 cells[C4_ROWS][C4_COLS]; /* 0=empty, 1=Red, 2=Gold */
    vu_u8 win_cells[C4_ROWS][C4_COLS];
    vu_u8 turn;
    vu_u8 result;
    signed char last_r, last_c;
    signed char win_r0, win_c0, win_r1, win_c1;
    int ply;
} Connect4State;

static Connect4State g_c4;
static Connect4State g_c4_hist[C4_HIST_MAX];
static int g_c4_hist_n = 0;

/* Visual falling disc animation & UI state */
static int g_c4_cur_col = 3;
static int g_c4_hint_col = -1;
static int g_c4_anim_active = 0;
static int g_c4_anim_col = 0;
static int g_c4_anim_target_r = 0;
static int g_c4_anim_side = 1;
static int g_c4_anim_y = 0;
static int g_c4_anim_vy = 0;
static int g_c4_anim_bounced = 0;
static int g_c4_ai_pending = 0;
static int g_c4_ai_nodes = 0;

static const int C4_COL_ORDER[7] = { 3, 2, 4, 1, 5, 0, 6 };

static int c4_drop_row(const vu_u8 b[C4_ROWS][C4_COLS], int col) {
    if ((unsigned)col >= (unsigned)C4_COLS) return -1;
    for (int r = C4_ROWS - 1; r >= 0; --r) {
        if (b[r][col] == 0) return r;
    }
    return -1;
}

static int c4_has_win(const vu_u8 b[C4_ROWS][C4_COLS], int side) {
    /* Horizontal */
    for (int r = 0; r < C4_ROWS; ++r) {
        for (int c = 0; c <= C4_COLS - 4; ++c) {
            if (b[r][c] == side && b[r][c + 1] == side &&
                b[r][c + 2] == side && b[r][c + 3] == side) return 1;
        }
    }
    /* Vertical */
    for (int r = 0; r <= C4_ROWS - 4; ++r) {
        for (int c = 0; c < C4_COLS; ++c) {
            if (b[r][c] == side && b[r + 1][c] == side &&
                b[r + 2][c] == side && b[r + 3][c] == side) return 1;
        }
    }
    /* Diagonal down-right */
    for (int r = 0; r <= C4_ROWS - 4; ++r) {
        for (int c = 0; c <= C4_COLS - 4; ++c) {
            if (b[r][c] == side && b[r + 1][c + 1] == side &&
                b[r + 2][c + 2] == side && b[r + 3][c + 3] == side) return 1;
        }
    }
    /* Diagonal up-right */
    for (int r = 3; r < C4_ROWS; ++r) {
        for (int c = 0; c <= C4_COLS - 4; ++c) {
            if (b[r][c] == side && b[r - 1][c + 1] == side &&
                b[r - 2][c + 2] == side && b[r - 3][c + 3] == side) return 1;
        }
    }
    return 0;
}

static int c4_mark_win_cells(Connect4State *st, int side) {
    static const int drs[4] = { 0, 1, 1, -1 };
    static const int dcs[4] = { 1, 0, 1,  1 };
    vu_memset(st->win_cells, 0, sizeof(st->win_cells));
    st->win_r0 = -1;
    int found = 0;

    for (int r = 0; r < C4_ROWS; ++r) {
        for (int c = 0; c < C4_COLS; ++c) {
            if (st->cells[r][c] != side) continue;
            for (int d = 0; d < 4; ++d) {
                int dr = drs[d], dc = dcs[d];
                int er = r + 3 * dr, ec = c + 3 * dc;
                if ((unsigned)er >= (unsigned)C4_ROWS || (unsigned)ec >= (unsigned)C4_COLS) continue;
                if (st->cells[r + dr][c + dc] == side &&
                    st->cells[r + 2 * dr][c + 2 * dc] == side &&
                    st->cells[er][ec] == side) {
                    for (int k = 0; k < 4; ++k) {
                        st->win_cells[r + k * dr][c + k * dc] = 1;
                    }
                    if (!found) {
                        st->win_r0 = (signed char)r;
                        st->win_c0 = (signed char)c;
                        st->win_r1 = (signed char)er;
                        st->win_c1 = (signed char)ec;
                        /* Extend visual line if 5+ in a row */
                        int nr = er + dr, nc = ec + dc;
                        while ((unsigned)nr < (unsigned)C4_ROWS &&
                               (unsigned)nc < (unsigned)C4_COLS &&
                               st->cells[nr][nc] == side) {
                            st->win_cells[nr][nc] = 1;
                            st->win_r1 = (signed char)nr;
                            st->win_c1 = (signed char)nc;
                            nr += dr;
                            nc += dc;
                        }
                    }
                    found = 1;
                }
            }
        }
    }
    return found;
}

static void c4_new_game(void) {
    vu_memset(&g_c4, 0, sizeof(g_c4));
    g_c4.turn = 1;
    g_c4.result = RES_PLAYING;
    g_c4.last_r = -1;
    g_c4.last_c = -1;
    g_c4.win_r0 = -1;
    g_c4_hist_n = 0;
    g_c4_cur_col = 3;
    g_c4_hint_col = -1;
    g_c4_anim_active = 0;
    g_c4_ai_pending = 0;
    g_c4_ai_nodes = 0;
}

static int c4_play_col(int col, int animate, int record_stats) {
    if (g_c4.result != RES_PLAYING) return 0;
    int row = c4_drop_row(g_c4.cells, col);
    if (row < 0) return 0;

    if (g_c4_hist_n < C4_HIST_MAX) {
        vu_memcpy(&g_c4_hist[g_c4_hist_n++], &g_c4, sizeof(Connect4State));
    }

    int side = g_c4.turn;
    g_c4.cells[row][col] = (vu_u8)side;
    g_c4.last_r = (signed char)row;
    g_c4.last_c = (signed char)col;
    ++g_c4.ply;
    g_c4_hint_col = -1;

    if (animate && !g_headless) {
        g_c4_anim_active = 1;
        g_c4_anim_col = col;
        g_c4_anim_target_r = row;
        g_c4_anim_side = side;
        g_c4_anim_y = C4_RY - 20;
        g_c4_anim_vy = 5;
        g_c4_anim_bounced = 0;
    } else {
        g_c4_anim_active = 0;
    }

    if (c4_mark_win_cells(&g_c4, side)) {
        g_c4.result = (side == 1) ? RES_P1_WIN : RES_P2_WIN;
        if (record_stats) {
            stats_record_result(GAME_CONNECT4, g_mode, g_c4.result);
            if (!g_headless) stats_save_disk((char *)0, 0);
        }
        sfx_win();
    } else if (g_c4.ply >= C4_ROWS * C4_COLS) {
        g_c4.result = RES_DRAW;
        if (record_stats) {
            stats_record_result(GAME_CONNECT4, g_mode, g_c4.result);
            if (!g_headless) stats_save_disk((char *)0, 0);
        }
        sfx_drop();
    } else {
        g_c4.turn = (vu_u8)(3 - side);
        sfx_drop();
    }

    if (g_c4.result == RES_PLAYING && g_mode == MODE_VS_AI && g_c4.turn == 2) {
        g_c4_ai_pending = 1;
    } else {
        g_c4_ai_pending = 0;
    }
    return 1;
}

static int c4_undo(void) {
    if (g_c4_hist_n <= 0) return 0;
    g_c4_anim_active = 0;
    g_c4_ai_pending = 0;
    g_c4_hint_col = -1;

    if (g_mode == MODE_VS_AI) {
        int popped = 0;
        while (g_c4_hist_n > 0) {
            vu_memcpy(&g_c4, &g_c4_hist[--g_c4_hist_n], sizeof(Connect4State));
            popped = 1;
            if (g_c4.turn == 1) break;
        }
        return popped;
    }
    vu_memcpy(&g_c4, &g_c4_hist[--g_c4_hist_n], sizeof(Connect4State));
    return 1;
}

/* Connect Four Evaluation: Center column preference + all 69 4-cell windows */
static inline int c4_score_window(int a, int b, int c, int d, int side, int opp) {
    int my = (a == side) + (b == side) + (c == side) + (d == side);
    int op = (a == opp)  + (b == opp)  + (c == opp)  + (d == opp);
    if (my > 0 && op > 0) return 0;
    if (my == 4) return 10000;
    if (op == 4) return -10000;
    if (my == 3) return 32;
    if (my == 2) return 7;
    if (op == 3) return -38;
    if (op == 2) return -7;
    return 0;
}

static int c4_eval(const vu_u8 b[C4_ROWS][C4_COLS], int side) {
    static const int col_w[7] = { 1, 3, 5, 9, 5, 3, 1 };
    int opp = 3 - side;
    int score = 0;

    for (int r = 0; r < C4_ROWS; ++r) {
        for (int c = 0; c < C4_COLS; ++c) {
            if (b[r][c] == side) score += col_w[c];
            else if (b[r][c] == opp) score -= col_w[c];
        }
    }
    /* Horizontal windows */
    for (int r = 0; r < C4_ROWS; ++r) {
        for (int c = 0; c <= C4_COLS - 4; ++c) {
            score += c4_score_window(b[r][c], b[r][c + 1], b[r][c + 2], b[r][c + 3], side, opp);
        }
    }
    /* Vertical windows */
    for (int r = 0; r <= C4_ROWS - 4; ++r) {
        for (int c = 0; c < C4_COLS; ++c) {
            score += c4_score_window(b[r][c], b[r + 1][c], b[r + 2][c], b[r + 3][c], side, opp);
        }
    }
    /* Diagonal down-right */
    for (int r = 0; r <= C4_ROWS - 4; ++r) {
        for (int c = 0; c <= C4_COLS - 4; ++c) {
            score += c4_score_window(b[r][c], b[r + 1][c + 1], b[r + 2][c + 2], b[r + 3][c + 3], side, opp);
        }
    }
    /* Diagonal up-right */
    for (int r = 3; r < C4_ROWS; ++r) {
        for (int c = 0; c <= C4_COLS - 4; ++c) {
            score += c4_score_window(b[r][c], b[r - 1][c + 1], b[r - 2][c + 2], b[r - 3][c + 3], side, opp);
        }
    }
    return score;
}

static int c4_win_at(const vu_u8 b[C4_ROWS][C4_COLS], int r, int c, int side) {
    static const int drs[4] = { 0, 1, 1, -1 };
    static const int dcs[4] = { 1, 0, 1,  1 };
    for (int d = 0; d < 4; ++d) {
        int dr = drs[d], dc = dcs[d];
        int cnt = 1;
        int nr = r + dr, nc = c + dc;
        while ((unsigned)nr < (unsigned)C4_ROWS && (unsigned)nc < (unsigned)C4_COLS &&
               b[nr][nc] == side) {
            ++cnt;
            nr += dr;
            nc += dc;
        }
        nr = r - dr; nc = c - dc;
        while ((unsigned)nr < (unsigned)C4_ROWS && (unsigned)nc < (unsigned)C4_COLS &&
               b[nr][nc] == side) {
            ++cnt;
            nr -= dr;
            nc -= dc;
        }
        if (cnt >= 4) return 1;
    }
    return 0;
}

static int c4_alphabeta(vu_u8 b[C4_ROWS][C4_COLS], int side, int depth,
                        int alpha, int beta, int *nodes) {
    ++(*nodes);
    int opp = 3 - side;

    /* Quick immediate-win check for side-to-move */
    int any_move = 0;
    for (int i = 0; i < 7; ++i) {
        int col = C4_COL_ORDER[i];
        int row = c4_drop_row(b, col);
        if (row < 0) continue;
        any_move = 1;
        b[row][col] = (vu_u8)side;
        int win = c4_win_at(b, row, col, side);
        b[row][col] = 0;
        if (win) return 100000 + (depth - 1) * 100;
    }
    if (!any_move) return 0; /* Full board draw */
    if (depth <= 0) return c4_eval(b, side);

    int best = -INF_SCORE;
    for (int i = 0; i < 7; ++i) {
        int col = C4_COL_ORDER[i];
        int row = c4_drop_row(b, col);
        if (row < 0) continue;
        b[row][col] = (vu_u8)side;
        int sc = -c4_alphabeta(b, opp, depth - 1, -beta, -alpha, nodes);
        b[row][col] = 0;
        if (sc > best) best = sc;
        if (sc > alpha) alpha = sc;
        if (alpha >= beta) break;
    }
    return best;
}

static int c4_find_best_col(const vu_u8 src[C4_ROWS][C4_COLS], int side, int depth,
                            int *out_nodes) {
    vu_u8 b[C4_ROWS][C4_COLS];
    vu_memcpy(b, src, sizeof(b));
    int opp = 3 - side;
    int nodes = 0;

    /* 1. Immediate winning move detection (center-out order) */
    for (int i = 0; i < 7; ++i) {
        int col = C4_COL_ORDER[i];
        int row = c4_drop_row(b, col);
        if (row < 0) continue;
        b[row][col] = (vu_u8)side;
        int win = c4_win_at(b, row, col, side);
        b[row][col] = 0;
        if (win) {
            if (out_nodes) *out_nodes = 7;
            return col;
        }
    }

    /* 2. Immediate threat block detection */
    for (int i = 0; i < 7; ++i) {
        int col = C4_COL_ORDER[i];
        int row = c4_drop_row(b, col);
        if (row < 0) continue;
        b[row][col] = (vu_u8)opp;
        int opp_win = c4_win_at(b, row, col, opp);
        b[row][col] = 0;
        if (opp_win) {
            if (out_nodes) *out_nodes = 14;
            return col;
        }
    }

    /* 3. Fast 5-ply Alpha-Beta search with center-column preference */
    int best_col = -1;
    int best_sc = -INF_SCORE;
    int alpha = -INF_SCORE, beta = INF_SCORE;

    for (int i = 0; i < 7; ++i) {
        int col = C4_COL_ORDER[i];
        int row = c4_drop_row(b, col);
        if (row < 0) continue;
        if (best_col < 0) best_col = col;
        b[row][col] = (vu_u8)side;
        int sc = -c4_alphabeta(b, opp, depth - 1, -beta, -alpha, &nodes);
        b[row][col] = 0;
        if (sc > best_sc) {
            best_sc = sc;
            best_col = col;
        }
        if (sc > alpha) alpha = sc;
    }

    if (out_nodes) *out_nodes = nodes;
    return best_col;
}

static int c4_ai_depth_for_diff(void) {
    if (g_diff == DIFF_EASY) return 2;
    if (g_diff == DIFF_HARD) return 6;
    return 5; /* Required 5-ply Alpha-Beta default */
}

/* =========================================================================
 *  GAME 3: CHECKERS / DRAUGHTS (8x8) — Forced-Capture, Multi-Jump & Minimax
 * ========================================================================= */

enum {
    CK_EMPTY   = 0,
    CK_P1_MAN  = 1, /* Crimson (bottom, moves UP: dr = -1) */
    CK_P1_KING = 2,
    CK_P2_MAN  = 3, /* Ivory   (top, moves DOWN: dr = +1) */
    CK_P2_KING = 4
};

static inline int ck_side(vu_u8 pc) {
    if (pc == CK_P1_MAN || pc == CK_P1_KING) return 1;
    if (pc == CK_P2_MAN || pc == CK_P2_KING) return 2;
    return 0;
}

static inline int ck_is_king(vu_u8 pc) {
    return (pc == CK_P1_KING || pc == CK_P2_KING);
}

#define CK_HIST_MAX  128
#define CK_MAX_STEPS 64
#define CK_MAX_CHAIN 12
#define CK_MAX_MOVES 96

typedef struct {
    vu_u8 fr, fc;
    vu_u8 tr, tc;
    vu_u8 is_cap;
    vu_u8 cap_r, cap_c;
} CkStep;

typedef struct {
    vu_u8 path_r[CK_MAX_CHAIN + 1];
    vu_u8 path_c[CK_MAX_CHAIN + 1];
    vu_u8 cap_r[CK_MAX_CHAIN];
    vu_u8 cap_c[CK_MAX_CHAIN];
    vu_u8 hops;     /* 1 for quiet move or single jump; >=2 for multi-jump chain */
    vu_u8 is_cap;   /* 1 if capture move */
    vu_u8 promotes; /* 1 if crowns on final square */
} CkFullMove;

typedef struct {
    vu_u8 cells[8][8];
    vu_u8 turn;        /* 1=Crimson, 2=Ivory */
    vu_u8 result;
    vu_u8 chain_active;
    signed char chain_r, chain_c;
    signed char last_fr, last_fc, last_tr, last_tc;
    int ply;
    int no_prog;       /* Plies without capture or man advance (40-move draw rule) */
    int cap_by_p1;     /* Ivory pieces captured by Crimson */
    int cap_by_p2;     /* Crimson pieces captured by Ivory */
} CheckersState;

static CheckersState g_ck;
static CheckersState g_ck_hist[CK_HIST_MAX];
static int g_ck_hist_n = 0;

/* Interactive Checkers UI state */
static int g_ck_sel_r = -1, g_ck_sel_c = -1;
static int g_ck_cur_r = 5, g_ck_cur_c = 2;
static int g_ck_hint_fr = -1, g_ck_hint_fc = -1, g_ck_hint_tr = -1, g_ck_hint_tc = -1;
static int g_ck_ai_pending = 0;
static int g_ck_ai_nodes = 0;

static void ck_piece_dirs(vu_u8 pc, int drs[4], int dcs[4], int *nd) {
    if (pc == CK_P1_MAN) {
        drs[0] = -1; dcs[0] = -1;
        drs[1] = -1; dcs[1] =  1;
        *nd = 2;
    } else if (pc == CK_P2_MAN) {
        drs[0] =  1; dcs[0] = -1;
        drs[1] =  1; dcs[1] =  1;
        *nd = 2;
    } else {
        drs[0] = -1; dcs[0] = -1;
        drs[1] = -1; dcs[1] =  1;
        drs[2] =  1; dcs[2] = -1;
        drs[3] =  1; dcs[3] =  1;
        *nd = 4;
    }
}

/* Generate single capture jumps from a specific piece (r, c) */
static int ck_piece_jumps(const vu_u8 b[8][8], int r, int c, CkStep *out, int cap) {
    vu_u8 pc = b[r][c];
    int side = ck_side(pc);
    if (!side) return 0;
    int opp = 3 - side;
    int drs[4], dcs[4], nd = 0;
    ck_piece_dirs(pc, drs, dcs, &nd);

    int n = 0;
    for (int d = 0; d < nd; ++d) {
        int mr = r + drs[d], mc = c + dcs[d];
        int tr = r + 2 * drs[d], tc = c + 2 * dcs[d];
        if ((unsigned)tr >= 8u || (unsigned)tc >= 8u) continue;
        if (ck_side(b[mr][mc]) == opp && b[tr][tc] == CK_EMPTY) {
            if (n < cap) {
                out[n].fr = (vu_u8)r;
                out[n].fc = (vu_u8)c;
                out[n].tr = (vu_u8)tr;
                out[n].tc = (vu_u8)tc;
                out[n].is_cap = 1;
                out[n].cap_r = (vu_u8)mr;
                out[n].cap_c = (vu_u8)mc;
                ++n;
            }
        }
    }
    return n;
}

/* Generate single-hop legal steps for interactive human play (enforces forced capture & chains) */
static int ck_gen_single_steps(const CheckersState *st, CkStep out[CK_MAX_STEPS]) {
    if (st->chain_active) {
        return ck_piece_jumps(st->cells, st->chain_r, st->chain_c, out, CK_MAX_STEPS);
    }

    int side = st->turn;
    int cap_n = 0;
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            if (ck_side(st->cells[r][c]) != side) continue;
            cap_n += ck_piece_jumps(st->cells, r, c, out + cap_n, CK_MAX_STEPS - cap_n);
        }
    }
    if (cap_n > 0) return cap_n; /* Forced capture! */

    int n = 0;
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            vu_u8 pc = st->cells[r][c];
            if (ck_side(pc) != side) continue;
            int drs[4], dcs[4], nd = 0;
            ck_piece_dirs(pc, drs, dcs, &nd);
            for (int d = 0; d < nd; ++d) {
                int tr = r + drs[d], tc = c + dcs[d];
                if ((unsigned)tr >= 8u || (unsigned)tc >= 8u) continue;
                if (st->cells[tr][tc] == CK_EMPTY && n < CK_MAX_STEPS) {
                    out[n].fr = (vu_u8)r;
                    out[n].fc = (vu_u8)c;
                    out[n].tr = (vu_u8)tr;
                    out[n].tc = (vu_u8)tc;
                    out[n].is_cap = 0;
                    out[n].cap_r = 0;
                    out[n].cap_c = 0;
                    ++n;
                }
            }
        }
    }
    return n;
}

/* DFS helper to generate complete multi-jump chains for Minimax AI */
static void ck_dfs_jumps(vu_u8 b[8][8], int r, int c, int side,
                         CkFullMove *cur, CkFullMove out[CK_MAX_MOVES], int *out_n) {
    CkStep hops[4];
    int nh = ck_piece_jumps(b, r, c, hops, 4);
    if (nh == 0 || cur->hops >= CK_MAX_CHAIN) {
        if (cur->hops > 0 && *out_n < CK_MAX_MOVES) {
            vu_memcpy(&out[(*out_n)++], cur, sizeof(CkFullMove));
        }
        return;
    }

    vu_u8 pc = b[r][c];
    for (int i = 0; i < nh; ++i) {
        int tr = hops[i].tr, tc = hops[i].tc;
        int cr = hops[i].cap_r, cc = hops[i].cap_c;
        vu_u8 cap_pc = b[cr][cc];

        int crowned = 0;
        vu_u8 next_pc = pc;
        if (pc == CK_P1_MAN && tr == 0) { next_pc = CK_P1_KING; crowned = 1; }
        else if (pc == CK_P2_MAN && tr == 7) { next_pc = CK_P2_KING; crowned = 1; }

        b[r][c] = CK_EMPTY;
        b[cr][cc] = CK_EMPTY;
        b[tr][tc] = next_pc;

        int h = cur->hops;
        cur->cap_r[h] = (vu_u8)cr;
        cur->cap_c[h] = (vu_u8)cc;
        cur->path_r[h + 1] = (vu_u8)tr;
        cur->path_c[h + 1] = (vu_u8)tc;
        cur->hops = (vu_u8)(h + 1);
        cur->is_cap = 1;
        cur->promotes = (vu_u8)crowned;

        if (crowned) {
            /* Crowning ends the multi-jump chain */
            if (*out_n < CK_MAX_MOVES) {
                vu_memcpy(&out[(*out_n)++], cur, sizeof(CkFullMove));
            }
        } else {
            ck_dfs_jumps(b, tr, tc, side, cur, out, out_n);
        }

        cur->hops = (vu_u8)h;
        cur->promotes = 0;
        b[tr][tc] = CK_EMPTY;
        b[cr][cc] = cap_pc;
        b[r][c] = pc;
    }
}

static int ck_gen_full_moves(const vu_u8 src[8][8], int side, CkFullMove out[CK_MAX_MOVES]) {
    vu_u8 b[8][8];
    vu_memcpy(b, src, 64);

    int n = 0;
    /* 1. Try all capture chains first (forced capture) */
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            if (ck_side(b[r][c]) != side) continue;
            CkStep test[4];
            if (ck_piece_jumps(b, r, c, test, 4) > 0) {
                CkFullMove cur;
                vu_memset(&cur, 0, sizeof(cur));
                cur.path_r[0] = (vu_u8)r;
                cur.path_c[0] = (vu_u8)c;
                ck_dfs_jumps(b, r, c, side, &cur, out, &n);
            }
        }
    }
    if (n > 0) return n;

    /* 2. Quiet diagonal steps */
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            vu_u8 pc = b[r][c];
            if (ck_side(pc) != side) continue;
            int drs[4], dcs[4], nd = 0;
            ck_piece_dirs(pc, drs, dcs, &nd);
            for (int d = 0; d < nd; ++d) {
                int tr = r + drs[d], tc = c + dcs[d];
                if ((unsigned)tr >= 8u || (unsigned)tc >= 8u) continue;
                if (b[tr][tc] == CK_EMPTY && n < CK_MAX_MOVES) {
                    CkFullMove m;
                    vu_memset(&m, 0, sizeof(m));
                    m.path_r[0] = (vu_u8)r;
                    m.path_c[0] = (vu_u8)c;
                    m.path_r[1] = (vu_u8)tr;
                    m.path_c[1] = (vu_u8)tc;
                    m.hops = 1;
                    m.is_cap = 0;
                    m.promotes = (vu_u8)((pc == CK_P1_MAN && tr == 0) ||
                                         (pc == CK_P2_MAN && tr == 7));
                    vu_memcpy(&out[n++], &m, sizeof(CkFullMove));
                }
            }
        }
    }
    return n;
}

static void ck_apply_full_raw(vu_u8 b[8][8], const CkFullMove *m) {
    int fr = m->path_r[0], fc = m->path_c[0];
    int tr = m->path_r[m->hops], tc = m->path_c[m->hops];
    vu_u8 pc = b[fr][fc];
    b[fr][fc] = CK_EMPTY;
    if (m->is_cap) {
        for (int i = 0; i < m->hops; ++i) {
            b[m->cap_r[i]][m->cap_c[i]] = CK_EMPTY;
        }
    }
    if (pc == CK_P1_MAN && tr == 0) pc = CK_P1_KING;
    else if (pc == CK_P2_MAN && tr == 7) pc = CK_P2_KING;
    b[tr][tc] = pc;
}

static void ck_count_pieces(const vu_u8 b[8][8], int *p1_m, int *p1_k,
                            int *p2_m, int *p2_k) {
    int m1 = 0, k1 = 0, m2 = 0, k2 = 0;
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            vu_u8 pc = b[r][c];
            if (pc == CK_P1_MAN) ++m1;
            else if (pc == CK_P1_KING) ++k1;
            else if (pc == CK_P2_MAN) ++m2;
            else if (pc == CK_P2_KING) ++k2;
        }
    }
    if (p1_m) *p1_m = m1;
    if (p1_k) *p1_k = k1;
    if (p2_m) *p2_m = m2;
    if (p2_k) *p2_k = k2;
}

static void ck_new_game(void) {
    vu_memset(&g_ck, 0, sizeof(g_ck));
    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            if (((r + c) & 1) == 0) continue;
            if (r < 3) g_ck.cells[r][c] = CK_P2_MAN;
            else if (r > 4) g_ck.cells[r][c] = CK_P1_MAN;
        }
    }
    g_ck.turn = 1;
    g_ck.result = RES_PLAYING;
    g_ck.chain_active = 0;
    g_ck.chain_r = -1;
    g_ck.chain_c = -1;
    g_ck.last_fr = -1;
    g_ck.last_tr = -1;
    g_ck_hist_n = 0;
    g_ck_sel_r = -1;
    g_ck_sel_c = -1;
    g_ck_cur_r = 5;
    g_ck_cur_c = 2;
    g_ck_hint_fr = -1;
    g_ck_hint_tr = -1;
    g_ck_ai_pending = 0;
    g_ck_ai_nodes = 0;
}

static void ck_check_terminal(int record_stats) {
    int m1, k1, m2, k2;
    ck_count_pieces(g_ck.cells, &m1, &k1, &m2, &k2);
    if (m1 + k1 == 0) {
        g_ck.result = RES_P2_WIN;
    } else if (m2 + k2 == 0) {
        g_ck.result = RES_P1_WIN;
    } else if (g_ck.no_prog >= 80) {
        g_ck.result = RES_DRAW;
    } else {
        CkStep steps[CK_MAX_STEPS];
        if (ck_gen_single_steps(&g_ck, steps) == 0) {
            g_ck.result = (g_ck.turn == 1) ? RES_P2_WIN : RES_P1_WIN;
        }
    }
    if (g_ck.result != RES_PLAYING) {
        g_ck_ai_pending = 0;
        if (record_stats) {
            stats_record_result(GAME_CHECKERS, g_mode, g_ck.result);
            if (!g_headless) stats_save_disk((char *)0, 0);
        }
        sfx_win();
    }
}

/* Execute one interactive step (supports multi-jump chaining for human & 2P) */
static int ck_play_step(const CkStep *s, int record_stats) {
    if (g_ck.result != RES_PLAYING) return 0;

    /* Save undo snapshot only at start of turn (not mid-chain, or save each step cleanly) */
    if (!g_ck.chain_active && g_ck_hist_n < CK_HIST_MAX) {
        vu_memcpy(&g_ck_hist[g_ck_hist_n++], &g_ck, sizeof(CheckersState));
    }

    int side = g_ck.turn;
    vu_u8 pc = g_ck.cells[s->fr][s->fc];
    int was_man = !ck_is_king(pc);
    g_ck.cells[s->fr][s->fc] = CK_EMPTY;
    if (s->is_cap) {
        g_ck.cells[s->cap_r][s->cap_c] = CK_EMPTY;
        if (side == 1) ++g_ck.cap_by_p1;
        else ++g_ck.cap_by_p2;
    }

    int crowned = 0;
    if (pc == CK_P1_MAN && s->tr == 0) { pc = CK_P1_KING; crowned = 1; }
    else if (pc == CK_P2_MAN && s->tr == 7) { pc = CK_P2_KING; crowned = 1; }
    g_ck.cells[s->tr][s->tc] = pc;

    g_ck.last_fr = (signed char)s->fr;
    g_ck.last_fc = (signed char)s->fc;
    g_ck.last_tr = (signed char)s->tr;
    g_ck.last_tc = (signed char)s->tc;
    g_ck_hint_fr = -1;
    g_ck_hint_tr = -1;

    if (s->is_cap || was_man) g_ck.no_prog = 0;
    else ++g_ck.no_prog;

    /* Check for mandatory multi-jump continuation */
    if (s->is_cap && !crowned) {
        CkStep more[4];
        if (ck_piece_jumps(g_ck.cells, s->tr, s->tc, more, 4) > 0) {
            g_ck.chain_active = 1;
            g_ck.chain_r = (signed char)s->tr;
            g_ck.chain_c = (signed char)s->tc;
            g_ck_sel_r = s->tr;
            g_ck_sel_c = s->tc;
            set_toast("MULTI-JUMP! Continue jumping with highlighted piece", 120);
            sfx_capture();
            return 1;
        }
    }

    /* Turn finishes */
    g_ck.chain_active = 0;
    g_ck.chain_r = -1;
    g_ck.chain_c = -1;
    g_ck_sel_r = -1;
    g_ck_sel_c = -1;
    g_ck.turn = (vu_u8)(3 - side);
    ++g_ck.ply;

    if (crowned) {
        set_toast(side == 1 ? "Crimson piece crowned KING!" : "Ivory piece crowned KING!", 100);
        sfx_capture();
    } else if (s->is_cap) {
        sfx_capture();
    } else {
        sfx_move();
    }

    ck_check_terminal(record_stats);
    if (g_ck.result == RES_PLAYING && g_mode == MODE_VS_AI && g_ck.turn == 2) {
        g_ck_ai_pending = 1;
    } else {
        g_ck_ai_pending = 0;
    }
    return 1;
}

static int ck_play_full_move(const CkFullMove *m, int record_stats) {
    if (g_ck.result != RES_PLAYING || m->hops == 0) return 0;
    if (g_ck_hist_n < CK_HIST_MAX) {
        vu_memcpy(&g_ck_hist[g_ck_hist_n++], &g_ck, sizeof(CheckersState));
    }

    int side = g_ck.turn;
    int fr = m->path_r[0], fc = m->path_c[0];
    int tr = m->path_r[m->hops], tc = m->path_c[m->hops];
    vu_u8 pc = g_ck.cells[fr][fc];
    int was_man = !ck_is_king(pc);

    ck_apply_full_raw(g_ck.cells, m);
    if (m->is_cap) {
        if (side == 1) g_ck.cap_by_p1 += m->hops;
        else g_ck.cap_by_p2 += m->hops;
    }

    g_ck.chain_active = 0;
    g_ck.chain_r = -1;
    g_ck.chain_c = -1;
    g_ck.last_fr = (signed char)fr;
    g_ck.last_fc = (signed char)fc;
    g_ck.last_tr = (signed char)tr;
    g_ck.last_tc = (signed char)tc;
    g_ck_sel_r = -1;
    g_ck_sel_c = -1;
    g_ck_hint_fr = -1;
    g_ck_hint_tr = -1;

    if (m->is_cap || was_man) g_ck.no_prog = 0;
    else ++g_ck.no_prog;

    g_ck.turn = (vu_u8)(3 - side);
    ++g_ck.ply;

    if (m->is_cap && m->hops >= 2) {
        set_toast("AI executed a MULTI-JUMP chain!", 120);
        sfx_capture();
    } else if (m->is_cap) {
        sfx_capture();
    } else {
        sfx_move();
    }

    ck_check_terminal(record_stats);
    if (g_ck.result == RES_PLAYING && g_mode == MODE_VS_AI && g_ck.turn == 2) {
        g_ck_ai_pending = 1;
    } else {
        g_ck_ai_pending = 0;
    }
    return 1;
}

static int ck_undo(void) {
    if (g_ck_hist_n <= 0) return 0;
    g_ck_ai_pending = 0;
    g_ck_sel_r = -1;
    g_ck_sel_c = -1;
    g_ck_hint_fr = -1;
    g_ck_hint_tr = -1;

    if (g_mode == MODE_VS_AI) {
        int popped = 0;
        while (g_ck_hist_n > 0) {
            vu_memcpy(&g_ck, &g_ck_hist[--g_ck_hist_n], sizeof(CheckersState));
            popped = 1;
            if (g_ck.turn == 1) break;
        }
        return popped;
    }
    vu_memcpy(&g_ck, &g_ck_hist[--g_ck_hist_n], sizeof(CheckersState));
    return 1;
}

/* Checkers Positional & Endgame Evaluation */
static int ck_eval(const vu_u8 b[8][8], int side) {
    int s1 = 0, s2 = 0;
    int p1_cnt = 0, p2_cnt = 0;
    int k1_r[12], k1_c[12], k1_n = 0;
    int k2_r[12], k2_c[12], k2_n = 0;

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            vu_u8 pc = b[r][c];
            if (!pc) continue;
            int center = (r >= 2 && r <= 5 && c >= 2 && c <= 5) ? 10 : 0;
            int edge = (c == 0 || c == 7) ? 5 : 0; /* Edge men cannot be jumped */
            if (pc == CK_P1_MAN) {
                ++p1_cnt;
                int adv = (7 - r) * 4;
                int home = (r == 7) ? 12 : 0;
                s1 += 100 + adv + center + edge + home;
            } else if (pc == CK_P1_KING) {
                ++p1_cnt;
                s1 += 180 + center * 2;
                if (k1_n < 12) { k1_r[k1_n] = r; k1_c[k1_n] = c; ++k1_n; }
            } else if (pc == CK_P2_MAN) {
                ++p2_cnt;
                int adv = r * 4;
                int home = (r == 0) ? 12 : 0;
                s2 += 100 + adv + center + edge + home;
            } else if (pc == CK_P2_KING) {
                ++p2_cnt;
                s2 += 180 + center * 2;
                if (k2_n < 12) { k2_r[k2_n] = r; k2_c[k2_n] = c; ++k2_n; }
            }
        }
    }

    if (p1_cnt == 0) return (side == 1) ? -50000 : 50000;
    if (p2_cnt == 0) return (side == 2) ? -50000 : 50000;

    /* Endgame king-hunt bonus so winning side closes distance */
    if (p1_cnt + p2_cnt <= 7) {
        if (s1 > s2 + 80 && k1_n > 0) {
            int dist_sum = 0;
            for (int r = 0; r < 8; ++r) {
                for (int c = 0; c < 8; ++c) {
                    if (ck_side(b[r][c]) == 2) {
                        for (int i = 0; i < k1_n; ++i) {
                            dist_sum += ag_abs(r - k1_r[i]) + ag_abs(c - k1_c[i]);
                        }
                    }
                }
            }
            s1 += ag_max(0, 48 - dist_sum * 3);
        } else if (s2 > s1 + 80 && k2_n > 0) {
            int dist_sum = 0;
            for (int r = 0; r < 8; ++r) {
                for (int c = 0; c < 8; ++c) {
                    if (ck_side(b[r][c]) == 1) {
                        for (int i = 0; i < k2_n; ++i) {
                            dist_sum += ag_abs(r - k2_r[i]) + ag_abs(c - k2_c[i]);
                        }
                    }
                }
            }
            s2 += ag_max(0, 48 - dist_sum * 3);
        }
    }

    return (side == 1) ? (s1 - s2) : (s2 - s1);
}

static int ck_move_priority(const CkFullMove *m) {
    int p = 0;
    if (m->is_cap) p += 100 + m->hops * 50;
    if (m->promotes) p += 80;
    int tr = m->path_r[m->hops], tc = m->path_c[m->hops];
    if (tr >= 2 && tr <= 5 && tc >= 2 && tc <= 5) p += 15;
    return p;
}

static void ck_order_moves(CkFullMove moves[CK_MAX_MOVES], int n) {
    for (int i = 1; i < n; ++i) {
        CkFullMove key;
        vu_memcpy(&key, &moves[i], sizeof(CkFullMove));
        int kp = ck_move_priority(&key);
        int j = i - 1;
        while (j >= 0 && ck_move_priority(&moves[j]) < kp) {
            vu_memcpy(&moves[j + 1], &moves[j], sizeof(CkFullMove));
            --j;
        }
        vu_memcpy(&moves[j + 1], &key, sizeof(CkFullMove));
    }
}

static int ck_alphabeta(const vu_u8 b[8][8], int side, int depth, int qext,
                        int alpha, int beta, int *nodes) {
    ++(*nodes);
    CkFullMove moves[CK_MAX_MOVES];
    int n = ck_gen_full_moves(b, side, moves);
    if (n == 0) return -(50000 + depth * 50);

    if (depth <= 0) {
        /* Quiescence extension on forced captures (bounded by qext) */
        if (moves[0].is_cap && qext > 0) {
            depth = 1;
            --qext;
        } else {
            return ck_eval(b, side) + n * 3;
        }
    }

    ck_order_moves(moves, n);

    int best = -INF_SCORE;
    vu_u8 child[8][8];
    for (int i = 0; i < n; ++i) {
        vu_memcpy(child, b, 64);
        ck_apply_full_raw(child, &moves[i]);
        int sc = -ck_alphabeta(child, 3 - side, depth - 1, qext, -beta, -alpha, nodes);
        if (sc > best) best = sc;
        if (sc > alpha) alpha = sc;
        if (alpha >= beta) break;
    }
    return best;
}

static int ck_find_best_move(const vu_u8 b[8][8], int side, int depth,
                             CkFullMove *out_move, int *out_nodes) {
    CkFullMove moves[CK_MAX_MOVES];
    int n = ck_gen_full_moves(b, side, moves);
    if (n == 0) return 0;
    if (n == 1) {
        vu_memcpy(out_move, &moves[0], sizeof(CkFullMove));
        if (out_nodes) *out_nodes = 1;
        return 1;
    }
    ck_order_moves(moves, n);

    int nodes = 0;
    int best_sc = -INF_SCORE;
    int best_idx = 0;
    int alpha = -INF_SCORE, beta = INF_SCORE;
    vu_u8 child[8][8];

    for (int i = 0; i < n; ++i) {
        vu_memcpy(child, b, 64);
        ck_apply_full_raw(child, &moves[i]);
        int sc = -ck_alphabeta(child, 3 - side, depth - 1, 2, -beta, -alpha, &nodes);
        /* Tiny deterministic tie-break jitter for lively games */
        if (sc > best_sc || (sc == best_sc && (rng_next() & 3u) == 0u)) {
            best_sc = sc;
            best_idx = i;
        }
        if (sc > alpha) alpha = sc;
    }

    vu_memcpy(out_move, &moves[best_idx], sizeof(CkFullMove));
    if (out_nodes) *out_nodes = nodes;
    return 1;
}

static int ck_ai_depth_for_diff(void) {
    if (g_diff == DIFF_EASY) return 2;
    if (g_diff == DIFF_HARD) return 6;
    return 5;
}

/* =========================================================================
 *  BOARD RENDERERS (Othello, Connect Four, Checkers)
 * ========================================================================= */

static void draw_wood_frame_8x8(unsigned hi, unsigned mid, unsigned dk) {
    ag_panel(FRAME_X, FRAME_Y, FRAME_W, FRAME_H, mid, dk);
    ag_frame(FRAME_X + 1, FRAME_Y + 1, FRAME_W - 2, FRAME_H - 2, hi);
    ag_panel(BOARD8_X - 3, BOARD8_Y - 3, BOARD8_PX + 6, BOARD8_PX + 6, dk, hi);

    /* Algebraic rank/file coordinates A-H, 1-8 */
    for (int c = 0; c < 8; ++c) {
        char lbl[2] = { (char)('A' + c), 0 };
        int tx = BOARD8_X + c * BOARD8_SQ + (BOARD8_SQ - 5) / 2;
        ag_text(tx, BOARD8_Y - 12, lbl, 0xd4c3a6u);
        ag_text(tx, BOARD8_Y + BOARD8_PX + 6, lbl, 0xd4c3a6u);
    }
    for (int r = 0; r < 8; ++r) {
        char lbl[2] = { (char)('1' + r), 0 };
        int ty = BOARD8_Y + r * BOARD8_SQ + (BOARD8_SQ - 7) / 2;
        ag_text(BOARD8_X - 15, ty, lbl, 0xd4c3a6u);
        ag_text(BOARD8_X + BOARD8_PX + 9, ty, lbl, 0xd4c3a6u);
    }
}

/* ---- 1. Othello Board Renderer ---- */
static void draw_othello_board(int clicked, int mx, int my) {
    draw_wood_frame_8x8(C_WALNUT_HI, C_WALNUT_MID, C_WALNUT_DK);

    int human_can_move = (g_oth.result == RES_PLAYING && !g_oth_ai_pending &&
                          (g_mode == MODE_2P || g_oth.turn == 1));

    /* Precompute legal moves for highlighting */
    vu_u8 legal[8][8];
    vu_memset(legal, 0, sizeof(legal));
    if (g_oth.result == RES_PLAYING) {
        for (int r = 0; r < 8; ++r) {
            for (int c = 0; c < 8; ++c) {
                if (g_oth.cells[r][c] == 0 && oth_flips_for(g_oth.cells, r, c, g_oth.turn) > 0) {
                    legal[r][c] = 1;
                }
            }
        }
    }

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            int sx = BOARD8_X + c * BOARD8_SQ;
            int sy = BOARD8_Y + r * BOARD8_SQ;
            unsigned base = ((r + c) & 1) ? C_EMERALD_SQ2 : C_EMERALD_SQ1;
            ag_rect(sx, sy, BOARD8_SQ, BOARD8_SQ, base);
            ag_rect_a(sx, sy, BOARD8_SQ, 1, 0xffffffu, 22);
            ag_frame(sx, sy, BOARD8_SQ, BOARD8_SQ, C_EMERALD_LINE);

            /* Last move warm glow */
            if (r == g_oth.last_r && c == g_oth.last_c) {
                ag_rect_a(sx + 1, sy + 1, BOARD8_SQ - 2, BOARD8_SQ - 2, C_GOLD, 65);
            }
            /* Hint highlight */
            if (r == g_oth_hint_r && c == g_oth_hint_c) {
                ag_rect_a(sx + 1, sy + 1, BOARD8_SQ - 2, BOARD8_SQ - 2, AG_ACCENT, 95);
                ag_frame(sx + 1, sy + 1, BOARD8_SQ - 2, BOARD8_SQ - 2, 0xffffffu);
            }

            int cx = sx + BOARD8_SQ / 2;
            int cy = sy + BOARD8_SQ / 2;

            /* Flip flash glow ring */
            if (g_oth_flip_timer > 0 && g_oth_flip_mask[r][c]) {
                int flash_a = ag_min(170, g_oth_flip_timer * 15);
                draw_circle_alpha(cx, cy, 15, C_GOLD_HI, flash_a);
            }

            /* Draw disc (with horizontal flip animation on newly flipped squares) */
            if (g_oth.cells[r][c] != 0) {
                int disc_side = g_oth.cells[r][c];
                int scale_x = 256;
                if (g_oth_flip_timer > 0 && g_oth_flip_mask[r][c]) {
                    /* Timer counts 12 -> 1: 12..7 shows shrinking old side, 6..1 shows expanding new side */
                    if (g_oth_flip_timer > 6) {
                        disc_side = g_oth_flip_old[r][c];
                        scale_x = ((g_oth_flip_timer - 6) * 256) / 6;
                    } else {
                        scale_x = ((7 - g_oth_flip_timer) * 256) / 6;
                    }
                    scale_x = ag_clamp(scale_x, 24, 256);
                }
                draw_othello_disc(cx, cy, 13, disc_side, scale_x);

                /* Crisp center dot marking the newly placed disc */
                if (r == g_oth.last_r && c == g_oth.last_c) {
                    ag_fill_circle(cx, cy, 2, C_GOLD);
                }
            } else if (legal[r][c] && human_can_move) {
                /* Legal-move highlight ring */
                unsigned ring_c = (g_oth.turn == 1) ? 0x6ee7b7u : 0xfef08au;
                draw_circle_alpha(cx, cy, 10, ring_c, 36);
                ag_circle(cx, cy, 10, ring_c);
                ag_circle(cx, cy, 9, ag_blend(base, ring_c, 150));
                ag_fill_circle(cx, cy, 2, ring_c);
            }

            /* Keyboard cursor highlight */
            if (r == g_oth_cur_r && c == g_oth_cur_c && human_can_move) {
                ag_frame(sx + 1, sy + 1, BOARD8_SQ - 2, BOARD8_SQ - 2, AG_ACCENT);
                ag_frame(sx + 2, sy + 2, BOARD8_SQ - 4, BOARD8_SQ - 4, 0xffffffu);
            }

            /* Handle mouse click on square */
            if (clicked && human_can_move && ag_hit(mx, my, sx, sy, BOARD8_SQ, BOARD8_SQ)) {
                g_oth_cur_r = r;
                g_oth_cur_c = c;
                if (legal[r][c]) {
                    oth_play_move(r, c, 1);
                } else {
                    set_toast("Illegal square - click a glowing ring!", 80);
                    sfx_err();
                }
            }
        }
    }

    /* Classic 4 Othello star-point dots */
    static const int sp[2] = { 2, 6 };
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            int px = BOARD8_X + sp[i] * BOARD8_SQ;
            int py = BOARD8_Y + sp[j] * BOARD8_SQ;
            ag_fill_circle(px, py, 2, C_EMERALD_LINE);
        }
    }
}

/* ---- 2. Connect Four Rack Renderer ---- */
static void draw_connect4_board(int clicked, int mx, int my) {
    /* Dark studio backdrop well for rack stage */
    ag_panel(FRAME_X, FRAME_Y, FRAME_W, FRAME_H, 0x0b1120u, AG_BORDER);

    int human_can_move = (g_c4.result == RES_PLAYING && !g_c4_anim_active &&
                          !g_c4_ai_pending && (g_mode == MODE_2P || g_c4.turn == 1));

    /* Floating header preview strip above the cobalt rack (y = 34..80) */
    for (int c = 0; c < C4_COLS; ++c) {
        int cx = C4_RX + c * C4_PITCH + C4_PITCH / 2;
        int col_x = C4_RX + c * C4_PITCH;
        int can_drop = (c4_drop_row(g_c4.cells, c) >= 0);

        /* Column hover/cursor highlight beam */
        if (c == g_c4_cur_col && human_can_move) {
            ag_rect_a(col_x + 2, FRAME_Y + 4, C4_PITCH - 4, C4_RY - FRAME_Y - 4, AG_ACCENT, 34);
            /* Floating preview disc ready to drop */
            if (can_drop) {
                draw_c4_disc(cx, C4_RY - 23, 13, g_c4.turn);
                /* Tiny downward drop pointer triangle */
                ag_tri(cx - 5, C4_RY - 7, cx + 5, C4_RY - 7, cx, C4_RY - 2, AG_ACCENT);
            }
        }
        /* Hint beacon above suggested column */
        if (c == g_c4_hint_col && human_can_move) {
            ag_panel(cx - 14, FRAME_Y + 5, 28, 13, AG_WELL, AG_OK);
            ag_text(cx - 11, FRAME_Y + 8, "HINT", AG_OK);
        }
        /* Column number 1..7 */
        char num[2] = { (char)('1' + c), 0 };
        ag_text(cx - 2, FRAME_Y + 5, num,
                (c == g_c4_cur_col && human_can_move) ? 0xffffffu : AG_MUTED);
    }

    /* Step 1: Draw board well interior + settled discs + falling disc BEHIND rack front */
    ag_rect(C4_RX, C4_RY, C4_RW, C4_RH, 0x090e1au);

    /* Settled discs (except the currently falling disc's target slot) */
    for (int r = 0; r < C4_ROWS; ++r) {
        for (int c = 0; c < C4_COLS; ++c) {
            int side = g_c4.cells[r][c];
            if (!side) continue;
            if (g_c4_anim_active && r == g_c4_anim_target_r && c == g_c4_anim_col) continue;
            int cx = C4_RX + c * C4_PITCH + C4_PITCH / 2;
            int cy = C4_RY + r * C4_PITCH + C4_PITCH / 2;
            draw_c4_disc(cx, cy, 14, side);
        }
    }

    /* Smooth falling disc (rendered behind the perforated cobalt rack face!) */
    if (g_c4_anim_active) {
        int cx = C4_RX + g_c4_anim_col * C4_PITCH + C4_PITCH / 2;
        draw_c4_disc(cx, g_c4_anim_y, 14, g_c4_anim_side);
    }

    /* Step 2: Perforated Cobalt Vertical Rack Front Plate (real circular cutouts!) */
    int hole_r = 15;
    int hole_r2 = hole_r * hole_r;
    for (int y = 0; y < C4_RH; ++y) {
        int py = C4_RY + y;
        int cell_y = y % C4_PITCH;
        int dy = cell_y - C4_PITCH / 2;
        int dy2 = dy * dy;
        /* Smooth vertical molded-cobalt gradient */
        unsigned rack_col = ag_blend(0x2563ebu, 0x163280u, (y * 255) / ag_max(1, C4_RH - 1));
        unsigned *fb_row = ag_fb + py * AG_W;
        for (int x = 0; x < C4_RW; ++x) {
            int cell_x = x % C4_PITCH;
            int dx = cell_x - C4_PITCH / 2;
            int d2 = dx * dx + dy2;
            if (d2 <= hole_r2) {
                /* Inside circular hole: show underlying well or disc, add crisp rim bevel */
                if (d2 >= (hole_r - 1) * (hole_r - 1)) {
                    fb_row[C4_RX + x] = (dy < 0) ? 0x0f1f52u : 0x60a5fau;
                }
            } else {
                /* Solid cobalt rack webbing with subtle vertical rib shading */
                unsigned cpx = rack_col;
                if (cell_x == 0 || cell_x == C4_PITCH - 1) cpx = ag_blend(cpx, 0x0b163du, 90);
                else if (cell_x == 1) cpx = ag_blend(cpx, 0x93c5fdu, 45);
                fb_row[C4_RX + x] = cpx;
            }
        }
    }

    /* Rack outer molded border, sturdy cobalt side pillars & base stand */
    ag_frame(C4_RX, C4_RY, C4_RW, C4_RH, C_COBALT_HI);
    ag_rect(C4_RX + 1, C4_RY + 1, C4_RW - 2, 2, 0x93c5fdu);
    /* Left & right support legs */
    ag_grad_h(C4_RX - 10, C4_RY - 2, 10, C4_RH + 14, 0x172554u, 0x2563ebu);
    ag_frame(C4_RX - 10, C4_RY - 2, 10, C4_RH + 14, C_COBALT_HI);
    ag_grad_h(C4_RX + C4_RW, C4_RY - 2, 10, C4_RH + 14, 0x2563ebu, 0x172554u);
    ag_frame(C4_RX + C4_RW, C4_RY - 2, 10, C4_RH + 14, C_COBALT_HI);
    /* Base plinth */
    ag_grad_v(C4_RX - 16, C4_RY + C4_RH, C4_RW + 32, 13, 0x2563ebu, 0x0f1d4du);
    ag_frame(C4_RX - 16, C4_RY + C4_RH, C4_RW + 32, 13, C_COBALT_HI);

    /* Subtle column selection highlight on rack top edge */
    if (human_can_move) {
        int col_x = C4_RX + g_c4_cur_col * C4_PITCH;
        ag_rect(col_x + 2, C4_RY, C4_PITCH - 4, 3, AG_ACCENT);
    }

    /* Last dropped disc marker (subtle center dot) */
    if (g_c4.last_r >= 0 && !g_c4_anim_active && g_c4.result == RES_PLAYING) {
        int cx = C4_RX + g_c4.last_c * C4_PITCH + C4_PITCH / 2;
        int cy = C4_RY + g_c4.last_r * C4_PITCH + C4_PITCH / 2;
        ag_circle(cx, cy, 4, 0xffffffu);
    }

    /* Winning 4-in-a-row glow highlight! */
    if (g_c4.win_r0 >= 0 && !g_c4_anim_active) {
        int pulse = (ag_sin256(g_anim_tick * 12) + 256) / 2; /* 0..256 */
        int glow_a = 70 + (pulse * 80) / 256;
        for (int r = 0; r < C4_ROWS; ++r) {
            for (int c = 0; c < C4_COLS; ++c) {
                if (!g_c4.win_cells[r][c]) continue;
                int cx = C4_RX + c * C4_PITCH + C4_PITCH / 2;
                int cy = C4_RY + r * C4_PITCH + C4_PITCH / 2;
                draw_circle_alpha(cx, cy, 18, C_GOLD_HI, glow_a);
                ag_circle(cx, cy, 16, 0xffffffu);
                ag_circle(cx, cy, 15, C_GOLD_HI);
                ag_circle(cx, cy, 14, 0xffffffu);
            }
        }
        int x0 = C4_RX + g_c4.win_c0 * C4_PITCH + C4_PITCH / 2;
        int y0 = C4_RY + g_c4.win_r0 * C4_PITCH + C4_PITCH / 2;
        int x1 = C4_RX + g_c4.win_c1 * C4_PITCH + C4_PITCH / 2;
        int y1 = C4_RY + g_c4.win_r1 * C4_PITCH + C4_PITCH / 2;
        ag_thick_line(x0, y0, x1, y1, 2, 0xffffffu);
        ag_line(x0, y0, x1, y1, C_GOLD_HI);
    }

    /* Mouse click anywhere on a column (preview strip or rack column) drops disc */
    if (clicked && human_can_move &&
        ag_hit(mx, my, C4_RX, FRAME_Y + 4, C4_RW, (C4_RY + C4_RH) - (FRAME_Y + 4))) {
        int col = (mx - C4_RX) / C4_PITCH;
        if (col >= 0 && col < C4_COLS) {
            g_c4_cur_col = col;
            if (!c4_play_col(col, 1, 1)) {
                set_toast("Column is full - choose another column!", 80);
                sfx_err();
            }
        }
    }
}

/* ---- 3. Checkers Board Renderer ---- */
static void draw_checkers_board(int clicked, int mx, int my) {
    draw_wood_frame_8x8(0x7e4d30u, 0x522e1au, 0x2c170cu);

    int human_can_move = (g_ck.result == RES_PLAYING && !g_ck_ai_pending &&
                          (g_mode == MODE_2P || g_ck.turn == 1));

    CkStep legal[CK_MAX_STEPS];
    int legal_n = (g_ck.result == RES_PLAYING) ? ck_gen_single_steps(&g_ck, legal) : 0;
    int forced_cap = (legal_n > 0 && legal[0].is_cap);

    /* Collect movable pieces and destinations for the currently selected piece */
    vu_u8 must_move[8][8];
    vu_u8 dest_type[8][8]; /* 1 = quiet dest, 2 = capture dest */
    vu_memset(must_move, 0, sizeof(must_move));
    vu_memset(dest_type, 0, sizeof(dest_type));

    for (int i = 0; i < legal_n; ++i) {
        must_move[legal[i].fr][legal[i].fc] = 1;
        if (legal[i].fr == g_ck_sel_r && legal[i].fc == g_ck_sel_c) {
            dest_type[legal[i].tr][legal[i].tc] = legal[i].is_cap ? 2 : 1;
        }
    }

    for (int r = 0; r < 8; ++r) {
        for (int c = 0; c < 8; ++c) {
            int sx = BOARD8_X + c * BOARD8_SQ;
            int sy = BOARD8_Y + r * BOARD8_SQ;
            int is_dark = ((r + c) & 1);
            unsigned base = is_dark ? C_WOOD_SQ : C_MAPLE_SQ;
            unsigned grain = is_dark ? C_WOOD_GRAIN : C_MAPLE_GRAIN;

            ag_rect(sx, sy, BOARD8_SQ, BOARD8_SQ, base);
            /* Subtle horizontal wood grain streaks */
            for (int gy = 4; gy < BOARD8_SQ; gy += 7) {
                ag_rect(sx, sy + gy, BOARD8_SQ, 1, grain);
            }
            ag_rect_a(sx, sy, BOARD8_SQ, 1, 0xffffffu, is_dark ? 16 : 36);

            /* Last move golden wash */
            if ((r == g_ck.last_fr && c == g_ck.last_fc) ||
                (r == g_ck.last_tr && c == g_ck.last_tc)) {
                ag_rect_a(sx, sy, BOARD8_SQ, BOARD8_SQ, C_GOLD, 72);
            }

            /* Hint highlight */
            if (r == g_ck_hint_fr && c == g_ck_hint_fc) {
                ag_rect_a(sx, sy, BOARD8_SQ, BOARD8_SQ, AG_OK, 80);
                ag_frame(sx + 1, sy + 1, BOARD8_SQ - 2, BOARD8_SQ - 2, AG_OK);
            } else if (r == g_ck_hint_tr && c == g_ck_hint_tc) {
                ag_rect_a(sx, sy, BOARD8_SQ, BOARD8_SQ, AG_ACCENT, 95);
                ag_frame(sx + 1, sy + 1, BOARD8_SQ - 2, BOARD8_SQ - 2, 0xffffffu);
            }

            /* Selected piece highlight */
            if (r == g_ck_sel_r && c == g_ck_sel_c) {
                ag_rect_a(sx, sy, BOARD8_SQ, BOARD8_SQ, AG_ACCENT, 95);
                ag_frame(sx + 1, sy + 1, BOARD8_SQ - 2, BOARD8_SQ - 2, 0xffffffu);
            }

            int cx = sx + BOARD8_SQ / 2;
            int cy = sy + BOARD8_SQ / 2;

            /* Forced-capture beacon ring around pieces that must jump */
            if (human_can_move && forced_cap && must_move[r][c] &&
                !(r == g_ck_sel_r && c == g_ck_sel_c)) {
                ag_frame(sx + 1, sy + 1, BOARD8_SQ - 2, BOARD8_SQ - 2, C_GOLD_HI);
            }

            /* Draw checker piece */
            vu_u8 pc = g_ck.cells[r][c];
            if (pc) {
                draw_checker_piece(cx, cy, 12, ck_side(pc), ck_is_king(pc));
            }

            /* Legal destination dots / jump target rings */
            if (dest_type[r][c] == 1) {
                ag_fill_circle(cx, cy, 6, 0x0b1220u);
                ag_fill_circle(cx, cy, 4, AG_ACCENT);
                ag_px(cx - 1, cy - 1, 0xffffffu);
            } else if (dest_type[r][c] == 2) {
                draw_circle_alpha(cx, cy, 11, C_GOLD, 65);
                ag_circle(cx, cy, 11, C_GOLD_HI);
                ag_circle(cx, cy, 10, C_GOLD);
                ag_fill_circle(cx, cy, 4, C_GOLD_HI);
            }

            /* Keyboard cursor frame */
            if (r == g_ck_cur_r && c == g_ck_cur_c && human_can_move) {
                ag_frame(sx, sy, BOARD8_SQ, BOARD8_SQ, AG_ACCENT);
                ag_frame(sx + 1, sy + 1, BOARD8_SQ - 2, BOARD8_SQ - 2, 0xffffffu);
            }

            /* Mouse click interaction */
            if (clicked && human_can_move && ag_hit(mx, my, sx, sy, BOARD8_SQ, BOARD8_SQ)) {
                g_ck_cur_r = r;
                g_ck_cur_c = c;

                /* 1. If clicked square is a legal destination for selected piece, execute step */
                int played = 0;
                if (g_ck_sel_r >= 0) {
                    for (int i = 0; i < legal_n; ++i) {
                        if (legal[i].fr == g_ck_sel_r && legal[i].fc == g_ck_sel_c &&
                            legal[i].tr == r && legal[i].tc == c) {
                            ck_play_step(&legal[i], 1);
                            played = 1;
                            break;
                        }
                    }
                }
                /* 2. Otherwise select/toggle clicked friendly piece (if not locked in multi-jump) */
                if (!played && !g_ck.chain_active) {
                    if (r == g_ck_sel_r && c == g_ck_sel_c) {
                        g_ck_sel_r = -1;
                        g_ck_sel_c = -1;
                    } else if (ck_side(g_ck.cells[r][c]) == g_ck.turn) {
                        if (must_move[r][c]) {
                            g_ck_sel_r = r;
                            g_ck_sel_c = c;
                        } else if (forced_cap) {
                            set_toast("Forced capture! Select a gold-framed jumping piece", 110);
                            sfx_err();
                        } else {
                            set_toast("That piece has no legal moves", 80);
                            sfx_err();
                        }
                    } else {
                        g_ck_sel_r = -1;
                        g_ck_sel_c = -1;
                    }
                }
            }
        }
    }

    /* Hint trajectory line if active */
    if (g_ck_hint_fr >= 0 && g_ck_hint_tr >= 0) {
        int x0 = BOARD8_X + g_ck_hint_fc * BOARD8_SQ + BOARD8_SQ / 2;
        int y0 = BOARD8_Y + g_ck_hint_fr * BOARD8_SQ + BOARD8_SQ / 2;
        int x1 = BOARD8_X + g_ck_hint_tc * BOARD8_SQ + BOARD8_SQ / 2;
        int y1 = BOARD8_Y + g_ck_hint_tr * BOARD8_SQ + BOARD8_SQ / 2;
        ag_line(x0, y0, x1, y1, AG_OK);
        ag_fill_circle(x1, y1, 4, AG_ACCENT);
    }
}

/* =========================================================================
 *  STUDIO ACTIONS (Hint, Undo, New Game, Mode Switch, AI Turn)
 * ========================================================================= */

static void action_new_game(void) {
    if (g_active_game == GAME_OTHELLO) {
        oth_new_game();
        set_toast("Started new Othello / Reversi game (Black moves first)", 90);
    } else if (g_active_game == GAME_CONNECT4) {
        c4_new_game();
        set_toast("Started new Connect Four game (Red drops first)", 90);
    } else {
        ck_new_game();
        set_toast("Started new Checkers game (Crimson moves first)", 90);
    }
}

static void action_undo(void) {
    int ok = 0;
    if (g_active_game == GAME_OTHELLO) ok = oth_undo();
    else if (g_active_game == GAME_CONNECT4) ok = c4_undo();
    else ok = ck_undo();
    set_toast(ok ? "Move undone" : "Nothing to undo", 75);
}

static void action_hint(void) {
    if (g_active_game == GAME_OTHELLO) {
        if (g_oth.result != RES_PLAYING || g_oth_ai_pending) return;
        int hr = -1, hc = -1, nodes = 0;
        if (oth_find_best_move(g_oth.cells, g_oth.turn, 4, &hr, &hc, &nodes)) {
            g_oth_hint_r = hr;
            g_oth_hint_c = hc;
            g_oth_cur_r = hr;
            g_oth_cur_c = hc;
            char msg[64];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "AI Hint: Play ");
            str_cat_ch(msg, (int)sizeof(msg), (char)('A' + hc));
            str_cat_ch(msg, (int)sizeof(msg), (char)('1' + hr));
            str_cat(msg, (int)sizeof(msg), " (4-ply)");
            set_toast(msg, 120);
        }
    } else if (g_active_game == GAME_CONNECT4) {
        if (g_c4.result != RES_PLAYING || g_c4_ai_pending || g_c4_anim_active) return;
        int nodes = 0;
        int col = c4_find_best_col(g_c4.cells, g_c4.turn, 5, &nodes);
        if (col >= 0) {
            g_c4_hint_col = col;
            g_c4_cur_col = col;
            char msg[64];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "AI Hint: Drop in Column ");
            str_cat_int(msg, (int)sizeof(msg), col + 1);
            str_cat(msg, (int)sizeof(msg), " (5-ply)");
            set_toast(msg, 120);
        }
    } else {
        if (g_ck.result != RES_PLAYING || g_ck_ai_pending) return;
        if (g_ck.chain_active) {
            CkStep steps[4];
            int n = ck_piece_jumps(g_ck.cells, g_ck.chain_r, g_ck.chain_c, steps, 4);
            if (n > 0) {
                g_ck_hint_fr = steps[0].fr; g_ck_hint_fc = steps[0].fc;
                g_ck_hint_tr = steps[0].tr; g_ck_hint_tc = steps[0].tc;
                set_toast("AI Hint: Complete the highlighted multi-jump!", 120);
            }
            return;
        }
        CkFullMove best;
        int nodes = 0;
        if (ck_find_best_move(g_ck.cells, g_ck.turn, 4, &best, &nodes)) {
            g_ck_hint_fr = best.path_r[0];
            g_ck_hint_fc = best.path_c[0];
            g_ck_hint_tr = best.path_r[1];
            g_ck_hint_tc = best.path_c[1];
            g_ck_sel_r = best.path_r[0];
            g_ck_sel_c = best.path_c[0];
            char msg[64];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "AI Hint: ");
            str_cat_ch(msg, (int)sizeof(msg), (char)('A' + best.path_c[0]));
            str_cat_ch(msg, (int)sizeof(msg), (char)('1' + best.path_r[0]));
            str_cat(msg, (int)sizeof(msg), " -> ");
            str_cat_ch(msg, (int)sizeof(msg), (char)('A' + best.path_c[1]));
            str_cat_ch(msg, (int)sizeof(msg), (char)('1' + best.path_r[1]));
            set_toast(msg, 120);
        }
    }
}

static void action_toggle_mode(void) {
    g_mode = (g_mode == MODE_VS_AI) ? MODE_2P : MODE_VS_AI;
    g_oth_ai_pending = (g_mode == MODE_VS_AI && g_oth.result == RES_PLAYING && g_oth.turn == 2);
    g_c4_ai_pending  = (g_mode == MODE_VS_AI && g_c4.result  == RES_PLAYING && g_c4.turn  == 2);
    g_ck_ai_pending  = (g_mode == MODE_VS_AI && g_ck.result  == RES_PLAYING && g_ck.turn  == 2);
    set_toast(g_mode == MODE_VS_AI ? "Mode: Player 1 vs Minimax AI"
                                   : "Mode: Local 2-Player Hotseat", 100);
}

static void action_cycle_diff(void) {
    g_diff = (g_diff + 1) % 3;
    g_mode = MODE_VS_AI;
    set_toast(g_diff == DIFF_EASY   ? "AI Level: Easy (2-ply)"
            : (g_diff == DIFF_NORMAL ? "AI Level: Club (4/5-ply Alpha-Beta)"
                                     : "AI Level: Master (5/6-ply Alpha-Beta)"), 110);
}

static void run_pending_ai_if_ready(void) {
    if (g_mode != MODE_VS_AI) return;

    if (g_active_game == GAME_OTHELLO && g_oth_ai_pending && g_oth_flip_timer == 0) {
        g_oth_ai_pending = 0;
        if (g_oth.result == RES_PLAYING && g_oth.turn == 2) {
            int br = -1, bc = -1, nodes = 0;
            if (oth_find_best_move(g_oth.cells, 2, oth_ai_depth_for_diff(), &br, &bc, &nodes)) {
                g_oth_ai_nodes = nodes;
                oth_play_move(br, bc, 1);
            }
        }
    } else if (g_active_game == GAME_CONNECT4 && g_c4_ai_pending && !g_c4_anim_active) {
        g_c4_ai_pending = 0;
        if (g_c4.result == RES_PLAYING && g_c4.turn == 2) {
            int nodes = 0;
            int col = c4_find_best_col(g_c4.cells, 2, c4_ai_depth_for_diff(), &nodes);
            if (col >= 0) {
                g_c4_ai_nodes = nodes;
                c4_play_col(col, 1, 1);
            }
        }
    } else if (g_active_game == GAME_CHECKERS && g_ck_ai_pending) {
        g_ck_ai_pending = 0;
        if (g_ck.result == RES_PLAYING && g_ck.turn == 2) {
            CkFullMove best;
            int nodes = 0;
            if (ck_find_best_move(g_ck.cells, 2, ck_ai_depth_for_diff(), &best, &nodes)) {
                g_ck_ai_nodes = nodes;
                ck_play_full_move(&best, 1);
            }
        }
    }
}

/* =========================================================================
 *  STUDIO CHROME: TOP TABS, RIGHT SIDEBAR & STATUS BAR
 * ========================================================================= */

static void draw_topbar(int clicked, int mx, int my) {
    ag_grad_h(0, 0, AG_W, 24, C_BG_TOP, C_BG_BOT);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, AG_ACCENT);
    ag_text(14, 8, "VibeBoard", AG_TEXT);

    /* 3 Top Game Switcher Tabs */
    if (ag_button(78, 3, 86, 18, "1:Othello", g_active_game == GAME_OTHELLO,
                  C_EMERALD, clicked, mx, my)) {
        g_active_game = GAME_OTHELLO;
        set_toast("Game 1: Othello / Reversi (4-ply Alpha-Beta AI)", 90);
    }
    if (ag_button(168, 3, 94, 18, "2:Connect 4", g_active_game == GAME_CONNECT4,
                  AG_ACCENT, clicked, mx, my)) {
        g_active_game = GAME_CONNECT4;
        set_toast("Game 2: Connect Four (5-ply Alpha-Beta AI)", 90);
    }
    if (ag_button(266, 3, 92, 18, "3:Checkers", g_active_game == GAME_CHECKERS,
                  C_GOLD, clicked, mx, my)) {
        g_active_game = GAME_CHECKERS;
        set_toast("Game 3: Checkers / Draughts (Forced-Capture AI)", 90);
    }

    /* Mode summary pill */
    const char *mpill = (g_mode == MODE_VS_AI)
        ? (g_diff == DIFF_EASY ? "vs AI: Easy" : (g_diff == DIFF_HARD ? "vs AI: Hard" : "vs AI: Club"))
        : "2P Hotseat";
    ag_panel(368, 4, 126, 16, AG_WELL, AG_BORDER);
    ag_text_clip(376, 8, 114, mpill, g_mode == MODE_VS_AI ? AG_ACCENT : C_GOLD);

    if (ag_button(500, 3, 66, 18, "BMP [S]", 0, AG_OK, clicked, mx, my)) {
        g_want_bmp = 1;
    }
    if (ag_button(570, 3, 62, 18, "Quit [Q]", 0, AG_DANGER, clicked, mx, my)) {
        g_want_quit = 1;
    }
}

static void draw_sidebar(int clicked, int mx, int my) {
    ag_panel(SIDE_X, SIDE_Y, SIDE_W, SIDE_H, AG_PANEL, AG_BORDER);

    /* ---- 1. Turn & Status Banner (y = 32..80, h = 48) ---- */
    const char *title = "";
    char sub[64];
    sub[0] = 0;
    unsigned accent = AG_ACCENT;
    int icon_side = 1;
    int icon_king = 0;

    if (g_active_game == GAME_OTHELLO) {
        int bk = 0, wh = 0;
        oth_count_discs(g_oth.cells, &bk, &wh);
        int lm = (g_oth.result == RES_PLAYING) ? oth_count_moves(g_oth.cells, g_oth.turn) : 0;
        icon_side = (g_oth.result == RES_P2_WIN) ? 2 : (g_oth.result == RES_P1_WIN ? 1 : g_oth.turn);

        if (g_oth_ai_pending) {
            title = "WHITE AI THINKING...";
            ag_scpy(sub, "4-ply Mobility + Corner Alpha-Beta", (int)sizeof(sub));
            accent = AG_ACCENT2;
        } else if (g_oth.result == RES_P1_WIN) {
            title = "BLACK WINS OTHELLO!";
            str_cat(sub, (int)sizeof(sub), "Final Score: ");
            str_cat_int(sub, (int)sizeof(sub), bk);
            str_cat(sub, (int)sizeof(sub), " - ");
            str_cat_int(sub, (int)sizeof(sub), wh);
            accent = AG_OK;
        } else if (g_oth.result == RES_P2_WIN) {
            title = (g_mode == MODE_VS_AI) ? "AI (WHITE) WINS!" : "WHITE WINS OTHELLO!";
            str_cat(sub, (int)sizeof(sub), "Final Score: ");
            str_cat_int(sub, (int)sizeof(sub), bk);
            str_cat(sub, (int)sizeof(sub), " - ");
            str_cat_int(sub, (int)sizeof(sub), wh);
            accent = AG_DANGER;
        } else if (g_oth.result == RES_DRAW) {
            title = "OTHELLO DRAW!";
            ag_scpy(sub, "Tied 32 - 32! Start New Game.", (int)sizeof(sub));
            accent = C_GOLD;
        } else {
            title = (g_oth.turn == 1) ? "BLACK TO MOVE" : "WHITE TO MOVE";
            if (g_oth.last_passed) {
                str_cat(sub, (int)sizeof(sub), g_oth.last_passed == 1 ? "Black passed! " : "White passed! ");
            }
            str_cat_int(sub, (int)sizeof(sub), lm);
            str_cat(sub, (int)sizeof(sub), " legal move");
            if (lm != 1) str_cat(sub, (int)sizeof(sub), "s");
            accent = (g_oth.turn == 1) ? C_EMERALD : AG_ACCENT;
        }
    } else if (g_active_game == GAME_CONNECT4) {
        icon_side = (g_c4.result == RES_P2_WIN) ? 2 : (g_c4.result == RES_P1_WIN ? 1 : g_c4.turn);
        if (g_c4_ai_pending && !g_c4_anim_active) {
            title = "GOLD AI THINKING...";
            ag_scpy(sub, "5-ply Alpha-Beta threat search", (int)sizeof(sub));
            accent = AG_ACCENT2;
        } else if (g_c4.result == RES_P1_WIN) {
            title = "RED CONNECTS FOUR!";
            ag_scpy(sub, "Victory! Click New Game or Undo", (int)sizeof(sub));
            accent = AG_OK;
        } else if (g_c4.result == RES_P2_WIN) {
            title = (g_mode == MODE_VS_AI) ? "AI (GOLD) WINS!" : "GOLD CONNECTS FOUR!";
            ag_scpy(sub, "4-in-a-row! Click New Game or Undo", (int)sizeof(sub));
            accent = AG_DANGER;
        } else if (g_c4.result == RES_DRAW) {
            title = "CONNECT FOUR DRAW!";
            ag_scpy(sub, "All 42 slots filled with no 4-line", (int)sizeof(sub));
            accent = C_GOLD;
        } else {
            title = (g_c4.turn == 1) ? "RED TO DROP" : "GOLD TO DROP";
            str_cat(sub, (int)sizeof(sub), "Click col or press 1-7 + Enter");
            accent = (g_c4.turn == 1) ? C_CRIMSON : C_GOLD;
        }
    } else {
        icon_side = (g_ck.result == RES_P2_WIN) ? 2 : (g_ck.result == RES_P1_WIN ? 1 : g_ck.turn);
        icon_king = (g_ck.result == RES_P1_WIN || g_ck.result == RES_P2_WIN);
        CkStep tmp_s[CK_MAX_STEPS];
        int ln = (g_ck.result == RES_PLAYING) ? ck_gen_single_steps(&g_ck, tmp_s) : 0;
        int fcap = (ln > 0 && tmp_s[0].is_cap);

        if (g_ck_ai_pending) {
            title = "IVORY AI THINKING...";
            ag_scpy(sub, "5-ply Minimax + Capture Search", (int)sizeof(sub));
            accent = AG_ACCENT2;
        } else if (g_ck.result == RES_P1_WIN) {
            title = "CRIMSON WINS CHECKERS!";
            ag_scpy(sub, "All Ivory pieces captured/blocked", (int)sizeof(sub));
            accent = AG_OK;
        } else if (g_ck.result == RES_P2_WIN) {
            title = (g_mode == MODE_VS_AI) ? "AI (IVORY) WINS!" : "IVORY WINS CHECKERS!";
            ag_scpy(sub, "Crimson out of moves or pieces", (int)sizeof(sub));
            accent = AG_DANGER;
        } else if (g_ck.result == RES_DRAW) {
            title = "CHECKERS DRAW!";
            ag_scpy(sub, "40-move no-progress draw", (int)sizeof(sub));
            accent = C_GOLD;
        } else if (g_ck.chain_active) {
            title = "MULTI-JUMP CHAIN!";
            ag_scpy(sub, "Continue jumping with active piece", (int)sizeof(sub));
            accent = C_GOLD;
        } else {
            title = (g_ck.turn == 1) ? "CRIMSON TO MOVE" : "IVORY TO MOVE";
            if (fcap) {
                ag_scpy(sub, "FORCED CAPTURE active! Jump now", (int)sizeof(sub));
                accent = C_GOLD;
            } else {
                str_cat_int(sub, (int)sizeof(sub), ln);
                str_cat(sub, (int)sizeof(sub), " legal move");
                if (ln != 1) str_cat(sub, (int)sizeof(sub), "s");
                accent = (g_ck.turn == 1) ? C_CK_RED : AG_ACCENT;
            }
        }
    }

    ag_panel(SIDE_X + 6, SIDE_Y + 6, SIDE_W - 12, 46, AG_WELL, accent);
    ag_rect(SIDE_X + 7, SIDE_Y + 7, 4, 44, accent);
    if (g_active_game == GAME_OTHELLO) {
        draw_othello_disc(SIDE_X + 27, SIDE_Y + 29, 10, icon_side, 256);
    } else if (g_active_game == GAME_CONNECT4) {
        draw_c4_disc(SIDE_X + 27, SIDE_Y + 29, 10, icon_side);
    } else {
        draw_checker_piece(SIDE_X + 27, SIDE_Y + 28, 10, icon_side, icon_king);
    }
    ag_text_clip(SIDE_X + 44, SIDE_Y + 15, SIDE_W - 56, title, AG_TEXT);
    ag_text_clip(SIDE_X + 44, SIDE_Y + 31, SIDE_W - 56, sub, AG_MUTED);

    /* ---- 2. Live Game Telemetry / Disc Count Bar (y = 84..152, h = 68) ---- */
    int ty = SIDE_Y + 56;
    ag_panel(SIDE_X + 6, ty, SIDE_W - 12, 68, AG_WELL, AG_BORDER);

    if (g_active_game == GAME_OTHELLO) {
        int bk = 0, wh = 0;
        oth_count_discs(g_oth.cells, &bk, &wh);
        int tot = bk + wh;
        int empty = 64 - tot;

        ag_text(SIDE_X + 12, ty + 6, "LIVE DISC COUNT", C_EMERALD);
        char em_s[24];
        em_s[0] = 0;
        str_cat(em_s, (int)sizeof(em_s), "Empty: ");
        str_cat_int(em_s, (int)sizeof(em_s), empty);
        ag_text(SIDE_X + SIDE_W - 12 - ag_slen(em_s) * 6, ty + 6, em_s, AG_MUTED);

        /* Black vs White score row */
        draw_othello_disc(SIDE_X + 22, ty + 27, 7, 1, 256);
        char s1[24]; s1[0] = 0;
        str_cat(s1, (int)sizeof(s1), "Black: ");
        str_cat_int(s1, (int)sizeof(s1), bk);
        ag_text(SIDE_X + 34, ty + 24, s1, AG_TEXT);

        draw_othello_disc(SIDE_X + 156, ty + 27, 7, 2, 256);
        char s2[24]; s2[0] = 0;
        str_cat(s2, (int)sizeof(s2), g_mode == MODE_VS_AI ? "AI: " : "White: ");
        str_cat_int(s2, (int)sizeof(s2), wh);
        ag_text(SIDE_X + 168, ty + 24, s2, AG_TEXT);

        /* Live proportional Disc Count Bar */
        int bx = SIDE_X + 12, by = ty + 42, bw = SIDE_W - 24, bh = 16;
        ag_panel(bx, by, bw, bh, 0x090d16u, AG_BORDER2);
        int bk_w = (tot > 0) ? ((bk * (bw - 2)) / tot) : ((bw - 2) / 2);
        if (bk_w > 0) ag_grad_v(bx + 1, by + 1, bk_w, bh - 2, 0x334155u, 0x0f172au);
        if (bk_w < bw - 2) ag_grad_v(bx + 1 + bk_w, by + 1, (bw - 2) - bk_w, bh - 2, 0xf8fafcu, 0xcbd5e1u);
        /* Center 50% marker notch */
        ag_rect(bx + bw / 2, by, 1, bh, C_GOLD);
        /* Percentage / diff overlay */
        char diff_s[16]; diff_s[0] = 0;
        if (bk > wh) { str_cat(diff_s, (int)sizeof(diff_s), "+"); str_cat_int(diff_s, (int)sizeof(diff_s), bk - wh); }
        else if (wh > bk) { str_cat(diff_s, (int)sizeof(diff_s), "-"); str_cat_int(diff_s, (int)sizeof(diff_s), wh - bk); }
        else ag_scpy(diff_s, "EVEN", (int)sizeof(diff_s));
        ag_text(bx + 4, by + 5, diff_s, bk >= wh ? C_EMERALD : AG_DANGER);
    } else if (g_active_game == GAME_CONNECT4) {
        int r_cnt = 0, g_cnt = 0;
        for (int r = 0; r < C4_ROWS; ++r) {
            for (int c = 0; c < C4_COLS; ++c) {
                if (g_c4.cells[r][c] == 1) ++r_cnt;
                else if (g_c4.cells[r][c] == 2) ++g_cnt;
            }
        }
        ag_text(SIDE_X + 12, ty + 6, "RACK TELEMETRY", AG_ACCENT);
        char pl[24]; pl[0] = 0;
        str_cat(pl, (int)sizeof(pl), "Discs: ");
        str_cat_int(pl, (int)sizeof(pl), g_c4.ply);
        str_cat(pl, (int)sizeof(pl), "/42");
        ag_text(SIDE_X + SIDE_W - 12 - ag_slen(pl) * 6, ty + 6, pl, AG_MUTED);

        draw_c4_disc(SIDE_X + 22, ty + 27, 7, 1);
        char s1[24]; s1[0] = 0;
        str_cat(s1, (int)sizeof(s1), "Red: ");
        str_cat_int(s1, (int)sizeof(s1), r_cnt);
        ag_text(SIDE_X + 34, ty + 24, s1, AG_TEXT);

        draw_c4_disc(SIDE_X + 156, ty + 27, 7, 2);
        char s2[24]; s2[0] = 0;
        str_cat(s2, (int)sizeof(s2), g_mode == MODE_VS_AI ? "AI Gold: " : "Gold: ");
        str_cat_int(s2, (int)sizeof(s2), g_cnt);
        ag_text(SIDE_X + 168, ty + 24, s2, AG_TEXT);

        /* Column fill meter (7 mini bars) */
        int bx = SIDE_X + 14, by = ty + 42;
        ag_text(bx, by + 5, "Col Fill:", AG_MUTED);
        for (int c = 0; c < C4_COLS; ++c) {
            int filled = 0;
            for (int r = 0; r < C4_ROWS; ++r) if (g_c4.cells[r][c]) ++filled;
            int mx_b = bx + 62 + c * 28;
            ag_panel(mx_b, by + 1, 22, 16, 0x090d16u, c == g_c4_cur_col ? AG_ACCENT : AG_BORDER);
            int fh = (filled * 12) / C4_ROWS;
            if (fh > 0) {
                unsigned fc = (filled == C4_ROWS) ? AG_DANGER : C_COBALT_HI;
                ag_rect(mx_b + 2, by + 15 - fh, 18, fh, fc);
            }
            char cn[2] = { (char)('1' + c), 0 };
            ag_text(mx_b + 8, by + 5, cn, AG_TEXT);
        }
    } else {
        int m1, k1, m2, k2;
        ck_count_pieces(g_ck.cells, &m1, &k1, &m2, &k2);
        ag_text(SIDE_X + 12, ty + 6, "ARMY & KINGS", C_GOLD);
        char pl[24]; pl[0] = 0;
        str_cat(pl, (int)sizeof(pl), "Ply: ");
        str_cat_int(pl, (int)sizeof(pl), g_ck.ply);
        ag_text(SIDE_X + SIDE_W - 12 - ag_slen(pl) * 6, ty + 6, pl, AG_MUTED);

        draw_checker_piece(SIDE_X + 22, ty + 29, 7, 1, k1 > 0);
        char s1[32]; s1[0] = 0;
        str_cat(s1, (int)sizeof(s1), "Crimson: ");
        str_cat_int(s1, (int)sizeof(s1), m1 + k1);
        str_cat(s1, (int)sizeof(s1), " (");
        str_cat_int(s1, (int)sizeof(s1), k1);
        str_cat(s1, (int)sizeof(s1), "K)");
        ag_text(SIDE_X + 34, ty + 25, s1, AG_TEXT);

        draw_checker_piece(SIDE_X + 22, ty + 50, 7, 2, k2 > 0);
        char s2[32]; s2[0] = 0;
        str_cat(s2, (int)sizeof(s2), g_mode == MODE_VS_AI ? "AI Ivory: " : "Ivory: ");
        str_cat_int(s2, (int)sizeof(s2), m2 + k2);
        str_cat(s2, (int)sizeof(s2), " (");
        str_cat_int(s2, (int)sizeof(s2), k2);
        str_cat(s2, (int)sizeof(s2), "K)");
        ag_text(SIDE_X + 34, ty + 47, s2, AG_TEXT);

        /* Captured tally on right */
        char cp1[16]; cp1[0] = 0;
        str_cat(cp1, (int)sizeof(cp1), "Cap:");
        str_cat_int(cp1, (int)sizeof(cp1), g_ck.cap_by_p1);
        ag_text(SIDE_X + 218, ty + 25, cp1, AG_OK);

        char cp2[16]; cp2[0] = 0;
        str_cat(cp2, (int)sizeof(cp2), "Cap:");
        str_cat_int(cp2, (int)sizeof(cp2), g_ck.cap_by_p2);
        ag_text(SIDE_X + 218, ty + 47, cp2, AG_WARN);
    }

    /* ---- 3. Persistent Win/Loss Stats Table (y = 156..218, h = 62) ---- */
    int sy = ty + 72;
    ag_panel(SIDE_X + 6, sy, SIDE_W - 12, 62, AG_WELL, AG_BORDER);
    ag_rect(SIDE_X + 7, sy + 1, SIDE_W - 14, 15, AG_PANEL2);
    ag_text(SIDE_X + 12, sy + 5, "LIFETIME STATS (vs AI / 2P)", AG_ACCENT);
    ag_text(SIDE_X + SIDE_W - 58, sy + 5, g_stats_dirty ? "UNSAVED" : "SAVED",
            g_stats_dirty ? AG_WARN : AG_OK);

    static const char *gnames[3] = { "Othello", "Connect4", "Checkers" };
    int ws[3] = { g_stats.oth_w, g_stats.c4_w, g_stats.ck_w };
    int ls[3] = { g_stats.oth_l, g_stats.c4_l, g_stats.ck_l };
    int ds[3] = { g_stats.oth_d, g_stats.c4_d, g_stats.ck_d };
    int p2[3] = { g_stats.oth_2p, g_stats.c4_2p, g_stats.ck_2p };

    for (int i = 0; i < 3; ++i) {
        int ry = sy + 19 + i * 14;
        if (i == g_active_game) {
            ag_rect(SIDE_X + 8, ry - 2, SIDE_W - 16, 12, ag_blend(AG_WELL, AG_ACCENT, 45));
        }
        ag_text(SIDE_X + 12, ry, gnames[i], i == g_active_game ? 0xffffffu : AG_MUTED);
        char line[48]; line[0] = 0;
        str_cat(line, (int)sizeof(line), "W:");
        str_cat_int(line, (int)sizeof(line), ws[i]);
        str_cat(line, (int)sizeof(line), " L:");
        str_cat_int(line, (int)sizeof(line), ls[i]);
        str_cat(line, (int)sizeof(line), " D:");
        str_cat_int(line, (int)sizeof(line), ds[i]);
        str_cat(line, (int)sizeof(line), "  2P:");
        str_cat_int(line, (int)sizeof(line), p2[i]);
        ag_text(SIDE_X + 76, ry, line, i == g_active_game ? AG_TEXT : AG_MUTED);
    }

    /* ---- 4. Studio Control Buttons (y = 222..334) ---- */
    int bx0 = SIDE_X + 6;
    int r1y = sy + 66;

    /* Row 1: Mode Toggle & AI Level */
    if (ag_button(bx0, r1y, 134, 22,
                  g_mode == MODE_VS_AI ? "Mode: vs AI [M]" : "Mode: 2P [M]",
                  g_mode == MODE_VS_AI, AG_ACCENT, clicked, mx, my)) {
        action_toggle_mode();
    }
    const char *dlbl = (g_diff == DIFF_EASY) ? "AI: Easy [C]"
                     : ((g_diff == DIFF_HARD) ? "AI: Hard [C]" : "AI: Club [C]");
    if (ag_button(bx0 + 139, r1y, 135, 22, dlbl,
                  g_mode == MODE_VS_AI, AG_ACCENT2, clicked, mx, my)) {
        action_cycle_diff();
    }

    /* Row 2: Undo, New Game, Hint */
    int r2y = r1y + 26;
    if (ag_button(bx0, r2y, 88, 22, "Undo [U]", 0, C_GOLD, clicked, mx, my)) {
        action_undo();
    }
    if (ag_button(bx0 + 93, r2y, 92, 22, "New [N]", 0, AG_OK, clicked, mx, my)) {
        action_new_game();
    }
    if (ag_button(bx0 + 190, r2y, 84, 22, "Hint [H]", 0, AG_ACCENT, clicked, mx, my)) {
        action_hint();
    }

    /* Row 3: Audio SFX toggle & Save Stats */
    int r3y = r2y + 26;
    if (ag_button(bx0, r3y, 134, 20,
                  g_sound_on ? "Audio SFX: ON" : "Audio SFX: OFF",
                  g_sound_on, C_EMERALD, clicked, mx, my)) {
        g_sound_on ^= 1;
        set_toast(g_sound_on ? "Audio SFX enabled" : "Audio SFX muted", 80);
    }
    if (ag_button(bx0 + 139, r3y, 135, 20, "Save Stats", g_stats_dirty, AG_OK, clicked, mx, my)) {
        char spath[64];
        if (stats_save_disk(spath, (int)sizeof(spath)) == 0) {
            char msg[96]; msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Saved stats -> ");
            str_cat(msg, (int)sizeof(msg), spath);
            set_toast(msg, 120);
        } else {
            set_toast("Stats save failed (check /home/user)", 100);
        }
    }

    /* Row 4: Crisp Controls Legend Card */
    int r4y = r3y + 24;
    ag_panel(bx0, r4y, SIDE_W - 12, 30, 0x0b101au, AG_BORDER);
    if (g_active_game == GAME_CONNECT4) {
        ag_text_clip(bx0 + 6, r4y + 6, SIDE_W - 22, "Click col / A,D / 1-7 + Enter", AG_TEXT);
        ag_text_clip(bx0 + 6, r4y + 18, SIDE_W - 22, "Tab:Game  S:BMP  U:Undo  N:New", AG_MUTED);
    } else {
        ag_text_clip(bx0 + 6, r4y + 6, SIDE_W - 22, "Click square / WASD + Enter", AG_TEXT);
        ag_text_clip(bx0 + 6, r4y + 18, SIDE_W - 22, "1-3:Game  Shift+S:BMP  U:Undo", AG_MUTED);
    }
}

static void render_frame(int clicked, int mx, int my) {
    ag_clear(AG_BG);
    draw_topbar(clicked, mx, my);

    if (g_active_game == GAME_OTHELLO) {
        draw_othello_board(clicked, mx, my);
    } else if (g_active_game == GAME_CONNECT4) {
        draw_connect4_board(clicked, mx, my);
    } else {
        draw_checkers_board(clicked, mx, my);
    }

    draw_sidebar(clicked, mx, my);

    /* Bottom Status Bar */
    const char *left = (g_toast_timer > 0 && g_toast[0])
        ? g_toast
        : "VibeBoard Studio  |  1-3/Tab:Games  M:Mode  H:Hint  U:Undo  N:New  Q:Quit";

    char right[40];
    right[0] = 0;
    if (g_active_game == GAME_OTHELLO) {
        str_cat(right, (int)sizeof(right), "Othello ");
        str_cat_int(right, (int)sizeof(right), oth_ai_depth_for_diff());
        str_cat(right, (int)sizeof(right), "-ply");
        if (g_oth_ai_nodes > 0) {
            str_cat(right, (int)sizeof(right), " (");
            str_cat_int(right, (int)sizeof(right), g_oth_ai_nodes);
            str_cat(right, (int)sizeof(right), "n)");
        }
    } else if (g_active_game == GAME_CONNECT4) {
        str_cat(right, (int)sizeof(right), "Connect4 ");
        str_cat_int(right, (int)sizeof(right), c4_ai_depth_for_diff());
        str_cat(right, (int)sizeof(right), "-ply");
        if (g_c4_ai_nodes > 0) {
            str_cat(right, (int)sizeof(right), " (");
            str_cat_int(right, (int)sizeof(right), g_c4_ai_nodes);
            str_cat(right, (int)sizeof(right), "n)");
        }
    } else {
        str_cat(right, (int)sizeof(right), "Checkers ");
        str_cat_int(right, (int)sizeof(right), ck_ai_depth_for_diff());
        str_cat(right, (int)sizeof(right), "-ply");
        if (g_ck_ai_nodes > 0) {
            str_cat(right, (int)sizeof(right), " (");
            str_cat_int(right, (int)sizeof(right), g_ck_ai_nodes);
            str_cat(right, (int)sizeof(right), "n)");
        }
    }
    ag_statusbar(left, right);
}

/* =========================================================================
 *  KEYBOARD INPUT HANDLER
 * ========================================================================= */

static int handle_key(int k) {
    if (k == 'q' || k == 'Q' || k == 27) {
        g_want_quit = 1;
        return 1;
    }
    if (k == '\t') {
        g_active_game = (g_active_game + 1) % 3;
        return 1;
    }
    if (k == '!' || k == '[') {
        g_active_game = (k == '!') ? GAME_OTHELLO : ((g_active_game + 2) % 3);
        return 1;
    }
    if (k == '@' || k == ']') {
        g_active_game = (k == '@') ? GAME_CONNECT4 : ((g_active_game + 1) % 3);
        return 1;
    }
    if (k == '#') {
        g_active_game = GAME_CHECKERS;
        return 1;
    }
    if (k == 'm' || k == 'M') { action_toggle_mode(); return 1; }
    if (k == 'c' || k == 'C') { action_cycle_diff(); return 1; }
    if (k == 'u' || k == 'U' || k == 'z' || k == 'Z') { action_undo(); return 1; }
    if (k == 'n' || k == 'N' || k == 'r' || k == 'R') { action_new_game(); return 1; }
    if (k == 'h' || k == 'H') { action_hint(); return 1; }
    if (k == 'b' || k == 'B' || k == 'S') {
        g_want_bmp = 1;
        return 1;
    }

    if (g_active_game == GAME_OTHELLO) {
        if (k == '1') { g_active_game = GAME_OTHELLO; return 1; }
        if (k == '2') { g_active_game = GAME_CONNECT4; return 1; }
        if (k == '3') { g_active_game = GAME_CHECKERS; return 1; }
        if (k == 'w' || k == 'W' || k == 'i' || k == 'I') { g_oth_cur_r = (g_oth_cur_r + 7) & 7; return 1; }
        if (k == 's' || k == 'k' || k == 'K') { g_oth_cur_r = (g_oth_cur_r + 1) & 7; return 1; }
        if (k == 'a' || k == 'A' || k == 'j' || k == 'J') { g_oth_cur_c = (g_oth_cur_c + 7) & 7; return 1; }
        if (k == 'd' || k == 'D' || k == 'l' || k == 'L') { g_oth_cur_c = (g_oth_cur_c + 1) & 7; return 1; }
        if (k == '\n' || k == '\r' || k == ' ') {
            if (g_oth.result == RES_PLAYING && !g_oth_ai_pending &&
                (g_mode == MODE_2P || g_oth.turn == 1)) {
                if (!oth_play_move(g_oth_cur_r, g_oth_cur_c, 1)) {
                    set_toast("Move cursor (WASD) onto a highlighted ring", 80);
                    sfx_err();
                }
            }
            return 1;
        }
    } else if (g_active_game == GAME_CONNECT4) {
        if (k == 's') { g_want_bmp = 1; return 1; }
        if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
            g_c4_cur_col = (g_c4_cur_col + C4_COLS - 1) % C4_COLS;
            return 1;
        }
        if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
            g_c4_cur_col = (g_c4_cur_col + 1) % C4_COLS;
            return 1;
        }
        if (k >= '1' && k <= '7') {
            int col = k - '1';
            if (g_c4_cur_col == col && g_c4.result == RES_PLAYING &&
                !g_c4_anim_active && !g_c4_ai_pending &&
                (g_mode == MODE_2P || g_c4.turn == 1)) {
                if (!c4_play_col(col, 1, 1)) {
                    set_toast("Column is full!", 80);
                    sfx_err();
                }
            } else {
                g_c4_cur_col = col;
            }
            return 1;
        }
        if (k == '\n' || k == '\r' || k == ' ') {
            if (g_c4.result == RES_PLAYING && !g_c4_anim_active &&
                !g_c4_ai_pending && (g_mode == MODE_2P || g_c4.turn == 1)) {
                if (!c4_play_col(g_c4_cur_col, 1, 1)) {
                    set_toast("Column is full!", 80);
                    sfx_err();
                }
            }
            return 1;
        }
    } else {
        if (k == '1') { g_active_game = GAME_OTHELLO; return 1; }
        if (k == '2') { g_active_game = GAME_CONNECT4; return 1; }
        if (k == '3') { g_active_game = GAME_CHECKERS; return 1; }
        if (k == 'w' || k == 'W' || k == 'i' || k == 'I') { g_ck_cur_r = (g_ck_cur_r + 7) & 7; return 1; }
        if (k == 's' || k == 'k' || k == 'K') { g_ck_cur_r = (g_ck_cur_r + 1) & 7; return 1; }
        if (k == 'a' || k == 'A' || k == 'j' || k == 'J') { g_ck_cur_c = (g_ck_cur_c + 7) & 7; return 1; }
        if (k == 'd' || k == 'D' || k == 'l' || k == 'L') { g_ck_cur_c = (g_ck_cur_c + 1) & 7; return 1; }
        if (k == '\n' || k == '\r' || k == ' ') {
            if (g_ck.result == RES_PLAYING && !g_ck_ai_pending &&
                (g_mode == MODE_2P || g_ck.turn == 1)) {
                CkStep steps[CK_MAX_STEPS];
                int n = ck_gen_single_steps(&g_ck, steps);
                int moved = 0;
                if (g_ck_sel_r >= 0) {
                    for (int i = 0; i < n; ++i) {
                        if (steps[i].fr == g_ck_sel_r && steps[i].fc == g_ck_sel_c &&
                            steps[i].tr == g_ck_cur_r && steps[i].tc == g_ck_cur_c) {
                            ck_play_step(&steps[i], 1);
                            moved = 1;
                            break;
                        }
                    }
                }
                if (!moved && !g_ck.chain_active &&
                    ck_side(g_ck.cells[g_ck_cur_r][g_ck_cur_c]) == g_ck.turn) {
                    int can = 0;
                    for (int i = 0; i < n; ++i) {
                        if (steps[i].fr == g_ck_cur_r && steps[i].fc == g_ck_cur_c) {
                            can = 1;
                            break;
                        }
                    }
                    if (can) {
                        g_ck_sel_r = g_ck_cur_r;
                        g_ck_sel_c = g_ck_cur_c;
                    } else {
                        set_toast(n > 0 && steps[0].is_cap
                                  ? "Forced capture! Select a jumping piece"
                                  : "Selected piece has no legal moves", 90);
                        sfx_err();
                    }
                }
            }
            return 1;
        }
    }
    return 0;
}

/* =========================================================================
 *  ANIMATION TICK STEPPER
 * ========================================================================= */

static int step_animations(void) {
    int dirty = 0;

    if (g_oth_flip_timer > 0) {
        --g_oth_flip_timer;
        dirty = 1;
    }

    if (g_c4_anim_active) {
        int target_y = C4_RY + g_c4_anim_target_r * C4_PITCH + C4_PITCH / 2;
        g_c4_anim_vy += 4;
        g_c4_anim_y += g_c4_anim_vy;
        if (g_c4_anim_y >= target_y) {
            g_c4_anim_y = target_y;
            if (!g_c4_anim_bounced && g_c4_anim_vy >= 12) {
                g_c4_anim_bounced = 1;
                g_c4_anim_vy = -(g_c4_anim_vy / 4);
            } else {
                g_c4_anim_active = 0;
            }
        }
        dirty = 1;
    }

    /* Gentle winning glow pulse on Connect Four */
    if (g_active_game == GAME_CONNECT4 && g_c4.win_r0 >= 0) {
        ++g_anim_tick;
        dirty = 1;
    }

    if (g_toast_timer > 0) {
        --g_toast_timer;
        if (g_toast_timer == 0) dirty = 1;
    }

    return dirty;
}

/* =========================================================================
 *  CLI --help AND COMPREHENSIVE OFFSCREEN --self-test
 * ========================================================================= */

static void print_help(void) {
    vibe_print("VibeBoard - 3-in-1 Classic Strategy Board Game Studio (640x360)\n");
    vibe_print("Usage: vibeboard [--help | --self-test]\n\n");
    vibe_print("Games (switchable via top tabs, 1-3, or Tab):\n");
    vibe_print("  1. Othello / Reversi (8x8)  - 4-ply Mobility & Corner Alpha-Beta AI\n");
    vibe_print("  2. Connect Four      (7x6)  - 5-ply Alpha-Beta AI w/ Win/Block & Center\n");
    vibe_print("  3. Checkers/Draughts (8x8)  - Forced-Capture, Multi-Jump & 5-ply AI\n\n");
    vibe_print("Controls:\n");
    vibe_print("  Click / WASD+Enter    Play on 8x8 boards (Othello & Checkers)\n");
    vibe_print("  Click / 1-7 + Enter   Select & drop discs in Connect Four\n");
    vibe_print("  1 / 2 / 3 / Tab       Switch between Othello, Connect 4, Checkers\n");
    vibe_print("  M / C                 Toggle vs AI / 2P mode; cycle AI difficulty\n");
    vibe_print("  U / N / H             Undo / New Game / AI Hint\n");
    vibe_print("  S / B                 Export studio BMP to /home/user/vibeboard.bmp\n");
    vibe_print("  Q / Esc               Save stats (/home/user/vibeboard.stats) & Quit\n");
}

static int alloc_offscreen(void) {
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

static int verify_fb_nonuniform(int x0, int y0, int w, int h) {
    unsigned first = ag_fb[y0 * AG_W + x0];
    int diff = 0;
    for (int y = 0; y < h; y += 6) {
        const unsigned *row = ag_fb + (y0 + y) * AG_W + x0;
        for (int x = 0; x < w; x += 6) {
            if (row[x] != first) ++diff;
        }
    }
    return diff >= 80;
}

static int run_self_test(void) {
    g_headless = 1;
    if (alloc_offscreen() < 0) {
        vibe_print("vibeboard: FAIL (alloc)\n");
        return 1;
    }

    g_mode = MODE_2P;
    g_diff = DIFF_NORMAL;
    stats_reset(&g_stats);

    /* ---- 1. Verify Othello: initial 4 legal moves, flipping, auto-pass & 4-ply AI ---- */
    {
        oth_new_game();
        int mr[64], mc[64];
        int n0 = oth_gen_moves(g_oth.cells, 1, mr, mc);
        if (n0 != 4) {
            vibe_print("vibeboard: FAIL (othello initial moves != 4)\n");
            return 1;
        }
        /* Play (2,3): must flip (3,3) -> 4 Black, 1 White */
        if (!oth_play_move(2, 3, 0)) {
            vibe_print("vibeboard: FAIL (othello move 2,3)\n");
            return 1;
        }
        int bk = 0, wh = 0;
        oth_count_discs(g_oth.cells, &bk, &wh);
        if (bk != 4 || wh != 1 || g_oth.cells[3][3] != 1 || g_oth.turn != 2) {
            vibe_print("vibeboard: FAIL (othello disc flip)\n");
            return 1;
        }
        /* Verify Undo restores 2-2 */
        if (!oth_undo()) {
            vibe_print("vibeboard: FAIL (othello undo)\n");
            return 1;
        }
        oth_count_discs(g_oth.cells, &bk, &wh);
        if (bk != 2 || wh != 2 || g_oth.turn != 1) {
            vibe_print("vibeboard: FAIL (othello undo state)\n");
            return 1;
        }

        /* Verify 4-ply Alpha-Beta AI selects corner when available */
        oth_new_game();
        vu_memset(g_oth.cells, 0, 64);
        g_oth.cells[0][1] = 1;
        g_oth.cells[0][2] = 2; /* White can play (0,0) corner flipping (0,1) & (1,0)! */
        g_oth.cells[1][0] = 1;
        g_oth.cells[2][0] = 2;
        g_oth.cells[3][3] = 2;
        g_oth.cells[3][4] = 1;
        g_oth.cells[4][3] = 1;
        g_oth.cells[4][4] = 2;
        g_oth.cells[3][5] = 1;
        g_oth.cells[4][5] = 2;
        g_oth.turn = 2;
        int ar = -1, ac = -1, nodes = 0;
        if (!oth_find_best_move(g_oth.cells, 2, 4, &ar, &ac, &nodes) || ar != 0 || ac != 0) {
            vibe_print("vibeboard: FAIL (othello 4-ply corner pick)\n");
            return 1;
        }

        /* Verify auto-pass when opponent has no legal moves:
         * Row 0 right edge: (0,3)=empty, (0,4)=W, (0,5)=B, (0,6)=W, (0,7)=empty.
         * Black plays (0,7) flipping (0,6) -> White has only (0,4) against wall of B on right
         * and empty on left (0 moves!), while Black can still play (0,3) -> White auto-passes! */
        oth_new_game();
        vu_memset(g_oth.cells, 0, 64);
        g_oth.cells[0][4] = 2;
        g_oth.cells[0][5] = 1;
        g_oth.cells[0][6] = 2;
        g_oth.turn = 1;
        if (!oth_play_move(0, 7, 0) || g_oth.turn != 1 || g_oth.last_passed != 2) {
            vibe_print("vibeboard: FAIL (othello auto-pass)\n");
            return 1;
        }
    }

    /* ---- 2. Verify Connect Four: 4-in-a-row detection + 5-ply AI win/block ---- */
    {
        /* Horizontal 4-in-a-row */
        c4_new_game();
        g_c4.cells[5][1] = 1; g_c4.cells[5][2] = 1;
        g_c4.cells[5][3] = 1; g_c4.cells[5][4] = 1;
        if (!c4_has_win(g_c4.cells, 1)) {
            vibe_print("vibeboard: FAIL (c4 horiz win)\n"); return 1;
        }

        /* Vertical 4-in-a-row */
        c4_new_game();
        g_c4.cells[5][3] = 2; g_c4.cells[4][3] = 2;
        g_c4.cells[3][3] = 2; g_c4.cells[2][3] = 2;
        if (!c4_has_win(g_c4.cells, 2)) {
            vibe_print("vibeboard: FAIL (c4 vert win)\n"); return 1;
        }

        /* Diagonal 4-in-a-row */
        c4_new_game();
        g_c4.cells[5][1] = 1; g_c4.cells[4][2] = 1;
        g_c4.cells[3][3] = 1; g_c4.cells[2][4] = 1;
        if (!c4_has_win(g_c4.cells, 1)) {
            vibe_print("vibeboard: FAIL (c4 diag win)\n"); return 1;
        }

        /* AI Winning-Move Pick: Gold has 3 in bottom row cols 2,3,4 -> must play col 5 or 1 */
        c4_new_game();
        g_c4.cells[5][0] = 1; /* block col 0 */
        g_c4.cells[5][1] = 1; /* block col 1 so ONLY col 5 wins! */
        g_c4.cells[5][2] = 2;
        g_c4.cells[5][3] = 2;
        g_c4.cells[5][4] = 2;
        int nodes = 0;
        int best = c4_find_best_col(g_c4.cells, 2, 5, &nodes);
        if (best != 5) {
            vibe_print("vibeboard: FAIL (c4 AI winning move)\n"); return 1;
        }

        /* AI Immediate Block Pick: Red has 3 in col 3 (rows 5,4,3) -> Gold must block col 3! */
        c4_new_game();
        g_c4.cells[5][3] = 1;
        g_c4.cells[4][3] = 1;
        g_c4.cells[3][3] = 1;
        g_c4.cells[5][0] = 2;
        g_c4.cells[5][6] = 2;
        best = c4_find_best_col(g_c4.cells, 2, 5, &nodes);
        if (best != 3) {
            vibe_print("vibeboard: FAIL (c4 AI block move)\n"); return 1;
        }

        /* Actual gameplay drop detects win & populates win_cells */
        c4_new_game();
        g_c4.cells[5][1] = 1; g_c4.cells[5][2] = 1; g_c4.cells[5][3] = 1;
        g_c4.turn = 1;
        if (!c4_play_col(4, 0, 0) || g_c4.result != RES_P1_WIN || !g_c4.win_cells[5][4]) {
            vibe_print("vibeboard: FAIL (c4 play win detection)\n"); return 1;
        }
    }

    /* ---- 3. Verify Checkers: forced capture, multi-jump chain, crowning & AI ---- */
    {
        ck_new_game();
        int m1, k1, m2, k2;
        ck_count_pieces(g_ck.cells, &m1, &k1, &m2, &k2);
        CkStep s0[CK_MAX_STEPS];
        int n0 = ck_gen_single_steps(&g_ck, s0);
        if (m1 != 12 || m2 != 12 || k1 != 0 || k2 != 0 || n0 != 7) {
            vibe_print("vibeboard: FAIL (checkers start setup)\n"); return 1;
        }

        /* Forced capture + Multi-jump chain test */
        ck_new_game();
        vu_memset(g_ck.cells, 0, 64);
        g_ck.cells[5][2] = CK_P1_MAN; /* Crimson jumper */
        g_ck.cells[5][6] = CK_P1_MAN; /* Crimson non-jumper (must be excluded by forced capture!) */
        g_ck.cells[4][3] = CK_P2_MAN; /* First Ivory victim */
        g_ck.cells[2][5] = CK_P2_MAN; /* Second Ivory victim in chain! */
        g_ck.turn = 1;

        CkStep steps[CK_MAX_STEPS];
        int sn = ck_gen_single_steps(&g_ck, steps);
        if (sn != 1 || !steps[0].is_cap || steps[0].tr != 3 || steps[0].tc != 4) {
            vibe_print("vibeboard: FAIL (checkers forced capture)\n"); return 1;
        }

        /* Also verify AI full-move generator produces complete 2-hop double-jump */
        CkFullMove fm[CK_MAX_MOVES];
        int fn = ck_gen_full_moves(g_ck.cells, 1, fm);
        if (fn != 1 || fm[0].hops != 2 || fm[0].path_r[2] != 1 || fm[0].path_c[2] != 6) {
            vibe_print("vibeboard: FAIL (checkers full multi-jump gen)\n"); return 1;
        }

        /* Execute interactive step 1 -> chain_active must trigger on (3,4) */
        if (!ck_play_step(&steps[0], 0) || !g_ck.chain_active ||
            g_ck.chain_r != 3 || g_ck.chain_c != 4 || g_ck.cells[4][3] != CK_EMPTY) {
            vibe_print("vibeboard: FAIL (checkers chain step 1)\n"); return 1;
        }
        /* Execute interactive step 2 -> completes double capture & switches turn */
        sn = ck_gen_single_steps(&g_ck, steps);
        if (sn != 1 || steps[0].tr != 1 || steps[0].tc != 6) {
            vibe_print("vibeboard: FAIL (checkers chain step 2 gen)\n"); return 1;
        }
        /* Keep an Ivory piece elsewhere so game continues */
        g_ck.cells[0][1] = CK_P2_MAN;
        if (!ck_play_step(&steps[0], 0) || g_ck.chain_active ||
            g_ck.cells[2][5] != CK_EMPTY || g_ck.cells[1][6] != CK_P1_MAN || g_ck.turn != 2) {
            vibe_print("vibeboard: FAIL (checkers chain step 2 exec)\n"); return 1;
        }

        /* King crowning & backward movement check */
        g_ck.turn = 1;
        CkStep crown_step;
        crown_step.fr = 1; crown_step.fc = 6;
        crown_step.tr = 0; crown_step.tc = 7;
        crown_step.is_cap = 0; crown_step.cap_r = 0; crown_step.cap_c = 0;
        if (!ck_play_step(&crown_step, 0) || g_ck.cells[0][7] != CK_P1_KING) {
            vibe_print("vibeboard: FAIL (checkers crowning)\n"); return 1;
        }
        /* Verify newly crowned King at (0,7) can move backward to (1,6) */
        g_ck.turn = 1;
        sn = ck_gen_single_steps(&g_ck, steps);
        int king_back = 0;
        for (int i = 0; i < sn; ++i) {
            if (steps[i].fr == 0 && steps[i].fc == 7 &&
                steps[i].tr == 1 && steps[i].tc == 6) king_back = 1;
        }
        if (!king_back) {
            vibe_print("vibeboard: FAIL (checkers king backward move)\n"); return 1;
        }

        /* Verify Checkers Minimax AI picks legal move from opening */
        ck_new_game();
        CkFullMove ai_m;
        int nodes = 0;
        if (!ck_find_best_move(g_ck.cells, 2, 4, &ai_m, &nodes) || ai_m.hops == 0) {
            vibe_print("vibeboard: FAIL (checkers AI search)\n"); return 1;
        }
    }

    /* ---- 4. Verify Stats serialization/parse round-trip ---- */
    {
        BoardStats a, b;
        stats_reset(&a);
        a.oth_w = 5; a.oth_l = 2; a.oth_d = 1; a.oth_2p = 3;
        a.c4_w = 7;  a.c4_l = 4;  a.c4_d = 0;  a.c4_2p = 2;
        a.ck_w = 3;  a.ck_l = 1;  a.ck_d = 1;  a.ck_2p = 1;
        char txt[512];
        int len = stats_serialize(&a, txt, (int)sizeof(txt));
        if (len <= 0 || !stats_parse(txt, len, &b) || vu_memcmp(&a, &b, sizeof(BoardStats)) != 0) {
            vibe_print("vibeboard: FAIL (stats roundtrip)\n"); return 1;
        }
    }

    /* ---- 5. Offscreen Render of all 3 Games + BMP Export Verification ---- */
    g_mode = MODE_VS_AI;
    g_stats.oth_w = 4; g_stats.c4_w = 6; g_stats.ck_w = 3;

    /* Render Connect Four */
    c4_new_game();
    c4_play_col(3, 0, 0); c4_play_col(2, 0, 0);
    c4_play_col(3, 0, 0); c4_play_col(4, 0, 0);
    c4_play_col(3, 0, 0); c4_play_col(2, 0, 0);
    c4_play_col(3, 0, 0); /* Red vertical 4-in-a-row win */
    g_active_game = GAME_CONNECT4;
    render_frame(0, -1, -1);
    if (!verify_fb_nonuniform(C4_RX, C4_RY, C4_RW, C4_RH)) {
        vibe_print("vibeboard: FAIL (c4 render)\n"); return 1;
    }

    /* Render Checkers */
    ck_new_game();
    g_ck.cells[0][3] = CK_P1_KING;
    g_ck_sel_r = 5; g_ck_sel_c = 2;
    g_active_game = GAME_CHECKERS;
    render_frame(0, -1, -1);
    if (!verify_fb_nonuniform(BOARD8_X, BOARD8_Y, BOARD8_PX, BOARD8_PX)) {
        vibe_print("vibeboard: FAIL (checkers render)\n"); return 1;
    }

    /* Render Othello (active screenshot for test BMP with legal-move rings visible) */
    oth_new_game();
    oth_play_move(2, 3, 0);
    oth_play_move(2, 2, 0);
    g_oth_flip_timer = 0;
    g_oth_ai_pending = 0;
    g_active_game = GAME_OTHELLO;
    set_toast("VibeBoard Self-Test Snapshot", 60);
    render_frame(0, -1, -1);
    if (!verify_fb_nonuniform(BOARD8_X, BOARD8_Y, BOARD8_PX, BOARD8_PX)) {
        vibe_print("vibeboard: FAIL (othello render)\n"); return 1;
    }

    const char *test_bmp = "/home/user/vibeboard-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibeboard: FAIL (save bmp)\n");
        return 1;
    }
    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u || ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibeboard: FAIL (verify bmp)\n");
        return 1;
    }

    vibe_print("vibeboard: OK\n");
    return 0;
}

/* =========================================================================
 *  MAIN INTERACTIVE STUDIO LOOP
 * ========================================================================= */

int main(int argc, char **argv) {
    if (argc >= 2) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibeboard: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibeboard: failed to initialize 640x360 canvas\n");
        return 1;
    }

    g_rng = (vu_u64)(unsigned long)vibe_clock_ms() ^ 0xa5a55a5a13572468ull;
    stats_load_disk();
    oth_new_game();
    c4_new_game();
    ck_new_game();
    g_active_game = GAME_OTHELLO;
    g_mode = MODE_VS_AI;
    g_diff = DIFF_NORMAL;
    set_toast("Welcome to VibeBoard! Click a glowing ring or switch games [1-3]", 160);

    int dirty = 1;
    while (!g_want_quit) {
        unsigned long t0 = (unsigned long)vibe_clock_ms();

        /* 1. Drain keyboard events */
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { g_want_quit = 1; break; }
            if (k == 0) break;
            if (handle_key((int)k)) dirty = 1;
            if (g_want_quit) break;
        }
        if (g_want_quit) break;

        /* 2. Poll mouse click */
        long clk = vibe_click();
        if (clk < 0) break;
        int clicked = (clk > 0);
        int mx = -1, my = -1;
        if (clicked) {
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            dirty = 1;
        }

        /* 3. Advance flip / falling-disc / glow animations */
        if (step_animations()) dirty = 1;

        /* 4. Render & present (re-render once after click for zero 1-frame lag) */
        if (dirty) {
            render_frame(clicked, mx, my);
            if (g_want_quit) break;
            if (clicked) {
                render_frame(0, -1, -1);
            }
            if (g_want_bmp) {
                g_want_bmp = 0;
                char bpath[64];
                if (export_studio_bmp(bpath, (int)sizeof(bpath)) >= 0) {
                    char msg[96]; msg[0] = 0;
                    str_cat(msg, (int)sizeof(msg), "Exported BMP -> ");
                    str_cat(msg, (int)sizeof(msg), bpath);
                    set_toast(msg, 120);
                } else {
                    set_toast("BMP export failed (check /home/user)", 100);
                }
                render_frame(0, -1, -1);
            }
            if (ag_present() < 0) break;
            dirty = 0;
        }

        /* 5. Execute pending AI move AFTER presenting human's move & animation */
        int ai_ready = (g_mode == MODE_VS_AI) &&
            ((g_active_game == GAME_OTHELLO  && g_oth_ai_pending && g_oth_flip_timer == 0) ||
             (g_active_game == GAME_CONNECT4 && g_c4_ai_pending  && !g_c4_anim_active) ||
             (g_active_game == GAME_CHECKERS && g_ck_ai_pending));
        if (ai_ready) {
            run_pending_ai_if_ready();
            render_frame(0, -1, -1);
            if (ag_present() < 0) break;
            dirty = (g_oth_flip_timer > 0 || g_c4_anim_active);
        }

        unsigned long dt = (unsigned long)vibe_clock_ms() - t0;
        if (dt < 20ul) vibe_sleep((unsigned)(20ul - dt));
        else vibe_sleep(0u);
    }

    if (g_stats_dirty) {
        stats_save_disk((char *)0, 0);
    }
    return 0;
}
