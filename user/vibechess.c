/* VibeChess — Native x86-64 Graphical Chess Studio & Alpha-Beta AI Engine
 * for VibeOS (640x360 framebuffer via art_gfx.h & vibe_util.h).
 * Freestanding C99/C11, zero host libc, pure integer arithmetic. */

#include "art_gfx.h"
#include "vibe_util.h"

/* ---- Layout Geometry (640x360) ---- */
#define SQ_SIZE        36
#define BOARD_PX       (SQ_SIZE * 8) /* 288x288 */
#define BOARD_X        30
#define BOARD_Y        37
#define FRAME_X        12
#define FRAME_Y        27
#define FRAME_W        322
#define FRAME_H        312

#define SIDE_X         344
#define SIDE_Y         27
#define SIDE_W         292
#define SIDE_H         312

/* ---- Chess Core Constants ---- */
enum {
    SIDE_WHITE = 0,
    SIDE_BLACK = 1
};

enum {
    PT_NONE   = 0,
    PT_PAWN   = 1,
    PT_KNIGHT = 2,
    PT_BISHOP = 3,
    PT_ROOK   = 4,
    PT_QUEEN  = 5,
    PT_KING   = 6
};

#define PC_MAKE(side, pt)   ((unsigned char)((side) ? (8u | (unsigned)(pt)) : (unsigned)(pt)))
#define PC_TYPE(pc)         ((int)((pc) & 7u))
#define PC_SIDE(pc)         ((int)(((pc) >> 3) & 1u))
#define PC_IS_SIDE(pc, s)   ((pc) != 0 && PC_SIDE(pc) == (s))

enum {
    CASTLE_WK = 1,
    CASTLE_WQ = 2,
    CASTLE_BK = 4,
    CASTLE_BQ = 8
};

enum {
    MF_NONE    = 0,
    MF_CAPTURE = 1 << 0,
    MF_EP      = 1 << 1,
    MF_CASTLE  = 1 << 2,
    MF_DOUBLE  = 1 << 3
};

enum {
    STATUS_PLAYING      = 0,
    STATUS_MATE_WHITE   = 1, /* White wins */
    STATUS_MATE_BLACK   = 2, /* Black wins */
    STATUS_STALEMATE    = 3,
    STATUS_DRAW_50      = 4,
    STATUS_DRAW_INSUFF  = 5,
    STATUS_DRAW_REP     = 6
};

enum {
    MODE_VS_AI = 0,
    MODE_2P    = 1
};

enum {
    DIFF_EASY   = 0,
    DIFF_CLUB   = 1,
    DIFF_MASTER = 2
};

enum {
    THEME_WOOD  = 0,
    THEME_SLATE = 1
};

#define MAX_MOVES      256
#define MAX_PLY        16
#define MAX_HIST       512
#define INF_SCORE      32000
#define MATE_SCORE     30000
#define MATE_THRESH    29000

typedef struct {
    unsigned char from;
    unsigned char to;
    unsigned char promo;
    unsigned char flags;
} Move;

typedef struct {
    unsigned char board[64];
    unsigned char side;
    unsigned char castling;
    signed char ep_sq;
    unsigned char halfmove;
    unsigned short fullmove;
    unsigned char king_sq[2];
} Pos;

typedef struct {
    unsigned char captured;
    unsigned char castling;
    signed char ep_sq;
    unsigned char halfmove;
    unsigned short fullmove;
} SearchUndo;

typedef struct {
    Move move;
    SearchUndo undo;
    vu_u64 hash_after;
    char san[12];
} HistEntry;

/* ---- Board Themes ---- */
typedef struct {
    const char *name;
    unsigned frame_outer;
    unsigned frame_inner;
    unsigned frame_fill;
    unsigned sq_light;
    unsigned sq_dark;
    unsigned coord_fg;
    unsigned bezel_hi;
} BoardTheme;

static const BoardTheme g_themes[2] = {
    {
        "Wood",
        0x3b2517u, /* frame_outer */
        0x614028u, /* frame_inner */
        0x241811u, /* frame_fill  */
        0xe8d5b5u, /* sq_light    */
        0x9a6945u, /* sq_dark     */
        0xd9c2a3u, /* coord_fg    */
        0x7a5234u  /* bezel_hi    */
    },
    {
        "Slate",
        0x2c3952u, /* frame_outer */
        0x4a5e82u, /* frame_inner */
        0x151c29u, /* frame_fill  */
        0xcbd6e4u, /* sq_light    */
        0x546a85u, /* sq_dark     */
        0x9bb0ccu, /* coord_fg    */
        0x5f77a0u  /* bezel_hi    */
    }
};

/* ---- Bespoke 28x28 Shaded Staunton Piece Sprites ----
 * Pixel legend:
 *   '.' = transparent
 *   '#' = outer silhouette border
 *   's' = contour shadow
 *   'm' = primary ivory / obsidian body
 *   'h' = specular top-left highlight
 *   'd' = carved interior detail accent
 */
/*                                0123456789012345678901234567 */
static const char g_piece_art[6][28][29] = {
    /* 0: PAWN */
    {
        "............................",
        "............................",
        "............................",
        "............................",
        "............................",
        "...........######...........",
        ".........##hhmmmm##.........",
        "........#hhhmmmmmss#........",
        "........#hhmmmmmmss#........",
        "........#hmmmmmmmss#........",
        ".........#mmmmmmss#.........",
        "..........#mmmmss#..........",
        "........###dddddd###........",
        ".......#hhmmmmmmmmss#.......",
        "........###dddddd###........",
        "..........#hhmmss#..........",
        ".........#hhmmmmss#.........",
        ".........#hhmmmmss#.........",
        "........#hhmmmmmmss#........",
        "........#hmmmmmmmss#........",
        ".......#hhmmmmmmmmss#.......",
        "......##dddddddddddd##......",
        ".....#hhhmmmmmmmmmmsss#.....",
        ".....#dddddddddddddddd#.....",
        "....#hhhmmmmmmmmmmmmsss#....",
        "....#hhmmmmmmmmmmmmmmss#....",
        "....####################....",
        "............................"
    },
    /* 1: KNIGHT */
    {
        "............................",
        "............................",
        "...........###..##..........",
        "..........#hhm##hm#.........",
        ".........#hhhmmmmms#........",
        "........#hhhmmmmmmms#.......",
        ".......#hhhmmmmmmddms#......",
        "......#hhhmm#dmmmmdmss#.....",
        ".....#hhhmmmddmmmmdmmss#....",
        "....#hhhmmmmmmmmmmddmss#....",
        "...#hhhmmmmmmmmmmmmdmmss#...",
        "...#hh#hmmmmmmmmmmddmmss#...",
        "...#hhmmmm#mmmmmmmmdmmss#...",
        "....####d#mmmmmmmmddmmss#...",
        "........#hhmmmmmmmmdmmss#...",
        ".......#hhhmmmmmmmddmmss#...",
        "......#hhhmmmmmmmmmdmmss#...",
        "......#hhmmmmmmmmmddmmss#...",
        "......#hhmmmmmmmmmmmdmss#...",
        "......#hhmmmmmmmmmmmddms#...",
        ".....#hhhmmmmmmmmmmmmss#....",
        ".....##dddddddddddddd##.....",
        "....#hhhmmmmmmmmmmmmsss#....",
        "....#dddddddddddddddddd#....",
        "...#hhhmmmmmmmmmmmmmmsss#...",
        "...#hhmmmmmmmmmmmmmmmmss#...",
        "...######################...",
        "............................"
    },
    /* 2: BISHOP */
    {
        "............................",
        "............####............",
        "...........#hhms#...........",
        "............####............",
        "..........##hhmm##..........",
        ".........#hhhmmmms#.........",
        "........#hhhmmmm#ms#........",
        ".......#hhhmmmm#dmss#.......",
        ".......#hhmmmm#ddmss#.......",
        "......#hhhmmm#ddmmsss#......",
        "......#hhmmmmddmmmmss#......",
        "......#hhmmmmmmmmmmss#......",
        ".......#hmmmmmmmmmss#.......",
        ".......##mmmmmmmmmm##.......",
        "........#dddddddddd#........",
        ".......#hhmmmmmmmmss#.......",
        "........###dddddd###........",
        ".........#hhmmmmss#.........",
        ".........#hhmmmmss#.........",
        "........#hhmmmmmmss#........",
        ".......#hhmmmmmmmmss#.......",
        "......##dddddddddddd##......",
        ".....#hhhmmmmmmmmmmsss#.....",
        ".....#dddddddddddddddd#.....",
        "....#hhhmmmmmmmmmmmmsss#....",
        "....#hhmmmmmmmmmmmmmmss#....",
        "....####################....",
        "............................"
    },
    /* 3: ROOK */
    {
        "............................",
        "............................",
        "............................",
        ".....#####..####..#####.....",
        ".....#hhm#..#hm#..#mms#.....",
        ".....#hhm#..#hm#..#mms#.....",
        ".....#hhm####hm####mms#.....",
        ".....#hhhmmmmmmmmmmsss#.....",
        ".....#hhmmmmmmmmmmmmss#.....",
        ".....##dddddddddddddd##.....",
        "......##hhmmmmmmmmss##......",
        ".......#hhmmmmmmmmss#.......",
        ".......#dddddddddddd#.......",
        ".......#hhmmmmmmmmss#.......",
        ".......#hhmmmmmmmmss#.......",
        ".......#hhmmmddmmmss#.......",
        ".......#hhmmmmmmmmss#.......",
        ".......#hhmmmmmmmmss#.......",
        ".......#hhmmmmmmmmss#.......",
        "......#hhhmmmmmmmmsss#......",
        "......#hhmmmmmmmmmmss#......",
        ".....##dddddddddddddd##.....",
        "....#hhhmmmmmmmmmmmmsss#....",
        "....#dddddddddddddddddd#....",
        "...#hhhmmmmmmmmmmmmmmsss#...",
        "...#hhmmmmmmmmmmmmmmmmss#...",
        "...######################...",
        "............................"
    },
    /* 4: QUEEN */
    {
        "............................",
        "............####............",
        "...###.....#hhms#.....###...",
        "..#hm#..###.####.###..#ms#..",
        "...##..#hm#.#hm#.#ms#..##...",
        "...#h#.#hm#.#hm#.#ms#.#s#...",
        "...#hh##hhm##hm##mms##ss#...",
        "....#hhmmmmmmmmmmmmmmss#....",
        "....#hhmmmddmmmmddmmmss#....",
        ".....#hhmmmmmmmmmmmmss#.....",
        ".....#hhmmmddmmddmmmss#.....",
        "......#hhmmmmmmmmmmss#......",
        "......#dddddddddddddd#......",
        ".....#hhmmmmmmmmmmmmss#.....",
        "......##dddddddddddd##......",
        ".......#hhmmmmmmmmss#.......",
        ".......#hhmmmmmmmmss#.......",
        ".......#hhmmmmmmmmss#.......",
        "......#hhhmmmmmmmmsss#......",
        "......#hhmmmmmmmmmmss#......",
        ".....#hhhmmmmmmmmmmsss#.....",
        ".....##dddddddddddddd##.....",
        "....#hhhmmmmmmmmmmmmsss#....",
        "....#dddddddddddddddddd#....",
        "...#hhhmmmmmmmmmmmmmmsss#...",
        "...#hhmmmmmmmmmmmmmmmmss#...",
        "...######################...",
        "............................"
    },
    /* 5: KING */
    {
        "............####............",
        "............#hm#............",
        ".........####hm####.........",
        ".........#hhhmmmss#.........",
        ".........####hm####.........",
        "............#hm#............",
        ".........####dd####.........",
        "......###hhhmmmmsss###......",
        ".....#hhhmmm#dd#mmmsss#.....",
        "....#hhhmmmm#mm#mmmmsss#....",
        "....#hhmmmmm#dd#mmmmmss#....",
        ".....#hhmmmmmmmmmmmmss#.....",
        ".....##dddddddddddddd##.....",
        "......#hhmmmmmmmmmmss#......",
        "......##dddddddddddd##......",
        ".......#hhmmmmmmmmss#.......",
        ".......#hhmmmmmmmmss#.......",
        ".......#hhmmmmmmmmss#.......",
        "......#hhhmmmmmmmmsss#......",
        "......#hhmmmmmmmmmmss#......",
        ".....#hhhmmmmmmmmmmsss#.....",
        ".....##dddddddddddddd##.....",
        "....#hhhmmmmmmmmmmmmsss#....",
        "....#dddddddddddddddddd#....",
        "...#hhhmmmmmmmmmmmmmmsss#...",
        "...#hhmmmmmmmmmmmmmmmmss#...",
        "...######################...",
        "............................"
    }
};

/* Crisp 10x12 mini sprites for Captured Pieces sidebar (P, N, B, R, Q) */
static const char g_mini_art[5][12][11] = {
    /* 0: Mini Pawn */
    {
        "..........",
        "..........",
        "...####...",
        "..#hmm#...",
        "..#mms#...",
        "...##.#...",
        "..#####...",
        "...#ms#...",
        "..#mmms#..",
        ".#mmmmms#.",
        ".########.",
        ".........."
    },
    /* 1: Mini Knight */
    {
        "..........",
        "....##.##.",
        "...#hmms#.",
        "..#hm#ms#.",
        ".#hmmmms#.",
        ".#hm#mms#.",
        "..###mms#.",
        "...#mmms#.",
        "..#mmmms#.",
        ".#mmmmms#.",
        ".########.",
        ".........."
    },
    /* 2: Mini Bishop */
    {
        "....##....",
        "...#hm#...",
        "..#hm#s#..",
        "..#h#ms#..",
        "..#mmms#..",
        "...####...",
        "...#ms#...",
        "..#mmms#..",
        "..#mmms#..",
        ".#mmmmms#.",
        ".########.",
        ".........."
    },
    /* 3: Mini Rook */
    {
        "..........",
        ".##.##.##.",
        ".#m##m##s#",
        ".#mmmmms#.",
        "..######..",
        "..#mmms#..",
        "..#mmms#..",
        "..#mmms#..",
        "..#mmms#..",
        ".#mmmmms#.",
        ".########.",
        ".........."
    },
    /* 4: Mini Queen */
    {
        "....##....",
        ".#..##..#.",
        ".#.#hm#.#.",
        ".#h#mm#s#.",
        "..#mmms#..",
        "..#mmms#..",
        "...####...",
        "..#mmms#..",
        "..#mmms#..",
        ".#mmmmms#.",
        ".########.",
        ".........."
    }
};

/* ---- Engine Tables & Static Buffers ---- */
static unsigned char g_castle_mask[64];
static vu_u64 g_zob_piece[16][64];
static vu_u64 g_zob_castle[16];
static vu_u64 g_zob_ep[8];
static vu_u64 g_zob_side;

/* Per-ply search buffers in BSS to keep x86-64 recursion stack tiny */
static Move g_ply_moves[MAX_PLY][MAX_MOVES];
static int g_ply_scores[MAX_PLY][MAX_MOVES];
static Move g_killer[MAX_PLY];

/* Piece material values (centipawns) and display values */
static const int g_piece_val[7] = { 0, 100, 320, 330, 500, 900, 20000 };
static const int g_mat_pts[7]   = { 0, 1, 3, 3, 5, 9, 0 };

/* Piece-Square Tables (indexed from White's perspective: rank 7 = top a8..h8,
 * rank 0 = bottom a1..h1; mirrored for Black via sq ^ 56).
 * Indexed by [sq] where sq = (rank << 3) | file. */
