/* VibeArt -- Interactive ASCII/ANSI Art Studio, Big-Text Banner Maker
 * & BMP-to-ASCII Converter for VibeOS (x86-64 ELF64, 640x360).
 *
 * 3 Interactive Modes (keys 1..3 or top-bar tabs):
 *   1. ASCII Canvas Painter: 60x24 colored character grid, 16 vibrant ANSI
 *      colors, 12 classic brush glyphs (@ # * + = - : . / \ | _), Pencil,
 *      Box Frame (+---+), Line, BFS Flood Fill, Erase, Pick, 16-level Undo,
 *      preloaded with a VibeOS Retro Rocket & Mountain ASCII emblem.
 *   2. Big-Text Banner Maker (FIGlet-style): editable banner text (defaults
 *      to "VIBEOS") rendered from 5x7 block-font expansions in 4 styles
 *      (Solid #, Shadow @:, Slant /\, Double-Line +=) with live preview
 *      and Copy-to-Canvas.
 *   3. BMP-to-ASCII Converter: converts /home/user/artcraft.bmp, argv[1],
 *      or built-in procedural Sunset Portrait (plus Planet & Alpine scenes)
 *      into 60x24 luminance-shaded ASCII (" .:-=+*#%@") with Contrast,
 *      Invert, and Brightness sliders + ANSI/CRT tone modes.
 *
 * Exports plain ASCII .txt (/home/user/ascii.txt) and crisp 24-bit visual
 * BMP (/home/user/vibeart.bmp). Freestanding C99, zero libc, integer math. */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Core Constants & Layout Geometry (640 x 360)
 * ========================================================================= */

#define GRID_W          60
#define GRID_H          24
#define GRID_CELLS      (GRID_W * GRID_H)

#define UNDO_MAX        16
#define REDO_MAX        8

#define SRC_W           120
#define SRC_H           96
#define SRC_PIXELS      (SRC_W * SRC_H)

#define BANNER_MAX      12
#define BRUSH_COUNT     12
#define ANSI_COUNT      16

/* Exported visual BMP dimensions: 160x120x3 + 54 = 57,654 <= 65,536 */
#define BMP_OUT_W       160
#define BMP_OUT_H       120
#define BMP_OUT_STRIDE  (BMP_OUT_W * 3u)
#define BMP_OUT_BYTES   (54u + BMP_OUT_STRIDE * (unsigned)BMP_OUT_H)

/* Workspace geometry */
#define TOPBAR_H        24
#define STATUS_H        18
#define WORK_Y          27
#define WORK_H          312

/* Mode 1 Canvas Painter layout */
#define M1_LEFT_X       4
#define M1_LEFT_W       104
#define M1_MID_X        112
#define M1_MID_W        432
#define M1_RIGHT_X      548
#define M1_RIGHT_W      88
#define M1_GRID_X       118
#define M1_GRID_Y       51
#define M1_CW           7
#define M1_CH           11
#define M1_GRID_PW      (GRID_W * M1_CW) /* 420 */
#define M1_GRID_PH      (GRID_H * M1_CH) /* 264 */

/* Mode 2 Big-Text Banner Maker layout */
#define M2_TOP_X        4
#define M2_TOP_Y        27
#define M2_TOP_W        632
#define M2_TOP_H        58
#define M2_LEFT_X       4
#define M2_LEFT_Y       89
#define M2_LEFT_W       74
#define M2_LEFT_H       250
#define M2_PREV_X       82
#define M2_PREV_Y       89
#define M2_PREV_W       554
#define M2_PREV_H       250
#define M2_GRID_X       89
#define M2_GRID_Y       112
#define M2_CW           9
#define M2_CH           9
#define M2_GRID_PW      (GRID_W * M2_CW) /* 540 */
#define M2_GRID_PH      (GRID_H * M2_CH) /* 216 */

/* Mode 3 BMP-to-ASCII Converter layout */
#define M3_LEFT_X       4
#define M3_LEFT_W       192
#define M3_RIGHT_X      200
#define M3_RIGHT_W      436
#define M3_THUMB_X      40
#define M3_THUMB_Y      44
#define M3_GRID_X       208
#define M3_GRID_Y       51
#define M3_CW           7
#define M3_CH           11
#define M3_GRID_PW      (GRID_W * M3_CW) /* 420 */
#define M3_GRID_PH      (GRID_H * M3_CH) /* 264 */

#define TERM_BG         0x070a12u
#define TERM_GRID_COL   0x121928u

enum {
    MODE_CANVAS = 0,
    MODE_BANNER = 1,
    MODE_BMP    = 2
};

enum {
    TOOL_PENCIL = 0,
    TOOL_LINE   = 1,
    TOOL_BOX    = 2,
    TOOL_FILL   = 3,
    TOOL_ERASE  = 4,
    TOOL_PICK   = 5,
    TOOL_COUNT  = 6
};

enum {
    BSTYLE_SOLID  = 0,
    BSTYLE_SHADOW = 1,
    BSTYLE_SLANT  = 2,
    BSTYLE_DOUBLE = 3,
    BSTYLE_COUNT  = 4
};

enum {
    TONE_ANSI  = 0,
    TONE_GREEN = 1,
    TONE_AMBER = 2,
    TONE_WHITE = 3,
    TONE_COUNT = 4
};

enum {
    SCENE_SUNSET = 0,
    SCENE_PLANET = 1,
    SCENE_ALPINE = 2,
    SCENE_FILE   = 3
};

/* 16 vibrant ANSI colors: standard 0..7 (left col) + bright 8..15 (right col) */
static const unsigned ANSI_COLORS[ANSI_COUNT] = {
    0x334155u, /*  0: Charcoal (visible on dark terminal) */
    0xdc2626u, /*  1: Red */
    0x16a34au, /*  2: Green */
    0xca8a04u, /*  3: Yellow / Gold */
    0x2563ebu, /*  4: Blue */
    0x9333eau, /*  5: Magenta */
    0x0891b2u, /*  6: Cyan */
    0xcbd5e1u, /*  7: Light Gray */
    0x64748bu, /*  8: Bright Black / Slate */
    0xf87171u, /*  9: Bright Red / Coral */
    0x4ade80u, /* 10: Bright Green / Neon */
    0xfacc15u, /* 11: Bright Yellow / Sun */
    0x60a5fau, /* 12: Bright Blue / Sky */
    0xe879f9u, /* 13: Bright Magenta / Pink */
    0x22d3eeu, /* 14: Bright Cyan / Aqua */
    0xffffffu  /* 15: Pure White */
};

static const char *const ANSI_NAMES[ANSI_COUNT] = {
    "Charcoal", "Red",      "Green",    "Gold",
    "Blue",     "Magenta",  "Cyan",     "Silver",
    "Slate",    "Coral",    "NeonGrn",  "SunYel",
    "SkyBlue",  "Pink",     "Aqua",     "White"
};

/* 12 classic ASCII brush glyphs */
static const char BRUSH_GLYPHS[BRUSH_COUNT] = {
    '@', '#', '*', '+',
    '=', '-', ':', '.',
    '/', '\\', '|', '_'
};

static const char *const TOOL_NAMES[TOOL_COUNT] = {
    "Pencil", "Line", "Box", "Fill", "Erase", "Pick"
};

static const char *const BSTYLE_NAMES[BSTYLE_COUNT] = {
    "Solid #", "Shadow @:", "Slant /\\", "Double +="
};

static const char *const TONE_NAMES[TONE_COUNT] = {
    "ANSI 16", "CRT Grn", "CRT Amb", "MonoWht"
};

/* 10-level luminance-to-ASCII ramp (dark -> bright) */
static const char LUM_RAMP[11] = " .:-=+*#%@";

/* 60x24 colored ASCII character grid (2,880 bytes) */
typedef struct {
    char ch[GRID_H][GRID_W];
    unsigned char fg[GRID_H][GRID_W];
} AsciiGrid;

typedef struct {
    int mode;

    /* Mode 1: Canvas Painter */
    int tool;
    char brush_ch;
    int brush_fg;
    int show_grid;
    int line_auto;
    int anchor_active;
    int anchor_x;
    int anchor_y;
    int cur_x;
    int cur_y;
    int undo_count;
    int redo_count;

    /* Mode 2: Big-Text Banner Maker */
    char banner_text[BANNER_MAX + 1];
    int banner_len;
    int banner_style;
    int banner_fg;
    int banner_grad;
    int banner_border;
    int banner_editing;
    int cursor_on;

    /* Mode 3: BMP-to-ASCII Converter */
    int bmp_contrast;   /* 25..250 percent */
    int bmp_invert;     /* 0..100 percent */
    int bmp_bright;     /* -64..64 */
    int bmp_tone;       /* TONE_* */
    int bmp_scene;      /* SCENE_* */
    char bmp_arg_path[128];
    char bmp_src_label[40];

    /* Export sequence counters & UI status */
    int txt_seq;
    int bmp_seq;
    char status[96];
} VibeArtApp;

/* Static working grids (~8.6 KB) + small BFS queue (~5.7 KB) */
static AsciiGrid g_canvas;
static AsciiGrid g_banner;
static AsciiGrid g_bmp_ascii;
static short g_bfs_x[GRID_CELLS];
static short g_bfs_y[GRID_CELLS];

/* Dynamically allocated buffers via vibe_alloc */
static AsciiGrid *g_undo_stack = (AsciiGrid *)0;
static AsciiGrid *g_redo_stack = (AsciiGrid *)0;
static unsigned  *g_bmp_src    = (unsigned *)0;

/* =========================================================================
 * Freestanding Buffer, String & Grid Utilities
 * ========================================================================= */

static int alloc_studio_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!g_undo_stack) {
        g_undo_stack = (AsciiGrid *)vibe_alloc((unsigned)(UNDO_MAX * sizeof(AsciiGrid)));
        if (!g_undo_stack) return -VIBE_ENOMEM;
    }
    if (!g_redo_stack) {
        g_redo_stack = (AsciiGrid *)vibe_alloc((unsigned)(REDO_MAX * sizeof(AsciiGrid)));
        if (!g_redo_stack) return -VIBE_ENOMEM;
    }
    if (!g_bmp_src) {
        g_bmp_src = (unsigned *)vibe_alloc((unsigned)(SRC_PIXELS * 4u));
        if (!g_bmp_src) return -VIBE_ENOMEM;
    }
    return 0;
}

static void sb_ch(char *dst, int *pos, int cap, char c) {
    if (*pos < cap - 1) {
        dst[(*pos)++] = c;
        dst[*pos] = 0;
    }
}

static void sb_str(char *dst, int *pos, int cap, const char *s) {
    while (s && *s && *pos < cap - 1) {
        dst[(*pos)++] = *s++;
    }
    if (cap > 0) dst[*pos] = 0;
}

static void sb_int(char *dst, int *pos, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sb_str(dst, pos, cap, tmp);
}

static void set_status(VibeArtApp *app, const char *msg) {
    ag_scpy(app->status, msg, (int)sizeof(app->status));
}

static void grid_clear(AsciiGrid *g, unsigned char fg) {
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            g->ch[y][x] = ' ';
            g->fg[y][x] = fg;
        }
    }
}

static void grid_copy(AsciiGrid *dst, const AsciiGrid *src) {
    vu_memcpy(dst, src, sizeof(AsciiGrid));
}

static int grid_equal(const AsciiGrid *a, const AsciiGrid *b) {
    return vu_memcmp(a, b, sizeof(AsciiGrid)) == 0;
}

static void grid_set(AsciiGrid *g, int x, int y, char c, int fg) {
    if (x >= 0 && x < GRID_W && y >= 0 && y < GRID_H) {
        g->ch[y][x] = c;
        g->fg[y][x] = (unsigned char)(fg & 15);
    }
}

static void grid_put_str(AsciiGrid *g, int x, int y, const char *s, int fg) {
    if (y < 0 || y >= GRID_H || !s) return;
    while (*s) {
        if (x >= 0 && x < GRID_W) {
            g->ch[y][x] = *s;
            g->fg[y][x] = (unsigned char)(fg & 15);
        }
        ++x;
        ++s;
    }
}

static int grid_count_nonspace(const AsciiGrid *g) {
    int n = 0;
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (g->ch[y][x] != ' ') ++n;
        }
    }
    return n;
}

static int grid_contains_char(const AsciiGrid *g, char target) {
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (g->ch[y][x] == target) return 1;
        }
    }
    return 0;
}

static int nearest_ansi_color(int r, int g, int b) {
    int best_idx = 7;
    int best_dist = 0x7fffffff;
    /* Start from 0; allow all 16 colors */
    for (int i = 0; i < ANSI_COUNT; ++i) {
        unsigned c = ANSI_COLORS[i];
        int cr = (int)((c >> 16) & 255u);
        int cg = (int)((c >> 8) & 255u);
        int cb = (int)(c & 255u);
        int dr = r - cr;
        int dg = g - cg;
        int db = b - cb;
        /* Perceptual green-weighted squared distance */
        int dist = dr * dr * 3 + dg * dg * 4 + db * db * 2;
        if (dist < best_dist) {
            best_dist = dist;
            best_idx = i;
        }
    }
    return best_idx;
}

static char mirror_ascii_char(char c) {
    switch (c) {
    case '/':  return '\\';
    case '\\': return '/';
    case '<':  return '>';
    case '>':  return '<';
    case '(':  return ')';
    case ')':  return '(';
    case '[':  return ']';
    case ']':  return '[';
    case '{':  return '}';
    case '}':  return '{';
    default:   return c;
    }
}

static int shadow_ansi_for(int fg) {
    /* Darker complementary shadow shade for bright ANSI colors */
    if (fg >= 9 && fg <= 14) return fg - 8;
    if (fg == 15) return 8;
    if (fg == 7) return 8;
    return 0;
}

/* =========================================================================
 * Preloaded Art: VibeOS Retro Rocket & Mountain ASCII Emblem (60x24)
 * ========================================================================= */

