/* VibeSudoku - Interactive Sudoku & 10x10 Picross/Nonogram Logic Puzzle Studio
 * Native x86-64 ELF64 VibeOS application (640x360 software framebuffer).
 * Zero libc, freestanding C99/GNU11, pure integer math. */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Constants & Studio Palette
 * ========================================================================= */

#define TAB_SUDOKU   0
#define TAB_PICROSS  1

#define DIFF_EASY    0
#define DIFF_MEDIUM  1
#define DIFF_HARD    2
#define DIFF_COUNT   3

#define PIC_COUNT    4
#define PIC_EMPTY    0
#define PIC_FILL     1
#define PIC_MARK_X   2

#define PTOOL_CYCLE  0
#define PTOOL_FILL   1
#define PTOOL_MARK_X 2

/* Sudoku board geometry (exact 270x270: 9 cells x 30px) */
#define SDK_BX       18
#define SDK_BY       60
#define SDK_CELL     30
#define SDK_BW       (9 * SDK_CELL) /* 270 */
#define SDK_BH       (9 * SDK_CELL) /* 270 */

/* Picross 10x10 board geometry (210x210: 10 cells x 21px) */
#define PIC_BX       98
#define PIC_BY       114
#define PIC_CELL     21
#define PIC_BW       (10 * PIC_CELL) /* 210 */
#define PIC_BH       (10 * PIC_CELL) /* 210 */

/* Logic studio accent colors */
#define COL_CORAL        0xff6b6bu
#define COL_CORAL_BG     0x4d1f28u
#define COL_CORAL_DIM    0x8f3844u
#define COL_BOX_A        0x141b28u
#define COL_BOX_B        0x1a2335u
#define COL_PEER         0x212f49u
#define COL_SAME         0x332756u
#define COL_SEL          0x1b3d63u
#define COL_GIVEN_BG     0x111723u
#define COL_GIVEN_FG     0xf1f5f9u
#define COL_USER_FG      0x7dd3fcu
#define COL_HINT_FG      0x4ade80u
#define COL_NOTE_FG      0x8fa3bfu
#define COL_NOTE_HI      0x38bdf8u
#define COL_GRID_THIN    0x29354eu
#define COL_GRID_THICK   0x6f84a8u
#define COL_GOLD         0xfacc15u
#define COL_ROSE         0xf43f5eu
#define COL_EMERALD_BG   0x123828u

static const char *const DIFF_NAMES[DIFF_COUNT] = { "Easy", "Medium", "Hard" };
static const int DIFF_TARGET_CLUES[DIFF_COUNT]  = { 40, 32, 25 };

/* Canonical valid solved 9x9 Sudoku seed grid */
static const unsigned char BASE_SUDOKU[81] = {
    5,3,4, 6,7,8, 9,1,2,
    6,7,2, 1,9,5, 3,4,8,
    1,9,8, 3,4,2, 5,6,7,

    8,5,9, 7,6,1, 4,2,3,
    4,2,6, 8,5,3, 7,9,1,
    7,1,3, 9,2,4, 8,5,6,

    9,6,1, 5,3,7, 2,8,4,
    2,8,7, 4,1,9, 6,3,5,
    3,4,5, 2,8,6, 1,7,9
};

/* 4 Handcrafted 10x10 Pixel-Art Nonogram Puzzles */
typedef struct {
    const char *name;
    unsigned accent;
    const char *rows[10];
} PicPuzzleDef;

static const PicPuzzleDef PIC_PUZZLES[PIC_COUNT] = {
    {
        "Rocket", 0xf97316u,
        {
            "....##....",
            "...####...",
            "..######..",
            "..##..##..",
            "..######..",
            "..######..",
            ".########.",
            "###.##.###",
            "#..####..#",
            "...#..#..."
        }
    },
    {
        "Heart", 0xf43f5eu,
        {
            ".###..###.",
            "####..####",
            "##########",
            "##.#######",
            "##.#######",
            "##########",
            ".########.",
            "..######..",
            "...####...",
            "....##...."
        }
    },
    {
        "Smiley", 0xfacc15u,
        {
            "..######..",
            ".#......#.",
            "#........#",
            "#..#..#..#",
            "#..#..#..#",
            "#........#",
            "#.#....#.#",
            "#..####..#",
            ".#......#.",
            "..######.."
        }
    },
    {
        "Anchor", 0x38bdf8u,
        {
            "....##....",
            "...#..#...",
            "....##....",
            "..######..",
            "....##....",
            "....##....",
            "#...##...#",
            "##..##..##",
            ".########.",
            "...####..."
        }
    }
};

/* =========================================================================
 * Application State Structures
 * ========================================================================= */

typedef struct {
    int diff;
    unsigned char board[81];
    unsigned char given[81];
    unsigned char solution[81];
    unsigned char hinted[81];
    unsigned char check_wrong[81];
    unsigned short notes[81];
    int sel_r;
    int sel_c;
    int notes_mode;
    int hints_used;
    int mistakes;
    int solved;
    int auto_solved;
    unsigned start_ms;
    unsigned elapsed_sec;
    unsigned celebrate_until;
} SudokuState;

typedef struct {
    int puzzle_idx;
    int tool;
    unsigned char target[10][10];
    unsigned char cells[10][10];
    int row_clues[10][5];
    int row_clue_cnt[10];
    int col_clues[10][5];
    int col_clue_cnt[10];
    int target_total;
    int sel_r;
    int sel_c;
    int solved;
    int auto_solved;
    unsigned start_ms;
    unsigned elapsed_sec;
    unsigned celebrate_until;
} PicrossState;

typedef struct {
    unsigned easy_solved;
    unsigned medium_solved;
    unsigned hard_solved;
    unsigned easy_best;
    unsigned medium_best;
    unsigned hard_best;
    unsigned picross_solved;
    unsigned picross_mask;
} StudioStats;

typedef struct {
    int tab;
    unsigned rng;
    unsigned last_tick_sec;
    SudokuState sdk;
    PicrossState pic;
    StudioStats stats;
    char status[96];
} AppState;

static AppState app;

/* =========================================================================
 * Small Freestanding Helpers (PRNG, Strings, Time Formatting)
 * ========================================================================= */