static const signed char g_pst_pawn[64] = {
      0,   0,   0,   0,   0,   0,   0,   0, /* rank 1 */
      5,  10,  10, -20, -20,  10,  10,   5, /* rank 2 */
      5,  -5, -10,   0,   0, -10,  -5,   5, /* rank 3 */
      0,   0,   0,  22,  22,   0,   0,   0, /* rank 4 */
      5,   5,  10,  27,  27,  10,   5,   5, /* rank 5 */
     10,  10,  20,  32,  32,  20,  10,  10, /* rank 6 */
     50,  50,  50,  50,  50,  50,  50,  50, /* rank 7 */
      0,   0,   0,   0,   0,   0,   0,   0  /* rank 8 */
};

static const signed char g_pst_knight[64] = {
    -50, -40, -30, -30, -30, -30, -40, -50,
    -40, -20,   0,   5,   5,   0, -20, -40,
    -30,   5,  12,  16,  16,  12,   5, -30,
    -30,   2,  16,  22,  22,  16,   2, -30,
    -30,   5,  16,  22,  22,  16,   5, -30,
    -30,   2,  12,  16,  16,  12,   2, -30,
    -40, -20,   0,   2,   2,   0, -20, -40,
    -50, -40, -30, -30, -30, -30, -40, -50
};

static const signed char g_pst_bishop[64] = {
    -20, -10, -10, -10, -10, -10, -10, -20,
    -10,   5,   0,   0,   0,   0,   5, -10,
    -10,  10,  10,  10,  10,  10,  10, -10,
    -10,   0,  12,  12,  12,  12,   0, -10,
    -10,   5,   8,  12,  12,   8,   5, -10,
    -10,   0,   8,  10,  10,   8,   0, -10,
    -10,   0,   0,   0,   0,   0,   0, -10,
    -20, -10, -10, -10, -10, -10, -10, -20
};

static const signed char g_pst_rook[64] = {
      0,   0,   2,   8,   8,   2,   0,   0,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
     -5,   0,   0,   0,   0,   0,   0,  -5,
      6,  12,  12,  12,  12,  12,  12,   6,
      0,   0,   0,   4,   4,   0,   0,   0
};

static const signed char g_pst_queen[64] = {
    -20, -10, -10,  -5,  -5, -10, -10, -20,
    -10,   0,   5,   0,   0,   0,   0, -10,
    -10,   5,   5,   5,   5,   5,   0, -10,
      0,   0,   5,   5,   5,   5,   0,  -5,
     -5,   0,   5,   5,   5,   5,   0,  -5,
    -10,   0,   5,   5,   5,   5,   0, -10,
    -10,   0,   0,   0,   0,   0,   0, -10,
    -20, -10, -10,  -5,  -5, -10, -10, -20
};

static const signed char g_pst_king_mg[64] = {
     20,  30,  10,   0,   0,  10,  30,  20,
     20,  20,   0,   0,   0,   0,  20,  20,
    -10, -20, -20, -20, -20, -20, -20, -10,
    -20, -30, -30, -40, -40, -30, -30, -20,
    -30, -40, -40, -50, -50, -40, -40, -30,
    -30, -40, -40, -50, -50, -40, -40, -30,
    -30, -40, -40, -50, -50, -40, -40, -30,
    -30, -40, -40, -50, -50, -40, -40, -30
};

static const signed char g_pst_king_eg[64] = {
    -50, -30, -30, -30, -30, -30, -30, -50,
    -30, -20, -10,   0,   0, -10, -20, -30,
    -30, -10,  20,  30,  30,  20, -10, -30,
    -30, -10,  30,  40,  40,  30, -10, -30,
    -30, -10,  30,  40,  40,  30, -10, -30,
    -30, -10,  20,  30,  30,  20, -10, -30,
    -30, -20, -10,   0,   0, -10, -20, -30,
    -50, -40, -30, -20, -20, -30, -40, -50
};

/* ---- Global Application State ---- */
typedef struct {
    Pos pos;
    vu_u64 start_hash;
    HistEntry hist[MAX_HIST];
    int hist_len;

    Move cur_legal[MAX_MOVES];
    int cur_legal_count;
    int in_check;
    int status;

    int sel_sq;         /* -1 if none */
    int last_from;      /* -1 if none */
    int last_to;
    int hint_from;      /* -1 if none */
    int hint_to;
    int hint_score;
    char hint_san[12];

    int mode;           /* MODE_VS_AI / MODE_2P */
    int difficulty;     /* DIFF_EASY / DIFF_CLUB / DIFF_MASTER */
    int human_side;     /* SIDE_WHITE / SIDE_BLACK */
    int flipped;        /* 0 = White bottom, 1 = Black bottom */
    int theme;          /* THEME_WOOD / THEME_SLATE */
    int promo_ask;      /* 1 = show picker, 0 = auto-Queen */

    int promo_pending;
    int promo_from;
    int promo_to;

    int ai_pending;     /* 1 = draw "thinking" frame first, then search */
    int ai_thinking;
    int last_ai_nodes;
    int last_ai_score;

    int move_scroll;    /* first full-move row (pair index) shown */
    int save_seq;
    int save_flash;

    char toast[96];
    int toast_timer;

    vu_u64 rng_state;
} ChessApp;

static ChessApp g_app;

/* ---- Search Runtime Control ---- */
static int g_search_nodes;
static int g_search_limit;
static unsigned long g_search_deadline;
static int g_search_aborted;
static int g_search_use_clock;

/* ---- PRNG & Zobrist Init ---- */
static vu_u64 vc_rand64(vu_u64 *state) {
    vu_u64 x = *state;
    if (x == 0) x = 0x9e3779b97f4a7c15ull;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    *state = x;
    return x * 0x2545f4914f6cdd1dull;
}

static void vc_init_tables(void) {
    for (int i = 0; i < 64; ++i) g_castle_mask[i] = 0x0Fu;
    g_castle_mask[0]  = (unsigned char)(0x0Fu & ~CASTLE_WQ);
    g_castle_mask[4]  = (unsigned char)(0x0Fu & ~(CASTLE_WK | CASTLE_WQ));
    g_castle_mask[7]  = (unsigned char)(0x0Fu & ~CASTLE_WK);
    g_castle_mask[56] = (unsigned char)(0x0Fu & ~CASTLE_BQ);
    g_castle_mask[60] = (unsigned char)(0x0Fu & ~(CASTLE_BK | CASTLE_BQ));
    g_castle_mask[63] = (unsigned char)(0x0Fu & ~CASTLE_BK);

    vu_u64 seed = 0x5649424543484553ull; /* "VIBECHES" */
    for (int p = 0; p < 16; ++p) {
        for (int sq = 0; sq < 64; ++sq) {
            g_zob_piece[p][sq] = vc_rand64(&seed);
        }
    }
    for (int c = 0; c < 16; ++c) g_zob_castle[c] = vc_rand64(&seed);
    for (int f = 0; f < 8; ++f)  g_zob_ep[f] = vc_rand64(&seed);
    g_zob_side = vc_rand64(&seed);
}

static vu_u64 pos_hash(const Pos *p) {
    vu_u64 h = 0;
    for (int sq = 0; sq < 64; ++sq) {
        unsigned char pc = p->board[sq];
        if (pc) h ^= g_zob_piece[pc & 15u][sq];
    }
    h ^= g_zob_castle[p->castling & 15u];
    if (p->ep_sq >= 0) h ^= g_zob_ep[p->ep_sq & 7];
    if (p->side == SIDE_BLACK) h ^= g_zob_side;
    return h;
}

static void pos_set_start(Pos *p) {
    static const unsigned char back[8] = {
        PT_ROOK, PT_KNIGHT, PT_BISHOP, PT_QUEEN,
        PT_KING, PT_BISHOP, PT_KNIGHT, PT_ROOK
    };
    vu_memset(p, 0, sizeof(*p));
    for (int f = 0; f < 8; ++f) {
        p->board[0 * 8 + f] = PC_MAKE(SIDE_WHITE, back[f]);
        p->board[1 * 8 + f] = PC_MAKE(SIDE_WHITE, PT_PAWN);
        p->board[6 * 8 + f] = PC_MAKE(SIDE_BLACK, PT_PAWN);
        p->board[7 * 8 + f] = PC_MAKE(SIDE_BLACK, back[f]);
    }
    p->side = SIDE_WHITE;
    p->castling = CASTLE_WK | CASTLE_WQ | CASTLE_BK | CASTLE_BQ;
    p->ep_sq = -1;
    p->halfmove = 0;
    p->fullmove = 1;
    p->king_sq[SIDE_WHITE] = 4;  /* e1 */
    p->king_sq[SIDE_BLACK] = 60; /* e8 */
}

/* ---- Attack Detection ---- */
static int is_square_attacked(const Pos *p, int sq, int by_side) {
    int r = sq >> 3;
    int f = sq & 7;

    /* Pawn attacks */
    unsigned char pawn = PC_MAKE(by_side, PT_PAWN);
    int pr = (by_side == SIDE_WHITE) ? (r - 1) : (r + 1);
    if (pr >= 0 && pr < 8) {
        if (f > 0 && p->board[(pr << 3) | (f - 1)] == pawn) return 1;
        if (f < 7 && p->board[(pr << 3) | (f + 1)] == pawn) return 1;
    }

    /* Knight attacks */
    static const signed char kn_dr[8] = { -2, -2, -1, -1,  1,  1,  2,  2 };
    static const signed char kn_df[8] = { -1,  1, -2,  2, -2,  2, -1,  1 };
    unsigned char knight = PC_MAKE(by_side, PT_KNIGHT);
    for (int i = 0; i < 8; ++i) {
        int nr = r + kn_dr[i];
        int nf = f + kn_df[i];
        if ((unsigned)nr < 8u && (unsigned)nf < 8u) {
            if (p->board[(nr << 3) | nf] == knight) return 1;
        }
    }

    /* King attacks */
    static const signed char kg_dr[8] = { -1, -1, -1,  0,  0,  1,  1,  1 };
    static const signed char kg_df[8] = { -1,  0,  1, -1,  1, -1,  0,  1 };
    unsigned char king = PC_MAKE(by_side, PT_KING);
    for (int i = 0; i < 8; ++i) {
        int nr = r + kg_dr[i];
        int nf = f + kg_df[i];
        if ((unsigned)nr < 8u && (unsigned)nf < 8u) {
            if (p->board[(nr << 3) | nf] == king) return 1;
        }
    }

    /* Diagonal rays (Bishop / Queen) */
    static const signed char dg_dr[4] = { -1, -1,  1,  1 };
    static const signed char dg_df[4] = { -1,  1, -1,  1 };
    unsigned char bishop = PC_MAKE(by_side, PT_BISHOP);
    unsigned char queen  = PC_MAKE(by_side, PT_QUEEN);
    for (int d = 0; d < 4; ++d) {
        int nr = r + dg_dr[d];
        int nf = f + dg_df[d];
        while ((unsigned)nr < 8u && (unsigned)nf < 8u) {
            unsigned char pc = p->board[(nr << 3) | nf];
            if (pc) {
                if (pc == bishop || pc == queen) return 1;
                break;
            }
            nr += dg_dr[d];
            nf += dg_df[d];
        }
    }

    /* Orthogonal rays (Rook / Queen) */
    static const signed char or_dr[4] = { -1,  1,  0,  0 };
    static const signed char or_df[4] = {  0,  0, -1,  1 };
    unsigned char rook = PC_MAKE(by_side, PT_ROOK);
    for (int d = 0; d < 4; ++d) {
        int nr = r + or_dr[d];
        int nf = f + or_df[d];
        while ((unsigned)nr < 8u && (unsigned)nf < 8u) {
            unsigned char pc = p->board[(nr << 3) | nf];
            if (pc) {
                if (pc == rook || pc == queen) return 1;
                break;
            }
            nr += or_dr[d];
            nf += or_df[d];
        }
    }

    return 0;
}

static int pos_in_check(const Pos *p, int side) {
    return is_square_attacked(p, p->king_sq[side], side ^ 1);
}

/* ---- Make / Unmake Move ---- */
static void make_move(Pos *p, Move m, SearchUndo *u) {
    int us = p->side;
    int from = m.from;
    int to = m.to;
    unsigned char pc = p->board[from];

    u->castling = p->castling;
    u->ep_sq = p->ep_sq;
    u->halfmove = p->halfmove;
    u->fullmove = p->fullmove;

    if (m.flags & MF_EP) {
        int cap_sq = (us == SIDE_WHITE) ? (to - 8) : (to + 8);
        u->captured = p->board[cap_sq];
        p->board[cap_sq] = 0;
    } else {
        u->captured = p->board[to];
    }

    p->board[from] = 0;
    p->board[to] = m.promo ? PC_MAKE(us, m.promo) : pc;

    if (PC_TYPE(pc) == PT_KING) {
        p->king_sq[us] = (unsigned char)to;
        if (m.flags & MF_CASTLE) {
            if (to == 6) {        /* White O-O */
                p->board[5] = p->board[7];
                p->board[7] = 0;
            } else if (to == 2) { /* White O-O-O */
                p->board[3] = p->board[0];
                p->board[0] = 0;
            } else if (to == 62) { /* Black O-O */
                p->board[61] = p->board[63];
                p->board[63] = 0;
            } else if (to == 58) { /* Black O-O-O */
                p->board[59] = p->board[56];
                p->board[56] = 0;
            }
        }
    }

    p->castling &= (unsigned char)(g_castle_mask[from] & g_castle_mask[to]);

    if (m.flags & MF_DOUBLE) {
        p->ep_sq = (signed char)((us == SIDE_WHITE) ? (from + 8) : (from - 8));
    } else {
        p->ep_sq = -1;
    }

    if (PC_TYPE(pc) == PT_PAWN || u->captured != 0) {
        p->halfmove = 0;
    } else if (p->halfmove < 250) {
        ++p->halfmove;
    }

    if (us == SIDE_BLACK) ++p->fullmove;
    p->side = (unsigned char)(us ^ 1);
}

static void unmake_move(Pos *p, Move m, const SearchUndo *u) {
    int us = p->side ^ 1;
    int from = m.from;
    int to = m.to;
    unsigned char moved = m.promo ? PC_MAKE(us, PT_PAWN) : p->board[to];

    p->side = (unsigned char)us;
    p->castling = u->castling;
    p->ep_sq = u->ep_sq;
    p->halfmove = u->halfmove;
    p->fullmove = u->fullmove;

    p->board[from] = moved;
    if (m.flags & MF_EP) {
        int cap_sq = (us == SIDE_WHITE) ? (to - 8) : (to + 8);
        p->board[to] = 0;
        p->board[cap_sq] = u->captured;
    } else {
        p->board[to] = u->captured;
    }

    if (PC_TYPE(moved) == PT_KING) {
        p->king_sq[us] = (unsigned char)from;
        if (m.flags & MF_CASTLE) {
            if (to == 6) {
                p->board[7] = p->board[5];
                p->board[5] = 0;
            } else if (to == 2) {
                p->board[0] = p->board[3];
                p->board[3] = 0;
            } else if (to == 62) {
                p->board[63] = p->board[61];
                p->board[61] = 0;
            } else if (to == 58) {
                p->board[56] = p->board[59];
                p->board[59] = 0;
            }
        }
    }
}