static void load_rocket_emblem(AsciiGrid *g) {
    grid_clear(g, 7);

    /* Crisp outer frame */
    grid_set(g, 0, 0, '+', 6);
    grid_set(g, GRID_W - 1, 0, '+', 6);
    grid_set(g, 0, GRID_H - 1, '+', 6);
    grid_set(g, GRID_W - 1, GRID_H - 1, '+', 6);
    for (int x = 1; x < GRID_W - 1; ++x) {
        grid_set(g, x, 0, '-', 6);
        grid_set(g, x, GRID_H - 1, '-', 6);
    }
    for (int y = 1; y < GRID_H - 1; ++y) {
        grid_set(g, 0, y, '|', 6);
        grid_set(g, GRID_W - 1, y, '|', 6);
    }

    /* Starfield across night sky */
    static const struct { unsigned char x, y, fg; char ch; } stars[] = {
        {  3, 1, 8, '.' }, { 10, 1, 11, '*' }, { 19, 1, 14, '.' },
        { 36, 1, 8, '.' }, { 45, 1, 11, '*' }, { 54, 1, 15, '.' },
        { 14, 2, 14, '+' }, { 22, 2, 8, '.' }, { 40, 2, 15, '.' },
        { 51, 2, 13, '+' }, { 17, 3, 11, '*' }, { 38, 3, 8, '.' },
        { 48, 3, 14, '*' }, { 56, 3, 8, '.' }, {  5, 5, 8, '.' },
        { 13, 5, 15, '.' }, { 43, 5, 11, '*' }, { 53, 5, 14, '.' },
        {  9, 6, 14, '+' }, { 20, 6, 8, '.' }, { 39, 6, 13, '+' },
        {  3, 7, 11, '*' }, { 16, 7, 8, '.' }, { 47, 7, 15, '.' },
        { 55, 7, 11, '*' }, { 11, 8, 8, '.' }, { 42, 8, 14, '.' },
        {  6, 9, 15, '.' }, { 19, 9, 11, '*' }, { 50, 9, 8, '.' },
        {  4,10, 8, '.' }, { 15,10, 14, '+' }, { 44,10, 11, '*' },
        { 55,10, 13, '.' }
    };
    int star_n = (int)(sizeof(stars) / sizeof(stars[0]));
    for (int i = 0; i < star_n; ++i) {
        grid_set(g, stars[i].x, stars[i].y, stars[i].ch, stars[i].fg);
    }

    /* Crescent moon in upper left */
    grid_put_str(g, 4, 2, ".-", 11);
    grid_put_str(g, 3, 3, "(",  11);
    grid_put_str(g, 4, 4, "'-", 11);

    /* Ringed distant planet in upper right */
    grid_put_str(g, 48, 4, "__",   13);
    grid_put_str(g, 46, 5, "-(  )-", 13);
    grid_put_str(g, 48, 5, "oo",   14);

    /* Centered VibeOS Retro Rocket (cols 24..35, rows 2..16) */
    grid_put_str(g, 29, 2, "/\\", 9);
    grid_put_str(g, 28, 3, "/  \\", 9);
    grid_put_str(g, 29, 3, "^^", 15);
    grid_put_str(g, 27, 4, "/====\\", 9);
    grid_put_str(g, 28, 4, "====", 11);

    grid_put_str(g, 26, 5, "|  ()  |", 15);
    grid_put_str(g, 29, 5, "()", 14);
    grid_put_str(g, 26, 6, "| VIBE |", 15);
    grid_put_str(g, 28, 6, "VIBE", 11);
    grid_put_str(g, 26, 7, "|  OS  |", 15);
    grid_put_str(g, 29, 7, "OS", 14);
    grid_put_str(g, 26, 8, "|______|", 15);

    /* Swept rocket booster fins */
    grid_put_str(g, 25, 9,  "/|  ||  |\\", 15);
    grid_set(g, 25, 9, '/', 9);
    grid_set(g, 34, 9, '\\', 9);
    grid_put_str(g, 29, 9, "||", 14);

    grid_put_str(g, 24, 10, "/_|__||__|_\\", 7);
    grid_put_str(g, 24, 10, "/_", 9);
    grid_put_str(g, 34, 10, "_\\", 9);
    grid_put_str(g, 29, 10, "||", 14);

    /* Thruster flame plume & exhaust clouds */
    grid_put_str(g, 27, 11, "\\\\**//", 9);
    grid_put_str(g, 29, 11, "**", 11);
    grid_put_str(g, 28, 12, "\\**/", 11);
    grid_put_str(g, 29, 13, "\\/", 3);
    grid_put_str(g, 29, 14, "::", 9);
    grid_put_str(g, 28, 15, ".::.", 8);
    grid_put_str(g, 26, 16, ".(....).", 7);
    grid_put_str(g, 24, 17, "..(      )..", 8);

    /* Left Snow-Capped Mountain Range (rows 12..19) */
    grid_put_str(g,  9, 12, "/\\", 15);
    grid_put_str(g,  8, 13, "/  \\", 15);
    grid_put_str(g,  7, 14, "/ ** \\", 15);
    grid_put_str(g, 16, 14, "/\\", 14);
    grid_put_str(g,  6, 15, "/  ::  \\", 12);
    grid_put_str(g, 15, 15, "/  \\", 12);
    grid_put_str(g,  5, 16, "/   ::   \\", 12);
    grid_put_str(g, 14, 16, "/ :: \\", 4);
    grid_put_str(g,  4, 17, "/  /\\  ..  \\", 4);
    grid_put_str(g, 14, 17, "/  ..  \\", 4);
    grid_put_str(g,  3, 18, "/  /  \\    / \\", 4);
    grid_put_str(g, 16, 18, "/    \\", 4);
    grid_put_str(g,  2, 19, "/__/____\\__/___\\______\\", 10);

    /* Right Snow-Capped Mountain Range (rows 12..19) */
    grid_put_str(g, 48, 12, "/\\", 15);
    grid_put_str(g, 47, 13, "/  \\", 15);
    grid_put_str(g, 40, 14, "/\\", 14);
    grid_put_str(g, 46, 14, "/ ** \\", 15);
    grid_put_str(g, 39, 15, "/  \\", 12);
    grid_put_str(g, 45, 15, "/  ::  \\", 12);
    grid_put_str(g, 38, 16, "/ :: \\", 4);
    grid_put_str(g, 44, 16, "/   ::   \\", 12);
    grid_put_str(g, 37, 17, "/  ..  \\", 4);
    grid_put_str(g, 43, 17, "/  ..  /\\  \\", 4);
    grid_put_str(g, 36, 18, "/    \\", 4);
    grid_put_str(g, 42, 18, "/ \\    /  \\  \\", 4);
    grid_put_str(g, 35, 19, "/______/___\\__/____\\__\\", 10);

    /* Pine silhouettes along valley foothills */
    grid_put_str(g, 25, 18, "/\\", 2);
    grid_put_str(g, 33, 18, "/\\", 2);
    grid_put_str(g, 24, 19, "/__\\", 10);
    grid_put_str(g, 32, 19, "/__\\", 10);

    /* Horizon divider & retro emblem footer */
    for (int x = 1; x < GRID_W - 1; ++x) {
        grid_set(g, x, 20, '=', 6);
    }
    grid_put_str(g,  3, 21, "/\\", 10);
    grid_put_str(g,  7, 21, "/\\", 2);
    grid_put_str(g, 14, 21, "*  VIBEOS RETRO ROCKET STUDIO  *", 11);
    grid_put_str(g, 51, 21, "/\\", 2);
    grid_put_str(g, 55, 21, "/\\", 10);

    grid_put_str(g,  2, 22, "/__\\", 2);
    grid_put_str(g,  6, 22, "/__\\", 10);
    grid_put_str(g, 15, 22, "60x24 ANSI ASCII ART & BANNER", 14);
    grid_put_str(g, 50, 22, "/__\\", 10);
    grid_put_str(g, 54, 22, "/__\\", 2);
}

/* =========================================================================
 * Mode 1: ASCII Canvas Painter Tools & Multi-Level Undo/Redo
 * ========================================================================= */

static void canvas_push_undo(VibeArtApp *app) {
    if (!g_undo_stack) return;
    if (app->undo_count >= UNDO_MAX) {
        for (int i = 1; i < UNDO_MAX; ++i) {
            grid_copy(&g_undo_stack[i - 1], &g_undo_stack[i]);
        }
        app->undo_count = UNDO_MAX - 1;
    }
    grid_copy(&g_undo_stack[app->undo_count++], &g_canvas);
    app->redo_count = 0;
}

static int canvas_undo(VibeArtApp *app) {
    if (!g_undo_stack || app->undo_count <= 0) {
        set_status(app, "Nothing to undo");
        return 0;
    }
    if (g_redo_stack) {
        if (app->redo_count >= REDO_MAX) {
            for (int i = 1; i < REDO_MAX; ++i) {
                grid_copy(&g_redo_stack[i - 1], &g_redo_stack[i]);
            }
            app->redo_count = REDO_MAX - 1;
        }
        grid_copy(&g_redo_stack[app->redo_count++], &g_canvas);
    }
    grid_copy(&g_canvas, &g_undo_stack[--app->undo_count]);
    app->anchor_active = 0;
    set_status(app, "Undo applied");
    return 1;
}

static int canvas_redo(VibeArtApp *app) {
    if (!g_redo_stack || app->redo_count <= 0) {
        set_status(app, "Nothing to redo");
        return 0;
    }
    if (g_undo_stack) {
        if (app->undo_count >= UNDO_MAX) {
            for (int i = 1; i < UNDO_MAX; ++i) {
                grid_copy(&g_undo_stack[i - 1], &g_undo_stack[i]);
            }
            app->undo_count = UNDO_MAX - 1;
        }
        grid_copy(&g_undo_stack[app->undo_count++], &g_canvas);
    }
    grid_copy(&g_canvas, &g_redo_stack[--app->redo_count]);
    app->anchor_active = 0;
    set_status(app, "Redo applied");
    return 1;
}

static void canvas_draw_box(AsciiGrid *g, int x0, int y0, int x1, int y1, int fg) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    x0 = ag_clamp(x0, 0, GRID_W - 1);
    x1 = ag_clamp(x1, 0, GRID_W - 1);
    y0 = ag_clamp(y0, 0, GRID_H - 1);
    y1 = ag_clamp(y1, 0, GRID_H - 1);

    for (int x = x0; x <= x1; ++x) {
        grid_set(g, x, y0, '-', fg);
        grid_set(g, x, y1, '-', fg);
    }
    for (int y = y0; y <= y1; ++y) {
        grid_set(g, x0, y, '|', fg);
        grid_set(g, x1, y, '|', fg);
    }
    grid_set(g, x0, y0, '+', fg);
    grid_set(g, x1, y0, '+', fg);
    grid_set(g, x0, y1, '+', fg);
    grid_set(g, x1, y1, '+', fg);
}

static void canvas_draw_line(AsciiGrid *g, int x0, int y0, int x1, int y1,
                             char ch, int fg, int auto_glyph) {
    int dx_raw = x1 - x0;
    int dy_raw = y1 - y0;
    char draw_ch = ch;

    if (auto_glyph) {
        int adx = ag_abs(dx_raw);
        int ady = ag_abs(dy_raw);
        if (adx == 0 && ady == 0) {
            draw_ch = ch;
        } else if (ady * 3 <= adx) {
            draw_ch = '-';
        } else if (adx * 3 <= ady) {
            draw_ch = '|';
        } else if ((dx_raw > 0 && dy_raw > 0) || (dx_raw < 0 && dy_raw < 0)) {
            draw_ch = '\\';
        } else {
            draw_ch = '/';
        }
    }

    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        grid_set(g, x0, y0, draw_ch, fg);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static int canvas_flood_fill(AsciiGrid *g, int sx, int sy, char fill_ch, int fill_fg) {
    if (sx < 0 || sx >= GRID_W || sy < 0 || sy >= GRID_H) return 0;
    char target_ch = g->ch[sy][sx];
    unsigned char target_fg = g->fg[sy][sx];
    unsigned char new_fg = (unsigned char)(fill_fg & 15);

    if (target_ch == fill_ch && (target_ch == ' ' || target_fg == new_fg)) {
        return 0;
    }

    int head = 0, tail = 0;
    g_bfs_x[tail] = (short)sx;
    g_bfs_y[tail] = (short)sy;
    ++tail;

    g->ch[sy][sx] = fill_ch;
    g->fg[sy][sx] = new_fg;
    int filled = 1;

    static const int dx4[4] = { 1, -1, 0, 0 };
    static const int dy4[4] = { 0, 0, 1, -1 };

    while (head < tail) {
        int cx = g_bfs_x[head];
        int cy = g_bfs_y[head];
        ++head;
        for (int d = 0; d < 4; ++d) {
            int nx = cx + dx4[d];
            int ny = cy + dy4[d];
            if (nx < 0 || nx >= GRID_W || ny < 0 || ny >= GRID_H) continue;
            if (g->ch[ny][nx] != target_ch) continue;
            if (target_ch != ' ' && g->fg[ny][nx] != target_fg) continue;
            g->ch[ny][nx] = fill_ch;
            g->fg[ny][nx] = new_fg;
            if (tail < GRID_CELLS) {
                g_bfs_x[tail] = (short)nx;
                g_bfs_y[tail] = (short)ny;
                ++tail;
            }
            ++filled;
        }
    }
    return filled;
}

static void canvas_flip_h(VibeArtApp *app) {
    canvas_push_undo(app);
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W / 2; ++x) {
            int rx = GRID_W - 1 - x;
            char lc = mirror_ascii_char(g_canvas.ch[y][x]);
            char rc = mirror_ascii_char(g_canvas.ch[y][rx]);
            unsigned char lf = g_canvas.fg[y][x];
            unsigned char rf = g_canvas.fg[y][rx];
            g_canvas.ch[y][x] = rc;
            g_canvas.fg[y][x] = rf;
            g_canvas.ch[y][rx] = lc;
            g_canvas.fg[y][rx] = lf;
        }
    }
    set_status(app, "Flipped canvas horizontally");
}

static void canvas_rainbow_recolor(VibeArtApp *app) {
    static const unsigned char rainbow[6] = { 9, 11, 10, 14, 12, 13 };
    canvas_push_undo(app);
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (g_canvas.ch[y][x] != ' ') {
                g_canvas.fg[y][x] = rainbow[((x / 5) + (y / 2)) % 6];
            }
        }
    }
    set_status(app, "Applied ANSI rainbow gradient to canvas glyphs");
}