static unsigned rng_next(unsigned *state) {
    unsigned x = *state;
    if (!x) x = 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static int rng_range(unsigned *state, int n) {
    if (n <= 1) return 0;
    return (int)(rng_next(state) % (unsigned)n);
}

static void sb_append(char *dst, int *pos, int cap, const char *s) {
    if (!s) return;
    while (*s && *pos < cap - 1) {
        dst[(*pos)++] = *s++;
    }
    dst[*pos] = 0;
}

static void sb_append_u(char *dst, int *pos, int cap, unsigned v) {
    char tmp[16];
    ag_int_str(tmp, (long)v);
    sb_append(dst, pos, cap, tmp);
}

static void sb_append_2d(char *dst, int *pos, int cap, unsigned v) {
    if (v > 99u) v = 99u;
    if (*pos < cap - 1) dst[(*pos)++] = (char)('0' + (v / 10u));
    if (*pos < cap - 1) dst[(*pos)++] = (char)('0' + (v % 10u));
    dst[*pos] = 0;
}

static void format_mmss(char *out, int cap, unsigned total_sec) {
    unsigned mins = total_sec / 60u;
    unsigned secs = total_sec % 60u;
    if (mins > 99u) mins = 99u;
    int p = 0;
    out[0] = 0;
    sb_append_2d(out, &p, cap, mins);
    sb_append(out, &p, cap, ":");
    sb_append_2d(out, &p, cap, secs);
}

static void set_status(const char *msg) {
    ag_scpy(app.status, msg, (int)sizeof(app.status));
}

static int popcount9(unsigned mask) {
    int c = 0;
    mask &= 0x1ffu;
    while (mask) {
        mask &= (mask - 1u);
        ++c;
    }
    return c;
}

/* =========================================================================
 * Persistent Stats (/home/user/sudoku.stats)
 * ========================================================================= */

static void build_stats_path(char *out, int cap, int rev) {
    int p = 0;
    out[0] = 0;
    sb_append(out, &p, cap, "/home/user/sudoku.stats");
    if (rev > 1) {
        sb_append(out, &p, cap, ".");
        sb_append_u(out, &p, cap, (unsigned)rev);
    }
}

static int stats_serialize(const StudioStats *st, char *buf, int cap) {
    int p = 0;
    buf[0] = 0;
    sb_append(buf, &p, cap, "VIBESUDOKU_STATS_V1\n");
    sb_append(buf, &p, cap, "easy_solved=");    sb_append_u(buf, &p, cap, st->easy_solved);    sb_append(buf, &p, cap, "\n");
    sb_append(buf, &p, cap, "medium_solved=");  sb_append_u(buf, &p, cap, st->medium_solved);  sb_append(buf, &p, cap, "\n");
    sb_append(buf, &p, cap, "hard_solved=");    sb_append_u(buf, &p, cap, st->hard_solved);    sb_append(buf, &p, cap, "\n");
    sb_append(buf, &p, cap, "easy_best=");      sb_append_u(buf, &p, cap, st->easy_best);      sb_append(buf, &p, cap, "\n");
    sb_append(buf, &p, cap, "medium_best=");    sb_append_u(buf, &p, cap, st->medium_best);    sb_append(buf, &p, cap, "\n");
    sb_append(buf, &p, cap, "hard_best=");      sb_append_u(buf, &p, cap, st->hard_best);      sb_append(buf, &p, cap, "\n");
    sb_append(buf, &p, cap, "picross_solved="); sb_append_u(buf, &p, cap, st->picross_solved); sb_append(buf, &p, cap, "\n");
    sb_append(buf, &p, cap, "picross_mask=");   sb_append_u(buf, &p, cap, st->picross_mask);   sb_append(buf, &p, cap, "\n");
    return p;
}

static int stats_parse(const char *txt, StudioStats *out) {
    if (!txt || vu_strncmp(txt, "VIBESUDOKU_STATS_V1", 19) != 0) return 0;
    StudioStats tmp;
    vu_memset(&tmp, 0, sizeof(tmp));
    const char *p = txt;
    while (*p) {
        while (*p == '\r' || *p == '\n' || *p == ' ') ++p;
        if (!*p) break;
        const char *line = p;
        while (*p && *p != '\n' && *p != '\r') ++p;
        const char *eq = line;
        while (eq < p && *eq != '=') ++eq;
        if (eq < p && *eq == '=') {
            char key[32];
            char val[24];
            int kl = (int)(eq - line);
            int vl = (int)(p - (eq + 1));
            if (kl > 0 && kl < (int)sizeof(key) && vl > 0 && vl < (int)sizeof(val)) {
                vu_memcpy(key, line, (unsigned long)kl);
                key[kl] = 0;
                vu_memcpy(val, eq + 1, (unsigned long)vl);
                val[vl] = 0;
                vu_i64 num = 0;
                if (vu_parse_i64(val, &num) && num >= 0) {
                    unsigned u = (unsigned)num;
                    if (vu_strcmp(key, "easy_solved") == 0) tmp.easy_solved = u;
                    else if (vu_strcmp(key, "medium_solved") == 0) tmp.medium_solved = u;
                    else if (vu_strcmp(key, "hard_solved") == 0) tmp.hard_solved = u;
                    else if (vu_strcmp(key, "easy_best") == 0) tmp.easy_best = u;
                    else if (vu_strcmp(key, "medium_best") == 0) tmp.medium_best = u;
                    else if (vu_strcmp(key, "hard_best") == 0) tmp.hard_best = u;
                    else if (vu_strcmp(key, "picross_solved") == 0) tmp.picross_solved = u;
                    else if (vu_strcmp(key, "picross_mask") == 0) tmp.picross_mask = u & 0xfu;
                }
            }
        }
    }
    *out = tmp;
    return 1;
}

static void stats_load(StudioStats *st) {
    vu_memset(st, 0, sizeof(*st));
    char path[64];
    char buf[512];
    for (int rev = 1; rev <= 99; ++rev) {
        build_stats_path(path, (int)sizeof(path), rev);
        long n = vibe_read_file(path, buf, (unsigned)(sizeof(buf) - 1u));
        if (n <= 0) {
            if (rev == 1) return;
            break;
        }
        buf[n] = 0;
        StudioStats parsed;
        if (stats_parse(buf, &parsed)) {
            *st = parsed;
        }
    }
}

static long stats_save(const StudioStats *st) {
    char buf[512];
    char path[64];
    int len = stats_serialize(st, buf, (int)sizeof(buf));
    if (len <= 0) return -VIBE_EINVAL;
    for (int rev = 1; rev <= 99; ++rev) {
        build_stats_path(path, (int)sizeof(path), rev);
        long rc = vibe_save_file(path, buf, (unsigned)len);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void stats_record_sudoku_win(StudioStats *st, int diff, unsigned sec) {
    if (sec == 0u) sec = 1u;
    if (diff == DIFF_EASY) {
        st->easy_solved++;
        if (st->easy_best == 0u || sec < st->easy_best) st->easy_best = sec;
    } else if (diff == DIFF_MEDIUM) {
        st->medium_solved++;
        if (st->medium_best == 0u || sec < st->medium_best) st->medium_best = sec;
    } else {
        st->hard_solved++;
        if (st->hard_best == 0u || sec < st->hard_best) st->hard_best = sec;
    }
    (void)stats_save(st);
}

static void stats_record_picross_win(StudioStats *st, int puz_idx) {
    st->picross_solved++;
    if (puz_idx >= 0 && puz_idx < PIC_COUNT) {
        st->picross_mask |= (1u << puz_idx);
    }
    (void)stats_save(st);
}

static unsigned stats_total_sudoku(const StudioStats *st) {
    return st->easy_solved + st->medium_solved + st->hard_solved;
}

static unsigned stats_best_for_diff(const StudioStats *st, int diff) {
    if (diff == DIFF_EASY) return st->easy_best;
    if (diff == DIFF_MEDIUM) return st->medium_best;
    return st->hard_best;
}

/* =========================================================================
 * Sudoku Backtracking Solver, Verifier & Generator
 * ========================================================================= */

static inline int sdk_box(int r, int c) {
    return (r / 3) * 3 + (c / 3);
}

typedef struct {
    unsigned char grid[81];
    unsigned short row_m[9];
    unsigned short col_m[9];
    unsigned short box_m[9];
    unsigned char *out_sol;
    int max_sols;
    int sol_count;
    int nodes;
    int node_limit;
} BtSolver;

static void bt_search(BtSolver *s) {
    if (s->sol_count >= s->max_sols || s->nodes >= s->node_limit) return;
    s->nodes++;

    /* MRV (Minimum Remaining Values): choose empty cell with fewest legal digits */
    int best_idx = -1;
    int best_cnt = 10;
    unsigned best_avail = 0;

    for (int i = 0; i < 81; ++i) {
        if (s->grid[i] != 0) continue;
        int r = i / 9;
        int c = i % 9;
        int b = sdk_box(r, c);
        unsigned used = (unsigned)(s->row_m[r] | s->col_m[c] | s->box_m[b]);
        unsigned avail = 0x1ffu & ~used;
        if (avail == 0u) return; /* Dead end */
        int cnt = popcount9(avail);
        if (cnt < best_cnt) {
            best_cnt = cnt;
            best_idx = i;
            best_avail = avail;
            if (cnt == 1) break;
        }
    }

    if (best_idx < 0) {
        /* Complete valid solution found */
        if (s->out_sol && s->sol_count == 0) {
            vu_memcpy(s->out_sol, s->grid, 81);
        }
        s->sol_count++;
        return;
    }

    int r = best_idx / 9;
    int c = best_idx % 9;
    int b = sdk_box(r, c);

    for (int d = 0; d < 9; ++d) {
        unsigned short bit = (unsigned short)(1u << d);
        if (!(best_avail & bit)) continue;
        s->grid[best_idx] = (unsigned char)(d + 1);
        s->row_m[r] |= bit;
        s->col_m[c] |= bit;
        s->box_m[b] |= bit;

        bt_search(s);

        s->row_m[r] &= (unsigned short)~bit;
        s->col_m[c] &= (unsigned short)~bit;
        s->box_m[b] &= (unsigned short)~bit;
        s->grid[best_idx] = 0;

        if (s->sol_count >= s->max_sols || s->nodes >= s->node_limit) return;
    }
}

/* Returns number of solutions found up to max_sols, or -1 if node_limit hit */
static int sudoku_solve(const unsigned char puzzle[81], unsigned char out_sol[81],
                        int max_sols, int node_limit) {
    BtSolver s;
    vu_memset(&s, 0, sizeof(s));
    s.out_sol = out_sol;
    s.max_sols = max_sols;
    s.node_limit = node_limit;

    for (int i = 0; i < 81; ++i) {
        unsigned char v = puzzle[i];
        s.grid[i] = v;
        if (v == 0) continue;
        if (v > 9) return 0;
        int r = i / 9;
        int c = i % 9;
        int b = sdk_box(r, c);
        unsigned short bit = (unsigned short)(1u << (v - 1));
        if ((s.row_m[r] & bit) || (s.col_m[c] & bit) || (s.box_m[b] & bit)) {
            return 0; /* Initial board has conflict */
        }
        s.row_m[r] |= bit;
        s.col_m[c] |= bit;
        s.box_m[b] |= bit;
    }

    bt_search(&s);
    if (s.nodes >= s.node_limit && s.sol_count < s.max_sols) {
        return -1;
    }
    return s.sol_count;
}

static int sudoku_verify_complete(const unsigned char grid[81]) {
    unsigned short row_m[9];
    unsigned short col_m[9];
    unsigned short box_m[9];
    vu_memset(row_m, 0, sizeof(row_m));
    vu_memset(col_m, 0, sizeof(col_m));
    vu_memset(box_m, 0, sizeof(box_m));

    for (int r = 0; r < 9; ++r) {
        for (int c = 0; c < 9; ++c) {
            unsigned char v = grid[r * 9 + c];
            if (v < 1 || v > 9) return 0;
            unsigned short bit = (unsigned short)(1u << (v - 1));
            int b = sdk_box(r, c);
            if ((row_m[r] & bit) || (col_m[c] & bit) || (box_m[b] & bit)) {
                return 0;
            }
            row_m[r] |= bit;
            col_m[c] |= bit;
            box_m[b] |= bit;
        }
    }
    for (int i = 0; i < 9; ++i) {
        if (row_m[i] != 0x1ffu || col_m[i] != 0x1ffu || box_m[i] != 0x1ffu) {
            return 0;
        }
    }
    return 1;
}

static int sudoku_cell_conflict(const unsigned char board[81], int r, int c) {
    unsigned char v = board[r * 9 + c];
    if (v == 0) return 0;
    for (int i = 0; i < 9; ++i) {
        if (i != c && board[r * 9 + i] == v) return 1;
        if (i != r && board[i * 9 + c] == v) return 1;
    }
    int br = (r / 3) * 3;
    int bc = (c / 3) * 3;
    for (int rr = br; rr < br + 3; ++rr) {
        for (int cc = bc; cc < bc + 3; ++cc) {
            if ((rr != r || cc != c) && board[rr * 9 + cc] == v) return 1;
        }
    }
    return 0;
}

static int sudoku_count_conflicts(const unsigned char board[81]) {
    int n = 0;
    for (int r = 0; r < 9; ++r) {
        for (int c = 0; c < 9; ++c) {
            if (sudoku_cell_conflict(board, r, c)) ++n;
        }
    }
    return n;
}

static int sudoku_count_filled(const unsigned char board[81]) {
    int n = 0;
    for (int i = 0; i < 81; ++i) {
        if (board[i] != 0) ++n;
    }
    return n;
}

static void shuffle_int(int *arr, int n, unsigned *rng) {
    for (int i = n - 1; i > 0; --i) {
        int j = rng_range(rng, i + 1);
        int tmp = arr[i];
        arr[i] = arr[j];
        arr[j] = tmp;
    }
}

static void sudoku_generate(SudokuState *g, int diff, unsigned *rng, unsigned now_ms) {
    vu_memset(g, 0, sizeof(*g));
    g->diff = ag_clamp(diff, 0, DIFF_COUNT - 1);

    /* 1. Randomize digits, row bands/rows, col stacks/cols, and optional transpose */
    int dmap[9] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
    int bands[3] = { 0, 1, 2 };
    int stacks[3] = { 0, 1, 2 };
    int rmap[9];
    int cmap[9];

    shuffle_int(dmap, 9, rng);
    shuffle_int(bands, 3, rng);
    shuffle_int(stacks, 3, rng);

    for (int b = 0; b < 3; ++b) {
        int local_r[3] = { 0, 1, 2 };
        int local_c[3] = { 0, 1, 2 };
        shuffle_int(local_r, 3, rng);
        shuffle_int(local_c, 3, rng);
        for (int k = 0; k < 3; ++k) {
            rmap[b * 3 + k] = bands[b] * 3 + local_r[k];
            cmap[b * 3 + k] = stacks[b] * 3 + local_c[k];
        }
    }

    int transpose = rng_range(rng, 2);
    for (int r = 0; r < 9; ++r) {
        for (int c = 0; c < 9; ++c) {
            int sr = transpose ? cmap[c] : rmap[r];
            int sc = transpose ? rmap[r] : cmap[c];
            unsigned char base_d = BASE_SUDOKU[sr * 9 + sc];
            g->solution[r * 9 + c] = (unsigned char)dmap[base_d - 1];
        }
    }

    /* 2. Clue removal verified uniquely solvable by recursive backtracking solver */
    vu_memcpy(g->board, g->solution, 81);
    int order[81];
    for (int i = 0; i < 81; ++i) order[i] = i;
    shuffle_int(order, 81, rng);

    int target_clues = DIFF_TARGET_CLUES[g->diff];
    int clues = 81;

    for (int k = 0; k < 81 && clues > target_clues; ++k) {
        int idx = order[k];
        unsigned char saved = g->board[idx];
        g->board[idx] = 0;

        int sols = sudoku_solve(g->board, (unsigned char *)0, 2, 20000);
        if (sols == 1) {
            clues--;
        } else {
            g->board[idx] = saved;
        }
    }

    /* Final verification with solver */
    unsigned char verified[81];
    if (sudoku_solve(g->board, verified, 2, 100000) == 1 &&
        sudoku_verify_complete(verified)) {
        vu_memcpy(g->solution, verified, 81);
    }

    /* Mark given clues and pick first empty cell for selection */
    g->sel_r = 4;
    g->sel_c = 4;
    int picked = 0;
    for (int i = 0; i < 81; ++i) {
        if (g->board[i] != 0) {
            g->given[i] = 1;
        } else if (!picked) {
            g->sel_r = i / 9;
            g->sel_c = i % 9;
            picked = 1;
        }
    }

    g->start_ms = now_ms;
    g->elapsed_sec = 0;
}

static void sudoku_clear_peer_notes(SudokuState *g, int r, int c, int digit) {
    if (digit < 1 || digit > 9) return;
    unsigned short bit = (unsigned short)(1u << digit);
    for (int i = 0; i < 9; ++i) {
        g->notes[r * 9 + i] &= (unsigned short)~bit;
        g->notes[i * 9 + c] &= (unsigned short)~bit;
    }
    int br = (r / 3) * 3;
    int bc = (c / 3) * 3;
    for (int rr = br; rr < br + 3; ++rr) {
        for (int cc = bc; cc < bc + 3; ++cc) {
            g->notes[rr * 9 + cc] &= (unsigned short)~bit;
        }
    }
}

static void sudoku_check_victory(SudokuState *g, StudioStats *stats, unsigned now_ms) {
    if (g->solved) return;
    if (sudoku_verify_complete(g->board)) {
        g->solved = 1;
        g->elapsed_sec = (now_ms - g->start_ms) / 1000u;
        g->celebrate_until = now_ms + 3600u;
        vu_memset(g->check_wrong, 0, sizeof(g->check_wrong));
        if (!g->auto_solved) {
            stats_record_sudoku_win(stats, g->diff, g->elapsed_sec);
            char msg[96];
            char tm[16];
            format_mmss(tm, (int)sizeof(tm), g->elapsed_sec);
            int p = 0;
            msg[0] = 0;
            sb_append(msg, &p, (int)sizeof(msg), "SOLVED ");
            sb_append(msg, &p, (int)sizeof(msg), DIFF_NAMES[g->diff]);
            sb_append(msg, &p, (int)sizeof(msg), " Sudoku in ");
            sb_append(msg, &p, (int)sizeof(msg), tm);
            sb_append(msg, &p, (int)sizeof(msg), "! Stats saved.");
            set_status(msg);
        }
    }
}

static void sudoku_place_digit(SudokuState *g, StudioStats *stats, int digit, unsigned now_ms) {
    if (g->solved) return;
    int idx = g->sel_r * 9 + g->sel_c;
    if (g->given[idx]) {
        set_status("Given clue cell is locked.");
        return;
    }

    if (digit == 0) {
        g->board[idx] = 0;
        g->notes[idx] = 0;
        g->check_wrong[idx] = 0;
        g->hinted[idx] = 0;
        set_status("Cleared cell.");
        return;
    }

    if (g->notes_mode) {
        if (g->board[idx] != 0) {
            /* Clear placed digit if toggling notes in an occupied editable cell */
            g->board[idx] = 0;
            g->check_wrong[idx] = 0;
            g->hinted[idx] = 0;
        }
        g->notes[idx] ^= (unsigned short)(1u << digit);
        return;
    }

    g->board[idx] = (unsigned char)digit;
    g->notes[idx] = 0;
    g->check_wrong[idx] = 0;
    g->hinted[idx] = 0;
    sudoku_clear_peer_notes(g, g->sel_r, g->sel_c, digit);

    if (sudoku_cell_conflict(g->board, g->sel_r, g->sel_c)) {
        g->mistakes++;
        set_status("Conflict! Duplicate digit in row, column, or 3x3 box.");
    } else {
        set_status("Placed digit.");
        sudoku_check_victory(g, stats, now_ms);
    }
}

static void sudoku_action_hint(SudokuState *g, StudioStats *stats, unsigned now_ms) {
    if (g->solved) {
        set_status("Puzzle already solved! Click New Puzzle to play again.");
        return;
    }
    int target = -1;
    int sel_idx = g->sel_r * 9 + g->sel_c;

    /* Prefer currently selected cell if it is editable and not yet correct */
    if (!g->given[sel_idx] && g->board[sel_idx] != g->solution[sel_idx]) {
        target = sel_idx;
    } else {
        /* Next prefer any wrong editable cell */
        for (int i = 0; i < 81; ++i) {
            if (!g->given[i] && g->board[i] != 0 && g->board[i] != g->solution[i]) {
                target = i;
                break;
            }
        }
        /* Next pick empty cell with fewest legal candidates */
        if (target < 0) {
            int best_cand = 10;
            for (int i = 0; i < 81; ++i) {
                if (g->board[i] != 0) continue;
                int r = i / 9, c = i % 9;
                int cnt = 0;
                for (int d = 1; d <= 9; ++d) {
                    g->board[i] = (unsigned char)d;
                    if (!sudoku_cell_conflict(g->board, r, c)) ++cnt;
                }
                g->board[i] = 0;
                if (cnt < best_cand) {
                    best_cand = cnt;
                    target = i;
                }
            }
        }
    }

    if (target < 0) return;
    int r = target / 9;
    int c = target % 9;
    g->sel_r = r;
    g->sel_c = c;
    g->board[target] = g->solution[target];
    g->notes[target] = 0;
    g->check_wrong[target] = 0;
    g->hinted[target] = 1;
    g->hints_used++;
    sudoku_clear_peer_notes(g, r, c, (int)g->solution[target]);

    char msg[80];
    int p = 0;
    msg[0] = 0;
    sb_append(msg, &p, (int)sizeof(msg), "Hint placed ");
    sb_append_u(msg, &p, (int)sizeof(msg), (unsigned)g->solution[target]);
    sb_append(msg, &p, (int)sizeof(msg), " at R");
    sb_append_u(msg, &p, (int)sizeof(msg), (unsigned)(r + 1));
    sb_append(msg, &p, (int)sizeof(msg), "C");
    sb_append_u(msg, &p, (int)sizeof(msg), (unsigned)(c + 1));
    set_status(msg);

    sudoku_check_victory(g, stats, now_ms);
}

static void sudoku_action_check(SudokuState *g, StudioStats *stats, unsigned now_ms) {
    if (g->solved) {
        set_status("Board is already completely solved!");
        return;
    }
    int wrong = 0;
    int empty = 0;
    for (int i = 0; i < 81; ++i) {
        if (g->board[i] == 0) {
            g->check_wrong[i] = 0;
            ++empty;
        } else if (!g->given[i] && g->board[i] != g->solution[i]) {
            g->check_wrong[i] = 1;
            ++wrong;
        } else {
            g->check_wrong[i] = 0;
        }
    }

    if (wrong == 0 && empty == 0) {
        sudoku_check_victory(g, stats, now_ms);
        return;
    }

    char msg[96];
    int p = 0;
    msg[0] = 0;
    if (wrong == 0) {
        sb_append(msg, &p, (int)sizeof(msg), "Check OK! All placed digits correct (");
        sb_append_u(msg, &p, (int)sizeof(msg), (unsigned)empty);
        sb_append(msg, &p, (int)sizeof(msg), " left).");
    } else {
        g->mistakes += wrong;
        sb_append(msg, &p, (int)sizeof(msg), "Check found ");
        sb_append_u(msg, &p, (int)sizeof(msg), (unsigned)wrong);
        sb_append(msg, &p, (int)sizeof(msg), " incorrect cell(s) marked coral.");
    }
    set_status(msg);
}

static void sudoku_action_auto_solve(SudokuState *g, unsigned now_ms) {
    unsigned char base_puzzle[81];
    unsigned char solved[81];
    for (int i = 0; i < 81; ++i) {
        base_puzzle[i] = g->given[i] ? g->board[i] : 0;
    }

    /* Run real backtracking solver on current board first, fallback to given puzzle */
    int ok = (sudoku_solve(g->board, solved, 1, 100000) >= 1 &&
              sudoku_verify_complete(solved));
    if (!ok) {
        ok = (sudoku_solve(base_puzzle, solved, 1, 100000) >= 1 &&
              sudoku_verify_complete(solved));
    }
    if (!ok) {
        vu_memcpy(solved, g->solution, 81);
    }

    vu_memcpy(g->board, solved, 81);
    vu_memcpy(g->solution, solved, 81);
    vu_memset(g->notes, 0, sizeof(g->notes));
    vu_memset(g->check_wrong, 0, sizeof(g->check_wrong));
    g->solved = 1;
    g->auto_solved = 1;
    g->elapsed_sec = (now_ms - g->start_ms) / 1000u;
    set_status("Auto-Solved via recursive backtracking solver!");
}

static void sudoku_action_auto_notes(SudokuState *g) {
    if (g->solved) return;
    int filled = 0;
    for (int r = 0; r < 9; ++r) {
        for (int c = 0; c < 9; ++c) {
            int idx = r * 9 + c;
            if (g->board[idx] != 0) {
                g->notes[idx] = 0;
                continue;
            }
            unsigned short mask = 0;
            for (int d = 1; d <= 9; ++d) {
                g->board[idx] = (unsigned char)d;
                if (!sudoku_cell_conflict(g->board, r, c)) {
                    mask |= (unsigned short)(1u << d);
                }
            }
            g->board[idx] = 0;
            g->notes[idx] = mask;
            ++filled;
        }
    }
    if (filled > 0) {
        set_status("Auto-populated legal pencil candidates for empty cells.");
    }
}

/* =========================================================================
 * Picross / Nonogram 10x10 Engine (Dynamic Clue Computation & Solving)
 * ========================================================================= */

static int pic_calc_runs(const unsigned char line[10], int out[5]) {
    int cnt = 0;
    int run = 0;
    for (int i = 0; i < 10; ++i) {
        if (line[i] == PIC_FILL) {
            ++run;
        } else if (run > 0) {
            out[cnt++] = run;
            run = 0;
        }
    }
    if (run > 0) out[cnt++] = run;
    if (cnt == 0) {
        out[0] = 0;
        cnt = 1;
    }
    return cnt;
}

static int pic_runs_equal(const int a[5], int na, const int b[5], int nb) {
    if (na != nb) return 0;
    for (int i = 0; i < na; ++i) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

static int pic_row_satisfied(const PicrossState *p, int r) {
    int runs[5];
    int n = pic_calc_runs(p->cells[r], runs);
    return pic_runs_equal(runs, n, p->row_clues[r], p->row_clue_cnt[r]);
}

static int pic_col_satisfied(const PicrossState *p, int c) {
    unsigned char col[10];
    for (int r = 0; r < 10; ++r) col[r] = p->cells[r][c];
    int runs[5];
    int n = pic_calc_runs(col, runs);
    return pic_runs_equal(runs, n, p->col_clues[c], p->col_clue_cnt[c]);
}

static int pic_is_solved(const PicrossState *p) {
    for (int i = 0; i < 10; ++i) {
        if (!pic_row_satisfied(p, i)) return 0;
        if (!pic_col_satisfied(p, i)) return 0;
    }
    return 1;
}

static void pic_load_puzzle(PicrossState *p, int idx, unsigned now_ms) {
    int saved_tool = p->tool;
    vu_memset(p, 0, sizeof(*p));
    p->puzzle_idx = ag_clamp(idx, 0, PIC_COUNT - 1);
    p->tool = saved_tool;
    p->sel_r = 0;
    p->sel_c = 0;

    const PicPuzzleDef *def = &PIC_PUZZLES[p->puzzle_idx];
    int total = 0;
    for (int r = 0; r < 10; ++r) {
        for (int c = 0; c < 10; ++c) {
            unsigned char v = (def->rows[r][c] == '#') ? PIC_FILL : PIC_EMPTY;
            p->target[r][c] = v;
            if (v == PIC_FILL) ++total;
        }
        p->row_clue_cnt[r] = pic_calc_runs(p->target[r], p->row_clues[r]);
    }
    for (int c = 0; c < 10; ++c) {
        unsigned char col[10];
        for (int r = 0; r < 10; ++r) col[r] = p->target[r][c];
        p->col_clue_cnt[c] = pic_calc_runs(col, p->col_clues[c]);
    }

    p->target_total = total;
    p->start_ms = now_ms;
    p->elapsed_sec = 0;
}

static void pic_check_victory(PicrossState *p, StudioStats *stats, unsigned now_ms) {
    if (p->solved) return;
    if (pic_is_solved(p)) {
        p->solved = 1;
        p->elapsed_sec = (now_ms - p->start_ms) / 1000u;
        p->celebrate_until = now_ms + 3800u;
        if (!p->auto_solved) {
            stats_record_picross_win(stats, p->puzzle_idx);
            char msg[96];
            char tm[16];
            format_mmss(tm, (int)sizeof(tm), p->elapsed_sec);
            int k = 0;
            msg[0] = 0;
            sb_append(msg, &k, (int)sizeof(msg), "NONOGRAM SOLVED! ");
            sb_append(msg, &k, (int)sizeof(msg), PIC_PUZZLES[p->puzzle_idx].name);
            sb_append(msg, &k, (int)sizeof(msg), " in ");
            sb_append(msg, &k, (int)sizeof(msg), tm);
            sb_append(msg, &k, (int)sizeof(msg), "!");
            set_status(msg);
        }
    }
}

static void pic_apply_cell(PicrossState *p, StudioStats *stats,
                           int r, int c, int mode, unsigned now_ms) {
    if (p->solved) return;
    if (r < 0 || r >= 10 || c < 0 || c >= 10) return;
    p->sel_r = r;
    p->sel_c = c;
    unsigned char cur = p->cells[r][c];
    if (mode == PTOOL_CYCLE) {
        if (cur == PIC_EMPTY) p->cells[r][c] = PIC_FILL;
        else if (cur == PIC_FILL) p->cells[r][c] = PIC_MARK_X;
        else p->cells[r][c] = PIC_EMPTY;
    } else if (mode == PTOOL_FILL) {
        p->cells[r][c] = (cur == PIC_FILL) ? PIC_EMPTY : PIC_FILL;
    } else {
        p->cells[r][c] = (cur == PIC_MARK_X) ? PIC_EMPTY : PIC_MARK_X;
    }
    pic_check_victory(p, stats, now_ms);
}

static void pic_action_hint(PicrossState *p, StudioStats *stats, unsigned now_ms) {
    if (p->solved) {
        set_status("Nonogram already solved!");
        return;
    }
    /* First fix any wrongly filled cell */
    for (int r = 0; r < 10; ++r) {
        for (int c = 0; c < 10; ++c) {
            if (p->cells[r][c] == PIC_FILL && p->target[r][c] == PIC_EMPTY) {
                p->cells[r][c] = PIC_MARK_X;
                p->sel_r = r;
                p->sel_c = c;
                set_status("Hint removed an incorrect fill and marked X.");
                pic_check_victory(p, stats, now_ms);
                return;
            }
        }
    }
    /* Prefer selected cell if it should be filled */
    if (p->target[p->sel_r][p->sel_c] == PIC_FILL &&
        p->cells[p->sel_r][p->sel_c] != PIC_FILL) {
        p->cells[p->sel_r][p->sel_c] = PIC_FILL;
        set_status("Hint filled selected cell.");
        pic_check_victory(p, stats, now_ms);
        return;
    }
    /* Otherwise reveal first missing target cell */
    for (int r = 0; r < 10; ++r) {
        for (int c = 0; c < 10; ++c) {
            if (p->target[r][c] == PIC_FILL && p->cells[r][c] != PIC_FILL) {
                p->cells[r][c] = PIC_FILL;
                p->sel_r = r;
                p->sel_c = c;
                set_status("Hint revealed a missing target cell.");
                pic_check_victory(p, stats, now_ms);
                return;
            }
        }
    }
}

static void pic_action_reveal(PicrossState *p, unsigned now_ms) {
    for (int r = 0; r < 10; ++r) {
        for (int c = 0; c < 10; ++c) {
            p->cells[r][c] = p->target[r][c];
        }
    }
    p->solved = 1;
    p->auto_solved = 1;
    p->elapsed_sec = (now_ms - p->start_ms) / 1000u;
    set_status("Revealed 10x10 Nonogram artwork.");
}

/* =========================================================================
 * BMP Export (/home/user/vibesudoku.bmp)
 * ========================================================================= */

static void build_bmp_path(char *out, int cap, const char *base, int seq) {
    int p = 0;
    out[0] = 0;
    sb_append(out, &p, cap, base);
    if (seq > 1) {
        sb_append(out, &p, cap, "-");
        sb_append_u(out, &p, cap, (unsigned)seq);
    }
    sb_append(out, &p, cap, ".bmp");
}

static long export_studio_bmp(char *saved_path, int cap) {
    for (int seq = 1; seq <= 99; ++seq) {
        build_bmp_path(saved_path, cap, "/home/user/vibesudoku", seq);
        long rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* =========================================================================
 * Celebration Sparkle Overlay
 * ========================================================================= */

static void draw_celebration(int cx, int cy, int rad, unsigned now_ms, unsigned until_ms) {
    if (now_ms >= until_ms) return;
    unsigned phase = (until_ms - now_ms) / 28u;
    static const unsigned cols[4] = { AG_OK, AG_ACCENT, COL_GOLD, AG_ACCENT2 };
    for (int i = 0; i < 16; ++i) {
        int ang = (i * 22 + (int)(phase * 7u)) % 360;
        int rr = rad + ((int)((phase + (unsigned)(i * 13)) % 22u)) - 8;
        int x = cx + (ag_cos256(ang) * rr) / 256;
        int y = cy + (ag_sin256(ang) * rr) / 256;
        unsigned col = cols[i & 3];
        ag_rect(x - 1, y - 1, 3, 3, col);
        ag_px(x, y - 3, col);
        ag_px(x, y + 3, col);
        ag_px(x - 3, y, col);
        ag_px(x + 3, y, col);
    }
}

/* =========================================================================
 * Rendering & Interaction: Tab 1 — Sudoku Studio
 * ========================================================================= */

static int render_sudoku_tab(int clicked, int mx, int my, unsigned now_ms, int *want_bmp) {
    SudokuState *g = &app.sdk;
    int dirty = 0;
    int sel_digit = (int)g->board[g->sel_r * 9 + g->sel_c];

    /* Handle click on 9x9 Sudoku board */
    if (clicked && ag_hit(mx, my, SDK_BX, SDK_BY, SDK_BW, SDK_BH)) {
        int c = (mx - SDK_BX) / SDK_CELL;
        int r = (my - SDK_BY) / SDK_CELL;
        if (r >= 0 && r < 9 && c >= 0 && c < 9) {
            g->sel_r = r;
            g->sel_c = c;
            sel_digit = (int)g->board[r * 9 + c];
            dirty = 1;
        }
    }

    /* Outer board bevel & shadow frame */
    ag_panel(SDK_BX - 3, SDK_BY - 3, SDK_BW + 6, SDK_BH + 6,
             AG_WELL, g->solved ? AG_OK : COL_GRID_THICK);

    /* Draw 9x9 cells */
    int total_conflicts = 0;
    int digit_counts[10];
    vu_memset(digit_counts, 0, sizeof(digit_counts));

    for (int r = 0; r < 9; ++r) {
        for (int c = 0; c < 9; ++c) {
            int idx = r * 9 + c;
            int cx = SDK_BX + c * SDK_CELL;
            int cy = SDK_BY + r * SDK_CELL;
            int v = (int)g->board[idx];
            if (v >= 1 && v <= 9) digit_counts[v]++;

            int is_sel = (r == g->sel_r && c == g->sel_c);
            int is_peer = (r == g->sel_r || c == g->sel_c ||
                           sdk_box(r, c) == sdk_box(g->sel_r, g->sel_c));
            int is_same = (sel_digit != 0 && v == sel_digit && !is_sel);
            int conflict = sudoku_cell_conflict(g->board, r, c);
            int wrong = g->check_wrong[idx];
            if (conflict) ++total_conflicts;

            /* Background color hierarchy */
            unsigned bg = (((r / 3) + (c / 3)) & 1) ? COL_BOX_B : COL_BOX_A;
            if (g->given[idx]) bg = ag_blend(bg, COL_GIVEN_BG, 95);
            if (is_peer && !is_sel) bg = ag_blend(bg, COL_PEER, 150);
            if (is_same) bg = ag_blend(bg, COL_SAME, 190);
            if (is_sel) bg = COL_SEL;
            if (wrong) bg = ag_blend(bg, COL_CORAL_BG, 210);
            if (conflict) bg = ag_blend(bg, COL_CORAL_BG, 225);
            if (g->solved) bg = ag_blend(bg, COL_EMERALD_BG, 70);

            ag_rect(cx, cy, SDK_CELL, SDK_CELL, bg);

            /* Subtle corner marker for given clues */
            if (g->given[idx]) {
                ag_rect(cx + 2, cy + 2, 2, 2, 0x475569u);
            }

            /* Conflict coral glow inner border */
            if (conflict || wrong) {
                ag_frame(cx + 1, cy + 1, SDK_CELL - 2, SDK_CELL - 2, COL_CORAL);
            }

            /* Cell contents: placed digit OR 3x3 pencil notes */
            if (v != 0) {
                unsigned fg = g->given[idx] ? COL_GIVEN_FG :
                              (g->hinted[idx] ? COL_HINT_FG : COL_USER_FG);
                if (conflict || wrong) fg = COL_CORAL;
                else if (g->solved && !g->given[idx]) fg = AG_OK;

                char ch = (char)('0' + v);
                if (g->given[idx]) {
                    /* Bold shadow effect for fixed clues */
                    ag_char(cx + 11, cy + 9, ch, 0x070a12u, 2);
                }
                ag_char(cx + 10, cy + 8, ch, fg, 2);
            } else if (g->notes[idx] != 0) {
                /* 3x3 tiny candidate marks inside 30x30 cell */
                for (int d = 1; d <= 9; ++d) {
                    if (!(g->notes[idx] & (1u << d))) continue;
                    int mr = (d - 1) / 3;
                    int mc = (d - 1) % 3;
                    int nx = cx + 3 + mc * 9;
                    int ny = cy + 2 + mr * 9;
                    unsigned nfg = (sel_digit == d) ? COL_NOTE_HI : COL_NOTE_FG;
                    ag_char(nx, ny, (char)('0' + d), nfg, 1);
                }
            }
        }
    }

    /* Crisp thin 1px internal cell lines */
    for (int i = 1; i < 9; ++i) {
        if (i % 3 == 0) continue;
        ag_rect(SDK_BX + i * SDK_CELL, SDK_BY, 1, SDK_BH, COL_GRID_THIN);
        ag_rect(SDK_BX, SDK_BY + i * SDK_CELL, SDK_BW, 1, COL_GRID_THIN);
    }

    /* Thick 3x3 box borders (2px bright dividers + 2px outer rim) */
    unsigned box_col = g->solved ? AG_OK : COL_GRID_THICK;
    for (int b = 1; b <= 2; ++b) {
        int ox = SDK_BX + b * 3 * SDK_CELL - 1;
        int oy = SDK_BY + b * 3 * SDK_CELL - 1;
        ag_rect(ox, SDK_BY, 2, SDK_BH, box_col);
        ag_rect(SDK_BX, oy, SDK_BW, 2, box_col);
    }
    ag_frame(SDK_BX, SDK_BY, SDK_BW, SDK_BH, box_col);
    ag_frame(SDK_BX - 1, SDK_BY - 1, SDK_BW + 2, SDK_BH + 2, box_col);

    /* Selected cell crisp 2px cyan focus ring on top of grid lines */
    {
        int sx = SDK_BX + g->sel_c * SDK_CELL;
        int sy = SDK_BY + g->sel_r * SDK_CELL;
        unsigned fc = g->notes_mode ? AG_ACCENT2 : AG_ACCENT;
        ag_frame(sx, sy, SDK_CELL, SDK_CELL, fc);
        ag_frame(sx + 1, sy + 1, SDK_CELL - 2, SDK_CELL - 2, fc);
    }

    /* Celebration sparkles around board if freshly solved */
    if (g->solved && now_ms < g->celebrate_until) {
        draw_celebration(SDK_BX + SDK_BW / 2, SDK_BY + SDK_BH / 2,
                         138, now_ms, g->celebrate_until);
    }

    /* =====================================================================
     * Right Control Studio Panel (x = 302..626, y = 58..332)
     * ===================================================================== */

    /* Card 1: Live Timer & Progress (x=304, y=58, w=156, h=44) */
    ag_panel(304, 58, 156, 44, AG_PANEL, AG_BORDER);
    {
        unsigned sec = g->solved ? g->elapsed_sec : ((now_ms - g->start_ms) / 1000u);
        char tm[16];
        format_mmss(tm, (int)sizeof(tm), sec);
        ag_text(312, 64, "TIMER", AG_MUTED);
        ag_text_s(312, 76, tm, g->solved ? AG_OK : AG_TEXT, 2);

        int filled = sudoku_count_filled(g->board);
        char prog[24];
        int p = 0;
        prog[0] = 0;
        sb_append_u(prog, &p, (int)sizeof(prog), (unsigned)filled);
        sb_append(prog, &p, (int)sizeof(prog), "/81");
        ag_text(406, 64, DIFF_NAMES[g->diff], AG_ACCENT);
        ag_text(406, 79, prog, AG_MUTED);
    }

    /* Card 2: Stats & Accuracy (x=466, y=58, w=160, h=44) */
    ag_panel(466, 58, 160, 44, AG_PANEL, AG_BORDER);
    {
        unsigned best = stats_best_for_diff(&app.stats, g->diff);
        char best_s[16];
        if (best > 0u) format_mmss(best_s, (int)sizeof(best_s), best);
        else ag_scpy(best_s, "--:--", (int)sizeof(best_s));

        char l1[24], l2[32];
        int p1 = 0, p2 = 0;
        l1[0] = 0; l2[0] = 0;
        sb_append(l1, &p1, (int)sizeof(l1), "Solved: ");
        sb_append_u(l1, &p1, (int)sizeof(l1), stats_total_sudoku(&app.stats));
        sb_append(l2, &p2, (int)sizeof(l2), "Hints: ");
        sb_append_u(l2, &p2, (int)sizeof(l2), (unsigned)g->hints_used);
        sb_append(l2, &p2, (int)sizeof(l2), "  Err: ");
        sb_append_u(l2, &p2, (int)sizeof(l2), (unsigned)g->mistakes);

        ag_text_clip(474, 65, 80, l1, AG_TEXT);
        ag_text(558, 65, "Best:", AG_MUTED);
        ag_text(590, 65, best_s, AG_OK);
        ag_text(474, 82, l2, g->mistakes > 0 ? COL_CORAL : AG_MUTED);
    }

    /* Difficulty Selector + New Puzzle Row (y = 108, h = 22) */
    for (int d = 0; d < DIFF_COUNT; ++d) {
        int bx = 304 + d * 64;
        if (ag_button(bx, 108, 60, 22, DIFF_NAMES[d],
                      g->diff == d, AG_ACCENT, clicked, mx, my)) {
            if (g->diff != d) {
                sudoku_generate(g, d, &app.rng, now_ms);
                set_status("Generated new Sudoku puzzle!");
                dirty = 1;
            }
        }
    }
    if (ag_button(498, 108, 128, 22, "New Puzzle", 0, AG_ACCENT2, clicked, mx, my)) {
        sudoku_generate(g, g->diff, &app.rng, now_ms);
        set_status("Generated fresh randomized Sudoku!");
        dirty = 1;
    }

    /* Number Pad Card (x=304, y=136, w=322, h=84) */
    ag_panel(304, 136, 322, 84, AG_PANEL, g->notes_mode ? AG_ACCENT2 : AG_BORDER);
    ag_text(312, 141, g->notes_mode ? "PENCIL NOTES PAD [N]" : "NUMBER PAD [1-9]",
            g->notes_mode ? AG_ACCENT2 : AG_MUTED);
    {
        char cell_lbl[20];
        int p = 0;
        cell_lbl[0] = 0;
        sb_append(cell_lbl, &p, (int)sizeof(cell_lbl), "Cell R");
        sb_append_u(cell_lbl, &p, (int)sizeof(cell_lbl), (unsigned)(g->sel_r + 1));
        sb_append(cell_lbl, &p, (int)sizeof(cell_lbl), "C");
        sb_append_u(cell_lbl, &p, (int)sizeof(cell_lbl), (unsigned)(g->sel_c + 1));
        ag_text(558, 141, cell_lbl, AG_ACCENT);
    }

    /* 2 rows x 5 buttons: 1..5 on row 0, 6..9 + Erase on row 1 */
    for (int i = 0; i < 10; ++i) {
        int row = i / 5;
        int col = i % 5;
        int bx = 309 + col * 63;
        int by = 154 + row * 32;
        int bw = 58;
        int bh = 28;
        int digit = (i < 9) ? (i + 1) : 0;

        char lbl[8];
        if (digit > 0) {
            lbl[0] = (char)('0' + digit);
            lbl[1] = 0;
        } else {
            ag_scpy(lbl, "Erase", (int)sizeof(lbl));
        }

        int complete9 = (digit > 0 && digit_counts[digit] == 9);
        int active = (digit > 0 && sel_digit == digit);
        unsigned acc = g->notes_mode ? AG_ACCENT2 : (complete9 ? AG_OK : AG_ACCENT);

        if (ag_button(bx, by, bw, bh, lbl, active, acc, clicked, mx, my)) {
            sudoku_place_digit(g, &app.stats, digit, now_ms);
            dirty = 1;
        }
        /* Remaining count badge on digit keys 1..9 */
        if (digit > 0) {
            int rem = 9 - digit_counts[digit];
            if (rem == 0) {
                ag_rect(bx + bw - 8, by + 3, 5, 5, AG_OK);
            } else if (rem > 0) {
                char rch[2];
                rch[0] = (char)('0' + rem);
                rch[1] = 0;
                ag_text(bx + bw - 8, by + 3, rch, AG_MUTED);
            } else {
                ag_text(bx + bw - 8, by + 3, "!", COL_CORAL);
            }
        }
    }

    /* Tool Action Buttons (y = 226..278) */
    if (ag_button(304, 226, 156, 24,
                  g->notes_mode ? "Notes: ON [N]" : "Notes: OFF [N]",
                  g->notes_mode, AG_ACCENT2, clicked, mx, my)) {
        g->notes_mode ^= 1;
        set_status(g->notes_mode ? "Pencil Notes mode ON (toggle 1-9 marks)."
                                 : "Normal digit placement mode.");
        dirty = 1;
    }
    if (ag_button(466, 226, 77, 24, "Hint [H]", 0, AG_OK, clicked, mx, my)) {
        sudoku_action_hint(g, &app.stats, now_ms);
        dirty = 1;
    }
    if (ag_button(549, 226, 77, 24, "Check [C]", 0, AG_ACCENT, clicked, mx, my)) {
        sudoku_action_check(g, &app.stats, now_ms);
        dirty = 1;
    }

    if (ag_button(304, 256, 104, 24, "Auto-Solve", 0, AG_WARN, clicked, mx, my)) {
        sudoku_action_auto_solve(g, now_ms);
        dirty = 1;
    }
    if (ag_button(414, 256, 104, 24, "Auto-Notes", 0, AG_ACCENT2, clicked, mx, my)) {
        sudoku_action_auto_notes(g);
        dirty = 1;
    }
    if (ag_button(524, 256, 102, 24, "Save BMP [S]", 0, AG_OK, clicked, mx, my)) {
        *want_bmp = 1;
        dirty = 1;
    }

    /* Bottom Feedback / Celebration Banner (x=304, y=286, w=322, h=46) */
    if (g->solved) {
        ag_panel(304, 286, 322, 46, COL_EMERALD_BG, AG_OK);
        char tm[16];
        format_mmss(tm, (int)sizeof(tm), g->elapsed_sec);
        char line1[64];
        int p = 0;
        line1[0] = 0;
        sb_append(line1, &p, (int)sizeof(line1),
                  g->auto_solved ? "AUTO-SOLVED (" : "PUZZLE SOLVED! ");
        sb_append(line1, &p, (int)sizeof(line1), DIFF_NAMES[g->diff]);
        sb_append(line1, &p, (int)sizeof(line1), g->auto_solved ? ")  Time " : "  Time ");
        sb_append(line1, &p, (int)sizeof(line1), tm);
        ag_text(314, 296, line1, AG_OK);
        ag_text(314, 313, "Click 'New Puzzle' or switch to Picross 10x10!", AG_TEXT);
    } else if (total_conflicts > 0) {
        ag_panel(304, 286, 322, 46, COL_CORAL_BG, COL_CORAL);
        char msg[64];
        int p = 0;
        msg[0] = 0;
        sb_append(msg, &p, (int)sizeof(msg), "CONFLICT ALERT: ");
        sb_append_u(msg, &p, (int)sizeof(msg), (unsigned)total_conflicts);
        sb_append(msg, &p, (int)sizeof(msg), " duplicate cell(s) glowing coral");
        ag_text(314, 296, msg, COL_CORAL);
        ag_text(314, 313, "Fix highlighted row/col/box or press 0/BS to erase.", AG_TEXT);
    } else {
        ag_panel(304, 286, 322, 46, AG_WELL, AG_BORDER);
        ag_text(314, 296, "WASD/IJKL:Select   1-9:Place   0/BS:Erase", AG_TEXT);
        ag_text(314, 313, "N:Notes  H:Hint  C:Check  Shift+S:BMP  Tab:Picross", AG_MUTED);
    }

    return dirty;
}

/* =========================================================================
 * Rendering & Interaction: Tab 2 — Picross / Nonogram 10x10
 * ========================================================================= */

static int render_picross_tab(int clicked, int mx, int my, unsigned now_ms, int *want_bmp) {
    PicrossState *p = &app.pic;
    const PicPuzzleDef *def = &PIC_PUZZLES[p->puzzle_idx];
    int dirty = 0;

    /* Handle click on 10x10 grid */
    if (clicked && ag_hit(mx, my, PIC_BX, PIC_BY, PIC_BW, PIC_BH)) {
        int c = (mx - PIC_BX) / PIC_CELL;
        int r = (my - PIC_BY) / PIC_CELL;
        if (r >= 0 && r < 10 && c >= 0 && c < 10) {
            pic_apply_cell(p, &app.stats, r, c, p->tool, now_ms);
            dirty = 1;
        }
    }

    /* Clue Header Panel Backdrop */
    ag_panel(16, 56, 296, 272, AG_PANEL, p->solved ? AG_OK : AG_BORDER);

    /* Top-left corner puzzle badge inside clue area */
    ag_panel(20, 60, 74, 50, AG_WELL, AG_BORDER);
    ag_text(27, 68, "10 x 10", AG_ACCENT);
    ag_text_clip(27, 81, 62, def->name, AG_TEXT);
    ag_text(27, 94, p->solved ? "SOLVED!" : "NONOGRAM", p->solved ? AG_OK : AG_MUTED);

    /* Column clues (above grid: x = PIC_BX..PIC_BX+210, y = 60..112) */
    int cols_ok = 0;
    for (int c = 0; c < 10; ++c) {
        int sat = pic_col_satisfied(p, c);
        if (sat) ++cols_ok;
        int x0 = PIC_BX + c * PIC_CELL;
        unsigned cbg = (c == p->sel_c) ? 0x1e2c44u : AG_WELL;
        if (sat) cbg = ag_blend(cbg, COL_EMERALD_BG, 140);
        ag_rect(x0 + 1, 60, PIC_CELL - 2, 52, cbg);

        int n = p->col_clue_cnt[c];
        int base_y = 110 - n * 11;
        for (int k = 0; k < n; ++k) {
            char num[8];
            ag_int_str(num, p->col_clues[c][k]);
            int nw = ag_slen(num) * 6;
            int tx = x0 + (PIC_CELL - nw) / 2;
            int ty = base_y + k * 11;
            unsigned fg = sat ? AG_OK : ((c == p->sel_c) ? AG_ACCENT : AG_TEXT);
            ag_text(tx, ty, num, fg);
        }
    }

    /* Row clues (left of grid: x = 20..94, y = PIC_BY..PIC_BY+210) */
    int rows_ok = 0;
    for (int r = 0; r < 10; ++r) {
        int sat = pic_row_satisfied(p, r);
        if (sat) ++rows_ok;
        int y0 = PIC_BY + r * PIC_CELL;
        unsigned rbg = (r == p->sel_r) ? 0x1e2c44u : AG_WELL;
        if (sat) rbg = ag_blend(rbg, COL_EMERALD_BG, 140);
        ag_rect(20, y0 + 1, 75, PIC_CELL - 2, rbg);

        /* Right-align run-length numbers toward the grid */
        int n = p->row_clue_cnt[r];
        int rx = 91;
        for (int k = n - 1; k >= 0; --k) {
            char num[8];
            ag_int_str(num, p->row_clues[r][k]);
            int nw = ag_slen(num) * 6;
            rx -= nw;
            unsigned fg = sat ? AG_OK : ((r == p->sel_r) ? AG_ACCENT : AG_TEXT);
            ag_text(rx, y0 + 7, num, fg);
            rx -= 5;
        }
    }

    /* Draw 10x10 Nonogram cells */
    int filled_cnt = 0;
    for (int r = 0; r < 10; ++r) {
        for (int c = 0; c < 10; ++c) {
            int cx = PIC_BX + c * PIC_CELL;
            int cy = PIC_BY + r * PIC_CELL;
            unsigned char v = p->cells[r][c];
            if (v == PIC_FILL) ++filled_cnt;

            unsigned bg = (((r / 5) + (c / 5)) & 1) ? COL_BOX_B : COL_BOX_A;
            if (r == p->sel_r || c == p->sel_c) bg = ag_blend(bg, COL_PEER, 95);
            ag_rect(cx, cy, PIC_CELL, PIC_CELL, bg);

            if (v == PIC_FILL) {
                unsigned fcol = p->solved ? def->accent : AG_ACCENT;
                ag_rect(cx + 2, cy + 2, PIC_CELL - 4, PIC_CELL - 4, fcol);
                /* Crisp bevel highlight */
                ag_rect(cx + 2, cy + 2, PIC_CELL - 4, 2, ag_blend(fcol, 0xffffffu, 85));
                ag_rect(cx + 2, cy + 2, 2, PIC_CELL - 4, ag_blend(fcol, 0xffffffu, 55));
            } else if (v == PIC_MARK_X) {
                unsigned xcol = 0x94a3b8u;
                ag_line(cx + 5, cy + 5, cx + PIC_CELL - 6, cy + PIC_CELL - 6, xcol);
                ag_line(cx + PIC_CELL - 6, cy + 5, cx + 5, cy + PIC_CELL - 6, xcol);
            }
        }
    }

    /* Thin 1px cell grid lines + thick 5x5 midpoint crosshairs */
    for (int i = 1; i < 10; ++i) {
        if (i == 5) continue;
        ag_rect(PIC_BX + i * PIC_CELL, PIC_BY, 1, PIC_BH, COL_GRID_THIN);
        ag_rect(PIC_BX, PIC_BY + i * PIC_CELL, PIC_BW, 1, COL_GRID_THIN);
    }
    unsigned pborder = p->solved ? AG_OK : COL_GRID_THICK;
    ag_rect(PIC_BX + 5 * PIC_CELL - 1, PIC_BY, 2, PIC_BH, pborder);
    ag_rect(PIC_BX, PIC_BY + 5 * PIC_CELL - 1, PIC_BW, 2, pborder);
    ag_frame(PIC_BX, PIC_BY, PIC_BW, PIC_BH, pborder);
    ag_frame(PIC_BX - 1, PIC_BY - 1, PIC_BW + 2, PIC_BH + 2, pborder);

    /* Selected cursor outline on 10x10 board */
    if (!p->solved) {
        int sx = PIC_BX + p->sel_c * PIC_CELL;
        int sy = PIC_BY + p->sel_r * PIC_CELL;
        ag_frame(sx, sy, PIC_CELL, PIC_CELL, AG_ACCENT);
        ag_frame(sx + 1, sy + 1, PIC_CELL - 2, PIC_CELL - 2, AG_ACCENT);
    }

    if (p->solved && now_ms < p->celebrate_until) {
        draw_celebration(PIC_BX + PIC_BW / 2, PIC_BY + PIC_BH / 2,
                         112, now_ms, p->celebrate_until);
    }

    /* =====================================================================
     * Right Picross Control Panel (x = 322..626, y = 56..328)
     * ===================================================================== */

    /* Puzzle Selector Card (x=322, y=56, w=304, h=64) */
    ag_panel(322, 56, 304, 64, AG_PANEL, AG_BORDER);
    ag_text(330, 62, "SELECT 10x10 PUZZLE", AG_MUTED);
    for (int i = 0; i < PIC_COUNT; ++i) {
        int row = i / 2;
        int col = i % 2;
        int bx = 330 + col * 146;
        int by = 74 + row * 22;
        int done = (int)((app.stats.picross_mask >> i) & 1u);
        char lbl[24];
        int k = 0;
        lbl[0] = 0;
        sb_append_u(lbl, &k, (int)sizeof(lbl), (unsigned)(i + 1));
        sb_append(lbl, &k, (int)sizeof(lbl), ". ");
        sb_append(lbl, &k, (int)sizeof(lbl), PIC_PUZZLES[i].name);
        if (done) sb_append(lbl, &k, (int)sizeof(lbl), " [OK]");

        if (ag_button(bx, by, 140, 19, lbl, p->puzzle_idx == i,
                      PIC_PUZZLES[i].accent, clicked, mx, my)) {
            if (p->puzzle_idx != i) {
                pic_load_puzzle(p, i, now_ms);
                set_status("Loaded 10x10 Nonogram puzzle.");
                dirty = 1;
            }
        }
    }

    /* Live Mini Preview & Telemetry Card (x=322, y=126, w=304, h=76) */
    ag_panel(322, 126, 304, 76, AG_PANEL, AG_BORDER);
    {
        /* 60x60 live pixel-art preview (6px per cell) */
        int px0 = 332;
        int py0 = 134;
        ag_panel(px0 - 2, py0 - 2, 64, 64, AG_WELL, p->solved ? def->accent : AG_BORDER);
        for (int r = 0; r < 10; ++r) {
            for (int c = 0; c < 10; ++c) {
                if (p->cells[r][c] == PIC_FILL) {
                    ag_rect(px0 + c * 6, py0 + r * 6, 6, 6,
                            p->solved ? def->accent : AG_ACCENT);
                } else {
                    ag_rect(px0 + c * 6, py0 + r * 6, 6, 6, 0x0e131eu);
                }
            }
        }

        /* Live Timer & Row/Col progress */
        unsigned sec = p->solved ? p->elapsed_sec : ((now_ms - p->start_ms) / 1000u);
        char tm[16];
        format_mmss(tm, (int)sizeof(tm), sec);
        ag_text(408, 134, "TIMER", AG_MUTED);
        ag_text_s(408, 145, tm, p->solved ? AG_OK : AG_TEXT, 2);

        char st1[32], st2[32], st3[32];
        int k1 = 0, k2 = 0, k3 = 0;
        st1[0] = 0; st2[0] = 0; st3[0] = 0;
        sb_append(st1, &k1, (int)sizeof(st1), "Filled: ");
        sb_append_u(st1, &k1, (int)sizeof(st1), (unsigned)filled_cnt);
        sb_append(st1, &k1, (int)sizeof(st1), "/");
        sb_append_u(st1, &k1, (int)sizeof(st1), (unsigned)p->target_total);

        sb_append(st2, &k2, (int)sizeof(st2), "Rows: ");
        sb_append_u(st2, &k2, (int)sizeof(st2), (unsigned)rows_ok);
        sb_append(st2, &k2, (int)sizeof(st2), "/10  Cols: ");
        sb_append_u(st2, &k2, (int)sizeof(st2), (unsigned)cols_ok);
        sb_append(st2, &k2, (int)sizeof(st2), "/10");

        sb_append(st3, &k3, (int)sizeof(st3), "Nonograms Solved: ");
        sb_append_u(st3, &k3, (int)sizeof(st3), app.stats.picross_solved);

        ag_text(508, 136, st1, AG_TEXT);
        ag_text(408, 170, st2, (rows_ok == 10 && cols_ok == 10) ? AG_OK : AG_MUTED);
        ag_text(408, 185, st3, AG_ACCENT);
    }

    /* Click Mode Selector (x=322, y=208, w=304, h=26) */
    if (ag_button(322, 208, 98, 24, "Click: Cycle",
                  p->tool == PTOOL_CYCLE, AG_ACCENT, clicked, mx, my)) {
        p->tool = PTOOL_CYCLE;
        set_status("Click mode: Cycle (Empty -> Fill -> Mark X).");
        dirty = 1;
    }
    if (ag_button(425, 208, 98, 24, "Tool: Fill",
                  p->tool == PTOOL_FILL, AG_OK, clicked, mx, my)) {
        p->tool = PTOOL_FILL;
        set_status("Click mode: Toggle Fill.");
        dirty = 1;
    }
    if (ag_button(528, 208, 98, 24, "Tool: Mark X",
                  p->tool == PTOOL_MARK_X, AG_ACCENT2, clicked, mx, my)) {
        p->tool = PTOOL_MARK_X;
        set_status("Click mode: Toggle X marker.");
        dirty = 1;
    }

    /* Action Buttons (y = 238, h = 24) */
    if (ag_button(322, 238, 72, 24, "Hint [H]", 0, AG_OK, clicked, mx, my)) {
        pic_action_hint(p, &app.stats, now_ms);
        dirty = 1;
    }
    if (ag_button(399, 238, 72, 24, "Reset", 0, COL_CORAL, clicked, mx, my)) {
        pic_load_puzzle(p, p->puzzle_idx, now_ms);
        set_status("Reset current 10x10 Nonogram.");
        dirty = 1;
    }
    if (ag_button(476, 238, 72, 24, "Reveal", 0, AG_WARN, clicked, mx, my)) {
        pic_action_reveal(p, now_ms);
        dirty = 1;
    }
    if (ag_button(553, 238, 73, 24, "BMP [S]", 0, AG_ACCENT, clicked, mx, my)) {
        *want_bmp = 1;
        dirty = 1;
    }

    /* Celebration / Guide Banner (x=322, y=270, w=304, h=58) */
    if (p->solved) {
        ag_panel(322, 270, 304, 58, COL_EMERALD_BG, AG_OK);
        char tm[16];
        format_mmss(tm, (int)sizeof(tm), p->elapsed_sec);
        char l1[64];
        int k = 0;
        l1[0] = 0;
        sb_append(l1, &k, (int)sizeof(l1), "ARTWORK COMPLETE: ");
        sb_append(l1, &k, (int)sizeof(l1), def->name);
        sb_append(l1, &k, (int)sizeof(l1), " (");
        sb_append(l1, &k, (int)sizeof(l1), tm);
        sb_append(l1, &k, (int)sizeof(l1), ")");
        ag_text(332, 282, l1, AG_OK);
        ag_text(332, 300, "All 10 rows and 10 columns match clues!", AG_TEXT);
        ag_text(332, 313, "Pick another puzzle above or press Tab.", AG_MUTED);
    } else {
        ag_panel(322, 270, 304, 58, AG_WELL, AG_BORDER);
        ag_text(332, 280, "Click cell to Fill/Mark-X (or pick Tool).", AG_TEXT);
        ag_text(332, 296, "Keys: WASD/IJKL Move  Space:Fill  X:Mark", AG_MUTED);
        ag_text(332, 311, "Green clues = satisfied run-length line!", AG_OK);
    }

    return dirty;
}

/* =========================================================================
 * Full Frame Render & Interaction Dispatcher
 * ========================================================================= */

static int render_frame(int clicked, int mx, int my, unsigned now_ms, int *want_bmp) {
    int dirty = 0;

    ag_clear(AG_BG);
    ag_topbar("VibeSudoku", "Logic Puzzle Studio",
              app.tab == TAB_SUDOKU ? "SUDOKU 9x9" : "PICROSS 10x10");

    /* Tab Strip (y = 26..50) */
    ag_rect(0, 24, AG_W, 27, 0x131926u);
    ag_rect(0, 50, AG_W, 1, AG_BORDER);

    if (ag_button(14, 27, 146, 20, "1. Sudoku Studio",
                  app.tab == TAB_SUDOKU, AG_ACCENT, clicked, mx, my)) {
        if (app.tab != TAB_SUDOKU) {
            app.tab = TAB_SUDOKU;
            set_status("Switched to Sudoku Studio (9x9).");
            dirty = 1;
        }
    }
    if (ag_button(166, 27, 146, 20, "2. Picross 10x10",
                  app.tab == TAB_PICROSS, AG_ACCENT2, clicked, mx, my)) {
        if (app.tab != TAB_PICROSS) {
            app.tab = TAB_PICROSS;
            set_status("Switched to Picross / Nonogram (10x10).");
            dirty = 1;
        }
    }

    /* Career summary badge on right side of tab strip */
    {
        int pic_unique = 0;
        for (int i = 0; i < PIC_COUNT; ++i) {
            if ((app.stats.picross_mask >> i) & 1u) ++pic_unique;
        }
        char badge[64];
        int p = 0;
        badge[0] = 0;
        sb_append(badge, &p, (int)sizeof(badge), "Career  Sudoku:");
        sb_append_u(badge, &p, (int)sizeof(badge), stats_total_sudoku(&app.stats));
        sb_append(badge, &p, (int)sizeof(badge), "  Picross:");
        sb_append_u(badge, &p, (int)sizeof(badge), (unsigned)pic_unique);
        sb_append(badge, &p, (int)sizeof(badge), "/4");
        int bw = ag_slen(badge) * 6;
        ag_panel(AG_W - bw - 22, 29, bw + 12, 16, AG_WELL, AG_BORDER);
        ag_text(AG_W - bw - 16, 33, badge, AG_MUTED);
    }

    if (app.tab == TAB_SUDOKU) {
        if (render_sudoku_tab(clicked, mx, my, now_ms, want_bmp)) dirty = 1;
    } else {
        if (render_picross_tab(clicked, mx, my, now_ms, want_bmp)) dirty = 1;
    }

    ag_statusbar(app.status, "Tab:Mode  Q/Esc:Quit");
    return dirty;
}

/* =========================================================================
 * Interactive BMP Export Helper
 * ========================================================================= */

static void do_interactive_bmp_export(unsigned now_ms) {
    int dummy = 0;
    render_frame(0, 0, 0, now_ms, &dummy);
    char path[96];
    long rc = export_studio_bmp(path, (int)sizeof(path));
    if (rc > 54) {
        char msg[96];
        int p = 0;
        msg[0] = 0;
        sb_append(msg, &p, (int)sizeof(msg), "Exported BMP -> ");
        sb_append(msg, &p, (int)sizeof(msg), path);
        set_status(msg);
    } else {
        char msg[96];
        int p = 0;
        msg[0] = 0;
        sb_append(msg, &p, (int)sizeof(msg), "BMP export failed (err ");
        sb_append_u(msg, &p, (int)sizeof(msg), (unsigned)(-rc));
        sb_append(msg, &p, (int)sizeof(msg), ")");
        set_status(msg);
    }
}

/* =========================================================================
 * Keyboard Input Handling
 * ========================================================================= */

static int handle_key(int k, unsigned now_ms, int *dirty, int *want_bmp) {
    if (k == 'q' || k == 'Q' || k == 27) {
        return 1; /* Quit */
    }

    if (k == '\t') {
        app.tab = (app.tab == TAB_SUDOKU) ? TAB_PICROSS : TAB_SUDOKU;
        set_status(app.tab == TAB_SUDOKU ? "Switched to Sudoku Studio (9x9)."
                                         : "Switched to Picross / Nonogram (10x10).");
        *dirty = 1;
        return 0;
    }

    /* Shift+S or 'b'/'B'/'e'/'E' exports BMP (lowercase 's' moves cursor down) */
    if (k == 'S' || k == 'b' || k == 'B' || k == 'e' || k == 'E') {
        *want_bmp = 1;
        *dirty = 1;
        return 0;
    }

    if (app.tab == TAB_SUDOKU) {
        SudokuState *g = &app.sdk;
        if (k == 'w' || k == 'W' || k == 'i' || k == 'I') {
            g->sel_r = (g->sel_r + 8) % 9;
            *dirty = 1;
        } else if (k == 's' || k == 'k' || k == 'K') {
            g->sel_r = (g->sel_r + 1) % 9;
            *dirty = 1;
        } else if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
            g->sel_c = (g->sel_c + 8) % 9;
            *dirty = 1;
        } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
            g->sel_c = (g->sel_c + 1) % 9;
            *dirty = 1;
        } else if (k >= '1' && k <= '9') {
            sudoku_place_digit(g, &app.stats, k - '0', now_ms);
            *dirty = 1;
        } else if (k == '0' || k == '\b' || k == 127) {
            sudoku_place_digit(g, &app.stats, 0, now_ms);
            *dirty = 1;
        } else if (k == 'n' || k == 'N') {
            g->notes_mode ^= 1;
            set_status(g->notes_mode ? "Pencil Notes mode ON."
                                     : "Pencil Notes mode OFF.");
            *dirty = 1;
        } else if (k == 'h' || k == 'H') {
            sudoku_action_hint(g, &app.stats, now_ms);
            *dirty = 1;
        } else if (k == 'c' || k == 'C') {
            sudoku_action_check(g, &app.stats, now_ms);
            *dirty = 1;
        } else if (k == 'r' || k == 'R') {
            sudoku_generate(g, g->diff, &app.rng, now_ms);
            set_status("Generated fresh randomized Sudoku!");
            *dirty = 1;
        }
    } else {
        PicrossState *p = &app.pic;
        if (k == 'w' || k == 'W' || k == 'i' || k == 'I') {
            p->sel_r = (p->sel_r + 9) % 10;
            *dirty = 1;
        } else if (k == 's' || k == 'k' || k == 'K') {
            p->sel_r = (p->sel_r + 1) % 10;
            *dirty = 1;
        } else if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
            p->sel_c = (p->sel_c + 9) % 10;
            *dirty = 1;
        } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
            p->sel_c = (p->sel_c + 1) % 10;
            *dirty = 1;
        } else if (k == ' ' || k == '\n') {
            pic_apply_cell(p, &app.stats, p->sel_r, p->sel_c, PTOOL_FILL, now_ms);
            *dirty = 1;
        } else if (k == 'x' || k == 'X') {
            pic_apply_cell(p, &app.stats, p->sel_r, p->sel_c, PTOOL_MARK_X, now_ms);
            *dirty = 1;
        } else if (k == '0' || k == '\b' || k == 127) {
            if (!p->solved) {
                p->cells[p->sel_r][p->sel_c] = PIC_EMPTY;
                pic_check_victory(p, &app.stats, now_ms);
                *dirty = 1;
            }
        } else if (k == 'h' || k == 'H') {
            pic_action_hint(p, &app.stats, now_ms);
            *dirty = 1;
        } else if (k >= '1' && k <= '4') {
            pic_load_puzzle(p, k - '1', now_ms);
            set_status("Switched 10x10 Nonogram puzzle.");
            *dirty = 1;
        } else if (k == 'r' || k == 'R') {
            pic_load_puzzle(p, p->puzzle_idx, now_ms);
            set_status("Reset current 10x10 Nonogram.");
            *dirty = 1;
        }
    }

    return 0;
}

/* =========================================================================
 * CLI Usage & Offscreen --self-test
 * ========================================================================= */

static void print_usage(void) {
    vibe_print(
        "VibeSudoku - Sudoku & 10x10 Picross Logic Puzzle Studio (640x360)\n"
        "Usage:\n"
        "  vibesudoku               Launch interactive Logic Puzzle Studio\n"
        "  vibesudoku --help        Print this usage summary\n"
        "  vibesudoku --self-test   Verify Sudoku generator/solver, Nonogram clues, BMP\n"
        "\n"
        "Sudoku Controls:\n"
        "  Click / WASD / IJKL      Select cell\n"
        "  1-9                      Place digit (or toggle pencil mark in Notes mode)\n"
        "  0 / Backspace            Erase cell\n"
        "  N                        Toggle Pencil Notes mode (3x3 candidates)\n"
        "  H / C / R                Hint / Check / New Puzzle\n"
        "Picross (10x10) Controls:\n"
        "  Click / Space / X        Fill cell / Mark X (or Cycle mode)\n"
        "  1-4 / H / R              Select Rocket/Heart/Smiley/Anchor / Hint / Reset\n"
        "Global Controls:\n"
        "  Tab                      Switch between Sudoku and Picross tabs\n"
        "  Shift+S / B / E          Export studio screenshot (/home/user/vibesudoku.bmp)\n"
        "  Q / Esc                  Quit\n"
    );
}

static int verify_picross_clues(void) {
    PicrossState p;
    for (int idx = 0; idx < PIC_COUNT; ++idx) {
        pic_load_puzzle(&p, idx, 0u);

        /* Sum of row clues must equal sum of col clues and target_total */
        int row_sum = 0;
        int col_sum = 0;
        for (int i = 0; i < 10; ++i) {
            for (int k = 0; k < p.row_clue_cnt[i]; ++k) row_sum += p.row_clues[i][k];
            for (int k = 0; k < p.col_clue_cnt[i]; ++k) col_sum += p.col_clues[i][k];
        }
        if (row_sum != p.target_total || col_sum != p.target_total || p.target_total < 20) {
            return 0;
        }

        /* Empty grid must NOT be solved; target grid MUST be solved */
        if (pic_is_solved(&p)) return 0;
        for (int r = 0; r < 10; ++r) {
            for (int c = 0; c < 10; ++c) p.cells[r][c] = p.target[r][c];
        }
        if (!pic_is_solved(&p)) return 0;

        /* Verify exact spot-checked clues for each handcrafted puzzle */
        if (idx == 0) {
            /* Rocket row 7 = "###.##.###" -> (3, 2, 3), col 4 -> (3, 5) */
            static const int exp_r7[5] = { 3, 2, 3, 0, 0 };
            static const int exp_c4[5] = { 3, 5, 0, 0, 0 };
            if (!pic_runs_equal(p.row_clues[7], p.row_clue_cnt[7], exp_r7, 3)) return 0;
            if (!pic_runs_equal(p.col_clues[4], p.col_clue_cnt[4], exp_c4, 2)) return 0;
        } else if (idx == 1) {
            /* Heart row 0 = ".###..###." -> (3, 3), row 2 = "##########" -> (10) */
            static const int exp_r0[5] = { 3, 3, 0, 0, 0 };
            static const int exp_r2[5] = { 10, 0, 0, 0, 0 };
            if (!pic_runs_equal(p.row_clues[0], p.row_clue_cnt[0], exp_r0, 2)) return 0;
            if (!pic_runs_equal(p.row_clues[2], p.row_clue_cnt[2], exp_r2, 1)) return 0;
        } else if (idx == 2) {
            /* Smiley row 3 = "#..#..#..#" -> (1, 1, 1, 1), row 7 = "#..####..#" -> (1, 4, 1) */
            static const int exp_r3[5] = { 1, 1, 1, 1, 0 };
            static const int exp_r7[5] = { 1, 4, 1, 0, 0 };
            if (!pic_runs_equal(p.row_clues[3], p.row_clue_cnt[3], exp_r3, 4)) return 0;
            if (!pic_runs_equal(p.row_clues[7], p.row_clue_cnt[7], exp_r7, 3)) return 0;
        } else if (idx == 3) {
            /* Anchor row 7 = "##..##..##" -> (2, 2, 2), col 4 -> (1, 8) */
            static const int exp_r7[5] = { 2, 2, 2, 0, 0 };
            static const int exp_c4[5] = { 1, 8, 0, 0, 0 };
            if (!pic_runs_equal(p.row_clues[7], p.row_clue_cnt[7], exp_r7, 3)) return 0;
            if (!pic_runs_equal(p.col_clues[4], p.col_clue_cnt[4], exp_c4, 2)) return 0;
        }
    }
    return 1;
}

static int run_self_test(void) {
    /* Headless-safe offscreen allocation (do not open graphical canvas) */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vibesudoku: FAIL alloc framebuffer\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("vibesudoku: FAIL alloc io scratch\n");
            return 1;
        }
    }

    vu_memset(&app, 0, sizeof(app));
    app.tab = TAB_SUDOKU;
    app.rng = 0x50d0c0deu ^ (unsigned)vibe_clock_ms();

    /* 1. Generate a randomized Medium Sudoku board */
    sudoku_generate(&app.sdk, DIFF_MEDIUM, &app.rng, 0u);
    int clues = sudoku_count_filled(app.sdk.board);
    if (clues < 20 || clues > 50) {
        vibe_print("vibesudoku: FAIL unexpected medium clue count\n");
        return 1;
    }

    /* 2. Solve with real recursive backtracking solver & verify uniqueness + 1..9 */
    if (sudoku_count_conflicts(app.sdk.board) != 0) {
        vibe_print("vibesudoku: FAIL generated board has conflicts\n");
        return 1;
    }
    unsigned char solved[81];
    vu_memset(solved, 0, sizeof(solved));
    int sols = sudoku_solve(app.sdk.board, solved, 2, 100000);
    if (sols != 1) {
        vibe_print("vibesudoku: FAIL medium puzzle not uniquely solvable\n");
        return 1;
    }
    if (!sudoku_verify_complete(solved) || sudoku_count_conflicts(solved) != 0) {
        vibe_print("vibesudoku: FAIL solved board invalid\n");
        return 1;
    }
    for (int i = 0; i < 81; ++i) {
        if (app.sdk.board[i] != 0 && app.sdk.board[i] != solved[i]) {
            vibe_print("vibesudoku: FAIL solver modified given clue\n");
            return 1;
        }
        if (solved[i] != app.sdk.solution[i]) {
            vibe_print("vibesudoku: FAIL solution mismatch\n");
            return 1;
        }
    }

    /* 3. Verify Nonogram 10x10 clue calculation for all 4 puzzles */
    if (!verify_picross_clues()) {
        vibe_print("vibesudoku: FAIL nonogram clue verification\n");
        return 1;
    }

    /* 4. Verify persistent stats serialize/parse round-trip */
    StudioStats st_a, st_b;
    vu_memset(&st_a, 0, sizeof(st_a));
    st_a.easy_solved = 3;
    st_a.medium_solved = 2;
    st_a.hard_solved = 1;
    st_a.easy_best = 95;
    st_a.medium_best = 184;
    st_a.hard_best = 312;
    st_a.picross_solved = 4;
    st_a.picross_mask = 0x0fu;
    char sbuf[512];
    if (stats_serialize(&st_a, sbuf, (int)sizeof(sbuf)) <= 0 ||
        !stats_parse(sbuf, &st_b) ||
        vu_memcmp(&st_a, &st_b, sizeof(StudioStats)) != 0) {
        vibe_print("vibesudoku: FAIL stats round-trip\n");
        return 1;
    }

    /* 5. Render studio UI with solved Medium Sudoku + sample notes and export BMP */
    sudoku_action_auto_notes(&app.sdk);
    set_status("Self-test: Medium Sudoku uniquely solved & verified!");
    int dummy = 0;
    render_frame(0, 0, 0, 1000u, &dummy);

    const char *test_bmp = "/home/user/vibesudoku-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd <= 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd16(ag_io_scratch + 28) != 24u ||
            ag_rd32(ag_io_scratch + 18) != 160u ||
            ag_rd32(ag_io_scratch + 22) != 90u) {
            vibe_print("vibesudoku: FAIL existing test bmp invalid\n");
            return 1;
        }
    } else if (rc <= 54) {
        vibe_print("vibesudoku: FAIL bmp export err ");
        vu_print_i64(-rc);
        vibe_print("\n");
        return 1;
    }

    vibe_print("vibesudoku: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Studio Loop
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
        vibe_print("vibesudoku: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibesudoku: failed to open 640x360 canvas\n");
        return 1;
    }

    vu_memset(&app, 0, sizeof(app));
    unsigned now_ms = (unsigned)vibe_clock_ms();
    app.rng = 0x71be50du ^ now_ms ^ (now_ms << 11);
    app.tab = TAB_SUDOKU;
    stats_load(&app.stats);

    sudoku_generate(&app.sdk, DIFF_MEDIUM, &app.rng, now_ms);
    app.pic.tool = PTOOL_CYCLE;
    pic_load_puzzle(&app.pic, 0, now_ms);
    set_status("WASD/Click:Select | 1-9:Place | N:Notes | H:Hint | C:Check | Shift+S:BMP");

    int dirty = 1;
    int want_bmp = 0;

    for (;;) {
        now_ms = (unsigned)vibe_clock_ms();

        /* Live timer tick (1 Hz) and celebration animation refresh */
        unsigned cur_sec = now_ms / 1000u;
        if (cur_sec != app.last_tick_sec) {
            app.last_tick_sec = cur_sec;
            if ((app.tab == TAB_SUDOKU && !app.sdk.solved) ||
                (app.tab == TAB_PICROSS && !app.pic.solved)) {
                dirty = 1;
            }
        }
        if ((app.tab == TAB_SUDOKU && app.sdk.solved && now_ms < app.sdk.celebrate_until) ||
            (app.tab == TAB_PICROSS && app.pic.solved && now_ms < app.pic.celebrate_until)) {
            dirty = 1;
        }

        if (want_bmp) {
            do_interactive_bmp_export(now_ms);
            want_bmp = 0;
            dirty = 1;
        }

        if (dirty) {
            render_frame(0, 0, 0, now_ms, &want_bmp);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        /* Drain pending keyboard input */
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (handle_key((int)k, now_ms, &dirty, &want_bmp)) {
                quit = 1;
                break;
            }
        }
        if (quit) break;

        /* Drain pending mouse clicks */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            long mx = vibe_mouse_x();
            long my = vibe_mouse_y();
            if (mx < 0 || my < 0) { quit = 1; break; }
            if (render_frame(1, (int)mx, (int)my, now_ms, &want_bmp)) {
                dirty = 1;
            }
        }
        if (quit) break;

        if (!dirty && !want_bmp) {
            if (vibe_sleep(20) < 0) break;
        }
    }

    return 0;
}