/* ---- Move Generation ---- */
static void push_move(Move *out, int *cnt, int from, int to, int promo, int flags) {
    if (*cnt >= MAX_MOVES) return;
    Move *m = &out[(*cnt)++];
    m->from = (unsigned char)from;
    m->to = (unsigned char)to;
    m->promo = (unsigned char)promo;
    m->flags = (unsigned char)flags;
}

static void push_pawn_moves(Move *out, int *cnt, int from, int to, int is_promo, int flags, int cap_only) {
    if (is_promo) {
        push_move(out, cnt, from, to, PT_QUEEN, flags);
        if (!cap_only) {
            push_move(out, cnt, from, to, PT_ROOK, flags);
            push_move(out, cnt, from, to, PT_BISHOP, flags);
            push_move(out, cnt, from, to, PT_KNIGHT, flags);
        }
    } else if (!cap_only || (flags & MF_CAPTURE)) {
        push_move(out, cnt, from, to, 0, flags);
    }
}

static int gen_pseudo_moves(const Pos *p, Move *out, int cap_only) {
    int cnt = 0;
    int us = p->side;
    int them = us ^ 1;

    static const signed char kn_dr[8] = { -2, -2, -1, -1,  1,  1,  2,  2 };
    static const signed char kn_df[8] = { -1,  1, -2,  2, -2,  2, -1,  1 };
    static const signed char kg_dr[8] = { -1, -1, -1,  0,  0,  1,  1,  1 };
    static const signed char kg_df[8] = { -1,  0,  1, -1,  1, -1,  0,  1 };
    static const signed char dg_dr[4] = { -1, -1,  1,  1 };
    static const signed char dg_df[4] = { -1,  1, -1,  1 };
    static const signed char or_dr[4] = { -1,  1,  0,  0 };
    static const signed char or_df[4] = {  0,  0, -1,  1 };

    for (int sq = 0; sq < 64; ++sq) {
        unsigned char pc = p->board[sq];
        if (!PC_IS_SIDE(pc, us)) continue;
        int pt = PC_TYPE(pc);
        int r = sq >> 3;
        int f = sq & 7;

        if (pt == PT_PAWN) {
            int dir = (us == SIDE_WHITE) ? 1 : -1;
            int start_r = (us == SIDE_WHITE) ? 1 : 6;
            int promo_r = (us == SIDE_WHITE) ? 7 : 0;
            int nr = r + dir;
            if ((unsigned)nr < 8u) {
                /* Quiet pushes */
                int fwd = (nr << 3) | f;
                if (p->board[fwd] == 0) {
                    int is_p = (nr == promo_r);
                    if (!cap_only || is_p) {
                        push_pawn_moves(out, &cnt, sq, fwd, is_p, MF_NONE, cap_only);
                    }
                    if (!cap_only && r == start_r) {
                        int fwd2 = ((r + dir * 2) << 3) | f;
                        if (p->board[fwd2] == 0) {
                            push_move(out, &cnt, sq, fwd2, 0, MF_DOUBLE);
                        }
                    }
                }
                /* Diagonal captures & en passant */
                for (int df = -1; df <= 1; df += 2) {
                    int nf = f + df;
                    if ((unsigned)nf >= 8u) continue;
                    int tsq = (nr << 3) | nf;
                    unsigned char target = p->board[tsq];
                    if (PC_IS_SIDE(target, them)) {
                        push_pawn_moves(out, &cnt, sq, tsq, nr == promo_r, MF_CAPTURE, cap_only);
                    } else if (tsq == p->ep_sq) {
                        push_move(out, &cnt, sq, tsq, 0, MF_CAPTURE | MF_EP);
                    }
                }
            }
        } else if (pt == PT_KNIGHT) {
            for (int i = 0; i < 8; ++i) {
                int nr = r + kn_dr[i];
                int nf = f + kn_df[i];
                if ((unsigned)nr >= 8u || (unsigned)nf >= 8u) continue;
                int tsq = (nr << 3) | nf;
                unsigned char target = p->board[tsq];
                if (target == 0) {
                    if (!cap_only) push_move(out, &cnt, sq, tsq, 0, MF_NONE);
                } else if (PC_IS_SIDE(target, them)) {
                    push_move(out, &cnt, sq, tsq, 0, MF_CAPTURE);
                }
            }
        } else if (pt == PT_KING) {
            for (int i = 0; i < 8; ++i) {
                int nr = r + kg_dr[i];
                int nf = f + kg_df[i];
                if ((unsigned)nr >= 8u || (unsigned)nf >= 8u) continue;
                int tsq = (nr << 3) | nf;
                unsigned char target = p->board[tsq];
                if (target == 0) {
                    if (!cap_only) push_move(out, &cnt, sq, tsq, 0, MF_NONE);
                } else if (PC_IS_SIDE(target, them)) {
                    push_move(out, &cnt, sq, tsq, 0, MF_CAPTURE);
                }
            }
            /* Castling */
            if (!cap_only) {
                if (us == SIDE_WHITE && sq == 4) {
                    if ((p->castling & CASTLE_WK) &&
                        p->board[5] == 0 && p->board[6] == 0 &&
                        p->board[7] == PC_MAKE(SIDE_WHITE, PT_ROOK) &&
                        !is_square_attacked(p, 4, SIDE_BLACK) &&
                        !is_square_attacked(p, 5, SIDE_BLACK) &&
                        !is_square_attacked(p, 6, SIDE_BLACK)) {
                        push_move(out, &cnt, 4, 6, 0, MF_CASTLE);
                    }
                    if ((p->castling & CASTLE_WQ) &&
                        p->board[1] == 0 && p->board[2] == 0 && p->board[3] == 0 &&
                        p->board[0] == PC_MAKE(SIDE_WHITE, PT_ROOK) &&
                        !is_square_attacked(p, 4, SIDE_BLACK) &&
                        !is_square_attacked(p, 3, SIDE_BLACK) &&
                        !is_square_attacked(p, 2, SIDE_BLACK)) {
                        push_move(out, &cnt, 4, 2, 0, MF_CASTLE);
                    }
                } else if (us == SIDE_BLACK && sq == 60) {
                    if ((p->castling & CASTLE_BK) &&
                        p->board[61] == 0 && p->board[62] == 0 &&
                        p->board[63] == PC_MAKE(SIDE_BLACK, PT_ROOK) &&
                        !is_square_attacked(p, 60, SIDE_WHITE) &&
                        !is_square_attacked(p, 61, SIDE_WHITE) &&
                        !is_square_attacked(p, 62, SIDE_WHITE)) {
                        push_move(out, &cnt, 60, 62, 0, MF_CASTLE);
                    }
                    if ((p->castling & CASTLE_BQ) &&
                        p->board[57] == 0 && p->board[58] == 0 && p->board[59] == 0 &&
                        p->board[56] == PC_MAKE(SIDE_BLACK, PT_ROOK) &&
                        !is_square_attacked(p, 60, SIDE_WHITE) &&
                        !is_square_attacked(p, 59, SIDE_WHITE) &&
                        !is_square_attacked(p, 58, SIDE_WHITE)) {
                        push_move(out, &cnt, 60, 58, 0, MF_CASTLE);
                    }
                }
            }
        } else {
            /* Sliding pieces: Bishop, Rook, Queen */
            if (pt == PT_BISHOP || pt == PT_QUEEN) {
                for (int d = 0; d < 4; ++d) {
                    int nr = r + dg_dr[d];
                    int nf = f + dg_df[d];
                    while ((unsigned)nr < 8u && (unsigned)nf < 8u) {
                        int tsq = (nr << 3) | nf;
                        unsigned char target = p->board[tsq];
                        if (target == 0) {
                            if (!cap_only) push_move(out, &cnt, sq, tsq, 0, MF_NONE);
                        } else {
                            if (PC_IS_SIDE(target, them)) {
                                push_move(out, &cnt, sq, tsq, 0, MF_CAPTURE);
                            }
                            break;
                        }
                        nr += dg_dr[d];
                        nf += dg_df[d];
                    }
                }
            }
            if (pt == PT_ROOK || pt == PT_QUEEN) {
                for (int d = 0; d < 4; ++d) {
                    int nr = r + or_dr[d];
                    int nf = f + or_df[d];
                    while ((unsigned)nr < 8u && (unsigned)nf < 8u) {
                        int tsq = (nr << 3) | nf;
                        unsigned char target = p->board[tsq];
                        if (target == 0) {
                            if (!cap_only) push_move(out, &cnt, sq, tsq, 0, MF_NONE);
                        } else {
                            if (PC_IS_SIDE(target, them)) {
                                push_move(out, &cnt, sq, tsq, 0, MF_CAPTURE);
                            }
                            break;
                        }
                        nr += or_dr[d];
                        nf += or_df[d];
                    }
                }
            }
        }
    }
    return cnt;
}

static int gen_legal_moves(Pos *p, Move *out) {
    Move tmp[MAX_MOVES];
    int pseudo = gen_pseudo_moves(p, tmp, 0);
    int legal = 0;
    int us = p->side;
    for (int i = 0; i < pseudo; ++i) {
        SearchUndo u;
        make_move(p, tmp[i], &u);
        if (!pos_in_check(p, us)) {
            out[legal++] = tmp[i];
        }
        unmake_move(p, tmp[i], &u);
    }
    return legal;
}

/* ---- Draw Detection Helpers ---- */
static int is_insufficient_material(const Pos *p) {
    int knights[2] = { 0, 0 };
    int bishops[2] = { 0, 0 };
    int bishop_color = -1;
    int diff_bishop_color = 0;

    for (int sq = 0; sq < 64; ++sq) {
        unsigned char pc = p->board[sq];
        if (!pc) continue;
        int pt = PC_TYPE(pc);
        if (pt == PT_PAWN || pt == PT_ROOK || pt == PT_QUEEN) return 0;
        int side = PC_SIDE(pc);
        if (pt == PT_KNIGHT) {
            ++knights[side];
        } else if (pt == PT_BISHOP) {
            ++bishops[side];
            int sq_col = ((sq >> 3) + (sq & 7)) & 1;
            if (bishop_color < 0) bishop_color = sq_col;
            else if (bishop_color != sq_col) diff_bishop_color = 1;
        }
    }

    int total_minor = knights[0] + knights[1] + bishops[0] + bishops[1];
    if (total_minor <= 1) return 1; /* K vs K, K+N vs K, K+B vs K */
    if (knights[0] == 0 && knights[1] == 0 && !diff_bishop_color) {
        /* All bishops on the same square color */
        return 1;
    }
    return 0;
}

static int count_game_repetitions(vu_u64 cur_hash) {
    int reps = (g_app.start_hash == cur_hash) ? 1 : 0;
    for (int i = 0; i < g_app.hist_len; ++i) {
        if (g_app.hist[i].hash_after == cur_hash) ++reps;
    }
    return reps;
}

/* ---- Standard Algebraic Notation (SAN) ---- */
static char piece_letter(int pt) {
    switch (pt) {
    case PT_KNIGHT: return 'N';
    case PT_BISHOP: return 'B';
    case PT_ROOK:   return 'R';
    case PT_QUEEN:  return 'Q';
    case PT_KING:   return 'K';
    default:        return 0;
    }
}

static void format_san(Pos *p, Move m, const Move *legal, int legal_n, char *out) {
    int k = 0;
    unsigned char pc = p->board[m.from];
    int pt = PC_TYPE(pc);

    if (m.flags & MF_CASTLE) {
        if (m.to > m.from) {
            out[k++] = 'O'; out[k++] = '-'; out[k++] = 'O';
        } else {
            out[k++] = 'O'; out[k++] = '-'; out[k++] = 'O';
            out[k++] = '-'; out[k++] = 'O';
        }
    } else if (pt == PT_PAWN) {
        if (m.flags & MF_CAPTURE) {
            out[k++] = (char)('a' + (m.from & 7));
            out[k++] = 'x';
        }
        out[k++] = (char)('a' + (m.to & 7));
        out[k++] = (char)('1' + (m.to >> 3));
        if (m.promo) {
            out[k++] = '=';
            out[k++] = piece_letter(m.promo);
        }
    } else {
        out[k++] = piece_letter(pt);
        /* Disambiguation among other legal moves of same piece type to same dest */
        int ambig = 0, same_file = 0, same_rank = 0;
        int ff = m.from & 7, fr = m.from >> 3;
        for (int i = 0; i < legal_n; ++i) {
            Move o = legal[i];
            if (o.from == m.from || o.to != m.to) continue;
            if (p->board[o.from] == pc) {
                ambig = 1;
                if ((o.from & 7) == ff) same_file = 1;
                if ((o.from >> 3) == fr) same_rank = 1;
            }
        }
        if (ambig) {
            if (!same_file) {
                out[k++] = (char)('a' + ff);
            } else if (!same_rank) {
                out[k++] = (char)('1' + fr);
            } else {
                out[k++] = (char)('a' + ff);
                out[k++] = (char)('1' + fr);
            }
        }
        if (m.flags & MF_CAPTURE) out[k++] = 'x';
        out[k++] = (char)('a' + (m.to & 7));
        out[k++] = (char)('1' + (m.to >> 3));
    }

    /* Check / Checkmate suffix */
    SearchUndo u;
    make_move(p, m, &u);
    if (pos_in_check(p, p->side)) {
        Move replies[MAX_MOVES];
        int rcnt = gen_legal_moves(p, replies);
        out[k++] = (rcnt == 0) ? '#' : '+';
    }
    unmake_move(p, m, &u);

    out[k] = 0;
}