static void canvas_click_cell(VibeArtApp *app, int cx, int cy) {
    if (cx < 0 || cx >= GRID_W || cy < 0 || cy >= GRID_H) return;
    app->cur_x = cx;
    app->cur_y = cy;

    if (app->tool == TOOL_PENCIL) {
        if (g_canvas.ch[cy][cx] != app->brush_ch ||
            g_canvas.fg[cy][cx] != (unsigned char)app->brush_fg) {
            canvas_push_undo(app);
            grid_set(&g_canvas, cx, cy, app->brush_ch, app->brush_fg);
        }
        char msg[64];
        int p = 0;
        msg[0] = 0;
        sb_str(msg, &p, (int)sizeof(msg), "Painted '");
        sb_ch(msg, &p, (int)sizeof(msg), app->brush_ch);
        sb_str(msg, &p, (int)sizeof(msg), "' at (");
        sb_int(msg, &p, (int)sizeof(msg), cx);
        sb_ch(msg, &p, (int)sizeof(msg), ',');
        sb_int(msg, &p, (int)sizeof(msg), cy);
        sb_ch(msg, &p, (int)sizeof(msg), ')');
        set_status(app, msg);
    } else if (app->tool == TOOL_ERASE) {
        if (g_canvas.ch[cy][cx] != ' ') {
            canvas_push_undo(app);
            grid_set(&g_canvas, cx, cy, ' ', 7);
        }
        set_status(app, "Erased cell");
    } else if (app->tool == TOOL_PICK) {
        char picked = g_canvas.ch[cy][cx];
        int pfg = (int)g_canvas.fg[cy][cx];
        if (picked != ' ') {
            app->brush_ch = picked;
            app->brush_fg = pfg;
            char msg[64];
            int p = 0;
            msg[0] = 0;
            sb_str(msg, &p, (int)sizeof(msg), "Picked '");
            sb_ch(msg, &p, (int)sizeof(msg), picked);
            sb_str(msg, &p, (int)sizeof(msg), "' in ");
            sb_str(msg, &p, (int)sizeof(msg), ANSI_NAMES[pfg & 15]);
            set_status(app, msg);
            app->tool = TOOL_PENCIL;
        } else {
            set_status(app, "Blank cell -- pick a drawn character");
        }
    } else if (app->tool == TOOL_FILL) {
        char tc = g_canvas.ch[cy][cx];
        unsigned char tf = g_canvas.fg[cy][cx];
        if (tc == app->brush_ch && (tc == ' ' || tf == (unsigned char)app->brush_fg)) {
            set_status(app, "Region already matches active brush");
            return;
        }
        canvas_push_undo(app);
        int filled = canvas_flood_fill(&g_canvas, cx, cy, app->brush_ch, app->brush_fg);
        char msg[64];
        int p = 0;
        msg[0] = 0;
        sb_str(msg, &p, (int)sizeof(msg), "Flood filled ");
        sb_int(msg, &p, (int)sizeof(msg), filled);
        sb_str(msg, &p, (int)sizeof(msg), " cells");
        set_status(app, msg);
    } else if (app->tool == TOOL_BOX || app->tool == TOOL_LINE) {
        if (!app->anchor_active) {
            app->anchor_active = 1;
            app->anchor_x = cx;
            app->anchor_y = cy;
            char msg[72];
            int p = 0;
            msg[0] = 0;
            sb_str(msg, &p, (int)sizeof(msg),
                   app->tool == TOOL_BOX ? "Box start (" : "Line start (");
            sb_int(msg, &p, (int)sizeof(msg), cx);
            sb_ch(msg, &p, (int)sizeof(msg), ',');
            sb_int(msg, &p, (int)sizeof(msg), cy);
            sb_str(msg, &p, (int)sizeof(msg), ") -- click end point");
            set_status(app, msg);
        } else {
            canvas_push_undo(app);
            if (app->tool == TOOL_BOX) {
                canvas_draw_box(&g_canvas, app->anchor_x, app->anchor_y,
                                cx, cy, app->brush_fg);
                set_status(app, "Drew +---+ ASCII box frame");
            } else {
                canvas_draw_line(&g_canvas, app->anchor_x, app->anchor_y,
                                 cx, cy, app->brush_ch, app->brush_fg, app->line_auto);
                set_status(app, "Drew ASCII line");
            }
            app->anchor_active = 0;
        }
    }
}

/* =========================================================================
 * Mode 2: Big-Text Banner Maker (FIGlet-Style 5x7 Block-Font Expansions)
 * ========================================================================= */

static int font5x7_px(char ch, int col, int row) {
    if (col < 0 || col >= 5 || row < 0 || row >= 7) return 0;
    unsigned char uc = (unsigned char)ch;
    if (uc < 32 || uc > 126) return 0;
    return (ag_font5x7[uc - 32][col] >> row) & 1;
}

static int banner_row_fg(const VibeArtApp *app, int row) {
    if (!app->banner_grad) return app->banner_fg;
    static const unsigned char grad_cyber[7] = { 15, 14, 14, 12, 13, 13, 5 };
    static const unsigned char grad_fire[7]  = { 15, 11, 11, 3,  9,  9,  1 };
    static const unsigned char grad_neon[7]  = { 15, 10, 10, 14, 12, 12, 6 };
    int r = ag_clamp(row, 0, 6);
    if (app->banner_fg == 1 || app->banner_fg == 3 ||
        app->banner_fg == 9 || app->banner_fg == 11) {
        return grad_fire[r];
    }
    if (app->banner_fg == 2 || app->banner_fg == 10) {
        return grad_neon[r];
    }
    return grad_cyber[r];
}

static void banner_render(VibeArtApp *app) {
    grid_clear(&g_banner, 7);

    const char *txt = app->banner_text;
    int len = app->banner_len;
    if (len <= 0) {
        grid_put_str(&g_banner, 16, 11, "(Type text to generate banner)", 8);
        return;
    }

    int style = app->banner_style;
    int wide = (style == BSTYLE_SOLID && len <= 5) ? 2 : 1;
    int glyph_w = 5 * wide;
    int extra_w = 0;
    int gap = 2;

    if (style == BSTYLE_SOLID) {
        gap = (wide == 2) ? 1 : (len <= 8 ? 2 : 1);
    } else if (style == BSTYLE_SHADOW) {
        extra_w = 1;
        gap = (len <= 7) ? 2 : 1;
    } else if (style == BSTYLE_SLANT) {
        extra_w = 3;
        gap = (len <= 7) ? 2 : 1;
    } else { /* BSTYLE_DOUBLE */
        extra_w = 1;
        gap = (len <= 7) ? 2 : 1;
    }

    int step = glyph_w + (style == BSTYLE_DOUBLE ? 1 : 0) + gap;
    if (style == BSTYLE_SHADOW) step = 5 + gap;
    if (style == BSTYLE_SLANT)  step = 5 + gap;

    /* Shrink gap if string is long so it stays inside 58 columns */
    while (step > 5 && ((len - 1) * step + glyph_w + extra_w > GRID_W - 2)) {
        --step;
    }

    int total_w = (len - 1) * step + glyph_w + extra_w;
    int total_h = (style == BSTYLE_SHADOW || style == BSTYLE_DOUBLE) ? 8 : 7;
    int start_x = (GRID_W - total_w) / 2;
    if (start_x < 1) start_x = 1;
    int start_y = (GRID_H - total_h) / 2;

    /* Optional decorative marquee frame */
    if (app->banner_border) {
        int bx0 = ag_max(1, start_x - 3);
        int bx1 = ag_min(GRID_W - 2, start_x + total_w + 2);
        int by0 = ag_max(1, start_y - 3);
        int by1 = ag_min(GRID_H - 2, start_y + total_h + 2);
        int bcol = app->banner_grad ? 6 : shadow_ansi_for(app->banner_fg);
        if (bcol == 0) bcol = 8;

        for (int x = bx0 + 1; x < bx1; ++x) {
            grid_set(&g_banner, x, by0, '=', bcol);
            grid_set(&g_banner, x, by1, '=', bcol);
        }
        for (int y = by0 + 1; y < by1; ++y) {
            grid_set(&g_banner, bx0, y, '|', bcol);
            grid_set(&g_banner, bx1, y, '|', bcol);
        }
        grid_set(&g_banner, bx0, by0, '+', 11);
        grid_set(&g_banner, bx1, by0, '+', 11);
        grid_set(&g_banner, bx0, by1, '+', 11);
        grid_set(&g_banner, bx1, by1, '+', 11);

        /* Subtle style label along bottom border */
        const char *tag = BSTYLE_NAMES[style];
        int tag_w = ag_slen(tag) + 4;
        if (bx1 - bx0 > tag_w + 4) {
            int tx = (bx0 + bx1 - tag_w) / 2;
            grid_put_str(&g_banner, tx, by1, "[ ", bcol);
            grid_put_str(&g_banner, tx + 2, by1, tag, 14);
            grid_put_str(&g_banner, tx + 2 + ag_slen(tag), by1, " ]", bcol);
        }
    }

    /* Pass 1: Shadow / Double-Line echo layer (drawn underneath foreground) */
    if (style == BSTYLE_SHADOW || style == BSTYLE_DOUBLE) {
        for (int idx = 0; idx < len; ++idx) {
            char ch = txt[idx];
            int gx0 = start_x + idx * step;
            for (int r = 0; r < 7; ++r) {
                int sh_col = shadow_ansi_for(banner_row_fg(app, r));
                for (int c = 0; c < 5; ++c) {
                    if (!font5x7_px(ch, c, r)) continue;
                    if (style == BSTYLE_SHADOW) {
                        grid_set(&g_banner, gx0 + c + 1, start_y + r + 1, ':', sh_col);
                    } else {
                        /* Double-Line parallel echo */
                        int l = font5x7_px(ch, c - 1, r);
                        int ri = font5x7_px(ch, c + 1, r);
                        int u = font5x7_px(ch, c, r - 1);
                        int d = font5x7_px(ch, c, r + 1);
                        if ((u || d) && !ri) {
                            grid_set(&g_banner, gx0 + c + 1, start_y + r, '|', sh_col);
                        }
                        if ((l || ri) && !d) {
                            grid_set(&g_banner, gx0 + c, start_y + r + 1, '=', sh_col);
                        }
                        if (!ri && !d) {
                            grid_set(&g_banner, gx0 + c + 1, start_y + r + 1, '+', sh_col);
                        }
                    }
                }
            }
        }
    }

    /* Pass 2: Primary foreground strokes */
    for (int idx = 0; idx < len; ++idx) {
        char ch = txt[idx];
        int gx0 = start_x + idx * step;
        for (int r = 0; r < 7; ++r) {
            int fg = banner_row_fg(app, r);
            int slant_shift = (style == BSTYLE_SLANT) ? ((6 - r) / 2) : 0;

            for (int c = 0; c < 5; ++c) {
                if (!font5x7_px(ch, c, r)) continue;

                if (style == BSTYLE_SOLID) {
                    for (int k = 0; k < wide; ++k) {
                        grid_set(&g_banner, gx0 + c * wide + k, start_y + r, '#', fg);
                    }
                } else if (style == BSTYLE_SHADOW) {
                    grid_set(&g_banner, gx0 + c, start_y + r, '@', fg);
                } else if (style == BSTYLE_SLANT) {
                    int l  = font5x7_px(ch, c - 1, r);
                    int ri = font5x7_px(ch, c + 1, r);
                    int u  = font5x7_px(ch, c, r - 1);
                    int d  = font5x7_px(ch, c, r + 1);
                    int ul = font5x7_px(ch, c - 1, r - 1);
                    int ur = font5x7_px(ch, c + 1, r - 1);
                    int dl = font5x7_px(ch, c - 1, r + 1);
                    int dr = font5x7_px(ch, c + 1, r + 1);

                    int diag_dn = ul + dr;
                    int diag_up = ur + dl;
                    char gch = '/';
                    if ((l || ri) && !u && !d) {
                        gch = (r >= 5) ? '_' : '=';
                    } else if (diag_dn > diag_up && !(u && d)) {
                        gch = '\\';
                    } else if (diag_up > diag_dn && !(u && d)) {
                        gch = '/';
                    } else if (u && !d && !ri && l && c >= 3) {
                        gch = '\\';
                    }
                    grid_set(&g_banner, gx0 + c + slant_shift, start_y + r, gch, fg);
                } else { /* BSTYLE_DOUBLE */
                    int l  = font5x7_px(ch, c - 1, r);
                    int ri = font5x7_px(ch, c + 1, r);
                    int u  = font5x7_px(ch, c, r - 1);
                    int d  = font5x7_px(ch, c, r + 1);
                    char gch;
                    if ((l || ri) && (u || d)) gch = '+';
                    else if (l || ri)          gch = '=';
                    else if (u || d)           gch = '|';
                    else                       gch = '+';
                    grid_set(&g_banner, gx0 + c, start_y + r, gch, fg);
                }
            }
        }
    }
}

static void banner_set_text(VibeArtApp *app, const char *s) {
    int n = 0;
    while (s && s[n] && n < BANNER_MAX) {
        char c = s[n];
        if (c < 32 || c > 126) c = ' ';
        app->banner_text[n++] = c;
    }
    app->banner_text[n] = 0;
    app->banner_len = n;
    banner_render(app);
}

static void banner_copy_to_canvas(VibeArtApp *app) {
    canvas_push_undo(app);
    grid_copy(&g_canvas, &g_banner);
    app->anchor_active = 0;
    app->mode = MODE_CANVAS;
    set_status(app, "Banner copied to Canvas (U to undo, 2 for Banner)");
}

/* =========================================================================
 * Mode 3: BMP-to-ASCII Converter & Built-In Procedural Sample Images
 * ========================================================================= */

/* Built-in procedural Sunset Portrait (120x96): twilight gradient, setting
 * sun with halo, coastal mountains, shimmering sea reflection, and a crisp
 * rim-lit portrait silhouette facing the sunset. */