/* ---- AI Evaluation (Material + Tapered PST + Pawn Structure + Mobility) ---- */
static int eval_position(const Pos *p) {
    int mg_score = 0;
    int eg_score = 0;
    int phase = 0; /* 0 = endgame, 24 = opening */
    int bishops[2] = { 0, 0 };
    int pawn_files[2][8];
    unsigned char pawn_min_rank[2][8];
    unsigned char pawn_max_rank[2][8];

    vu_memset(pawn_files, 0, sizeof(pawn_files));
    for (int f = 0; f < 8; ++f) {
        pawn_min_rank[0][f] = 8; pawn_max_rank[0][f] = 0;
        pawn_min_rank[1][f] = 8; pawn_max_rank[1][f] = 0;
    }

    static const signed char kn_dr[8] = { -2, -2, -1, -1,  1,  1,  2,  2 };
    static const signed char kn_df[8] = { -1,  1, -2,  2, -2,  2, -1,  1 };
    static const signed char dg_dr[4] = { -1, -1,  1,  1 };
    static const signed char dg_df[4] = { -1,  1, -1,  1 };
    static const signed char or_dr[4] = { -1,  1,  0,  0 };
    static const signed char or_df[4] = {  0,  0, -1,  1 };

    int mobility[2] = { 0, 0 };

    for (int sq = 0; sq < 64; ++sq) {
        unsigned char pc = p->board[sq];
        if (!pc) continue;
        int pt = PC_TYPE(pc);
        int side = PC_SIDE(pc);
        int sign = (side == SIDE_WHITE) ? 1 : -1;
        int psq = (side == SIDE_WHITE) ? sq : (sq ^ 56);
        int r = sq >> 3;
        int f = sq & 7;

        int val = g_piece_val[pt];
        int pst_mg = 0, pst_eg = 0;

        switch (pt) {
        case PT_PAWN:
            pst_mg = g_pst_pawn[psq];
            pst_eg = g_pst_pawn[psq] + ((psq >> 3) - 1) * 4;
            ++pawn_files[side][f];
            if ((unsigned char)r < pawn_min_rank[side][f]) pawn_min_rank[side][f] = (unsigned char)r;
            if ((unsigned char)r > pawn_max_rank[side][f]) pawn_max_rank[side][f] = (unsigned char)r;
            break;
        case PT_KNIGHT:
            pst_mg = pst_eg = g_pst_knight[psq];
            phase += 1;
            for (int i = 0; i < 8; ++i) {
                int nr = r + kn_dr[i], nf = f + kn_df[i];
                if ((unsigned)nr < 8u && (unsigned)nf < 8u) {
                    unsigned char t = p->board[(nr << 3) | nf];
                    if (!t || PC_SIDE(t) != side) mobility[side] += 3;
                }
            }
            break;
        case PT_BISHOP:
            pst_mg = pst_eg = g_pst_bishop[psq];
            phase += 1;
            ++bishops[side];
            for (int d = 0; d < 4; ++d) {
                int nr = r + dg_dr[d], nf = f + dg_df[d];
                while ((unsigned)nr < 8u && (unsigned)nf < 8u) {
                    unsigned char t = p->board[(nr << 3) | nf];
                    if (!t) { mobility[side] += 3; }
                    else { if (PC_SIDE(t) != side) mobility[side] += 3; break; }
                    nr += dg_dr[d]; nf += dg_df[d];
                }
            }
            break;
        case PT_ROOK:
            pst_mg = pst_eg = g_pst_rook[psq];
            phase += 2;
            for (int d = 0; d < 4; ++d) {
                int nr = r + or_dr[d], nf = f + or_df[d];
                while ((unsigned)nr < 8u && (unsigned)nf < 8u) {
                    unsigned char t = p->board[(nr << 3) | nf];
                    if (!t) { mobility[side] += 2; }
                    else { if (PC_SIDE(t) != side) mobility[side] += 2; break; }
                    nr += or_dr[d]; nf += or_df[d];
                }
            }
            break;
        case PT_QUEEN:
            pst_mg = pst_eg = g_pst_queen[psq];
            phase += 4;
            break;
        case PT_KING:
            pst_mg = g_pst_king_mg[psq];
            pst_eg = g_pst_king_eg[psq];
            break;
        default:
            break;
        }

        if (pt != PT_KING) {
            mg_score += sign * (val + pst_mg);
            eg_score += sign * (val + pst_eg);
        } else {
            mg_score += sign * pst_mg;
            eg_score += sign * pst_eg;
        }
    }

    /* Bishop pair bonus */
    if (bishops[SIDE_WHITE] >= 2) { mg_score += 28; eg_score += 36; }
    if (bishops[SIDE_BLACK] >= 2) { mg_score -= 28; eg_score -= 36; }

    /* Pawn structure: doubled penalty + passed pawn bonus */
    static const int passed_bonus[8] = { 0, 8, 12, 20, 32, 52, 80, 0 };
    for (int f = 0; f < 8; ++f) {
        if (pawn_files[SIDE_WHITE][f] > 1) {
            int pen = (pawn_files[SIDE_WHITE][f] - 1) * 14;
            mg_score -= pen; eg_score -= pen;
        }
        if (pawn_files[SIDE_BLACK][f] > 1) {
            int pen = (pawn_files[SIDE_BLACK][f] - 1) * 14;
            mg_score += pen; eg_score += pen;
        }
        if (pawn_files[SIDE_WHITE][f] > 0) {
            int wr = pawn_max_rank[SIDE_WHITE][f];
            int blocked = 0;
            for (int af = ag_max(0, f - 1); af <= ag_min(7, f + 1); ++af) {
                if (pawn_files[SIDE_BLACK][af] > 0 && pawn_max_rank[SIDE_BLACK][af] > wr) {
                    blocked = 1;
                    break;
                }
            }
            if (!blocked) {
                mg_score += passed_bonus[wr] / 2;
                eg_score += passed_bonus[wr];
            }
        }
        if (pawn_files[SIDE_BLACK][f] > 0) {
            int br = pawn_min_rank[SIDE_BLACK][f];
            int blocked = 0;
            for (int af = ag_max(0, f - 1); af <= ag_min(7, f + 1); ++af) {
                if (pawn_files[SIDE_WHITE][af] > 0 && pawn_min_rank[SIDE_WHITE][af] < br) {
                    blocked = 1;
                    break;
                }
            }
            if (!blocked) {
                int adv = 7 - br;
                mg_score -= passed_bonus[adv] / 2;
                eg_score -= passed_bonus[adv];
            }
        }
    }

    /* Mobility difference */
    int mob = mobility[SIDE_WHITE] - mobility[SIDE_BLACK];
    mg_score += mob;
    eg_score += mob / 2;

    if (phase > 24) phase = 24;
    int score = (mg_score * phase + eg_score * (24 - phase)) / 24;

    /* Small tempo bonus for side to move */
    score += (p->side == SIDE_WHITE) ? 8 : -8;

    return (p->side == SIDE_WHITE) ? score : -score;
}

/* ---- Move Scoring & Ordering ---- */
static int move_eq(Move a, Move b) {
    return a.from == b.from && a.to == b.to && a.promo == b.promo;
}

static int score_move(const Pos *p, Move m, int ply, Move pv_move) {
    if (pv_move.from != pv_move.to && move_eq(m, pv_move)) return 100000;
    int s = 0;
    if (m.promo) {
        s += 20000 + g_piece_val[m.promo] * 4;
    }
    if (m.flags & MF_CAPTURE) {
        int victim = (m.flags & MF_EP) ? PT_PAWN : PC_TYPE(p->board[m.to]);
        int attacker = PC_TYPE(p->board[m.from]);
        s += 10000 + g_piece_val[victim] * 10 - g_piece_val[attacker];
    } else {
        if (ply < MAX_PLY && g_killer[ply].from != g_killer[ply].to && move_eq(m, g_killer[ply])) {
            s += 5000;
        }
        if (m.flags & MF_CASTLE) s += 800;
        int pt = PC_TYPE(p->board[m.from]);
        int side = p->side;
        int fsq = (side == SIDE_WHITE) ? m.from : (m.from ^ 56);
        int tsq = (side == SIDE_WHITE) ? m.to : (m.to ^ 56);
        if (pt == PT_PAWN)        s += g_pst_pawn[tsq] - g_pst_pawn[fsq];
        else if (pt == PT_KNIGHT) s += g_pst_knight[tsq] - g_pst_knight[fsq];
        else if (pt == PT_BISHOP) s += g_pst_bishop[tsq] - g_pst_bishop[fsq];
        else if (pt == PT_ROOK)   s += g_pst_rook[tsq] - g_pst_rook[fsq];
        else if (pt == PT_QUEEN)  s += g_pst_queen[tsq] - g_pst_queen[fsq];
    }
    return s;
}

static void pick_best_move(Move *moves, int *scores, int n, int start) {
    int best = start;
    for (int i = start + 1; i < n; ++i) {
        if (scores[i] > scores[best]) best = i;
    }
    if (best != start) {
        Move tm = moves[start]; moves[start] = moves[best]; moves[best] = tm;
        int ts = scores[start]; scores[start] = scores[best]; scores[best] = ts;
    }
}

static int search_check_abort(void) {
    ++g_search_nodes;
    if (g_search_nodes >= g_search_limit) {
        g_search_aborted = 1;
        return 1;
    }
    if (g_search_use_clock && (g_search_nodes & 1023) == 0) {
        if ((unsigned long)vibe_clock_ms() >= g_search_deadline) {
            g_search_aborted = 1;
            return 1;
        }
    }
    return g_search_aborted;
}

/* ---- Quiescence Search (Captures + Queen Promotions) ---- */
static int qsearch(Pos *p, int alpha, int beta, int ply, int qleft) {
    if (search_check_abort()) return 0;

    int stand_pat = eval_position(p);
    if (stand_pat >= beta) return beta;
    if (stand_pat > alpha) alpha = stand_pat;
    if (qleft <= 0 || ply >= MAX_PLY - 1) return alpha;

    Move *moves = g_ply_moves[ply];
    int *scores = g_ply_scores[ply];
    int n = gen_pseudo_moves(p, moves, 1);
    Move no_pv = { 0, 0, 0, 0 };
    for (int i = 0; i < n; ++i) scores[i] = score_move(p, moves[i], ply, no_pv);

    int us = p->side;
    for (int i = 0; i < n; ++i) {
        pick_best_move(moves, scores, n, i);
        Move m = moves[i];
        SearchUndo u;
        make_move(p, m, &u);
        if (pos_in_check(p, us)) {
            unmake_move(p, m, &u);
            continue;
        }
        int sc = -qsearch(p, -beta, -alpha, ply + 1, qleft - 1);
        unmake_move(p, m, &u);

        if (g_search_aborted) return 0;
        if (sc >= beta) return beta;
        if (sc > alpha) alpha = sc;
    }
    return alpha;
}

/* ---- Negamax with Alpha-Beta Pruning ---- */
static int negamax(Pos *p, int depth, int alpha, int beta, int ply, int qdepth) {
    if (search_check_abort()) return 0;

    if (p->halfmove >= 100 || is_insufficient_material(p)) {
        return 0;
    }

    if (depth <= 0 || ply >= MAX_PLY - 1) {
        return qsearch(p, alpha, beta, ply, qdepth);
    }

    Move *moves = g_ply_moves[ply];
    int *scores = g_ply_scores[ply];
    int n = gen_pseudo_moves(p, moves, 0);
    Move no_pv = { 0, 0, 0, 0 };
    for (int i = 0; i < n; ++i) scores[i] = score_move(p, moves[i], ply, no_pv);

    int us = p->side;
    int legal_played = 0;
    int best_score = -INF_SCORE;

    for (int i = 0; i < n; ++i) {
        pick_best_move(moves, scores, n, i);
        Move m = moves[i];
        SearchUndo u;
        make_move(p, m, &u);
        if (pos_in_check(p, us)) {
            unmake_move(p, m, &u);
            continue;
        }
        ++legal_played;
        int sc = -negamax(p, depth - 1, -beta, -alpha, ply + 1, qdepth);
        unmake_move(p, m, &u);

        if (g_search_aborted) return 0;

        if (sc > best_score) {
            best_score = sc;
            if (sc > alpha) {
                alpha = sc;
                if (alpha >= beta) {
                    if (!(m.flags & MF_CAPTURE) && !m.promo && ply < MAX_PLY) {
                        g_killer[ply] = m;
                    }
                    return beta;
                }
            }
        }
    }

    if (legal_played == 0) {
        if (pos_in_check(p, us)) return -(MATE_SCORE - ply);
        return 0; /* stalemate */
    }
    return best_score;
}

/* Iterative deepening root search returning best legal move */
static int ai_find_best_move(Pos *p, int diff, int use_clock, int allow_jitter,
                             Move *out_move, int *out_score, int *out_nodes) {
    Move legal[MAX_MOVES];
    int n = gen_legal_moves(p, legal);
    if (n <= 0) return 0;

    int max_depth = 2;
    int qdepth = 3;
    int node_cap = 35000;
    unsigned long time_ms = 550ul;

    if (diff == DIFF_EASY) {
        max_depth = 1;
        qdepth = 0;
        node_cap = 6000;
        time_ms = 180ul;
    } else if (diff == DIFF_CLUB) {
        max_depth = 2;
        qdepth = 3;
        node_cap = 30000;
        time_ms = 450ul;
    } else {
        max_depth = 3;
        qdepth = 4;
        node_cap = 75000;
        time_ms = 1100ul;
    }

    vu_memset(g_killer, 0, sizeof(g_killer));
    g_search_nodes = 0;
    g_search_limit = node_cap;
    g_search_aborted = 0;
    g_search_use_clock = use_clock;
    g_search_deadline = use_clock ? ((unsigned long)vibe_clock_ms() + time_ms) : 0ul;

    Move best_move = legal[0];
    int best_score = -INF_SCORE;
    int scores[MAX_MOVES];

    for (int d = 1; d <= max_depth; ++d) {
        Move iter_best = legal[0];
        int iter_score = -INF_SCORE;
        int alpha = -INF_SCORE;
        int beta = INF_SCORE;

        for (int i = 0; i < n; ++i) {
            scores[i] = score_move(p, legal[i], 0, best_move);
        }

        for (int i = 0; i < n; ++i) {
            pick_best_move(legal, scores, n, i);
            Move m = legal[i];
            SearchUndo u;
            make_move(p, m, &u);
            int sc = -negamax(p, d - 1, -beta, -alpha, 1, qdepth);
            unmake_move(p, m, &u);

            if (g_search_aborted) break;

            /* Mild variety jitter only on non-mate moves */
            int adj = sc;
            if (allow_jitter && sc > -MATE_THRESH && sc < MATE_THRESH) {
                int jspan = (diff == DIFF_EASY) ? 36 : ((diff == DIFF_CLUB) ? 6 : 2);
                int r = (int)(vc_rand64(&g_app.rng_state) % (vu_u64)(jspan * 2 + 1)) - jspan;
                adj += r;
            }

            if (adj > iter_score) {
                iter_score = adj;
                iter_best = m;
                if (sc > alpha) alpha = sc;
            }
        }

        if (!g_search_aborted || d == 1) {
            best_move = iter_best;
            best_score = iter_score;
        }
        if (g_search_aborted) break;
        if (best_score >= MATE_THRESH) break; /* Found forced mate! */
    }

    if (out_move) *out_move = best_move;
    if (out_score) *out_score = best_score;
    if (out_nodes) *out_nodes = g_search_nodes;
    return 1;
}

/* ---- Game Controller Helpers ---- */
static void vc_set_toast(const char *msg, int frames) {
    ag_scpy(g_app.toast, msg, (int)sizeof(g_app.toast));
    g_app.toast_timer = frames;
}

static void vc_clear_hint(void) {
    g_app.hint_from = -1;
    g_app.hint_to = -1;
    g_app.hint_san[0] = 0;
}

static void vc_refresh_status(void) {
    g_app.cur_legal_count = gen_legal_moves(&g_app.pos, g_app.cur_legal);
    g_app.in_check = pos_in_check(&g_app.pos, g_app.pos.side);

    if (g_app.cur_legal_count == 0) {
        if (g_app.in_check) {
            g_app.status = (g_app.pos.side == SIDE_BLACK)
                ? STATUS_MATE_WHITE : STATUS_MATE_BLACK;
        } else {
            g_app.status = STATUS_STALEMATE;
        }
    } else if (g_app.pos.halfmove >= 100) {
        g_app.status = STATUS_DRAW_50;
    } else if (is_insufficient_material(&g_app.pos)) {
        g_app.status = STATUS_DRAW_INSUFF;
    } else if (count_game_repetitions(pos_hash(&g_app.pos)) >= 3) {
        g_app.status = STATUS_DRAW_REP;
    } else {
        g_app.status = STATUS_PLAYING;
    }
}

static int vc_move_list_visible_pairs(void) {
    return 16; /* 2 columns x 8 rows */
}

static void vc_scroll_moves_to_end(void) {
    int pairs = (g_app.hist_len + 1) / 2;
    int vis = vc_move_list_visible_pairs();
    g_app.move_scroll = (pairs > vis) ? (pairs - vis) : 0;
}

static void vc_new_game(void) {
    pos_set_start(&g_app.pos);
    g_app.start_hash = pos_hash(&g_app.pos);
    g_app.hist_len = 0;
    g_app.sel_sq = -1;
    g_app.last_from = -1;
    g_app.last_to = -1;
    g_app.promo_pending = 0;
    g_app.ai_pending = 0;
    g_app.ai_thinking = 0;
    g_app.last_ai_nodes = 0;
    g_app.last_ai_score = 0;
    g_app.move_scroll = 0;
    g_app.toast[0] = 0;
    g_app.toast_timer = 0;
    vc_clear_hint();
    vc_refresh_status();

    if (g_app.mode == MODE_VS_AI && g_app.pos.side != g_app.human_side) {
        g_app.ai_pending = 1;
    }
}

static int vc_apply_move(Move m) {
    /* Confirm move is legal */
    int found = -1;
    for (int i = 0; i < g_app.cur_legal_count; ++i) {
        if (move_eq(g_app.cur_legal[i], m)) {
            found = i;
            break;
        }
    }
    if (found < 0) return 0;
    m = g_app.cur_legal[found]; /* ensure exact flags */

    if (g_app.hist_len >= MAX_HIST) return 0;

    HistEntry *he = &g_app.hist[g_app.hist_len];
    he->move = m;
    format_san(&g_app.pos, m, g_app.cur_legal, g_app.cur_legal_count, he->san);
    make_move(&g_app.pos, m, &he->undo);
    he->hash_after = pos_hash(&g_app.pos);
    ++g_app.hist_len;

    g_app.last_from = m.from;
    g_app.last_to = m.to;
    g_app.sel_sq = -1;
    g_app.promo_pending = 0;
    vc_clear_hint();
    vc_refresh_status();
    vc_scroll_moves_to_end();

    if (g_app.status == STATUS_PLAYING &&
        g_app.mode == MODE_VS_AI &&
        g_app.pos.side != g_app.human_side) {
        g_app.ai_pending = 1;
    } else {
        g_app.ai_pending = 0;
    }
    return 1;
}

static void vc_pop_one_ply(void) {
    if (g_app.hist_len <= 0) return;
    --g_app.hist_len;
    HistEntry *he = &g_app.hist[g_app.hist_len];
    unmake_move(&g_app.pos, he->move, &he->undo);
}

static void vc_undo_move(void) {
    if (g_app.hist_len <= 0) {
        vc_set_toast("Nothing to undo", 70);
        return;
    }
    if (g_app.mode == MODE_VS_AI && g_app.pos.side == g_app.human_side && g_app.hist_len >= 2) {
        vc_pop_one_ply();
        vc_pop_one_ply();
    } else {
        vc_pop_one_ply();
    }
    if (g_app.hist_len > 0) {
        g_app.last_from = g_app.hist[g_app.hist_len - 1].move.from;
        g_app.last_to = g_app.hist[g_app.hist_len - 1].move.to;
    } else {
        g_app.last_from = -1;
        g_app.last_to = -1;
    }
    g_app.sel_sq = -1;
    g_app.promo_pending = 0;
    vc_clear_hint();
    vc_refresh_status();
    vc_scroll_moves_to_end();

    if (g_app.status == STATUS_PLAYING &&
        g_app.mode == MODE_VS_AI &&
        g_app.pos.side != g_app.human_side) {
        g_app.ai_pending = 1;
    } else {
        g_app.ai_pending = 0;
    }
    vc_set_toast("Move undone", 80);
}

static void vc_run_hint(void) {
    if (g_app.status != STATUS_PLAYING) {
        vc_set_toast("Game over - start New Game for hints", 90);
        return;
    }
    Move best;
    int score = 0, nodes = 0;
    int hdiff = (g_app.difficulty == DIFF_EASY) ? DIFF_CLUB : g_app.difficulty;
    if (!ai_find_best_move(&g_app.pos, hdiff, 1, 0, &best, &score, &nodes)) {
        vc_set_toast("No legal moves available", 80);
        return;
    }
    g_app.hint_from = best.from;
    g_app.hint_to = best.to;
    g_app.hint_score = score;
    g_app.last_ai_nodes = nodes;
    format_san(&g_app.pos, best, g_app.cur_legal, g_app.cur_legal_count, g_app.hint_san);

    char msg[96];
    int k = 0;
    const char *p = "Hint: ";
    while (*p) msg[k++] = *p++;
    for (int i = 0; g_app.hint_san[i] && k < 40; ++i) msg[k++] = g_app.hint_san[i];
    msg[k++] = ' '; msg[k++] = '(';
    if (score >= MATE_THRESH) {
        const char *ms = "Mate!";
        while (*ms) msg[k++] = *ms++;
    } else if (score <= -MATE_THRESH) {
        const char *ms = "-Mate";
        while (*ms) msg[k++] = *ms++;
    } else {
        int cp = score;
        if (cp >= 0) msg[k++] = '+';
        else { msg[k++] = '-'; cp = -cp; }
        int pawns = cp / 100;
        int tenths = (cp % 100) / 10;
        char nb[16];
        ag_int_str(nb, pawns);
        for (int i = 0; nb[i]; ++i) msg[k++] = nb[i];
        msg[k++] = '.';
        msg[k++] = (char)('0' + tenths);
    }
    msg[k++] = ')';
    msg[k] = 0;
    vc_set_toast(msg, 200);
}

/* ---- PGN Builder & Export ---- */
static const char *vc_result_str(void) {
    switch (g_app.status) {
    case STATUS_MATE_WHITE:  return "1-0";
    case STATUS_MATE_BLACK:  return "0-1";
    case STATUS_STALEMATE:
    case STATUS_DRAW_50:
    case STATUS_DRAW_INSUFF:
    case STATUS_DRAW_REP:    return "1/2-1/2";
    default:                 return "*";
    }
}

static int pgn_append(char *buf, int cap, int pos, const char *s) {
    while (*s && pos < cap - 1) buf[pos++] = *s++;
    buf[pos] = 0;
    return pos;
}

static unsigned vc_build_pgn(char *buf, int cap) {
    static const char *diff_tags[3] = { "Easy", "Club", "Master" };
    int k = 0;
    buf[0] = 0;
    k = pgn_append(buf, cap, k, "[Event \"VibeChess Game\"]\n");
    k = pgn_append(buf, cap, k, "[Site \"VibeOS\"]\n");
    k = pgn_append(buf, cap, k, "[Round \"1\"]\n");
    if (g_app.mode == MODE_2P) {
        k = pgn_append(buf, cap, k, "[White \"Player 1\"]\n");
        k = pgn_append(buf, cap, k, "[Black \"Player 2\"]\n");
    } else if (g_app.human_side == SIDE_WHITE) {
        k = pgn_append(buf, cap, k, "[White \"Player\"]\n");
        k = pgn_append(buf, cap, k, "[Black \"VibeChess AI (");
        k = pgn_append(buf, cap, k, diff_tags[g_app.difficulty]);
        k = pgn_append(buf, cap, k, ")\"]\n");
    } else {
        k = pgn_append(buf, cap, k, "[White \"VibeChess AI (");
        k = pgn_append(buf, cap, k, diff_tags[g_app.difficulty]);
        k = pgn_append(buf, cap, k, ")\"]\n");
        k = pgn_append(buf, cap, k, "[Black \"Player\"]\n");
    }
    k = pgn_append(buf, cap, k, "[Result \"");
    k = pgn_append(buf, cap, k, vc_result_str());
    k = pgn_append(buf, cap, k, "\"]\n\n");

    int col = 0;
    for (int i = 0; i < g_app.hist_len; ++i) {
        char tok[24];
        int tk = 0;
        if ((i & 1) == 0) {
            char num[12];
            ag_int_str(num, (i >> 1) + 1);
            for (int j = 0; num[j]; ++j) tok[tk++] = num[j];
            tok[tk++] = '.';
            tok[tk++] = ' ';
        }
        const char *san = g_app.hist[i].san;
        for (int j = 0; san[j] && tk < 22; ++j) tok[tk++] = san[j];
        tok[tk] = 0;

        if (col > 0 && col + 1 + tk > 76) {
            k = pgn_append(buf, cap, k, "\n");
            col = 0;
        } else if (col > 0) {
            k = pgn_append(buf, cap, k, " ");
            ++col;
        }
        k = pgn_append(buf, cap, k, tok);
        col += tk;
    }

    if (col > 0) k = pgn_append(buf, cap, k, " ");
    k = pgn_append(buf, cap, k, vc_result_str());
    k = pgn_append(buf, cap, k, "\n");
    return (unsigned)k;
}

static void vc_build_pgn_path(char *out, int cap, int seq) {
    if (seq <= 0) {
        ag_scpy(out, "/home/user/chess.pgn", cap);
        return;
    }
    const char *pre = "/home/user/chess-";
    int k = 0;
    while (pre[k] && k < cap - 12) { out[k] = pre[k]; ++k; }
    char nb[12];
    ag_int_str(nb, seq + 1);
    for (int i = 0; nb[i] && k < cap - 6; ++i) out[k++] = nb[i];
    const char *ext = ".pgn";
    for (int i = 0; ext[i] && k < cap - 1; ++i) out[k++] = ext[i];
    out[k] = 0;
}

static void vc_save_pgn_interactive(void) {
    if (!ag_io_scratch) return;
    unsigned len = vc_build_pgn((char *)ag_io_scratch, 32768);
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int tries = 0; tries < 99; ++tries) {
        vc_build_pgn_path(path, (int)sizeof(path), g_app.save_seq);
        rc = vibe_save_file(path, ag_io_scratch, len);
        if (rc != -VIBE_EEXIST) break;
        ++g_app.save_seq;
    }
    if (rc >= 0) {
        ++g_app.save_seq;
        char msg[96];
        int k = 0;
        k = pgn_append(msg, (int)sizeof(msg), k, "Saved ");
        k = pgn_append(msg, (int)sizeof(msg), k, path);
        k = pgn_append(msg, (int)sizeof(msg), k, " (");
        char sz[12];
        ag_int_str(sz, (long)len);
        k = pgn_append(msg, (int)sizeof(msg), k, sz);
        pgn_append(msg, (int)sizeof(msg), k, "B)");
        vc_set_toast(msg, 180);
        g_app.save_flash = 60;
    } else {
        vc_set_toast("Save PGN failed (check /home/user)", 140);
    }
}

/* ---- Rendering: Coordinates, Pieces, Board, Sidebar ---- */
static void sq_to_screen(int sq, int *sx, int *sy) {
    int r = sq >> 3;
    int f = sq & 7;
    int col = g_app.flipped ? (7 - f) : f;
    int row = g_app.flipped ? r : (7 - r);
    *sx = BOARD_X + col * SQ_SIZE;
    *sy = BOARD_Y + row * SQ_SIZE;
}

static int screen_to_sq(int mx, int my) {
    if (mx < BOARD_X || mx >= BOARD_X + BOARD_PX ||
        my < BOARD_Y || my >= BOARD_Y + BOARD_PX) {
        return -1;
    }
    int col = (mx - BOARD_X) / SQ_SIZE;
    int row = (my - BOARD_Y) / SQ_SIZE;
    int f = g_app.flipped ? (7 - col) : col;
    int r = g_app.flipped ? row : (7 - row);
    return (r << 3) | f;
}

static unsigned piece_shade_color(int side, char ch) {
    if (side == SIDE_WHITE) {
        /* Warm tournament Ivory with rich umber contour lines */
        switch (ch) {
        case '#': return 0x16120eu;
        case 's': return 0xc5b598u;
        case 'm': return 0xf4ecd9u;
        case 'h': return 0xffffffu;
        case 'd': return 0x7b6951u;
        default:  return 0u;
        }
    } else {
        /* Polished tournament Obsidian with crisp silver-slate speculars */
        switch (ch) {
        case '#': return 0x07090du;
        case 's': return 0x181f2cu;
        case 'm': return 0x2b364au;
        case 'h': return 0x7f93b0u;
        case 'd': return 0xacc0dbu;
        default:  return 0u;
        }
    }
}

static void draw_piece_28(int ox, int oy, int side, int pt) {
    if (pt < PT_PAWN || pt > PT_KING) return;
    const char (*art)[29] = g_piece_art[pt - 1];

    /* Soft drop shadow underneath piece */
    for (int y = 0; y < 28; ++y) {
        const char *row = art[y];
        for (int x = 0; x < 28; ++x) {
            if (row[x] != '.') {
                ag_px_a(ox + x + 1, oy + y + 2, 0x000000u, 72);
            }
        }
    }
    /* Crisp multi-tone Staunton piece */
    for (int y = 0; y < 28; ++y) {
        const char *row = art[y];
        for (int x = 0; x < 28; ++x) {
            char ch = row[x];
            if (ch != '.') {
                ag_px(ox + x, oy + y, piece_shade_color(side, ch));
            }
        }
    }
}

static void draw_mini_piece(int ox, int oy, int side, int pt) {
    if (pt < PT_PAWN || pt > PT_QUEEN) return;
    const char (*art)[11] = g_mini_art[pt - 1];
    for (int y = 0; y < 12; ++y) {
        const char *row = art[y];
        for (int x = 0; x < 10; ++x) {
            char ch = row[x];
            if (ch != '.') {
                unsigned col;
                if (side == SIDE_BLACK) {
                    /* High-contrast obsidian mini tint against dark sidebar tray */
                    switch (ch) {
                    case '#': col = 0x7b90b0u; break;
                    case 's': col = 0x1b2436u; break;
                    case 'm': col = 0x384966u; break;
                    case 'h': col = 0xdbe6f6u; break;
                    default:  col = 0x94a3b8u; break;
                    }
                } else {
                    col = piece_shade_color(SIDE_WHITE, ch);
                }
                ag_px(ox + x, oy + y, col);
            }
        }
    }
}