static void gen_sunset_portrait(unsigned *img) {
    const int sun_x = 76;
    const int sun_y = 39;
    const int horizon = 57;

    for (int y = 0; y < SRC_H; ++y) {
        for (int x = 0; x < SRC_W; ++x) {
            unsigned rgb;

            if (y < horizon) {
                /* Multi-stop sunset sky gradient */
                int r, g, b;
                if (y < 26) {
                    int t = (y * 255) / 26;
                    r = 18 + ((135 - 18) * t) / 255;
                    g = 16 + ((42 - 16) * t) / 255;
                    b = 54 + ((108 - 54) * t) / 255;
                } else {
                    int t = ((y - 26) * 255) / (horizon - 26);
                    r = 135 + ((255 - 135) * t) / 255;
                    g = 42  + ((168 - 42) * t) / 255;
                    b = 108 + ((58 - 108) * t) / 255;
                }

                /* Subtle dusk cloud streaks */
                int wave = ag_sin256(x * 5 + y * 9);
                if (y > 10 && y < 34 && wave > 140) {
                    int boost = (wave - 140) / 4;
                    r = ag_min(255, r + boost);
                    g = ag_min(255, g + boost / 2);
                    b = ag_min(255, b + boost / 3);
                }

                /* Glowing sun disc & atmospheric halo */
                int dx = x - sun_x;
                int dy = y - sun_y;
                int d2 = dx * dx + dy * dy;
                if (d2 <= 14 * 14) {
                    r = 255; g = 250; b = 220;
                } else if (d2 <= 18 * 18) {
                    r = 255; g = 212; b = 108;
                } else if (d2 <= 38 * 38) {
                    int dist = (int)ag_isqrt((unsigned)d2);
                    int glow = ((38 - dist) * 110) / 20;
                    r = ag_min(255, r + glow);
                    g = ag_min(255, g + (glow * 3) / 4);
                    b = ag_min(255, b + glow / 4);
                }
                rgb = ag_rgb(r, g, b);

                /* Distant mountain bay framing left and right edges */
                int ridge_h = 0;
                int dl = ag_abs(x - 16);
                if (dl < 28) ridge_h = ag_max(ridge_h, (28 - dl) / 2);
                int dr = ag_abs(x - 106);
                if (dr < 26) ridge_h = ag_max(ridge_h, ((26 - dr) * 16) / 26);
                if (y >= horizon - ridge_h) {
                    rgb = ag_rgb(38, 22, 48);
                }
            } else {
                /* Ocean surface with rippling sun reflection */
                int wy = y - horizon;
                int t = (wy * 255) / (SRC_H - horizon);
                int r = 115 - (95 * t) / 255;
                int g = 46  - (34 * t) / 255;
                int b = 78  - (36 * t) / 255;

                int spread = 14 + (wy * 22) / (SRC_H - horizon);
                int rx = ag_abs(x - sun_x);
                int ripple = ag_sin256(wy * 38 + x * 7);
                if (rx < spread) {
                    int core = ((spread - rx) * 255) / spread;
                    if (ripple > -40 || rx < 6) {
                        int shimmer = (core * (180 + ripple / 3)) / 255;
                        r = ag_min(255, r + (shimmer * 210) / 255);
                        g = ag_min(255, g + (shimmer * 165) / 255);
                        b = ag_min(255, b + (shimmer * 65) / 255);
                    }
                }
                rgb = ag_rgb(r, g, b);
            }

            /* Foreground Sunset Portrait Silhouette (head & shoulders profile) */
            int in_sil = 0;
            int is_rim = 0;

            /* Head ellipse centered at (40, 44), rx=11, ry=13 */
            int hx = x - 40;
            int hy = y - 44;
            int head_val = hx * hx * 169 + hy * hy * 121;
            int head_lim = 11 * 11 * 169; /* 20449 */
            if (head_val <= head_lim) {
                in_sil = 1;
                if (hx > 3 && head_val >= head_lim - 4200) is_rim = 1;
            }
            /* Subtle nose/brow profile facing right toward sun */
            if (x >= 49 && x <= 53 && y >= 43 && y <= 49) {
                int nx = x - 49;
                if (y >= 44 + nx / 2 && y <= 49 - nx / 2) {
                    in_sil = 1;
                    if (x >= 51) is_rim = 1;
                }
            }
            /* Neck */
            if (x >= 35 && x <= 44 && y >= 55 && y <= 66) {
                in_sil = 1;
                if (x >= 43) is_rim = 1;
            }
            /* Shoulders & bust */
            if (y >= 65) {
                int sy = y - 65;
                int half_w = 11 + (sy * 26) / 31;
                if (half_w > 34) half_w = 34;
                int sx = x - 40;
                if (sx >= -half_w && sx <= half_w) {
                    in_sil = 1;
                    if (sx >= half_w - 2) is_rim = 1;
                }
            }

            if (in_sil) {
                if (is_rim) {
                    rgb = ag_rgb(255, 198, 96);
                } else {
                    /* Deep plum-indigo silhouette with subtle warm bounce */
                    int bounce = (x > 40) ? (x - 40) / 2 : 0;
                    rgb = ag_rgb(16 + bounce, 11 + bounce / 2, 26);
                }
            }

            img[y * SRC_W + x] = rgb;
        }
    }
}

/* Bonus procedural scene: Retro Ringed Planet with 3D terminator lighting */
static void gen_retro_planet(unsigned *img) {
    const int cx = 60, cy = 48, rad = 28;
    for (int y = 0; y < SRC_H; ++y) {
        for (int x = 0; x < SRC_W; ++x) {
            /* Starfield backdrop */
            unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
            h ^= h >> 13;
            h *= 1274126177u;
            unsigned rgb = ag_rgb(6, 9, 18);
            if ((h & 255u) == 0u) rgb = ag_rgb(245, 248, 255);
            else if ((h & 127u) == 1u) rgb = ag_rgb(130, 175, 220);

            int dx = x - cx;
            int dy = y - cy;
            int d2 = dx * dx + dy * dy;

            /* Tilted Saturn ring coordinates */
            int rx = (dx * 224 + dy * 120) >> 8;
            int ry = (-dx * 120 + dy * 224) >> 8;
            int ring_e = (rx * rx) / 36 + (ry * ry) / 4;
            int in_ring = (ring_e >= 42 && ring_e <= 105);

            /* Back half of ring (behind planet) */
            if (in_ring && ry < 0) {
                int band = ((ring_e / 8) & 1) ? 215 : 145;
                rgb = ag_rgb(band, (band * 4) / 5, (band * 3) / 5);
            }

            /* 3D shaded sphere */
            if (d2 <= rad * rad) {
                int dz = (int)ag_isqrt((unsigned)(rad * rad - d2));
                /* Light direction: upper-left-front (-135, -110, 185) */
                int ndotl = (-dx * 135 - dy * 110 + dz * 185) / rad;
                int lit = ag_clamp(ndotl + 24, 10, 255);
                int stripe = ag_sin256(dy * 12 + dx * 2) / 10;
                int r = ag_clamp(((80 + stripe) * lit) >> 8, 8, 255);
                int g = ag_clamp(((180 + stripe) * lit) >> 8, 12, 255);
                int b = ag_clamp(((245 - stripe) * lit) >> 8, 24, 255);
                rgb = ag_rgb(r, g, b);
            }

            /* Front half of ring (in front of planet) */
            if (in_ring && ry >= 0) {
                int band = ((ring_e / 8) & 1) ? 240 : 165;
                rgb = ag_rgb(band, (band * 220) / 255, (band * 155) / 255);
            }

            img[y * SRC_W + x] = rgb;
        }
    }
}

/* Bonus procedural scene: Moonlit Alpine Peaks & Reflection Lake */
static void gen_alpine_vista(unsigned *img) {
    const int water_y = 62;
    for (int y = 0; y < SRC_H; ++y) {
        for (int x = 0; x < SRC_W; ++x) {
            int sy = (y < water_y) ? y : (water_y - 1 - ((y - water_y) * 5) / 4);
            if (sy < 0) sy = 0;

            /* Moonlit sky */
            int r = 12 + (sy * 28) / water_y;
            int g = 22 + (sy * 48) / water_y;
            int b = 48 + (sy * 76) / water_y;

            /* Full moon at (88, 20) */
            int mdx = x - 88, mdy = sy - 20;
            int md2 = mdx * mdx + mdy * mdy;
            if (md2 <= 100) {
                r = 250; g = 250; b = 235;
            } else if (md2 <= 400) {
                int glow = (400 - md2) / 5;
                r = ag_min(255, r + glow);
                g = ag_min(255, g + glow);
                b = ag_min(255, b + glow);
            }

            /* 3 sharp alpine peaks with lit right / shaded left facets */
            static const int px[3] = { 28, 64, 98 };
            static const int ph[3] = { 36, 46, 32 };
            for (int m = 0; m < 3; ++m) {
                int dx = x - px[m];
                int h = ph[m] - (ag_abs(dx) * 11) / 10;
                if (h > 0 && sy >= water_y - h) {
                    int snow = (sy < water_y - (h * 2) / 3);
                    if (dx >= 0) {
                        r = snow ? 240 : 95;
                        g = snow ? 248 : 138;
                        b = snow ? 255 : 188;
                    } else {
                        r = snow ? 165 : 32;
                        g = snow ? 185 : 52;
                        b = snow ? 215 : 88;
                    }
                }
            }

            /* Darken & ripple in water reflection */
            if (y >= water_y) {
                int rip = ag_sin256(y * 30 + x * 6) / 12;
                r = ag_clamp((r * 170) / 255 + rip, 6, 255);
                g = ag_clamp((g * 180) / 255 + rip, 10, 255);
                b = ag_clamp((b * 210) / 255 + rip, 18, 255);
            }
            img[y * SRC_W + x] = ag_rgb(r, g, b);
        }
    }
}

static void bmp_convert_to_ascii(VibeArtApp *app) {
    if (!g_bmp_src) return;

    int contrast = ag_clamp(app->bmp_contrast, 25, 250);
    int inv_pct  = ag_clamp(app->bmp_invert, 0, 100);
    int bright   = ag_clamp(app->bmp_bright, -64, 64);

    for (int gy = 0; gy < GRID_H; ++gy) {
        int sy0 = gy * 4;
        for (int gx = 0; gx < GRID_W; ++gx) {
            int sx0 = gx * 2;
            int sum_r = 0, sum_g = 0, sum_b = 0;

            /* 2x4 box-filter average for crisp, undistorted 60x24 cells */
            for (int dy = 0; dy < 4; ++dy) {
                const unsigned *row = g_bmp_src + (sy0 + dy) * SRC_W + sx0;
                for (int dx = 0; dx < 2; ++dx) {
                    unsigned px = row[dx];
                    sum_r += (int)((px >> 16) & 255u);
                    sum_g += (int)((px >> 8) & 255u);
                    sum_b += (int)(px & 255u);
                }
            }

            int r = sum_r >> 3;
            int g = sum_g >> 3;
            int b = sum_b >> 3;

            /* ITU-R BT.601 integer luminance */
            int lum = (77 * r + 150 * g + 29 * b) >> 8;
            lum = ag_clamp(lum + bright, 0, 255);

            /* Contrast adjustment around midpoint 128 */
            int adj = 128 + ((lum - 128) * contrast) / 100;
            adj = ag_clamp(adj, 0, 255);

            /* Smooth Invert slider (0% = normal, 100% = fully inverted) */
            int final_lum = (adj * (100 - inv_pct) + (255 - adj) * inv_pct) / 100;
            final_lum = ag_clamp(final_lum, 0, 255);

            int ramp_idx = (final_lum * 9 + 127) / 255;
            ramp_idx = ag_clamp(ramp_idx, 0, 9);
            char ach = LUM_RAMP[ramp_idx];

            int fg;
            if (app->bmp_tone == TONE_ANSI) {
                if (inv_pct > 50) {
                    fg = nearest_ansi_color(255 - r, 255 - g, 255 - b);
                } else {
                    fg = nearest_ansi_color(r, g, b);
                }
                if (ach != ' ' && fg == 0) fg = 8;
            } else if (app->bmp_tone == TONE_GREEN) {
                fg = (ramp_idx >= 6) ? 10 : 2;
            } else if (app->bmp_tone == TONE_AMBER) {
                fg = (ramp_idx >= 6) ? 11 : 3;
            } else {
                fg = (ramp_idx >= 6) ? 15 : 7;
            }

            g_bmp_ascii.ch[gy][gx] = ach;
            g_bmp_ascii.fg[gy][gx] = (unsigned char)fg;
        }
    }
}

static void bmp_load_scene(VibeArtApp *app, int scene) {
    if (!g_bmp_src) return;
    app->bmp_scene = scene;
    if (scene == SCENE_SUNSET) {
        gen_sunset_portrait(g_bmp_src);
        ag_scpy(app->bmp_src_label, "Sunset Portrait", (int)sizeof(app->bmp_src_label));
    } else if (scene == SCENE_PLANET) {
        gen_retro_planet(g_bmp_src);
        ag_scpy(app->bmp_src_label, "Retro Planet", (int)sizeof(app->bmp_src_label));
    } else {
        gen_alpine_vista(g_bmp_src);
        ag_scpy(app->bmp_src_label, "Alpine Vista", (int)sizeof(app->bmp_src_label));
    }
    bmp_convert_to_ascii(app);
}

static int bmp_try_load_file(VibeArtApp *app, const char *path) {
    if (!g_bmp_src || !path || !path[0]) return 0;
    long rc = ag_load_bmp_24(path, g_bmp_src, SRC_W, SRC_H);
    if (rc <= 54) return 0;

    app->bmp_scene = SCENE_FILE;
    /* Show basename in compact label */
    const char *base = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/') base = p + 1;
    }
    ag_scpy(app->bmp_src_label, base, (int)sizeof(app->bmp_src_label));
    bmp_convert_to_ascii(app);
    return 1;
}

static void bmp_copy_to_canvas(VibeArtApp *app) {
    canvas_push_undo(app);
    grid_copy(&g_canvas, &g_bmp_ascii);
    app->anchor_active = 0;
    app->mode = MODE_CANVAS;
    set_status(app, "BMP-to-ASCII copied to Canvas (U to undo, 3 for BMP)");
}

/* =========================================================================
 * Export Engine: Plain ASCII (.txt) & Visual 24-bit BMP (.bmp)
 * ========================================================================= */

static const AsciiGrid *active_mode_grid(const VibeArtApp *app) {
    if (app->mode == MODE_BANNER) return &g_banner;
    if (app->mode == MODE_BMP)    return &g_bmp_ascii;
    return &g_canvas;
}

static int format_grid_txt(const AsciiGrid *g, char *out, int cap) {
    int pos = 0;
    for (int y = 0; y < GRID_H; ++y) {
        int last = GRID_W - 1;
        while (last >= 0 && g->ch[y][last] == ' ') --last;
        for (int x = 0; x <= last; ++x) {
            if (pos < cap - 2) out[pos++] = g->ch[y][x];
        }
        if (pos < cap - 1) out[pos++] = '\n';
    }
    if (cap > 0) out[pos] = 0;
    return pos;
}