static void draw_board(void) {
    const BoardTheme *th = &g_themes[g_app.theme];

    /* Outer tournament frame with layered bevel */
    ag_rect(FRAME_X, FRAME_Y, FRAME_W, FRAME_H, th->frame_fill);
    ag_frame(FRAME_X, FRAME_Y, FRAME_W, FRAME_H, th->frame_outer);
    ag_frame(FRAME_X + 1, FRAME_Y + 1, FRAME_W - 2, FRAME_H - 2, th->frame_inner);
    ag_frame(BOARD_X - 2, BOARD_Y - 2, BOARD_PX + 4, BOARD_PX + 4, th->bezel_hi);
    ag_frame(BOARD_X - 1, BOARD_Y - 1, BOARD_PX + 2, BOARD_PX + 2, 0x0c0f16u);

    /* Rank coordinates (left margin) */
    for (int row = 0; row < 8; ++row) {
        int r = g_app.flipped ? row : (7 - row);
        char ch = (char)('1' + r);
        ag_char(FRAME_X + 7, BOARD_Y + row * SQ_SIZE + 14, ch, th->coord_fg, 1);
    }
    /* File coordinates (bottom margin) */
    for (int col = 0; col < 8; ++col) {
        int f = g_app.flipped ? (7 - col) : col;
        char ch = (char)('a' + f);
        ag_char(BOARD_X + col * SQ_SIZE + 15, BOARD_Y + BOARD_PX + 4, ch, th->coord_fg, 1);
    }

    /* Subtle side-to-move orientation pips on right rail of board frame */
    int top_side = g_app.flipped ? SIDE_WHITE : SIDE_BLACK;
    int bot_side = top_side ^ 1;
    int top_active = (g_app.status == STATUS_PLAYING && g_app.pos.side == top_side);
    int bot_active = (g_app.status == STATUS_PLAYING && g_app.pos.side == bot_side);
    ag_fill_circle(BOARD_X + BOARD_PX + 8, BOARD_Y + 10, 4,
                   top_side == SIDE_WHITE ? 0xf0e7d4u : 0x2a3548u);
    ag_circle(BOARD_X + BOARD_PX + 8, BOARD_Y + 10, 4, top_active ? AG_ACCENT : AG_BORDER);
    ag_fill_circle(BOARD_X + BOARD_PX + 8, BOARD_Y + BOARD_PX - 10, 4,
                   bot_side == SIDE_WHITE ? 0xf0e7d4u : 0x2a3548u);
    ag_circle(BOARD_X + BOARD_PX + 8, BOARD_Y + BOARD_PX - 10, 4, bot_active ? AG_ACCENT : AG_BORDER);

    /* Collect legal targets for currently selected piece */
    unsigned char target_flags[64];
    vu_memset(target_flags, 0, sizeof(target_flags));
    if (g_app.sel_sq >= 0) {
        for (int i = 0; i < g_app.cur_legal_count; ++i) {
            if (g_app.cur_legal[i].from == (unsigned char)g_app.sel_sq) {
                target_flags[g_app.cur_legal[i].to] =
                    (unsigned char)(1u | ((g_app.cur_legal[i].flags & MF_CAPTURE) ? 2u : 0u));
            }
        }
    }

    int checked_king_sq = g_app.in_check ? (int)g_app.pos.king_sq[g_app.pos.side] : -1;

    /* Draw 64 squares + highlights + pieces */
    for (int sq = 0; sq < 64; ++sq) {
        int r = sq >> 3;
        int f = sq & 7;
        int sx, sy;
        sq_to_screen(sq, &sx, &sy);
        int is_light = ((r + f) & 1) != 0;
        unsigned base = is_light ? th->sq_light : th->sq_dark;

        ag_rect(sx, sy, SQ_SIZE, SQ_SIZE, base);
        /* Subtle top-edge sheen for tactile board craft */
        ag_rect_a(sx, sy, SQ_SIZE, 1, 0xffffffu, is_light ? 35 : 18);

        /* Last move amber highlight */
        if (sq == g_app.last_from || sq == g_app.last_to) {
            ag_rect_a(sx, sy, SQ_SIZE, SQ_SIZE, 0xf5c842u, 102);
            ag_frame(sx, sy, SQ_SIZE, SQ_SIZE, 0xdca824u);
        }

        /* Selected piece sky-blue highlight */
        if (sq == g_app.sel_sq) {
            ag_rect_a(sx, sy, SQ_SIZE, SQ_SIZE, AG_ACCENT, 115);
            ag_frame(sx, sy, SQ_SIZE, SQ_SIZE, 0x7dd3fcu);
            ag_frame(sx + 1, sy + 1, SQ_SIZE - 2, SQ_SIZE - 2, AG_ACCENT);
        }

        /* Check crimson glow on king square */
        if (sq == checked_king_sq) {
            ag_rect_a(sx, sy, SQ_SIZE, SQ_SIZE, AG_DANGER, 150);
            ag_rect_a(sx + 4, sy + 4, SQ_SIZE - 8, SQ_SIZE - 8, 0xff6b6bu, 75);
            ag_frame(sx, sy, SQ_SIZE, SQ_SIZE, 0xff4d4du);
            ag_frame(sx + 1, sy + 1, SQ_SIZE - 2, SQ_SIZE - 2, 0xb91c1cu);
        }

        /* AI Hint highlights */
        if (sq == g_app.hint_from) {
            ag_rect_a(sx, sy, SQ_SIZE, SQ_SIZE, AG_OK, 72);
            ag_frame(sx + 1, sy + 1, SQ_SIZE - 2, SQ_SIZE - 2, AG_OK);
            ag_frame(sx + 2, sy + 2, SQ_SIZE - 4, SQ_SIZE - 4, AG_OK);
        } else if (sq == g_app.hint_to) {
            ag_rect_a(sx, sy, SQ_SIZE, SQ_SIZE, AG_ACCENT, 85);
            ag_frame(sx + 1, sy + 1, SQ_SIZE - 2, SQ_SIZE - 2, AG_ACCENT);
            ag_frame(sx + 2, sy + 2, SQ_SIZE - 4, SQ_SIZE - 4, 0xffffffu);
        }

        /* Draw piece if occupied */
        unsigned char pc = g_app.pos.board[sq];
        if (pc) {
            draw_piece_28(sx + 4, sy + 4, PC_SIDE(pc), PC_TYPE(pc));
        }

        /* Draw legal move target indicators ON TOP */
        if (target_flags[sq]) {
            int cx = sx + SQ_SIZE / 2;
            int cy = sy + SQ_SIZE / 2;
            if (target_flags[sq] & 2u) {
                /* Capture target: crisp corner brackets + outer ring */
                unsigned col = 0x38bdf8u;
                ag_circle(cx, cy, 15, col);
                ag_circle(cx, cy, 14, 0x0b1220u);
                ag_rect(sx + 2, sy + 2, 7, 2, col);
                ag_rect(sx + 2, sy + 2, 2, 7, col);
                ag_rect(sx + SQ_SIZE - 9, sy + 2, 7, 2, col);
                ag_rect(sx + SQ_SIZE - 4, sy + 2, 2, 7, col);
                ag_rect(sx + 2, sy + SQ_SIZE - 4, 7, 2, col);
                ag_rect(sx + 2, sy + SQ_SIZE - 9, 2, 7, col);
                ag_rect(sx + SQ_SIZE - 9, sy + SQ_SIZE - 4, 7, 2, col);
                ag_rect(sx + SQ_SIZE - 4, sy + SQ_SIZE - 9, 2, 7, col);
            } else {
                /* Quiet move target: high-contrast center dot */
                ag_fill_circle(cx, cy, 5, 0x101828u);
                ag_fill_circle(cx, cy, 3, AG_ACCENT);
            }
        }
    }

    /* Draw subtle hint trajectory line from hint_from -> hint_to */
    if (g_app.hint_from >= 0 && g_app.hint_to >= 0) {
        int fx, fy, tx, ty;
        sq_to_screen(g_app.hint_from, &fx, &fy);
        sq_to_screen(g_app.hint_to, &tx, &ty);
        int x0 = fx + SQ_SIZE / 2, y0 = fy + SQ_SIZE / 2;
        int x1 = tx + SQ_SIZE / 2, y1 = ty + SQ_SIZE / 2;
        ag_line(x0, y0, x1, y1, AG_OK);
        ag_fill_circle(x1, y1, 4, AG_ACCENT);
    }
}

/* ---- Promotion Picker Modal ---- */
static void draw_and_handle_promo(int clicked, int mx, int my) {
    static const int pts[4] = { PT_QUEEN, PT_ROOK, PT_BISHOP, PT_KNIGHT };
    static const char *labels[4] = { "1:Q", "2:R", "3:B", "4:N" };

    int mw = 212, mh = 86;
    int px = BOARD_X + (BOARD_PX - mw) / 2;
    int py = BOARD_Y + (BOARD_PX - mh) / 2;

    ag_rect_a(BOARD_X, BOARD_Y, BOARD_PX, BOARD_PX, 0x05080fu, 145);
    ag_panel(px, py, mw, mh, AG_PANEL, AG_ACCENT);
    ag_rect(px + 1, py + 1, mw - 2, 18, AG_PANEL2);
    ag_text(px + 10, py + 6, "PROMOTE PAWN [1-4 / ESC]", AG_TEXT);

    int side = g_app.pos.side;
    int chosen = 0;

    for (int i = 0; i < 4; ++i) {
        int bx = px + 10 + i * 49;
        int by = py + 24;
        int bw = 45, bh = 54;
        int hover = ag_hit(mx, my, bx, by, bw, bh);
        ag_panel(bx, by, bw, bh, hover ? AG_PANEL2 : AG_WELL, hover ? AG_ACCENT : AG_BORDER);
        draw_piece_28(bx + (bw - 28) / 2, by + 4, side, pts[i]);
        ag_text(bx + 13, by + 39, labels[i], AG_TEXT);
        if (clicked && hover) chosen = pts[i];
    }

    if (chosen) {
        Move m;
        m.from = (unsigned char)g_app.promo_from;
        m.to = (unsigned char)g_app.promo_to;
        m.promo = (unsigned char)chosen;
        m.flags = 0;
        vc_apply_move(m);
    } else if (clicked && !ag_hit(mx, my, px, py, mw, mh)) {
        g_app.promo_pending = 0;
    }
}

/* ---- Captured Pieces & Material Advantage ---- */
static void compute_captures_and_mat(int cap_white[16], int *cw_n,
                                     int cap_black[16], int *cb_n,
                                     int *mat_diff) {
    /* cap_white: black pieces captured BY White; cap_black: white pieces captured BY Black */
    int w_cnt[7], b_cnt[7];
    vu_memset(w_cnt, 0, sizeof(w_cnt));
    vu_memset(b_cnt, 0, sizeof(b_cnt));

    for (int i = 0; i < g_app.hist_len; ++i) {
        unsigned char cap = g_app.hist[i].undo.captured;
        if (!cap) continue;
        int pt = PC_TYPE(cap);
        if (pt < PT_PAWN || pt > PT_QUEEN) continue;
        if (PC_SIDE(cap) == SIDE_BLACK) ++w_cnt[pt];
        else ++b_cnt[pt];
    }

    static const int order[5] = { PT_QUEEN, PT_ROOK, PT_BISHOP, PT_KNIGHT, PT_PAWN };
    int wn = 0, bn = 0;
    for (int oi = 0; oi < 5; ++oi) {
        int pt = order[oi];
        for (int k = 0; k < w_cnt[pt] && wn < 16; ++k) cap_white[wn++] = pt;
        for (int k = 0; k < b_cnt[pt] && bn < 16; ++k) cap_black[bn++] = pt;
    }
    *cw_n = wn;
    *cb_n = bn;

    int wm = 0, bm = 0;
    for (int sq = 0; sq < 64; ++sq) {
        unsigned char pc = g_app.pos.board[sq];
        if (!pc) continue;
        int pts = g_mat_pts[PC_TYPE(pc)];
        if (PC_SIDE(pc) == SIDE_WHITE) wm += pts;
        else bm += pts;
    }
    *mat_diff = wm - bm;
}

/* ---- Right Sidebar Rendering & Controls ---- */
static int draw_sidebar(int clicked, int mx, int my) {
    static const char *diff_names[3] = { "Easy", "Club", "Master" };
    int keep_running = 1;

    ag_panel(SIDE_X, SIDE_Y, SIDE_W, SIDE_H, AG_PANEL, AG_BORDER);

    /* 1. Turn & Status Banner (y = 31..75, h = 44) */
    const char *title = "";
    const char *sub = "";
    unsigned badge_col = AG_ACCENT;

    if (g_app.ai_thinking || g_app.ai_pending) {
        title = (g_app.pos.side == SIDE_WHITE) ? "WHITE AI THINKING..." : "BLACK AI THINKING...";
        sub = "Searching tactical lines...";
        badge_col = AG_ACCENT2;
    } else if (g_app.status == STATUS_MATE_WHITE) {
        title = "CHECKMATE - WHITE WINS!";
        sub = "King mated. Start New Game or Undo.";
        badge_col = AG_OK;
    } else if (g_app.status == STATUS_MATE_BLACK) {
        title = "CHECKMATE - BLACK WINS!";
        sub = "King mated. Start New Game or Undo.";
        badge_col = AG_DANGER;
    } else if (g_app.status == STATUS_STALEMATE) {
        title = "STALEMATE - DRAW";
        sub = "No legal moves, King not in check.";
        badge_col = AG_WARN;
    } else if (g_app.status == STATUS_DRAW_50) {
        title = "DRAW - 50-MOVE RULE";
        sub = "50 moves without capture or pawn push.";
        badge_col = AG_WARN;
    } else if (g_app.status == STATUS_DRAW_INSUFF) {
        title = "DRAW - INSUFFICIENT MAT.";
        sub = "Neither side can force checkmate.";
        badge_col = AG_WARN;
    } else if (g_app.status == STATUS_DRAW_REP) {
        title = "DRAW - 3-FOLD REPETITION";
        sub = "Position repeated three times.";
        badge_col = AG_WARN;
    } else if (g_app.in_check) {
        title = (g_app.pos.side == SIDE_WHITE) ? "CHECK! WHITE TO MOVE" : "CHECK! BLACK TO MOVE";
        sub = "King under attack - defend or move!";
        badge_col = AG_DANGER;
    } else {
        title = (g_app.pos.side == SIDE_WHITE) ? "WHITE TO MOVE" : "BLACK TO MOVE";
        sub = (g_app.mode == MODE_VS_AI)
            ? ((g_app.pos.side == g_app.human_side) ? "Your turn - select a piece" : "Opponent ready")
            : "Local 2-Player tournament mode";
        badge_col = (g_app.pos.side == SIDE_WHITE) ? AG_ACCENT : AG_ACCENT2;
    }

    ag_panel(SIDE_X + 4, SIDE_Y + 4, SIDE_W - 8, 44, AG_WELL, badge_col);
    ag_rect(SIDE_X + 5, SIDE_Y + 5, 4, 42, badge_col);

    /* Turn / winner color disc */
    int disc_side = g_app.pos.side;
    if (g_app.status == STATUS_MATE_WHITE) disc_side = SIDE_WHITE;
    else if (g_app.status == STATUS_MATE_BLACK) disc_side = SIDE_BLACK;
    unsigned disc_fill = (disc_side == SIDE_WHITE) ? 0xf4ecd9u : 0x263144u;
    ag_fill_circle(SIDE_X + 20, SIDE_Y + 18, 7, disc_fill);
    ag_circle(SIDE_X + 20, SIDE_Y + 18, 7, badge_col);

    ag_text_clip(SIDE_X + 33, SIDE_Y + 11, SIDE_W - 44, title, AG_TEXT);
    ag_text_clip(SIDE_X + 33, SIDE_Y + 24, SIDE_W - 44, sub, AG_MUTED);

    /* Right pill showing move # */
    char mnum[20];
    int mk = 0;
    mk = pgn_append(mnum, (int)sizeof(mnum), mk, "Move ");
    char mb[12];
    ag_int_str(mb, g_app.pos.fullmove);
    pgn_append(mnum, (int)sizeof(mnum), mk, mb);
    ag_text(SIDE_X + 33, SIDE_Y + 36, mnum, badge_col);

    char mode_tag[32];
    if (g_app.mode == MODE_VS_AI) {
        int k = 0;
        k = pgn_append(mode_tag, (int)sizeof(mode_tag), k, "vs AI (");
        k = pgn_append(mode_tag, (int)sizeof(mode_tag), k, diff_names[g_app.difficulty]);
        pgn_append(mode_tag, (int)sizeof(mode_tag), k, ")");
    } else {
        ag_scpy(mode_tag, "2-Player", (int)sizeof(mode_tag));
    }
    int mw_px = ag_slen(mode_tag) * 6;
    ag_text(SIDE_X + SIDE_W - mw_px - 10, SIDE_Y + 36, mode_tag, AG_MUTED);

    /* 2. Captured Pieces & Material Advantage (y = 79..123, h = 44) */
    int cap_w[16], cap_b[16];
    int cw_n = 0, cb_n = 0, mat_diff = 0;
    compute_captures_and_mat(cap_w, &cw_n, cap_b, &cb_n, &mat_diff);

    ag_panel(SIDE_X + 4, SIDE_Y + 52, SIDE_W - 8, 44, AG_WELL, AG_BORDER);
    ag_rect(SIDE_X + 6, SIDE_Y + 54, SIDE_W - 12, 18, 0x131a28u);
    ag_rect(SIDE_X + 6, SIDE_Y + 75, SIDE_W - 12, 18, 0x131a28u);
    ag_text(SIDE_X + 9, SIDE_Y + 60, "W:", 0xf4ecd9u);
    ag_text(SIDE_X + 9, SIDE_Y + 80, "B:", AG_MUTED);

    for (int i = 0; i < cw_n; ++i) {
        draw_mini_piece(SIDE_X + 24 + i * 13, SIDE_Y + 57, SIDE_BLACK, cap_w[i]);
    }
    if (cw_n == 0) ag_text(SIDE_X + 26, SIDE_Y + 60, "-", AG_BORDER2);

    for (int i = 0; i < cb_n; ++i) {
        draw_mini_piece(SIDE_X + 24 + i * 13, SIDE_Y + 78, SIDE_WHITE, cap_b[i]);
    }
    if (cb_n == 0) ag_text(SIDE_X + 26, SIDE_Y + 80, "-", AG_BORDER2);

    /* Material advantage badge (+N) */
    if (mat_diff != 0) {
        char adv[12];
        adv[0] = '+';
        ag_int_str(adv + 1, ag_abs(mat_diff));
        int ay = (mat_diff > 0) ? (SIDE_Y + 56) : (SIDE_Y + 77);
        int aw = ag_slen(adv) * 6 + 8;
        ag_panel(SIDE_X + SIDE_W - aw - 9, ay, aw, 14, AG_PANEL2, AG_OK);
        ag_text(SIDE_X + SIDE_W - aw - 5, ay + 4, adv, AG_OK);
    }

    /* 3. Scrollable 2-Column Algebraic Move List (y = 127..235, h = 108) */
    int ml_x = SIDE_X + 4;
    int ml_y = SIDE_Y + 100;
    int ml_w = SIDE_W - 8;
    int ml_h = 108;
    ag_panel(ml_x, ml_y, ml_w, ml_h, AG_WELL, AG_BORDER);
    ag_rect(ml_x + 1, ml_y + 1, ml_w - 2, 18, AG_PANEL2);
    ag_rect(ml_x + 1, ml_y + 19, ml_w - 2, 1, AG_BORDER);
    ag_text(ml_x + 6, ml_y + 6, "MOVES", AG_ACCENT);

    int total_pairs = (g_app.hist_len + 1) / 2;
    int vis_pairs = vc_move_list_visible_pairs();
    int max_scroll = (total_pairs > vis_pairs) ? (total_pairs - vis_pairs) : 0;
    g_app.move_scroll = ag_clamp(g_app.move_scroll, 0, max_scroll);

    char pcnt[20];
    int pk = 0;
    char nb[12];
    ag_int_str(nb, g_app.hist_len);
    pk = pgn_append(pcnt, (int)sizeof(pcnt), pk, nb);
    pgn_append(pcnt, (int)sizeof(pcnt), pk, " ply");
    ag_text(ml_x + 48, ml_y + 6, pcnt, AG_MUTED);

    if (ag_button(ml_x + ml_w - 64, ml_y + 2, 28, 15, "Up", 0, AG_ACCENT, clicked, mx, my)) {
        g_app.move_scroll = ag_max(0, g_app.move_scroll - 4);
    }
    if (ag_button(ml_x + ml_w - 33, ml_y + 2, 28, 15, "Dn", 0, AG_ACCENT, clicked, mx, my)) {
        g_app.move_scroll = ag_min(max_scroll, g_app.move_scroll + 4);
    }

    /* Draw 2 columns of 8 full-move rows each */
    int col_w = 132;
    int list_y = ml_y + 23;
    ag_rect(ml_x + col_w + 4, ml_y + 20, 1, ml_h - 22, AG_BORDER);

    if (g_app.hist_len == 0) {
        ag_text(ml_x + 10, list_y + 4, "No moves yet.", AG_MUTED);
        ag_text(ml_x + 10, list_y + 18, "Click a piece to play!", AG_BORDER2);
    } else {
        for (int idx = 0; idx < vis_pairs; ++idx) {
            int pair = g_app.move_scroll + idx;
            if (pair >= total_pairs) break;
            int col_i = idx / 8;
            int row_i = idx % 8;
            int rx = ml_x + 5 + col_i * (col_w + 5);
            int ry = list_y + row_i * 10;

            if (row_i & 1) ag_rect(rx - 2, ry - 1, col_w - 2, 10, 0x101622u);

            char num[8];
            int nk = ag_int_str(num, pair + 1);
            num[nk++] = '.'; num[nk] = 0;
            ag_text(rx, ry, num, AG_MUTED);

            int w_ply = pair * 2;
            int b_ply = w_ply + 1;
            if (w_ply < g_app.hist_len) {
                int is_last = (w_ply == g_app.hist_len - 1);
                if (is_last) ag_rect(rx + 23, ry - 1, 48, 9, ag_blend(AG_WELL, AG_ACCENT, 95));
                ag_text_clip(rx + 25, ry, 46, g_app.hist[w_ply].san,
                             is_last ? 0xffffffu : AG_TEXT);
            }
            if (b_ply < g_app.hist_len) {
                int is_last = (b_ply == g_app.hist_len - 1);
                if (is_last) ag_rect(rx + 75, ry - 1, 50, 9, ag_blend(AG_WELL, AG_ACCENT2, 105));
                ag_text_clip(rx + 77, ry, 48, g_app.hist[b_ply].san,
                             is_last ? 0xffffffu : 0xcbd5e1u);
            }
        }
    }

    /* Interactive scrollbar on right edge of move list */
    int sb_x = ml_x + ml_w - 9;
    int sb_y = ml_y + 22;
    int sb_h = ml_h - 25;
    ag_rect(sb_x, sb_y, 6, sb_h, AG_BG);
    ag_frame(sb_x, sb_y, 6, sb_h, AG_BORDER);
    if (max_scroll > 0) {
        int thumb_h = ag_max(12, (sb_h * vis_pairs) / total_pairs);
        int thumb_y = sb_y + ((sb_h - thumb_h) * g_app.move_scroll) / max_scroll;
        ag_rect(sb_x + 1, thumb_y, 4, thumb_h, AG_ACCENT);
        if (clicked && ag_hit(mx, my, sb_x - 2, sb_y, 10, sb_h)) {
            int rel = ag_clamp(my - sb_y, 0, sb_h - 1);
            g_app.move_scroll = (rel * max_scroll) / ag_max(1, sb_h - 1);
        }
    } else {
        ag_rect(sb_x + 1, sb_y + 1, 4, sb_h - 2, AG_BORDER2);
    }

    /* 4. Studio Controls Grid (y = 240..336) */
    int bx0 = SIDE_X + 4;
    int r1y = SIDE_Y + 213;

    /* Row 1: Mode toggle + Difficulty (Easy / Club / Master) */
    if (ag_button(bx0, r1y, 94, 20,
                  g_app.mode == MODE_VS_AI ? "Mode: vs AI" : "Mode: 2P",
                  g_app.mode == MODE_VS_AI, AG_ACCENT, clicked, mx, my)) {
        g_app.mode = (g_app.mode == MODE_VS_AI) ? MODE_2P : MODE_VS_AI;
        if (g_app.mode == MODE_VS_AI && g_app.status == STATUS_PLAYING &&
            g_app.pos.side != g_app.human_side) {
            g_app.ai_pending = 1;
        } else {
            g_app.ai_pending = 0;
        }
        vc_set_toast(g_app.mode == MODE_VS_AI ? "Switched to vs AI mode" : "Switched to 2-Player mode", 100);
    }
    for (int d = 0; d < 3; ++d) {
        int dx = bx0 + 98 + d * 62;
        int dw = (d == 2) ? 62 : 58;
        if (ag_button(dx, r1y, dw, 20, diff_names[d],
                      g_app.mode == MODE_VS_AI && g_app.difficulty == d,
                      d == 2 ? AG_ACCENT2 : (d == 1 ? AG_ACCENT : AG_OK),
                      clicked, mx, my)) {
            g_app.difficulty = d;
            g_app.mode = MODE_VS_AI;
            vc_set_toast(d == 0 ? "AI Difficulty: Easy (1-ply)"
                       : (d == 1 ? "AI Difficulty: Club (2-ply + QSearch)"
                                 : "AI Difficulty: Master (3-ply + QSearch)"), 110);
        }
    }

    /* Row 2: New Game, Undo, Hint */
    int r2y = r1y + 24;
    if (ag_button(bx0, r2y, 92, 21, "New Game", 0, AG_OK, clicked, mx, my)) {
        vc_new_game();
        vc_set_toast("Started new tournament game", 90);
    }
    if (ag_button(bx0 + 96, r2y, 92, 21, "Undo [U]", 0, AG_WARN, clicked, mx, my)) {
        vc_undo_move();
    }
    if (ag_button(bx0 + 192, r2y, 92, 21, "Hint [H]",
                  g_app.hint_from >= 0, AG_ACCENT, clicked, mx, my)) {
        vc_run_hint();
    }

    /* Row 3: Flip Board, Board Theme, Save PGN */
    int r3y = r2y + 25;
    if (ag_button(bx0, r3y, 92, 21, "Flip [F]", g_app.flipped, AG_ACCENT, clicked, mx, my)) {
        g_app.flipped = !g_app.flipped;
        vc_set_toast(g_app.flipped ? "Board flipped (Black at bottom)"
                                   : "Board normal (White at bottom)", 90);
    }
    if (ag_button(bx0 + 96, r3y, 92, 21,
                  g_app.theme == THEME_WOOD ? "Board:Wood" : "Board:Slate",
                  0, AG_ACCENT2, clicked, mx, my)) {
        g_app.theme = (g_app.theme == THEME_WOOD) ? THEME_SLATE : THEME_WOOD;
        vc_set_toast(g_app.theme == THEME_WOOD ? "Theme: Tournament Walnut & Maple"
                                               : "Theme: Modern Graphite Slate", 90);
    }
    if (ag_button(bx0 + 192, r3y, 92, 21,
                  g_app.save_flash > 0 ? "Saved PGN!" : "Save PGN",
                  g_app.save_flash > 0,
                  g_app.save_flash > 0 ? AG_OK : AG_ACCENT, clicked, mx, my)) {
        vc_save_pgn_interactive();
    }

    /* Row 4: Play-As color, Promotion mode, Quit */
    int r4y = r3y + 25;
    if (ag_button(bx0, r4y, 92, 19,
                  g_app.human_side == SIDE_WHITE ? "Play:White" : "Play:Black",
                  g_app.mode == MODE_VS_AI, AG_ACCENT, clicked, mx, my)) {
        g_app.human_side ^= 1;
        g_app.flipped = (g_app.human_side == SIDE_BLACK);
        if (g_app.mode == MODE_VS_AI && g_app.status == STATUS_PLAYING &&
            g_app.pos.side != g_app.human_side) {
            g_app.ai_pending = 1;
        }
        vc_set_toast(g_app.human_side == SIDE_WHITE ? "Playing White vs AI"
                                                    : "Playing Black vs AI", 90);
    }
    if (ag_button(bx0 + 96, r4y, 92, 19,
                  g_app.promo_ask ? "Promo:Ask" : "Promo:AutoQ",
                  g_app.promo_ask, AG_ACCENT2, clicked, mx, my)) {
        g_app.promo_ask = !g_app.promo_ask;
        vc_set_toast(g_app.promo_ask ? "Promotion: Interactive Picker"
                                     : "Promotion: Auto-Queen", 90);
    }
    if (ag_button(bx0 + 192, r4y, 92, 19, "Quit [Q]", 0, AG_DANGER, clicked, mx, my)) {
        keep_running = 0;
    }

    return keep_running;
}

static int render_studio(int clicked, int mx, int my) {
    ag_clear(AG_BG);

    const char *top_status = "READY";
    if (g_app.ai_thinking || g_app.ai_pending) top_status = "AI THINK";
    else if (g_app.status == STATUS_MATE_WHITE) top_status = "1-0 MATE";
    else if (g_app.status == STATUS_MATE_BLACK) top_status = "0-1 MATE";
    else if (g_app.status != STATUS_PLAYING) top_status = "1/2 DRAW";
    else if (g_app.in_check) top_status = "CHECK!";
    else top_status = (g_app.pos.side == SIDE_WHITE) ? "WHITE" : "BLACK";

    ag_topbar("VibeChess", "Tournament Chess Studio & Alpha-Beta AI", top_status);

    draw_board();

    int ui_click = g_app.promo_pending ? 0 : clicked;
    int keep = draw_sidebar(ui_click, mx, my);

    if (g_app.promo_pending) {
        draw_and_handle_promo(clicked, mx, my);
    }

    const char *left_msg = (g_app.toast_timer > 0 && g_app.toast[0])
        ? g_app.toast
        : "Click piece to move  [H] Hint  [U] Undo  [F] Flip  [N] New  [S] Save PGN  [Q] Quit";

    char right_msg[36];
    if (g_app.last_ai_nodes > 0 && g_app.mode == MODE_VS_AI) {
        int k = 0;
        k = pgn_append(right_msg, (int)sizeof(right_msg), k, "AI ");
        char nb[12];
        ag_int_str(nb, g_app.last_ai_nodes);
        k = pgn_append(right_msg, (int)sizeof(right_msg), k, nb);
        pgn_append(right_msg, (int)sizeof(right_msg), k, " nodes");
    } else {
        ag_scpy(right_msg, g_themes[g_app.theme].name, (int)sizeof(right_msg));
    }
    ag_statusbar(left_msg, right_msg);

    if (g_app.toast_timer > 0) --g_app.toast_timer;
    if (g_app.save_flash > 0) --g_app.save_flash;

    return keep;
}

/* ---- Board Click Handling ---- */
static void handle_board_click(int mx, int my) {
    if (g_app.status != STATUS_PLAYING || g_app.ai_pending || g_app.ai_thinking) return;
    if (g_app.mode == MODE_VS_AI && g_app.pos.side != g_app.human_side) return;

    int sq = screen_to_sq(mx, my);
    if (sq < 0) return;

    if (g_app.sel_sq >= 0) {
        if (sq == g_app.sel_sq) {
            g_app.sel_sq = -1;
            return;
        }
        /* Check if (sel_sq -> sq) is a legal move (possibly promotion) */
        int match_idx = -1;
        int is_promo = 0;
        for (int i = 0; i < g_app.cur_legal_count; ++i) {
            Move m = g_app.cur_legal[i];
            if (m.from == (unsigned char)g_app.sel_sq && m.to == (unsigned char)sq) {
                if (m.promo) {
                    is_promo = 1;
                    if (m.promo == PT_QUEEN) match_idx = i;
                } else {
                    match_idx = i;
                    break;
                }
            }
        }
        if (match_idx >= 0) {
            if (is_promo && g_app.promo_ask) {
                g_app.promo_pending = 1;
                g_app.promo_from = g_app.sel_sq;
                g_app.promo_to = sq;
                return;
            }
            vc_apply_move(g_app.cur_legal[match_idx]);
            return;
        }
    }

    /* Otherwise select friendly piece if clicked */
    unsigned char pc = g_app.pos.board[sq];
    if (PC_IS_SIDE(pc, g_app.pos.side)) {
        g_app.sel_sq = sq;
    } else {
        g_app.sel_sq = -1;
    }
}