static long save_file_seq(const char *base_no_ext, const char *ext, int *seq,
                          const void *data, unsigned len,
                          char *saved_path, int path_cap) {
    char path[96];
    for (int tries = 0; tries < 99; ++tries) {
        int p = 0;
        path[0] = 0;
        sb_str(path, &p, (int)sizeof(path), base_no_ext);
        if (*seq > 1) sb_int(path, &p, (int)sizeof(path), *seq);
        sb_str(path, &p, (int)sizeof(path), ext);

        long rc = vibe_save_file(path, data, len);
        if (rc >= 0) {
            ag_scpy(saved_path, path, path_cap);
            ++(*seq);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
        ++(*seq);
    }
    return -VIBE_EEXIST;
}

static void export_ascii_txt_interactive(VibeArtApp *app) {
    if (!ag_io_scratch) return;
    const AsciiGrid *g = active_mode_grid(app);
    int len = format_grid_txt(g, (char *)ag_io_scratch, 65536);

    char out_path[96];
    long rc = save_file_seq("/home/user/ascii", ".txt", &app->txt_seq,
                            ag_io_scratch, (unsigned)len,
                            out_path, (int)sizeof(out_path));
    if (rc >= 0) {
        char msg[96];
        int p = 0;
        msg[0] = 0;
        sb_str(msg, &p, (int)sizeof(msg), "Saved ASCII text: ");
        sb_str(msg, &p, (int)sizeof(msg), out_path);
        set_status(app, msg);
    } else {
        set_status(app, "Export .txt failed (check /home/user space)");
    }
}

/* Build a crisp, peak-preserving 160x120 24-bit BMP of the active artwork
 * directly inside ag_io_scratch (57,654 bytes <= VIBE_IO_MAX). */
static void build_visual_bmp_from_fb(int fb_x, int fb_y, int fb_w, int fb_h) {
    for (unsigned i = 0; i < 54u; ++i) ag_io_scratch[i] = 0;
    ag_io_scratch[0] = 'B';
    ag_io_scratch[1] = 'M';
    ag_wr32(ag_io_scratch + 2,  BMP_OUT_BYTES);
    ag_wr32(ag_io_scratch + 10, 54u);
    ag_wr32(ag_io_scratch + 14, 40u);
    ag_wr32(ag_io_scratch + 18, (unsigned)BMP_OUT_W);
    ag_wr32(ag_io_scratch + 22, (unsigned)BMP_OUT_H);
    ag_wr16(ag_io_scratch + 26, 1u);
    ag_wr16(ag_io_scratch + 28, 24u);
    ag_wr32(ag_io_scratch + 34, BMP_OUT_STRIDE * (unsigned)BMP_OUT_H);

    const int art_x0 = 2, art_y0 = 10, art_w = 156, art_h = 108;

    for (int oy = 0; oy < BMP_OUT_H; ++oy) {
        unsigned char *row = ag_io_scratch + 54u +
                             (unsigned)(BMP_OUT_H - 1 - oy) * BMP_OUT_STRIDE;
        for (int ox = 0; ox < BMP_OUT_W; ++ox) {
            unsigned px;

            if (oy < 9) {
                /* Studio header bar */
                px = ag_blend(0x141c2cu, 0x202c46u, (ox * 255) / (BMP_OUT_W - 1));
                if (ox >= 4 && ox <= 6 && oy >= 2 && oy <= 6) px = AG_ACCENT;
                if (ox >= 10 && ox <= 42 && oy == 4) px = AG_TEXT;
                if (ox >= 122 && ox <= 154 && oy == 4) px = AG_ACCENT2;
            } else if (oy == 9 || oy == BMP_OUT_H - 1 ||
                       ox == 0 || ox == BMP_OUT_W - 1) {
                px = AG_BORDER2;
            } else if (ox >= art_x0 && ox < art_x0 + art_w &&
                       oy >= art_y0 && oy < art_y0 + art_h) {
                /* Peak-preserving box filter so thin 5x7 strokes never drop */
                int rx = ox - art_x0;
                int ry = oy - art_y0;
                int sx0 = fb_x + (rx * fb_w) / art_w;
                int sx1 = fb_x + ((rx + 1) * fb_w) / art_w;
                int sy0 = fb_y + (ry * fb_h) / art_h;
                int sy1 = fb_y + ((ry + 1) * fb_h) / art_h;
                if (sx1 <= sx0) sx1 = sx0 + 1;
                if (sy1 <= sy0) sy1 = sy0 + 1;
                sx0 = ag_clamp(sx0, 0, AG_W - 1);
                sx1 = ag_clamp(sx1, 1, AG_W);
                sy0 = ag_clamp(sy0, 0, AG_H - 1);
                sy1 = ag_clamp(sy1, 1, AG_H);

                int sr = 0, sg = 0, sb = 0, cnt = 0;
                int br = 0, bg = 0, bb = 0, best_luma = -1;
                for (int sy = sy0; sy < sy1; ++sy) {
                    const unsigned *fb_row = ag_fb + sy * AG_W;
                    for (int sx = sx0; sx < sx1; ++sx) {
                        unsigned sp = fb_row[sx];
                        int pr = (int)((sp >> 16) & 255u);
                        int pg = (int)((sp >> 8) & 255u);
                        int pb = (int)(sp & 255u);
                        sr += pr; sg += pg; sb += pb;
                        ++cnt;
                        int lm = pr * 3 + pg * 4 + pb;
                        if (lm > best_luma) {
                            best_luma = lm;
                            br = pr; bg = pg; bb = pb;
                        }
                    }
                }
                if (cnt < 1) cnt = 1;
                int fr = ((sr / cnt) + br * 2) / 3;
                int fg = ((sg / cnt) + bg * 2) / 3;
                int fb = ((sb / cnt) + bb * 2) / 3;
                px = ag_rgb(fr, fg, fb);
            } else {
                px = TERM_BG;
            }

            row[ox * 3 + 0] = (unsigned char)(px & 0xffu);
            row[ox * 3 + 1] = (unsigned char)((px >> 8) & 0xffu);
            row[ox * 3 + 2] = (unsigned char)((px >> 16) & 0xffu);
        }
    }
}

static void get_active_viewport(const VibeArtApp *app, int *x, int *y, int *w, int *h) {
    if (app->mode == MODE_BANNER) {
        *x = M2_GRID_X; *y = M2_GRID_Y; *w = M2_GRID_PW; *h = M2_GRID_PH;
    } else if (app->mode == MODE_BMP) {
        *x = M3_GRID_X; *y = M3_GRID_Y; *w = M3_GRID_PW; *h = M3_GRID_PH;
    } else {
        *x = M1_GRID_X; *y = M1_GRID_Y; *w = M1_GRID_PW; *h = M1_GRID_PH;
    }
}

static void export_visual_bmp_interactive(VibeArtApp *app) {
    if (!ag_fb || !ag_io_scratch) return;
    int vx, vy, vw, vh;
    get_active_viewport(app, &vx, &vy, &vw, &vh);
    build_visual_bmp_from_fb(vx, vy, vw, vh);

    char out_path[96];
    long rc = save_file_seq("/home/user/vibeart", ".bmp", &app->bmp_seq,
                            ag_io_scratch, BMP_OUT_BYTES,
                            out_path, (int)sizeof(out_path));
    if (rc >= 0) {
        char msg[96];
        int p = 0;
        msg[0] = 0;
        sb_str(msg, &p, (int)sizeof(msg), "Saved visual BMP: ");
        sb_str(msg, &p, (int)sizeof(msg), out_path);
        set_status(app, msg);
    } else {
        set_status(app, "Export .bmp failed (check /home/user space)");
    }
}

/* =========================================================================
 * 640x360 Studio UI Rendering & Immediate-Mode Interaction
 * ========================================================================= */

static void draw_ascii_grid(const AsciiGrid *g, int x0, int y0, int cw, int ch,
                            int show_grid, int anchor_on, int ax, int ay,
                            int cur_x, int cur_y) {
    int pw = GRID_W * cw;
    int ph = GRID_H * ch;

    ag_rect(x0, y0, pw, ph, TERM_BG);
    ag_frame(x0 - 1, y0 - 1, pw + 2, ph + 2, AG_BORDER2);

    if (show_grid) {
        for (int gx = 1; gx < GRID_W; ++gx) {
            ag_rect(x0 + gx * cw, y0, 1, ph, TERM_GRID_COL);
        }
        for (int gy = 1; gy < GRID_H; ++gy) {
            ag_rect(x0, y0 + gy * ch, pw, 1, TERM_GRID_COL);
        }
    }

    int ox = (cw - 5) / 2;
    int oy = (ch - 7) / 2;

    for (int gy = 0; gy < GRID_H; ++gy) {
        int py = y0 + gy * ch + oy;
        for (int gx = 0; gx < GRID_W; ++gx) {
            char c = g->ch[gy][gx];
            if (c > 32 && c <= 126) {
                unsigned col = ANSI_COLORS[g->fg[gy][gx] & 15];
                ag_char(x0 + gx * cw + ox, py, c, col, 1);
            }
        }
    }

    /* Subtle active cursor indicator */
    if (cur_x >= 0 && cur_x < GRID_W && cur_y >= 0 && cur_y < GRID_H) {
        ag_frame(x0 + cur_x * cw, y0 + cur_y * ch, cw, ch, 0x334155u);
    }

    /* Bright cyan anchor marker for 2-click Line / Box tools */
    if (anchor_on && ax >= 0 && ax < GRID_W && ay >= 0 && ay < GRID_H) {
        int rx = x0 + ax * cw;
        int ry = y0 + ay * ch;
        ag_rect_a(rx, ry, cw, ch, AG_ACCENT, 80);
        ag_frame(rx, ry, cw, ch, AG_ACCENT);
    }
}

static int render_mode_canvas(VibeArtApp *app, int clicked, int mx, int my) {
    int changed = 0;

    /* --- Left Sidebar: Tools, 12 ASCII Glyphs & Canvas Actions --- */
    ag_panel(M1_LEFT_X, WORK_Y, M1_LEFT_W, WORK_H, AG_PANEL, AG_BORDER);
    ag_text(M1_LEFT_X + 8, WORK_Y + 6, "TOOLS", AG_MUTED);

    for (int t = 0; t < TOOL_COUNT; ++t) {
        int col = t & 1;
        int row = t >> 1;
        int bx = M1_LEFT_X + 5 + col * 48;
        int by = WORK_Y + 18 + row * 22;
        unsigned ac = (t == TOOL_ERASE) ? AG_DANGER :
                      (t == TOOL_FILL)  ? AG_ACCENT2 : AG_ACCENT;
        if (ag_button(bx, by, 46, 19, TOOL_NAMES[t], app->tool == t, ac,
                      clicked, mx, my)) {
            app->tool = t;
            app->anchor_active = 0;
            char msg[48];
            int p = 0;
            msg[0] = 0;
            sb_str(msg, &p, (int)sizeof(msg), "Tool: ");
            sb_str(msg, &p, (int)sizeof(msg), TOOL_NAMES[t]);
            set_status(app, msg);
            changed = 1;
        }
    }

    ag_rect(M1_LEFT_X + 5, WORK_Y + 87, M1_LEFT_W - 10, 1, AG_BORDER);
    ag_text(M1_LEFT_X + 8, WORK_Y + 93, "GLYPHS (12)", AG_MUTED);

    for (int i = 0; i < BRUSH_COUNT; ++i) {
        int col = i & 3;
        int row = i >> 2;
        int bx = M1_LEFT_X + 5 + col * 24;
        int by = WORK_Y + 105 + row * 22;
        char lbl[2];
        lbl[0] = BRUSH_GLYPHS[i];
        lbl[1] = 0;
        int is_sel = (app->brush_ch == BRUSH_GLYPHS[i]);
        if (ag_button(bx, by, 22, 19, lbl, is_sel, AG_ACCENT, clicked, mx, my)) {
            app->brush_ch = BRUSH_GLYPHS[i];
            if (app->tool == TOOL_ERASE) app->tool = TOOL_PENCIL;
            changed = 1;
        }
    }

    ag_rect(M1_LEFT_X + 5, WORK_Y + 174, M1_LEFT_W - 10, 1, AG_BORDER);
    ag_text(M1_LEFT_X + 8, WORK_Y + 180, "ACTIONS", AG_MUTED);

    if (ag_button(M1_LEFT_X + 5, WORK_Y + 192, 46, 19, "Undo",
                  app->undo_count > 0, AG_WARN, clicked, mx, my)) {
        canvas_undo(app);
        changed = 1;
    }
    if (ag_button(M1_LEFT_X + 53, WORK_Y + 192, 46, 19, "Redo",
                  app->redo_count > 0, AG_ACCENT, clicked, mx, my)) {
        canvas_redo(app);
        changed = 1;
    }
    if (ag_button(M1_LEFT_X + 5, WORK_Y + 214, 46, 19, "Rocket",
                  0, AG_OK, clicked, mx, my)) {
        canvas_push_undo(app);
        load_rocket_emblem(&g_canvas);
        app->anchor_active = 0;
        set_status(app, "Loaded VibeOS Retro Rocket & Mountain emblem");
        changed = 1;
    }
    if (ag_button(M1_LEFT_X + 53, WORK_Y + 214, 46, 19, "Clear",
                  0, AG_DANGER, clicked, mx, my)) {
        canvas_push_undo(app);
        grid_clear(&g_canvas, 7);
        app->anchor_active = 0;
        set_status(app, "Cleared 60x24 canvas");
        changed = 1;
    }
    if (ag_button(M1_LEFT_X + 5, WORK_Y + 236, 46, 19, "FlipH",
                  0, AG_ACCENT2, clicked, mx, my)) {
        canvas_flip_h(app);
        changed = 1;
    }
    if (ag_button(M1_LEFT_X + 53, WORK_Y + 236, 46, 19, "Frame",
                  0, AG_ACCENT, clicked, mx, my)) {
        canvas_push_undo(app);
        canvas_draw_box(&g_canvas, 0, 0, GRID_W - 1, GRID_H - 1, app->brush_fg);
        set_status(app, "Added outer +---+ frame");
        changed = 1;
    }
    if (ag_button(M1_LEFT_X + 5, WORK_Y + 260, 94, 19,
                  app->show_grid ? "Grid: ON" : "Grid: OFF",
                  app->show_grid, AG_ACCENT, clicked, mx, my)) {
        app->show_grid ^= 1;
        changed = 1;
    }
    if (ag_button(M1_LEFT_X + 5, WORK_Y + 283, 94, 19,
                  app->line_auto ? "Line: Auto /\\" : "Line: Glyph",
                  app->line_auto, AG_ACCENT2, clicked, mx, my)) {
        app->line_auto ^= 1;
        changed = 1;
    }

    /* --- Center Panel: 60x24 Colored ASCII Canvas --- */
    ag_panel(M1_MID_X, WORK_Y, M1_MID_W, WORK_H, AG_PANEL, AG_BORDER);
    ag_text(M1_MID_X + 8, WORK_Y + 7, "ASCII CANVAS 60x24", AG_TEXT);

    if (app->anchor_active) {
        ag_text(M1_MID_X + 140, WORK_Y + 7, "[CLICK 2ND POINT]", AG_WARN);
    } else {
        char hdr[40];
        int p = 0;
        hdr[0] = 0;
        sb_str(hdr, &p, (int)sizeof(hdr), "Tool: ");
        sb_str(hdr, &p, (int)sizeof(hdr), TOOL_NAMES[app->tool]);
        sb_str(hdr, &p, (int)sizeof(hdr), " | Undo:");
        sb_int(hdr, &p, (int)sizeof(hdr), app->undo_count);
        ag_text(M1_MID_X + 140, WORK_Y + 7, hdr, AG_MUTED);
    }

    /* Active brush badge in panel header */
    ag_panel(M1_MID_X + M1_MID_W - 88, WORK_Y + 3, 82, 16, TERM_BG, AG_BORDER);
    ag_char(M1_MID_X + M1_MID_W - 82, WORK_Y + 7, app->brush_ch,
            ANSI_COLORS[app->brush_fg & 15], 1);
    ag_text_clip(M1_MID_X + M1_MID_W - 70, WORK_Y + 7, 60,
                 ANSI_NAMES[app->brush_fg & 15], AG_TEXT);

    draw_ascii_grid(&g_canvas, M1_GRID_X, M1_GRID_Y, M1_CW, M1_CH,
                    app->show_grid, app->anchor_active,
                    app->anchor_x, app->anchor_y, app->cur_x, app->cur_y);

    if (clicked && ag_hit(mx, my, M1_GRID_X, M1_GRID_Y, M1_GRID_PW, M1_GRID_PH)) {
        int gx = (mx - M1_GRID_X) / M1_CW;
        int gy = (my - M1_GRID_Y) / M1_CH;
        canvas_click_cell(app, gx, gy);
        changed = 1;
    }

    /* Footer hint strip inside center panel */
    char foot[76];
    int fp = 0;
    foot[0] = 0;
    sb_str(foot, &fp, (int)sizeof(foot), "POS ");
    sb_int(foot, &fp, (int)sizeof(foot), app->cur_x);
    sb_ch(foot, &fp, (int)sizeof(foot), ',');
    sb_int(foot, &fp, (int)sizeof(foot), app->cur_y);
    sb_str(foot, &fp, (int)sizeof(foot), " | P:Pen B:Box L:Line F:Fill X:Ers U:Undo");
    ag_text(M1_MID_X + 8, WORK_Y + 296, foot, AG_MUTED);

    /* --- Right Sidebar: 16 Vibrant ANSI Colors & Inspector --- */
    ag_panel(M1_RIGHT_X, WORK_Y, M1_RIGHT_W, WORK_H, AG_PANEL, AG_BORDER);
    ag_text(M1_RIGHT_X + 8, WORK_Y + 6, "16 ANSI", AG_MUTED);

    for (int i = 0; i < ANSI_COUNT; ++i) {
        int col = i / 8; /* 0..7 left column, 8..15 right column */
        int row = i % 8;
        int sx = M1_RIGHT_X + 7 + col * 39;
        int sy = WORK_Y + 19 + row * 21;
        int sel = (app->brush_fg == i);
        ag_rect(sx, sy, 35, 17, ANSI_COLORS[i]);
        ag_frame(sx, sy, 35, 17, sel ? 0xffffffu : AG_BORDER);
        if (sel) ag_frame(sx + 1, sy + 1, 33, 15, 0x000000u);
        if (clicked && ag_hit(mx, my, sx, sy, 35, 17)) {
            app->brush_fg = i;
            if (app->tool == TOOL_ERASE) app->tool = TOOL_PENCIL;
            changed = 1;
        }
    }

    /* Big 3x Brush Preview Card */
    int pv_x = M1_RIGHT_X + 6;
    int pv_y = WORK_Y + 192;
    ag_panel(pv_x, pv_y, 76, 56, TERM_BG, AG_BORDER2);
    ag_char(pv_x + 30, pv_y + 10, app->brush_ch, ANSI_COLORS[app->brush_fg & 15], 3);
    ag_text_clip(pv_x + 6, pv_y + 42, 64, ANSI_NAMES[app->brush_fg & 15], AG_MUTED);

    /* Bonus palette utility buttons */
    if (ag_button(M1_RIGHT_X + 6, WORK_Y + 256, 76, 21, "Rainbow",
                  0, AG_ACCENT2, clicked, mx, my)) {
        canvas_rainbow_recolor(app);
        changed = 1;
    }
    if (ag_button(M1_RIGHT_X + 6, WORK_Y + 281, 76, 21, "Banner->",
                  0, AG_ACCENT, clicked, mx, my)) {
        app->mode = MODE_BANNER;
        banner_render(app);
        set_status(app, "Mode 2: Big-Text Banner Maker (click text box to edit)");
        changed = 1;
    }

    return changed;
}

static int render_mode_banner(VibeArtApp *app, int clicked, int mx, int my) {
    int changed = 0;

    /* --- Top Banner Control Strip --- */
    ag_panel(M2_TOP_X, M2_TOP_Y, M2_TOP_W, M2_TOP_H, AG_PANEL, AG_BORDER);

    /* Row 1: Editable text box, Edit button, Presets, Copy-to-Canvas */
    ag_text(M2_TOP_X + 8, M2_TOP_Y + 12, "TEXT:", AG_MUTED);

    int bx = M2_TOP_X + 42, by = M2_TOP_Y + 6, bw = 204, bh = 21;
    unsigned box_bd = app->banner_editing ? AG_ACCENT : AG_BORDER2;
    ag_panel(bx, by, bw, bh, TERM_BG, box_bd);
    if (app->banner_editing) ag_frame(bx + 1, by + 1, bw - 2, bh - 2, AG_ACCENT);

    ag_text(bx + 7, by + 7, app->banner_text, 0xffffffu);
    if (app->banner_editing && app->cursor_on) {
        int cx = bx + 7 + app->banner_len * 6;
        if (cx < bx + bw - 8) ag_rect(cx, by + 4, 2, 13, AG_ACCENT);
    } else if (!app->banner_editing) {
        ag_text(bx + bw - 68, by + 7, "[Click/Ent]", 0x47597eu);
    }

    if (clicked && ag_hit(mx, my, bx, by, bw, bh)) {
        app->banner_editing = 1;
        app->cursor_on = 1;
        set_status(app, "TYPING BANNER: Type chars, Bksp=Del, Enter=Done");
        changed = 1;
    }

    if (ag_button(254, M2_TOP_Y + 6, 46, 21,
                  app->banner_editing ? "Done" : "Edit",
                  app->banner_editing, AG_ACCENT, clicked, mx, my)) {
        app->banner_editing ^= 1;
        app->cursor_on = 1;
        set_status(app, app->banner_editing
                            ? "TYPING BANNER: Type chars, Bksp=Del, Enter=Done"
                            : "Banner text locked (1-3:Modes, E:Txt, S:BMP)");
        changed = 1;
    }

    if (ag_button(305, M2_TOP_Y + 6, 48, 21, "VIBEOS", 0, AG_ACCENT2, clicked, mx, my)) {
        banner_set_text(app, "VIBEOS");
        app->banner_editing = 0;
        changed = 1;
    }
    if (ag_button(357, M2_TOP_Y + 6, 44, 21, "HELLO", 0, AG_ACCENT2, clicked, mx, my)) {
        banner_set_text(app, "HELLO");
        app->banner_editing = 0;
        changed = 1;
    }
    if (ag_button(405, M2_TOP_Y + 6, 44, 21, "RETRO", 0, AG_ACCENT2, clicked, mx, my)) {
        banner_set_text(app, "RETRO");
        app->banner_editing = 0;
        changed = 1;
    }
    if (ag_button(453, M2_TOP_Y + 6, 42, 21, "Clear", 0, AG_DANGER, clicked, mx, my)) {
        banner_set_text(app, "");
        app->banner_editing = 1;
        changed = 1;
    }
    if (ag_button(501, M2_TOP_Y + 6, 129, 21, "Copy -> Canvas", 1, AG_OK,
                  clicked, mx, my)) {
        app->banner_editing = 0;
        banner_copy_to_canvas(app);
        return 1;
    }

    /* Row 2: 4 Banner Style Buttons + Gradient & Border Toggles */
    ag_text(M2_TOP_X + 8, M2_TOP_Y + 38, "STYLE:", AG_MUTED);
    static const int st_x[BSTYLE_COUNT] = { 50, 134, 224, 312 };
    static const int st_w[BSTYLE_COUNT] = { 80,  86,  84,  90 };
    for (int s = 0; s < BSTYLE_COUNT; ++s) {
        if (ag_button(st_x[s], M2_TOP_Y + 32, st_w[s], 20, BSTYLE_NAMES[s],
                      app->banner_style == s, AG_ACCENT, clicked, mx, my)) {
            app->banner_style = s;
            banner_render(app);
            char msg[64];
            int p = 0;
            msg[0] = 0;
            sb_str(msg, &p, (int)sizeof(msg), "Banner style: ");
            sb_str(msg, &p, (int)sizeof(msg), BSTYLE_NAMES[s]);
            set_status(app, msg);
            changed = 1;
        }
    }

    if (ag_button(410, M2_TOP_Y + 32, 96, 20,
                  app->banner_grad ? "Color: Grad" : "Color: Solid",
                  app->banner_grad, AG_ACCENT2, clicked, mx, my)) {
        app->banner_grad ^= 1;
        banner_render(app);
        changed = 1;
    }
    if (ag_button(512, M2_TOP_Y + 32, 118, 20,
                  app->banner_border ? "Marquee: ON" : "Marquee: OFF",
                  app->banner_border, AG_WARN, clicked, mx, my)) {
        app->banner_border ^= 1;
        banner_render(app);
        changed = 1;
    }

    /* --- Left Column: 16 ANSI Swatches for Banner --- */
    ag_panel(M2_LEFT_X, M2_LEFT_Y, M2_LEFT_W, M2_LEFT_H, AG_PANEL, AG_BORDER);
    ag_text(M2_LEFT_X + 8, M2_LEFT_Y + 7, "PALETTE", AG_MUTED);

    for (int i = 0; i < ANSI_COUNT; ++i) {
        int col = i / 8;
        int row = i % 8;
        int sx = M2_LEFT_X + 6 + col * 32;
        int sy = M2_LEFT_Y + 21 + row * 22;
        int sel = (app->banner_fg == i);
        ag_rect(sx, sy, 29, 18, ANSI_COLORS[i]);
        ag_frame(sx, sy, 29, 18, sel ? 0xffffffu : AG_BORDER);
        if (sel) ag_frame(sx + 1, sy + 1, 27, 16, 0x000000u);
        if (clicked && ag_hit(mx, my, sx, sy, 29, 18)) {
            app->banner_fg = i;
            app->banner_grad = 0;
            banner_render(app);
            changed = 1;
        }
    }
    ag_text_clip(M2_LEFT_X + 6, M2_LEFT_Y + 204, 62,
                 app->banner_grad ? "Gradient" : ANSI_NAMES[app->banner_fg & 15],
                 AG_ACCENT);
    ag_text(M2_LEFT_X + 6, M2_LEFT_Y + 220, "Tab:Style", AG_MUTED);
    ag_text(M2_LEFT_X + 6, M2_LEFT_Y + 233, "C:ToCanv", AG_MUTED);

    /* --- Right Panel: Live 60x24 FIGlet Banner Preview --- */
    ag_panel(M2_PREV_X, M2_PREV_Y, M2_PREV_W, M2_PREV_H, AG_PANEL, AG_BORDER);
    char phdr[72];
    int hp = 0;
    phdr[0] = 0;
    sb_str(phdr, &hp, (int)sizeof(phdr), "LIVE FIGLET PREVIEW (60x24)  |  ");
    sb_str(phdr, &hp, (int)sizeof(phdr), BSTYLE_NAMES[app->banner_style]);
    sb_str(phdr, &hp, (int)sizeof(phdr), "  |  ");
    sb_int(phdr, &hp, (int)sizeof(phdr), app->banner_len);
    sb_str(phdr, &hp, (int)sizeof(phdr), "/12 chars");
    ag_text(M2_PREV_X + 8, M2_PREV_Y + 8, phdr, AG_TEXT);

    draw_ascii_grid(&g_banner, M2_GRID_X, M2_GRID_Y, M2_CW, M2_CH,
                    0, 0, -1, -1, -1, -1);

    return changed;
}

static int render_mode_bmp(VibeArtApp *app, int clicked, int mx, int my) {
    int changed = 0;

    /* --- Left Control Panel: Source Thumbnail, Scene Pickers & Sliders --- */
    ag_panel(M3_LEFT_X, WORK_Y, M3_LEFT_W, WORK_H, AG_PANEL, AG_BORDER);
    ag_text(M3_LEFT_X + 8, WORK_Y + 6, "BMP SOURCE (120x96)", AG_MUTED);

    /* Render RGB thumbnail directly to framebuffer */
    ag_frame(M3_THUMB_X - 1, M3_THUMB_Y - 1, SRC_W + 2, SRC_H + 2, AG_BORDER2);
    if (g_bmp_src) {
        for (int y = 0; y < SRC_H; ++y) {
            unsigned *dst = ag_fb + (M3_THUMB_Y + y) * AG_W + M3_THUMB_X;
            const unsigned *src = g_bmp_src + y * SRC_W;
            for (int x = 0; x < SRC_W; ++x) dst[x] = src[x];
        }
    }

    char slbl[52];
    int sp = 0;
    slbl[0] = 0;
    sb_str(slbl, &sp, (int)sizeof(slbl), "SRC: ");
    sb_str(slbl, &sp, (int)sizeof(slbl), app->bmp_src_label);
    ag_text_clip(M3_LEFT_X + 8, WORK_Y + 118, M3_LEFT_W - 16, slbl, AG_ACCENT);

    /* Source load & procedural preset buttons */
    if (ag_button(M3_LEFT_X + 6, WORK_Y + 131, 88, 19, "Load BMP",
                  app->bmp_scene == SCENE_FILE, AG_ACCENT, clicked, mx, my)) {
        const char *try_path = app->bmp_arg_path[0]
                                   ? app->bmp_arg_path
                                   : "/home/user/artcraft.bmp";
        if (bmp_try_load_file(app, try_path) ||
            bmp_try_load_file(app, "/home/user/vibeart.bmp")) {
            char msg[80];
            int p = 0;
            msg[0] = 0;
            sb_str(msg, &p, (int)sizeof(msg), "Loaded BMP: ");
            sb_str(msg, &p, (int)sizeof(msg), app->bmp_src_label);
            set_status(app, msg);
        } else {
            set_status(app, "No /home/user/artcraft.bmp found (using Sunset)");
            bmp_load_scene(app, SCENE_SUNSET);
        }
        changed = 1;
    }
    if (ag_button(M3_LEFT_X + 98, WORK_Y + 131, 88, 19, "Sunset",
                  app->bmp_scene == SCENE_SUNSET, AG_WARN, clicked, mx, my)) {
        bmp_load_scene(app, SCENE_SUNSET);
        set_status(app, "Loaded built-in Sunset Portrait");
        changed = 1;
    }
    if (ag_button(M3_LEFT_X + 6, WORK_Y + 153, 88, 19, "Planet",
                  app->bmp_scene == SCENE_PLANET, AG_ACCENT2, clicked, mx, my)) {
        bmp_load_scene(app, SCENE_PLANET);
        set_status(app, "Loaded built-in Retro Planet");
        changed = 1;
    }
    if (ag_button(M3_LEFT_X + 98, WORK_Y + 153, 88, 19, "Alpine",
                  app->bmp_scene == SCENE_ALPINE, AG_OK, clicked, mx, my)) {
        bmp_load_scene(app, SCENE_ALPINE);
        set_status(app, "Loaded built-in Alpine Vista");
        changed = 1;
    }

    /* Contrast, Invert & Brightness Sliders */
    if (ag_slider(M3_LEFT_X + 6, WORK_Y + 179, 180, 19, "Contrast",
                  &app->bmp_contrast, 25, 250, clicked, mx, my)) {
        bmp_convert_to_ascii(app);
        changed = 1;
    }
    if (ag_slider(M3_LEFT_X + 6, WORK_Y + 202, 180, 19, "Invert %",
                  &app->bmp_invert, 0, 100, clicked, mx, my)) {
        bmp_convert_to_ascii(app);
        changed = 1;
    }
    if (ag_slider(M3_LEFT_X + 6, WORK_Y + 225, 180, 19, "Bright",
                  &app->bmp_bright, -64, 64, clicked, mx, my)) {
        bmp_convert_to_ascii(app);
        changed = 1;
    }

    /* Quick Invert Flip & Tone Mode Toggle */
    if (ag_button(M3_LEFT_X + 6, WORK_Y + 250, 88, 19,
                  app->bmp_invert >= 50 ? "Invert: ON" : "Invert: OFF",
                  app->bmp_invert >= 50, AG_WARN, clicked, mx, my)) {
        app->bmp_invert = (app->bmp_invert >= 50) ? 0 : 100;
        bmp_convert_to_ascii(app);
        changed = 1;
    }
    if (ag_button(M3_LEFT_X + 98, WORK_Y + 250, 88, 19,
                  TONE_NAMES[app->bmp_tone], 0, AG_ACCENT, clicked, mx, my)) {
        app->bmp_tone = (app->bmp_tone + 1) % TONE_COUNT;
        bmp_convert_to_ascii(app);
        changed = 1;
    }

    if (ag_button(M3_LEFT_X + 6, WORK_Y + 274, 180, 22, "Copy -> Canvas",
                  1, AG_OK, clicked, mx, my)) {
        bmp_copy_to_canvas(app);
        return 1;
    }

    ag_text(M3_LEFT_X + 8, WORK_Y + 300, "Ramp: .:-=+*#%@", AG_MUTED);

    /* --- Right Panel: Live 60x24 Luminance-Shaded ASCII Output --- */
    ag_panel(M3_RIGHT_X, WORK_Y, M3_RIGHT_W, WORK_H, AG_PANEL, AG_BORDER);
    ag_text(M3_RIGHT_X + 8, WORK_Y + 7, "BMP -> ASCII OUTPUT (60x24)", AG_TEXT);

    char rhdr[48];
    int rp = 0;
    rhdr[0] = 0;
    sb_str(rhdr, &rp, (int)sizeof(rhdr), "CTR:");
    sb_int(rhdr, &rp, (int)sizeof(rhdr), app->bmp_contrast);
    sb_str(rhdr, &rp, (int)sizeof(rhdr), "% INV:");
    sb_int(rhdr, &rp, (int)sizeof(rhdr), app->bmp_invert);
    sb_ch(rhdr, &rp, (int)sizeof(rhdr), '%');
    ag_text(M3_RIGHT_X + M3_RIGHT_W - ag_slen(rhdr) * 6 - 8, WORK_Y + 7, rhdr, AG_ACCENT);

    draw_ascii_grid(&g_bmp_ascii, M3_GRID_X, M3_GRID_Y, M3_CW, M3_CH,
                    0, 0, -1, -1, -1, -1);

    ag_text(M3_RIGHT_X + 8, WORK_Y + 296,
            "I:Invert  -/=:Contrast  M:Tone  C:Copy->Canvas  E:Txt  S:BMP",
            AG_MUTED);

    return changed;
}

static int render_studio(VibeArtApp *app, int clicked, int mx, int my, int *quit) {
    int changed = 0;
    ag_clear(AG_BG);

    /* --- Top Studio Bar (y = 0..23) --- */
    ag_grad_h(0, 0, AG_W, TOPBAR_H, 0x151d2eu, 0x202b44u);
    ag_rect(0, TOPBAR_H - 1, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, AG_ACCENT);
    ag_text(14, 8, "VibeArt", 0xffffffu);

    /* 3 Mode Switcher Tabs */
    if (ag_button(66, 3, 76, 18, "1 Canvas", app->mode == MODE_CANVAS,
                  AG_ACCENT, clicked, mx, my)) {
        app->mode = MODE_CANVAS;
        app->banner_editing = 0;
        set_status(app, "Mode 1: 60x24 ASCII Canvas Painter");
        changed = 1;
    }
    if (ag_button(146, 3, 76, 18, "2 Banner", app->mode == MODE_BANNER,
                  AG_ACCENT2, clicked, mx, my)) {
        app->mode = MODE_BANNER;
        banner_render(app);
        set_status(app, "Mode 2: Big-Text Banner Maker (Click box or Enter to edit)");
        changed = 1;
    }
    if (ag_button(226, 3, 88, 18, "3 BMP->ASC", app->mode == MODE_BMP,
                  AG_WARN, clicked, mx, my)) {
        app->mode = MODE_BMP;
        app->banner_editing = 0;
        bmp_convert_to_ascii(app);
        set_status(app, "Mode 3: BMP-to-ASCII Converter");
        changed = 1;
    }

    /* Subtle studio subtitle in open topbar space */
    ag_text(334, 8, "ASCII & Banner Studio", AG_MUTED);

    /* Quick Export & Quit Buttons */
    int want_export_txt = 0;
    int want_export_bmp = 0;
    if (ag_button(476, 3, 56, 18, "Exp.TXT", 0, AG_OK, clicked, mx, my)) {
        want_export_txt = 1;
        changed = 1;
    }
    if (ag_button(536, 3, 56, 18, "Exp.BMP", 0, AG_ACCENT, clicked, mx, my)) {
        want_export_bmp = 1;
        changed = 1;
    }
    if (ag_button(596, 3, 40, 18, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        if (quit) *quit = 1;
        return 1;
    }

    /* --- Active Mode Workspace --- */
    if (app->mode == MODE_CANVAS) {
        if (render_mode_canvas(app, clicked, mx, my)) changed = 1;
    } else if (app->mode == MODE_BANNER) {
        if (render_mode_banner(app, clicked, mx, my)) changed = 1;
    } else {
        if (render_mode_bmp(app, clicked, mx, my)) changed = 1;
    }

    /* Execute exports AFTER workspace renders so ag_fb holds fresh pixels */
    if (want_export_txt) export_ascii_txt_interactive(app);
    if (want_export_bmp) export_visual_bmp_interactive(app);

    /* --- Bottom Status Bar (y = 342..359) --- */
    char right[40];
    int rp = 0;
    right[0] = 0;
    if (app->mode == MODE_CANVAS) {
        sb_str(right, &rp, (int)sizeof(right), "60x24 | '");
        sb_ch(right, &rp, (int)sizeof(right), app->brush_ch);
        sb_str(right, &rp, (int)sizeof(right), "' ");
        sb_str(right, &rp, (int)sizeof(right), ANSI_NAMES[app->brush_fg & 15]);
    } else if (app->mode == MODE_BANNER) {
        sb_str(right, &rp, (int)sizeof(right),
               app->banner_editing ? "TYPING | " : "BANNER | ");
        sb_str(right, &rp, (int)sizeof(right), BSTYLE_NAMES[app->banner_style]);
    } else {
        sb_str(right, &rp, (int)sizeof(right), TONE_NAMES[app->bmp_tone]);
        sb_str(right, &rp, (int)sizeof(right), " | C:");
        sb_int(right, &rp, (int)sizeof(right), app->bmp_contrast);
    }
    ag_statusbar(app->status, right);

    return changed;
}

/* =========================================================================
 * Keyboard Input Handling
 * ========================================================================= */

static int handle_key(VibeArtApp *app, int k, int *quit) {
    /* Esc always exits cleanly */
    if (k == 27) {
        *quit = 1;
        return 1;
    }
    /* Ctrl+E (5) and Ctrl+S (19) export from any mode */
    if (k == 5) {
        export_ascii_txt_interactive(app);
        return 1;
    }
    if (k == 19) {
        int dummy = 0;
        render_studio(app, 0, -1, -1, &dummy);
        export_visual_bmp_interactive(app);
        return 1;
    }

    /* Mode 2 Inline Banner Text Typing */
    if (app->mode == MODE_BANNER && app->banner_editing) {
        if (k == '\n' || k == '\r') {
            app->banner_editing = 0;
            set_status(app, "Banner updated (C:Copy->Canvas, Tab:Style, E:Txt, S:BMP)");
            return 1;
        }
        if (k == '\t') {
            app->banner_style = (app->banner_style + 1) % BSTYLE_COUNT;
            banner_render(app);
            return 1;
        }
        if (k == '\b' || k == 127) {
            if (app->banner_len > 0) {
                app->banner_text[--app->banner_len] = 0;
                banner_render(app);
            }
            return 1;
        }
        if (k >= 32 && k <= 126) {
            if (app->banner_len < BANNER_MAX) {
                app->banner_text[app->banner_len++] = (char)k;
                app->banner_text[app->banner_len] = 0;
                banner_render(app);
            }
            return 1;
        }
        return 0;
    }

    /* Global hotkeys (outside active banner text typing) */
    if (k == '1') {
        app->mode = MODE_CANVAS;
        set_status(app, "Mode 1: 60x24 ASCII Canvas Painter");
        return 1;
    }
    if (k == '2') {
        app->mode = MODE_BANNER;
        banner_render(app);
        set_status(app, "Mode 2: Big-Text Banner Maker (Enter to edit text)");
        return 1;
    }
    if (k == '3') {
        app->mode = MODE_BMP;
        bmp_convert_to_ascii(app);
        set_status(app, "Mode 3: BMP-to-ASCII Converter");
        return 1;
    }
    if (k == 'e' || k == 'E') {
        export_ascii_txt_interactive(app);
        return 1;
    }
    if (k == 's' || k == 'S') {
        int dummy = 0;
        render_studio(app, 0, -1, -1, &dummy);
        export_visual_bmp_interactive(app);
        return 1;
    }
    if (k == 'q' || k == 'Q') {
        *quit = 1;
        return 1;
    }

    /* Mode-specific shortcuts */
    if (app->mode == MODE_CANVAS) {
        if (k == 'p' || k == 'P') { app->tool = TOOL_PENCIL; app->anchor_active = 0; return 1; }
        if (k == 'l' || k == 'L') { app->tool = TOOL_LINE;   app->anchor_active = 0; return 1; }
        if (k == 'b' || k == 'B') { app->tool = TOOL_BOX;    app->anchor_active = 0; return 1; }
        if (k == 'f' || k == 'F') { app->tool = TOOL_FILL;   app->anchor_active = 0; return 1; }
        if (k == 'x' || k == 'X') { app->tool = TOOL_ERASE;  app->anchor_active = 0; return 1; }
        if (k == 'i' || k == 'I') { app->tool = TOOL_PICK;   app->anchor_active = 0; return 1; }
        if (k == 'u' || k == 'U' || k == 26) { canvas_undo(app); return 1; }
        if (k == 'y' || k == 'Y' || k == 25) { canvas_redo(app); return 1; }
        if (k == 'g' || k == 'G') { app->show_grid ^= 1; return 1; }
        if (k == 'a' || k == 'A') { app->line_auto ^= 1; return 1; }
        if (k == 'm' || k == 'M') { canvas_flip_h(app); return 1; }
        if (k == 'r' || k == 'R') {
            canvas_push_undo(app);
            load_rocket_emblem(&g_canvas);
            app->anchor_active = 0;
            set_status(app, "Restored VibeOS Retro Rocket & Mountain emblem");
            return 1;
        }
        if (k == 'c' || k == 'C') {
            canvas_push_undo(app);
            grid_clear(&g_canvas, 7);
            app->anchor_active = 0;
            set_status(app, "Cleared canvas");
            return 1;
        }
        if (k == '[') {
            app->brush_fg = (app->brush_fg + ANSI_COUNT - 1) % ANSI_COUNT;
            return 1;
        }
        if (k == ']') {
            app->brush_fg = (app->brush_fg + 1) % ANSI_COUNT;
            return 1;
        }
        /* Direct selection of any of the 12 classic brush glyphs */
        for (int i = 0; i < BRUSH_COUNT; ++i) {
            if (k == (int)BRUSH_GLYPHS[i]) {
                app->brush_ch = BRUSH_GLYPHS[i];
                if (app->tool == TOOL_ERASE) app->tool = TOOL_PENCIL;
                return 1;
            }
        }
    } else if (app->mode == MODE_BANNER) {
        if (k == '\n' || k == '\r' || k == 'i' || k == 'I' || k == 't' || k == 'T') {
            app->banner_editing = 1;
            app->cursor_on = 1;
            set_status(app, "TYPING BANNER: Type chars, Bksp=Del, Enter=Done");
            return 1;
        }
        if (k == '\b' || k == 127) {
            if (app->banner_len > 0) {
                app->banner_text[--app->banner_len] = 0;
                banner_render(app);
            }
            return 1;
        }
        if (k == '\t' || k == ' ') {
            app->banner_style = (app->banner_style + 1) % BSTYLE_COUNT;
            banner_render(app);
            return 1;
        }
        if (k == 'g' || k == 'G') { app->banner_grad ^= 1; banner_render(app); return 1; }
        if (k == 'b' || k == 'B') { app->banner_border ^= 1; banner_render(app); return 1; }
        if (k == 'c' || k == 'C') { banner_copy_to_canvas(app); return 1; }
        if (k == '[') {
            app->banner_fg = (app->banner_fg + ANSI_COUNT - 1) % ANSI_COUNT;
            app->banner_grad = 0;
            banner_render(app);
            return 1;
        }
        if (k == ']') {
            app->banner_fg = (app->banner_fg + 1) % ANSI_COUNT;
            app->banner_grad = 0;
            banner_render(app);
            return 1;
        }
    } else if (app->mode == MODE_BMP) {
        if (k == 'i' || k == 'I') {
            app->bmp_invert = (app->bmp_invert >= 50) ? 0 : 100;
            bmp_convert_to_ascii(app);
            return 1;
        }
        if (k == '-') {
            app->bmp_contrast = ag_clamp(app->bmp_contrast - 10, 25, 250);
            bmp_convert_to_ascii(app);
            return 1;
        }
        if (k == '=' || k == '+') {
            app->bmp_contrast = ag_clamp(app->bmp_contrast + 10, 25, 250);
            bmp_convert_to_ascii(app);
            return 1;
        }
        if (k == '[') {
            app->bmp_bright = ag_clamp(app->bmp_bright - 8, -64, 64);
            bmp_convert_to_ascii(app);
            return 1;
        }
        if (k == ']') {
            app->bmp_bright = ag_clamp(app->bmp_bright + 8, -64, 64);
            bmp_convert_to_ascii(app);
            return 1;
        }
        if (k == 'm' || k == 'M') {
            app->bmp_tone = (app->bmp_tone + 1) % TONE_COUNT;
            bmp_convert_to_ascii(app);
            return 1;
        }
        if (k == ' ' || k == 'n' || k == 'N') {
            int next = (app->bmp_scene == SCENE_FILE) ? SCENE_SUNSET
                                                      : (app->bmp_scene + 1) % 3;
            bmp_load_scene(app, next);
            return 1;
        }
        if (k == 'o' || k == 'O') {
            const char *p = app->bmp_arg_path[0] ? app->bmp_arg_path
                                                 : "/home/user/artcraft.bmp";
            if (!bmp_try_load_file(app, p)) bmp_load_scene(app, SCENE_SUNSET);
            return 1;
        }
        if (k == 'c' || k == 'C') {
            bmp_copy_to_canvas(app);
            return 1;
        }
    }

    return 0;
}

/* =========================================================================
 * CLI Help & Automated --self-test
 * ========================================================================= */

static void print_help(void) {
    vibe_print("VibeArt -- Interactive ASCII/ANSI Art Studio, Banner Maker & BMP->ASCII (640x360)\n\n");
    vibe_print("Usage:\n");
    vibe_print("  vibeart                  Launch interactive ASCII studio (Retro Rocket emblem)\n");
    vibe_print("  vibeart <image.bmp>      Launch and load a 24-bit BMP into BMP-to-ASCII mode\n");
    vibe_print("  vibeart --self-test      Generate VIBEOS banner + BMP->ASCII, save .txt/.bmp\n");
    vibe_print("  vibeart --help           Show this help message\n\n");
    vibe_print("Modes & Controls:\n");
    vibe_print("  1 / 2 / 3                Switch: 1=Canvas Painter  2=Big Banner  3=BMP->ASCII\n");
    vibe_print("  e / s  (or Ctrl+E/S)     Export /home/user/ascii.txt  /  /home/user/vibeart.bmp\n");
    vibe_print("  Canvas: P/L/B/F/X/I      Pencil / Line / Box(+---+) / Flood Fill / Erase / Pick\n");
    vibe_print("  Canvas: @#*+=-:./\\|_     Select classic ASCII brush glyph, [/] ANSI color, U Undo\n");
    vibe_print("  Banner: Enter / Tab / C  Edit banner text / Cycle 4 styles / Copy to Canvas\n");
    vibe_print("  BMP:    I / - = / M / C  Invert / Contrast / Tone mode / Copy to Canvas\n");
    vibe_print("  Esc / q / Quit           Exit cleanly\n");
}

static void init_app_defaults(VibeArtApp *app) {
    vu_memset(app, 0, sizeof(VibeArtApp));
    app->mode          = MODE_CANVAS;
    app->tool          = TOOL_PENCIL;
    app->brush_ch      = '@';
    app->brush_fg      = 14; /* Bright Cyan */
    app->show_grid     = 0;
    app->line_auto     = 1;
    app->cur_x         = 29;
    app->cur_y         = 6;

    app->banner_style  = BSTYLE_SHADOW;
    app->banner_fg     = 14;
    app->banner_grad   = 1;
    app->banner_border = 1;
    app->cursor_on     = 1;

    app->bmp_contrast  = 120;
    app->bmp_invert    = 0;
    app->bmp_bright    = 0;
    app->bmp_tone      = TONE_ANSI;
    app->bmp_scene     = SCENE_SUNSET;

    app->txt_seq       = 1;
    app->bmp_seq       = 1;

    load_rocket_emblem(&g_canvas);
    banner_set_text(app, "VIBEOS");
    bmp_load_scene(app, SCENE_SUNSET);
    set_status(app, "1:Canvas 2:Banner 3:BMP->ASCII | E:Export .txt  S:Save .bmp");
}

static int verify_ascii_ramp_grid(const AsciiGrid *g) {
    int seen_mask = 0;
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            char c = g->ch[y][x];
            int idx = -1;
            for (int r = 0; r < 10; ++r) {
                if (LUM_RAMP[r] == c) { idx = r; break; }
            }
            if (idx < 0) return 0;
            seen_mask |= (1 << idx);
        }
    }
    /* Require rich multi-level shading (at least 6 distinct luminance levels) */
    int levels = 0;
    for (int r = 0; r < 10; ++r) {
        if (seen_mask & (1 << r)) ++levels;
    }
    return levels >= 6;
}