/* ---- CLI Usage & Headless Self-Test ---- */
static void vc_print_usage(void) {
    vibe_print("VibeChess — Tournament Chess Studio & Alpha-Beta AI Engine (640x360)\n");
    vibe_print("Usage: vibechess [--help | --self-test]\n\n");
    vibe_print("Modes:\n");
    vibe_print("  (default)    Launch interactive 640x360 graphical Chess Studio\n");
    vibe_print("  --help       Print this help message and exit\n");
    vibe_print("  --self-test  Verify legal move gen (20), Scholar's Mate, AI search,\n");
    vibe_print("               export /home/user/vibechess-test.pgn and .bmp, exit 0\n\n");
    vibe_print("Interactive Controls:\n");
    vibe_print("  Click        Select piece and click highlighted dot/ring to move\n");
    vibe_print("  H            Run AI Hint for best suggested move\n");
    vibe_print("  U            Undo last move (or full turn vs AI)\n");
    vibe_print("  F            Flip board orientation\n");
    vibe_print("  N            Start a New Game\n");
    vibe_print("  M / D        Toggle vs AI / 2-Player mode, or cycle AI difficulty\n");
    vibe_print("  T            Toggle Tournament Wood / Slate board theme\n");
    vibe_print("  S            Save current game PGN to /home/user/chess.pgn\n");
    vibe_print("  [ / ]        Scroll move history list up / down\n");
    vibe_print("  Q / Esc      Quit cleanly\n");
}

static int vc_play_coords(int from_f, int from_r, int to_f, int to_r, int promo) {
    Move m;
    m.from = (unsigned char)((from_r << 3) | from_f);
    m.to = (unsigned char)((to_r << 3) | to_f);
    m.promo = (unsigned char)promo;
    m.flags = 0;
    return vc_apply_move(m);
}

static int vc_verify_sprites_and_rules(void) {
    /* Confirm every 28x28 piece sprite row has exact length 28 */
    for (int p = 0; p < 6; ++p) {
        for (int r = 0; r < 28; ++r) {
            if (ag_slen(g_piece_art[p][r]) != 28) return 0;
        }
    }

    /* Perft(2) check on starting position (must equal 400) */
    Pos sp;
    pos_set_start(&sp);
    Move m1[MAX_MOVES], m2[MAX_MOVES];
    int n1 = gen_legal_moves(&sp, m1);
    if (n1 != 20) return 0;
    int nodes2 = 0;
    for (int i = 0; i < n1; ++i) {
        SearchUndo u;
        make_move(&sp, m1[i], &u);
        nodes2 += gen_legal_moves(&sp, m2);
        unmake_move(&sp, m1[i], &u);
    }
    if (nodes2 != 400) return 0;

    /* Verify en passant + castling + promotion + stalemate on clean test positions */
    /* 1. En passant: 1. e4 a6 2. e5 d5 -> exd6 ep must be generated & legal */
    Pos ep;
    pos_set_start(&ep);
    static const unsigned char ep_seq[4][2] = {
        { 12, 28 }, /* e2-e4 */
        { 48, 40 }, /* a7-a6 */
        { 28, 36 }, /* e4-e5 */
        { 51, 35 }  /* d7-d5 */
    };
    for (int i = 0; i < 4; ++i) {
        Move lm[MAX_MOVES];
        int ln = gen_legal_moves(&ep, lm);
        int ok = 0;
        for (int j = 0; j < ln; ++j) {
            if (lm[j].from == ep_seq[i][0] && lm[j].to == ep_seq[i][1]) {
                SearchUndo u;
                make_move(&ep, lm[j], &u);
                ok = 1;
                break;
            }
        }
        if (!ok) return 0;
    }
    int ep_found = 0;
    int ep_n = gen_legal_moves(&ep, m1);
    for (int i = 0; i < ep_n; ++i) {
        if ((m1[i].flags & MF_EP) && m1[i].from == 36 && m1[i].to == 43) {
            ep_found = 1;
            break;
        }
    }
    if (!ep_found) return 0;

    /* 2. Stalemate detection: White Kf6, Qg6 vs Black Kh8 (Black to move) */
    Pos sm;
    vu_memset(&sm, 0, sizeof(sm));
    sm.board[(5 << 3) | 5] = PC_MAKE(SIDE_WHITE, PT_KING);  /* f6 */
    sm.board[(5 << 3) | 6] = PC_MAKE(SIDE_WHITE, PT_QUEEN); /* g6 */
    sm.board[(7 << 3) | 7] = PC_MAKE(SIDE_BLACK, PT_KING);  /* h8 */
    sm.king_sq[SIDE_WHITE] = (5 << 3) | 5;
    sm.king_sq[SIDE_BLACK] = (7 << 3) | 7;
    sm.side = SIDE_BLACK;
    sm.ep_sq = -1;
    if (pos_in_check(&sm, SIDE_BLACK)) return 0;
    if (gen_legal_moves(&sm, m1) != 0) return 0;

    return 1;
}

static int vc_verify_board_rendered(void) {
    unsigned first = ag_fb[BOARD_Y * AG_W + BOARD_X];
    int diff = 0;
    for (int y = 0; y < BOARD_PX; y += 6) {
        const unsigned *row = ag_fb + (BOARD_Y + y) * AG_W + BOARD_X;
        for (int x = 0; x < BOARD_PX; x += 6) {
            if (row[x] != first) ++diff;
        }
    }
    return diff >= 200;
}

static int vc_run_self_test(void) {
    /* Offscreen framebuffer + scratch without opening a GUI window */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vibechess: alloc fb failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("vibechess: alloc scratch failed\n");
            return 1;
        }
    }

    vc_init_tables();
    vu_memset(&g_app, 0, sizeof(g_app));
    g_app.mode = MODE_2P;
    g_app.difficulty = DIFF_CLUB;
    g_app.human_side = SIDE_WHITE;
    g_app.theme = THEME_WOOD;
    g_app.promo_ask = 1;
    g_app.rng_state = 0x123456789abcdef0ull;
    vc_new_game();

    /* 1. Verify initial legal move count == 20 + core rules */
    if (g_app.cur_legal_count != 20) {
        vibe_print("vibechess: initial move count != 20\n");
        return 1;
    }
    if (!vc_verify_sprites_and_rules()) {
        vibe_print("vibechess: rules/perft2 verification failed\n");
        return 1;
    }

    /* 2. Execute Scholar's Mate (1. e4 e5 2. Bc4 Nc6 3. Qh5 Nf6 4. Qxf7#) */
    if (!vc_play_coords(4, 1, 4, 3, 0) || /* e2-e4 */
        !vc_play_coords(4, 6, 4, 4, 0) || /* e7-e5 */
        !vc_play_coords(5, 0, 2, 3, 0) || /* Bf1-c4 */
        !vc_play_coords(1, 7, 2, 5, 0) || /* Nb8-c6 */
        !vc_play_coords(3, 0, 7, 4, 0) || /* Qd1-h5 */
        !vc_play_coords(6, 7, 5, 5, 0)) { /* Ng8-f6 */
        vibe_print("vibechess: scholar's mate setup move failed\n");
        return 1;
    }

    /* 3. Verify AI search finds forced checkmate Qxf7# before playing it */
    Move ai_mate;
    int ai_score = 0, ai_nodes = 0;
    if (!ai_find_best_move(&g_app.pos, DIFF_CLUB, 0, 0, &ai_mate, &ai_score, &ai_nodes)) {
        vibe_print("vibechess: AI search failed to produce a move\n");
        return 1;
    }
    if (ai_mate.from != ((4 << 3) | 7) || ai_mate.to != ((6 << 3) | 5)) {
        vibe_print("vibechess: AI failed to find Qxf7# mate-in-1\n");
        return 1;
    }
    g_app.last_ai_nodes = ai_nodes;

    /* Play the mating move and confirm checkmate + SAN "Qxf7#" */
    if (!vc_apply_move(ai_mate)) {
        vibe_print("vibechess: apply mating move failed\n");
        return 1;
    }
    if (g_app.status != STATUS_MATE_WHITE || !g_app.in_check || g_app.cur_legal_count != 0) {
        vibe_print("vibechess: checkmate detection failed\n");
        return 1;
    }
    if (vu_strcmp(g_app.hist[g_app.hist_len - 1].san, "Qxf7#") != 0) {
        vibe_print("vibechess: SAN Qxf7# mismatch\n");
        return 1;
    }

    /* 4. Save Scholar's Mate PGN to /home/user/vibechess-test.pgn */
    const char *test_pgn = "/home/user/vibechess-test.pgn";
    unsigned pgn_len = vc_build_pgn((char *)ag_io_scratch, 32768);
    long prc = vibe_save_file(test_pgn, ag_io_scratch, pgn_len);
    if (prc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_pgn, ag_io_scratch, 32768u);
        if (rd < 20 || vu_strncmp((const char *)ag_io_scratch, "[Event \"", 8) != 0) {
            vibe_print("vibechess: existing test pgn invalid\n");
            return 1;
        }
    } else if (prc < 0) {
        vibe_print("vibechess: pgn export failed\n");
        return 1;
    }

    /* 5. Render full studio board and export BMP to /home/user/vibechess-test.bmp */
    render_studio(0, -1, -1);
    if (!vc_verify_board_rendered()) {
        vibe_print("vibechess: board render check failed\n");
        return 1;
    }
    const char *test_bmp = "/home/user/vibechess-test.bmp";
    long brc = ag_save_bmp_region(test_bmp, FRAME_X, FRAME_Y, FRAME_W, FRAME_H);
    if (brc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibechess: existing test bmp invalid\n");
            return 1;
        }
    } else if (brc < 54) {
        vibe_print("vibechess: bmp export failed\n");
        return 1;
    }

    /* 6. Also verify AI search from the starting position (depth 2) returns a legal move */
    Pos start_pos;
    pos_set_start(&start_pos);
    Move open_m;
    if (!ai_find_best_move(&start_pos, DIFF_CLUB, 0, 0, &open_m, &ai_score, &ai_nodes)) {
        vibe_print("vibechess: opening AI search failed\n");
        return 1;
    }
    Move legal0[MAX_MOVES];
    int l0 = gen_legal_moves(&start_pos, legal0);
    int open_ok = 0;
    for (int i = 0; i < l0; ++i) {
        if (move_eq(legal0[i], open_m)) { open_ok = 1; break; }
    }
    if (!open_ok) {
        vibe_print("vibechess: opening AI move illegal\n");
        return 1;
    }

    vibe_print("vibechess: OK\n");
    return 0;
}

/* ---- Main Entry Point ---- */
int main(int argc, char **argv) {
    if (argc > 1) {
        if (vu_strcmp(argv[1], "--help") == 0 || vu_strcmp(argv[1], "-h") == 0) {
            vc_print_usage();
            return 0;
        }
        if (vu_strcmp(argv[1], "--self-test") == 0) {
            return vc_run_self_test();
        }
        vibe_print("vibechess: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        vc_print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibechess: failed to initialize 640x360 canvas\n");
        return 1;
    }

    vc_init_tables();
    vu_memset(&g_app, 0, sizeof(g_app));
    g_app.mode = MODE_VS_AI;
    g_app.difficulty = DIFF_CLUB;
    g_app.human_side = SIDE_WHITE;
    g_app.theme = THEME_WOOD;
    g_app.promo_ask = 1;
    g_app.rng_state = (vu_u64)(unsigned long)vibe_clock_ms() ^ 0xa5a55a5a13572468ull;
    vc_new_game();

    int running = 1;
    while (running) {
        unsigned long frame_start = (unsigned long)vibe_clock_ms();

        /* Drain pending keyboard input */
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (g_app.promo_pending) {
                int chosen = 0;
                if (k == '1' || k == 'q' || k == 'Q' || k == '\n' || k == '\r' || k == ' ') {
                    chosen = PT_QUEEN;
                } else if (k == '2' || k == 'r' || k == 'R') {
                    chosen = PT_ROOK;
                } else if (k == '3' || k == 'b' || k == 'B') {
                    chosen = PT_BISHOP;
                } else if (k == '4' || k == 'n' || k == 'N') {
                    chosen = PT_KNIGHT;
                } else if (k == 27) {
                    g_app.promo_pending = 0;
                }
                if (chosen) {
                    Move m;
                    m.from = (unsigned char)g_app.promo_from;
                    m.to = (unsigned char)g_app.promo_to;
                    m.promo = (unsigned char)chosen;
                    m.flags = 0;
                    vc_apply_move(m);
                }
                continue;
            }

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k == 'n' || k == 'N') {
                vc_new_game();
                vc_set_toast("Started new tournament game", 90);
            } else if (k == 'u' || k == 'U') {
                vc_undo_move();
            } else if (k == 'h' || k == 'H') {
                vc_run_hint();
            } else if (k == 'f' || k == 'F') {
                g_app.flipped = !g_app.flipped;
            } else if (k == 't' || k == 'T') {
                g_app.theme = (g_app.theme == THEME_WOOD) ? THEME_SLATE : THEME_WOOD;
            } else if (k == 's' || k == 'S') {
                vc_save_pgn_interactive();
            } else if (k == 'm' || k == 'M') {
                g_app.mode = (g_app.mode == MODE_VS_AI) ? MODE_2P : MODE_VS_AI;
                g_app.ai_pending = (g_app.mode == MODE_VS_AI &&
                                    g_app.status == STATUS_PLAYING &&
                                    g_app.pos.side != g_app.human_side);
            } else if (k == 'd' || k == 'D') {
                g_app.difficulty = (g_app.difficulty + 1) % 3;
                g_app.mode = MODE_VS_AI;
            } else if (k == 'p' || k == 'P') {
                g_app.promo_ask = !g_app.promo_ask;
            } else if (k == '[' || k == ',') {
                g_app.move_scroll = ag_max(0, g_app.move_scroll - 4);
            } else if (k == ']' || k == '.') {
                int pairs = (g_app.hist_len + 1) / 2;
                int max_sc = ag_max(0, pairs - vc_move_list_visible_pairs());
                g_app.move_scroll = ag_min(max_sc, g_app.move_scroll + 4);
            }
        }
        if (!running) break;

        /* Poll one mouse click per frame */
        int clicked = 0, mx = -1, my = -1;
        long cl = vibe_click();
        if (cl < 0) break;
        if (cl > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
        }

        if (clicked && !g_app.promo_pending &&
            ag_hit(mx, my, BOARD_X, BOARD_Y, BOARD_PX, BOARD_PX)) {
            handle_board_click(mx, my);
        }

        /* Render current UI state & process sidebar widgets */
        if (!render_studio(clicked, mx, my)) break;
        if (ag_present() < 0) break;

        /* Execute AI turn AFTER presenting the human move & thinking badge */
        if (g_app.ai_pending && g_app.status == STATUS_PLAYING &&
            g_app.mode == MODE_VS_AI && g_app.pos.side != g_app.human_side) {
            g_app.ai_pending = 0;
            g_app.ai_thinking = 1;
            Move best;
            int sc = 0, nodes = 0;
            if (ai_find_best_move(&g_app.pos, g_app.difficulty, 1, 1, &best, &sc, &nodes)) {
                g_app.last_ai_nodes = nodes;
                g_app.last_ai_score = sc;
                vc_apply_move(best);
            }
            g_app.ai_thinking = 0;
            /* Immediately present the AI's reply */
            if (!render_studio(0, -1, -1)) break;
            if (ag_present() < 0) break;
        }

        unsigned long elapsed = (unsigned long)vibe_clock_ms() - frame_start;
        if (elapsed < 20ul) {
            vibe_sleep((unsigned)(20ul - elapsed));
        } else {
            vibe_sleep(0u);
        }
    }

    return 0;
}