static unsigned sample_fb_hash(void) {
    unsigned h = 2166136261u;
    for (int y = 28; y < AG_H - 20; y += 4) {
        for (int x = 8; x < AG_W - 8; x += 5) {
            h ^= ag_getpx(x, y);
            h *= 16777619u;
        }
    }
    return h;
}

static int run_self_test(void) {
    if (alloc_studio_buffers() < 0) {
        vibe_print("vibeart: FAIL (alloc)\n");
        return 1;
    }

    VibeArtApp app;
    init_app_defaults(&app);

    /* 1. Verify preloaded Retro Rocket & Mountain emblem */
    if (grid_count_nonspace(&g_canvas) < 250) {
        vibe_print("vibeart: FAIL (rocket emblem)\n");
        return 1;
    }

    /* Allocate temporary verification grids off-stack (freestanding safety) */
    AsciiGrid *tmp_grids = (AsciiGrid *)vibe_alloc((unsigned)(6 * sizeof(AsciiGrid)));
    if (!tmp_grids) {
        vibe_print("vibeart: FAIL (test alloc)\n");
        return 1;
    }
    AsciiGrid *saved_emblem = &tmp_grids[0];
    AsciiGrid *style_grids  = &tmp_grids[1]; /* 4 grids: [1..4] */
    AsciiGrid *normal_ascii = &tmp_grids[5];

    /* 2. Verify Canvas tools: Box Frame (+---+), Line, Flood Fill, Erase, Undo */
    grid_copy(saved_emblem, &g_canvas);

    canvas_push_undo(&app);
    canvas_draw_box(&g_canvas, 4, 4, 14, 10, 11);
    if (g_canvas.ch[4][4] != '+' || g_canvas.ch[4][9] != '-' ||
        g_canvas.ch[7][4] != '|' || g_canvas.ch[10][14] != '+') {
        vibe_print("vibeart: FAIL (box tool)\n");
        return 1;
    }

    canvas_draw_line(&g_canvas, 5, 5, 13, 9, '#', 14, 1);
    if (g_canvas.ch[5][5] != '\\' || g_canvas.ch[9][13] != '\\') {
        vibe_print("vibeart: FAIL (line tool)\n");
        return 1;
    }

    /* Clear interior box pocket and test iterative BFS flood fill */
    canvas_draw_box(&g_canvas, 20, 4, 28, 8, 10);
    for (int y = 5; y <= 7; ++y) {
        for (int x = 21; x <= 27; ++x) grid_set(&g_canvas, x, y, ' ', 7);
    }
    int filled = canvas_flood_fill(&g_canvas, 24, 6, '*', 13);
    if (filled != 21 || g_canvas.ch[6][24] != '*') {
        vibe_print("vibeart: FAIL (flood fill)\n");
        return 1;
    }

    if (!canvas_undo(&app) || !grid_equal(&g_canvas, saved_emblem)) {
        vibe_print("vibeart: FAIL (undo round-trip)\n");
        return 1;
    }

    /* 3. Verify "VIBEOS" Big-Text Banner in all 4 FIGlet styles (borderless) */
    static const char expected_char[BSTYLE_COUNT] = { '#', '@', '/', '=' };
    app.banner_border = 0;
    for (int s = 0; s < BSTYLE_COUNT; ++s) {
        app.banner_style = s;
        banner_set_text(&app, "VIBEOS");
        if (grid_count_nonspace(&g_banner) < 60 ||
            !grid_contains_char(&g_banner, expected_char[s])) {
            vibe_print("vibeart: FAIL (banner style)\n");
            return 1;
        }
        if (s == BSTYLE_SHADOW && !grid_contains_char(&g_banner, ':')) {
            vibe_print("vibeart: FAIL (banner shadow)\n");
            return 1;
        }
        if (s == BSTYLE_SLANT && !grid_contains_char(&g_banner, '\\')) {
            vibe_print("vibeart: FAIL (banner slant)\n");
            return 1;
        }
        if (s == BSTYLE_DOUBLE && !grid_contains_char(&g_banner, '+')) {
            vibe_print("vibeart: FAIL (banner double)\n");
            return 1;
        }
        grid_copy(&style_grids[s], &g_banner);
    }
    if (grid_equal(&style_grids[0], &style_grids[1]) ||
        grid_equal(&style_grids[1], &style_grids[2]) ||
        grid_equal(&style_grids[2], &style_grids[3])) {
        vibe_print("vibeart: FAIL (banner style distinctness)\n");
        return 1;
    }

    /* Keep Shadow VIBEOS banner with marquee border for text export & rendering */
    app.banner_border = 1;
    app.banner_style = BSTYLE_SHADOW;
    banner_set_text(&app, "VIBEOS");

    /* 4. Verify BMP-to-ASCII conversion on procedural Sunset Portrait */
    app.bmp_contrast = 125;
    app.bmp_invert = 0;
    app.bmp_bright = 0;
    bmp_load_scene(&app, SCENE_SUNSET);
    if (!verify_ascii_ramp_grid(&g_bmp_ascii)) {
        vibe_print("vibeart: FAIL (bmp->ascii shading)\n");
        return 1;
    }
    grid_copy(normal_ascii, &g_bmp_ascii);

    app.bmp_invert = 100;
    app.bmp_contrast = 155;
    bmp_convert_to_ascii(&app);
    if (!verify_ascii_ramp_grid(&g_bmp_ascii) ||
        grid_equal(normal_ascii, &g_bmp_ascii)) {
        vibe_print("vibeart: FAIL (bmp->ascii invert/contrast)\n");
        return 1;
    }
    /* Restore normal Sunset ASCII for export */
    app.bmp_invert = 0;
    app.bmp_contrast = 125;
    bmp_convert_to_ascii(&app);

    /* 5. Save /home/user/vibeart-test.txt (VIBEOS Banner + Sunset ASCII) */
    int tpos = 0;
    char *txt_buf = (char *)ag_io_scratch;
    sb_str(txt_buf, &tpos, 65536, "=== VIBEART BIG BANNER: VIBEOS (Shadow @:) ===\n");
    tpos += format_grid_txt(&g_banner, txt_buf + tpos, 65536 - tpos);
    sb_str(txt_buf, &tpos, 65536, "\n=== VIBEART BMP->ASCII: Sunset Portrait ===\n");
    tpos += format_grid_txt(&g_bmp_ascii, txt_buf + tpos, 65536 - tpos);

    const char *txt_path = "/home/user/vibeart-test.txt";
    long wrc = vibe_save_file(txt_path, txt_buf, (unsigned)tpos);
    if (wrc == -VIBE_EEXIST) {
        long rd = vibe_read_file(txt_path, ag_io_scratch, 65536u);
        if (rd < 200) {
            vibe_print("vibeart: FAIL (existing txt invalid)\n");
            return 1;
        }
    } else if (wrc != (long)tpos) {
        vibe_print("vibeart: FAIL (save txt err ");
        vu_print_i64(wrc < 0 ? -wrc : wrc);
        vibe_print(")\n");
        return 1;
    }

    /* 6. Render all 3 studio modes offscreen & verify distinct visual output */
    int dummy_quit = 0;
    app.mode = MODE_CANVAS;
    render_studio(&app, 0, -1, -1, &dummy_quit);
    unsigned h_canvas = sample_fb_hash();

    app.mode = MODE_BANNER;
    render_studio(&app, 0, -1, -1, &dummy_quit);
    unsigned h_banner = sample_fb_hash();

    app.mode = MODE_BMP;
    render_studio(&app, 0, -1, -1, &dummy_quit);
    unsigned h_bmp = sample_fb_hash();

    if (h_canvas == h_banner || h_banner == h_bmp || h_canvas == h_bmp) {
        vibe_print("vibeart: FAIL (render delta)\n");
        return 1;
    }

    /* 7. Render Mode 1 Rocket Emblem & save crisp 160x120 visual BMP */
    app.mode = MODE_CANVAS;
    render_studio(&app, 0, -1, -1, &dummy_quit);
    build_visual_bmp_from_fb(M1_GRID_X, M1_GRID_Y, M1_GRID_PW, M1_GRID_PH);

    const char *bmp_path = "/home/user/vibeart-test.bmp";
    long brc = vibe_save_file(bmp_path, ag_io_scratch, BMP_OUT_BYTES);
    if (brc == -VIBE_EEXIST) {
        long brd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
        if (brd != (long)BMP_OUT_BYTES ||
            ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != (unsigned)BMP_OUT_W ||
            ag_rd32(ag_io_scratch + 22) != (unsigned)BMP_OUT_H ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            vibe_print("vibeart: FAIL (existing bmp invalid)\n");
            return 1;
        }
    } else if (brc != (long)BMP_OUT_BYTES) {
        vibe_print("vibeart: FAIL (save bmp err ");
        vu_print_i64(brc < 0 ? -brc : brc);
        vibe_print(")\n");
        return 1;
    }

    /* 8. End-to-end BMP reader -> ASCII converter round-trip test */
    if (!bmp_try_load_file(&app, bmp_path) ||
        grid_count_nonspace(&g_bmp_ascii) < 40) {
        vibe_print("vibeart: FAIL (bmp load round-trip)\n");
        return 1;
    }

    vibe_print("vibeart: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Main Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    const char *bmp_arg = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibeart: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_help();
            return 1;
        }
        bmp_arg = argv[i];
    }

    if (alloc_studio_buffers() < 0) {
        vibe_print("vibeart: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibeart: failed to open 640x360 canvas\n");
        return 1;
    }

    VibeArtApp app;
    init_app_defaults(&app);

    if (bmp_arg) {
        ag_scpy(app.bmp_arg_path, bmp_arg, (int)sizeof(app.bmp_arg_path));
        if (bmp_try_load_file(&app, bmp_arg)) {
            app.mode = MODE_BMP;
            char msg[96];
            int p = 0;
            msg[0] = 0;
            sb_str(msg, &p, (int)sizeof(msg), "Loaded BMP into ASCII converter: ");
            sb_str(msg, &p, (int)sizeof(msg), app.bmp_src_label);
            set_status(&app, msg);
        } else {
            app.mode = MODE_BMP;
            set_status(&app, "Could not load BMP arg -- showing Sunset Portrait");
        }
    } else {
        /* Silently preload /home/user/artcraft.bmp for Mode 3 if present */
        bmp_try_load_file(&app, "/home/user/artcraft.bmp");
    }

    int dirty = 1;
    int quit = 0;

    for (;;) {
        if (app.mode == MODE_BANNER && app.banner_editing) {
            long ms = vibe_clock_ms();
            int phase = (ms >= 0) ? (int)(((unsigned long)ms / 450ul) & 1ul) : 1;
            if (phase != app.cursor_on) {
                app.cursor_on = phase;
                dirty = 1;
            }
        }

        if (dirty) {
            render_studio(&app, 0, -1, -1, &quit);
            if (quit || ag_present() < 0) break;
            dirty = 0;
        }

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (handle_key(&app, (int)k, &quit)) dirty = 1;
            if (quit) break;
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
            if (render_studio(&app, 1, (int)mx, (int)my, &quit)) dirty = 1;
            if (quit) break;
        }
        if (quit) break;

        if (!dirty) {
            if (vibe_sleep(16) < 0) break;
        }
    }

    return 0;
}
