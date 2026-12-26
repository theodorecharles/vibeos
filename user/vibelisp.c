/* VibeLisp -- Interactive Lisp/Scheme Interpreter, Live S-Expression REPL
 * & Recursive Logo Turtle Graphics Playground for VibeOS (640x360).
 *
 * Uses user/art_gfx.h and user/vibe_util.h.
 * Freestanding x86-64 C99/GNU11, zero host libc, pure integer fixed-point math.
 *
 * Features:
 *   - Real compact lexically-scoped integer Lisp/Scheme evaluator:
 *       define, fn, lambda, let, let*, if, cond, begin, repeat, set!,
 *       and, or, not, +, -, *, /, %, <, >, =, <=, >=, !=, abs, sin, cos,
 *       min, max, sqrt
 *     with tail-call optimization, recursion depth guard, & step limit.
 *   - Built-in Logo Turtle Graphics primitives:
 *       fd, bk, rt, lt, pu, pd, home, hue, clear (plus goto, seth)
 *     rendering additive glowing neon vectors on a 380x308 Turtle Canvas.
 *   - 6 Preloaded Recursive Lisp+Turtle Programs (tabs 1..6):
 *       1. Fractal Binary Tree       4. Rainbow Spirograph Star
 *       2. Koch Snowflake            5. Dragon Curve
 *       3. Sierpinski Triangle       6. Fibonacci Spiral
 *   - Syntax-colored Lisp source pane, editable live REPL bar with history,
 *     live step-animation speed slider, .lisp & 24-bit BMP export, --help,
 *     and --self-test verification suite.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants, Studio Layout Geometry & Theme Palette (640x360)
 * ========================================================================= */

typedef long long i64;
typedef unsigned long long u64;

/* 380x308 Turtle Canvas geometry (right pane) */
#define CANVAS_X        256
#define CANVAS_Y        28
#define CANVAS_W        380
#define CANVAS_H        308
#define CANVAS_PIXELS   (CANVAS_W * CANVAS_H)

/* Left Code & Live Eval Pane geometry */
#define LP_X            3
#define LP_Y            27
#define LP_W            249
#define LP_H            310
#define LX              6
#define LW              243

#define CODE_Y          83
#define CODE_H          125
#define CODE_GUTTER_W   17
#define CODE_ROW_H      9
#define CODE_VIS_LINES  13
#define CODE_VIS_COLS   36

#define REPL_IN_X       6
#define REPL_IN_Y       267
#define REPL_IN_W       204
#define REPL_IN_H       18
#define REPL_LOG_Y      288
#define REPL_LOG_H      46

/* Interpreter & Turtle Limits */
#define SYM_MAX             512
#define SYM_NAME_MAX        32
#define EXPR_POOL_MAX       8192
#define ENV_FRAME_MAX       16384
#define ENV_BIND_MAX        65536
#define CLOSURE_MAX         2048
#define MAX_CALL_ARGS       16
#define MAX_RECURSION_DEPTH 96
#define MAX_PARSE_DEPTH     64
#define MAX_EVAL_STEPS      200000
#define TURTLE_SEG_MAX      8192

/* REPL & UI Limits */
#define REPL_BUF_CAP        192
#define REPL_HIST_MAX       16
#define REPL_LOG_MAX        4
#define REPL_LOG_CAP        44
#define PROG_COUNT          6
#define MAX_SRC_LINES       48

/* Extended key codes (optional compatibility) */
#define VL_KEY_DELETE       1004
#define VL_KEY_UP           1005
#define VL_KEY_DOWN         1006
#define VL_KEY_LEFT         1007
#define VL_KEY_RIGHT        1008
#define VL_KEY_HOME         1009
#define VL_KEY_END          1010

/* Syntax highlight & canvas colors */
#define COL_CANVAS_BG       0x060a14u
#define COL_GRID_SUB        0x0d1526u
#define COL_GRID_AXIS       0x16243eu
#define COL_SYN_DEFAULT     0xe2e8f0u
#define COL_SYN_COMMENT     0x64748bu
#define COL_SYN_FORM        0xc084fcu
#define COL_SYN_TURTLE      0x22d3eeu
#define COL_SYN_OP          0x7dd3fcu
#define COL_SYN_NUM         0xfbbf24u
#define COL_GUTTER_BG       0x0f1523u
#define COL_GUTTER_FG       0x526480u

static const unsigned PAREN_COLORS[4] = {
    0x38bdf8u, /* cyan */
    0xc084fcu, /* violet */
    0xfbbf24u, /* amber */
    0x34d399u  /* emerald */
};

/* =========================================================================
 * Exact Pure-Integer Q16 Fixed-Point Trigonometry (Zero Float)
 * ========================================================================= */

#define Q16_SHIFT 16
#define Q16_ONE   65536LL

/* Quarter-wave sine table (0..90 deg) scaled to 0..65536 = round(65536*sin(d)) */
static const int vl_sin_q16[91] = {
        0,  1144,  2287,  3430,  4572,  5712,  6850,  7987,  9121, 10252,
    11380, 12505, 13626, 14742, 15855, 16962, 18064, 19161, 20252, 21336,
    22415, 23486, 24550, 25607, 26656, 27697, 28729, 29753, 30767, 31772,
    32768, 33754, 34729, 35693, 36647, 37590, 38521, 39441, 40348, 41243,
    42126, 42995, 43852, 44695, 45525, 46341, 47143, 47930, 48703, 49461,
    50203, 50931, 51643, 52339, 53020, 53684, 54332, 54963, 55578, 56175,
    56756, 57319, 57865, 58393, 58903, 59396, 59870, 60326, 60764, 61183,
    61584, 61966, 62328, 62672, 62997, 63303, 63589, 63856, 64104, 64332,
    64540, 64729, 64898, 65048, 65177, 65287, 65376, 65446, 65496, 65526,
    65536
};

static int vl_norm_deg(i64 deg) {
    int d = (int)(deg % 360LL);
    if (d < 0) d += 360;
    return d;
}

static i64 vl_sin16(i64 deg) {
    int d = vl_norm_deg(deg);
    if (d <= 90)  return (i64)vl_sin_q16[d];
    if (d <= 180) return (i64)vl_sin_q16[180 - d];
    if (d <= 270) return -(i64)vl_sin_q16[d - 180];
    return -(i64)vl_sin_q16[360 - d];
}

static i64 vl_cos16(i64 deg) {
    return vl_sin16(deg + 90LL);
}

/* Milliscale integer trig (-1000..+1000) exposed to Lisp (sin deg)/(cos deg) */
static i64 vl_sin_milli(i64 deg) {
    i64 s = vl_sin16(deg);
    if (s >= 0) return (s * 1000LL + 32768LL) >> Q16_SHIFT;
    return -(((-s) * 1000LL + 32768LL) >> Q16_SHIFT);
}

static i64 vl_cos_milli(i64 deg) {
    return vl_sin_milli(deg + 90LL);
}

static i64 vl_round_q16(i64 v) {
    if (v >= 0) return (v + 32768LL) >> Q16_SHIFT;
    return -(((-v) + 32768LL) >> Q16_SHIFT);
}

/* =========================================================================
 * String Formatting Helpers (Freestanding, Zero Libc)
 * ========================================================================= */

static void str_cat(char *dst, int cap, const char *src) {
    if (cap <= 0 || !src) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len + i < cap - 1) {
        dst[len + i] = src[i];
        ++i;
    }
    dst[len + i] = 0;
}

static void str_cat_i64(char *dst, int cap, i64 v) {
    char tmp[32];
    int n = 0;
    int neg = 0;
    u64 u;
    if (v < 0) {
        neg = 1;
        u = (u64)(-(v + 1LL)) + 1ULL;
    } else {
        u = (u64)v;
    }
    do {
        tmp[n++] = (char)('0' + (u % 10ULL));
        u /= 10ULL;
    } while (u && n < 30);
    if (neg && n < 31) tmp[n++] = '-';
    int len = ag_slen(dst);
    while (n > 0 && len < cap - 1) {
        dst[len++] = tmp[--n];
    }
    dst[len] = 0;
}

/* =========================================================================
 * Preloaded Recursive Lisp+Turtle Programs (6 Showcase Presets)
 * ========================================================================= */

typedef struct {
    const char *tab_label;
    const char *title;
    const char *src;
} LispProgram;

static const LispProgram PROGRAMS[PROG_COUNT] = {
    {
        "1:Tree",
        "1. Fractal Binary Tree",
        "; Fractal Binary Tree (Emerald->Gold)\n"
        "(clear)\n"
        "(pu) (bk 121) (pd)\n"
        "(define (tree len d)\n"
        " (if (> d 0)\n"
        "  (begin\n"
        "   (hue (+ 32 (* d 12)))\n"
        "   (fd len)\n"
        "   (lt 24)\n"
        "   (tree (/ (* len 74) 100) (- d 1))\n"
        "   (rt 48)\n"
        "   (tree (/ (* len 74) 100) (- d 1))\n"
        "   (lt 24) (pu) (bk len) (pd))))\n"
        "(tree 74 9)\n"
    },
    {
        "2:Koch",
        "2. Koch Snowflake",
        "; Koch Snowflake Fractal Crystal\n"
        "(clear)\n"
        "(pu) (lt 90) (fd 121)\n"
        "(rt 90) (fd 70) (rt 90) (pd)\n"
        "(define (koch len d h)\n"
        " (if (= d 0)\n"
        "  (begin (hue h) (fd len))\n"
        "  (let ((s (/ len 3)))\n"
        "   (koch s (- d 1) h) (lt 60)\n"
        "   (koch s (- d 1) (+ h 16)) (rt 120)\n"
        "   (koch s (- d 1) (+ h 32)) (lt 60)\n"
        "   (koch s (- d 1) (+ h 48)))))\n"
        "(repeat 3\n"
        " (koch 243 4 185) (rt 120))\n"
    },
    {
        "3:Sierp",
        "3. Sierpinski Triangle",
        "; Sierpinski Neon Triangle Gasket\n"
        "(clear)\n"
        "(pu) (lt 90) (fd 144)\n"
        "(lt 90) (fd 124) (lt 90) (pd)\n"
        "(define (sierp len d h)\n"
        " (if (= d 0)\n"
        "  (begin (hue h)\n"
        "   (repeat 3 (fd len) (lt 120)))\n"
        "  (let ((s (/ len 2)))\n"
        "   (sierp s (- d 1) h)\n"
        "   (pu) (fd s) (pd)\n"
        "   (sierp s (- d 1) (+ h 32))\n"
        "   (pu) (bk s) (lt 60) (fd s) (rt 60)\n"
        "   (pd) (sierp s (- d 1) (+ h 64))\n"
        "   (pu) (lt 60) (bk s) (rt 60) (pd))))\n"
        "(sierp 288 5 290)\n"
    },
    {
        "4:Spiro",
        "4. Rainbow Spirograph Star",
        "; Rainbow Golden-Angle Star Spiral\n"
        "(clear)\n"
        "(pu) (bk 2) (pd)\n"
        "(define (spiro i n)\n"
        " (if (< i n)\n"
        "  (begin\n"
        "   (hue (* i 3))\n"
        "   (fd (+ 12 (/ (* i 12) 10)))\n"
        "   (rt 137)\n"
        "   (spiro (+ i 1) n))))\n"
        "(spiro 0 210)\n"
    },
    {
        "5:Dragon",
        "5. Dragon Curve",
        "; Heighway Paper-Folding Dragon\n"
        "(clear)\n"
        "(pu) (lt 90) (fd 95)\n"
        "(rt 90) (fd 38) (rt 90) (pd)\n"
        "(define step 0)\n"
        "(define (dragon len d dir)\n"
        " (if (= d 0)\n"
        "  (begin\n"
        "   (hue (+ 180 (/ step 4)))\n"
        "   (set! step (+ step 1))\n"
        "   (fd len))\n"
        "  (begin (rt (* dir 45))\n"
        "   (dragon len (- d 1) 1)\n"
        "   (lt (* dir 90))\n"
        "   (dragon len (- d 1) -1)\n"
        "   (rt (* dir 45)))))\n"
        "(dragon 7 10 1)\n"
    },
    {
        "6:Fib",
        "6. Fibonacci Spiral",
        "; Golden-Ratio Squares & Arcs\n"
        "(clear)\n"
        "(pu) (lt 90) (fd 65)\n"
        "(lt 90) (fd 40) (rt 90) (pd)\n"
        "(define (fib n)\n"
        " (if (< n 3) 1\n"
        "  (+ (fib (- n 1)) (fib (- n 2)))))\n"
        "(define (arc r n i)\n"
        " (if (< i n)\n"
        "  (begin\n"
        "   (fd (- (/ (* (+ i 1) r 157) (* 100 n))\n"
        "          (/ (* i r 157) (* 100 n))))\n"
        "   (rt (/ 90 n)) (arc r n (+ i 1)))))\n"
        "(define (spiral k)\n"
        " (if (< k 12)\n"
        "  (let ((r (* (fib k) 2)))\n"
        "   (hue (+ 195 (* k 12)))\n"
        "   (repeat 4 (fd r) (rt 90))\n"
        "   (hue (+ 25 (* k 3)))\n"
        "   (let ((n (if (> r 23) 15\n"
        "             (if (> r 9) 9 3))))\n"
        "    (rt (/ 45 n)) (arc r n 0)\n"
        "    (lt (/ 45 n)))\n"
        "   (spiral (+ k 1)))))\n"
        "(spiral 1)\n"
    }
};

/* =========================================================================
 * Turtle Graphics State & Glowing Neon Canvas Renderer
 * ========================================================================= */

typedef struct {
    short x0;
    short y0;
    short x1;
    short y1;
    unsigned short hue;
    short hdg;
    unsigned int pad;
} TurtleSeg;

static unsigned *turtle_fb = (unsigned *)0;
static TurtleSeg *t_segs = (TurtleSeg *)0;
static int t_seg_count = 0;

/* Live turtle kinematic state (Q16 fixed-point relative to canvas center) */
static i64 t_x_fp = 0;
static i64 t_y_fp = 0;
static int t_hdg = 0;      /* 0 = North (up), 90 = East, 180 = South, 270 = West */
static int t_pen = 1;      /* 1 = down, 0 = up */
static int t_hue = 185;    /* 0..359 */

/* Animation & display options */
static int anim_drawn = 0;
static int anim_speed = 62; /* 1..100 */
static int anim_paused = 0;
static int anim_accum = 0;
static int glow_on = 1;
static int grid_on = 1;

static void turtle_reset_state(void) {
    t_x_fp = 0;
    t_y_fp = 0;
    t_hdg = 0;
    t_pen = 1;
    t_hue = 185;
}

static void turtle_clear_canvas_bg(void) {
    if (!turtle_fb) return;
    for (int i = 0; i < CANVAS_PIXELS; ++i) {
        turtle_fb[i] = COL_CANVAS_BG;
    }
    if (!grid_on) return;

    int cx = CANVAS_W / 2;
    int cy = CANVAS_H / 2;
    for (int x = cx % 32; x < CANVAS_W; x += 32) {
        unsigned col = (x == cx) ? COL_GRID_AXIS : COL_GRID_SUB;
        for (int y = 0; y < CANVAS_H; ++y) {
            turtle_fb[y * CANVAS_W + x] = col;
        }
    }
    for (int y = cy % 32; y < CANVAS_H; y += 32) {
        unsigned col = (y == cy) ? COL_GRID_AXIS : COL_GRID_SUB;
        unsigned *row = turtle_fb + y * CANVAS_W;
        for (int x = 0; x < CANVAS_W; ++x) {
            row[x] = col;
        }
    }
    /* Crisp center crosshair tick */
    for (int d = -4; d <= 4; ++d) {
        turtle_fb[cy * CANVAS_W + (cx + d)] = 0x253b60u;
        turtle_fb[(cy + d) * CANVAS_W + cx] = 0x253b60u;
    }
}

static void turtle_clear_all(void) {
    t_seg_count = 0;
    anim_drawn = 0;
    anim_accum = 0;
    turtle_reset_state();
    turtle_clear_canvas_bg();
}

static void turtle_home(void) {
    t_x_fp = 0;
    t_y_fp = 0;
    t_hdg = 0;
}

static void turtle_fd(i64 dist) {
    /* Clamp single step distance so absurd values cannot overflow Q16 */
    if (dist > 4000LL) dist = 4000LL;
    if (dist < -4000LL) dist = -4000LL;

    i64 old_x = t_x_fp;
    i64 old_y = t_y_fp;
    i64 nx = old_x + dist * vl_sin16((i64)t_hdg);
    i64 ny = old_y - dist * vl_cos16((i64)t_hdg);
    t_x_fp = nx;
    t_y_fp = ny;

    if (t_pen && t_segs && t_seg_count < TURTLE_SEG_MAX) {
        int px0 = (CANVAS_W / 2) + (int)vl_round_q16(old_x);
        int py0 = (CANVAS_H / 2) + (int)vl_round_q16(old_y);
        int px1 = (CANVAS_W / 2) + (int)vl_round_q16(nx);
        int py1 = (CANVAS_H / 2) + (int)vl_round_q16(ny);

        TurtleSeg *s = &t_segs[t_seg_count++];
        s->x0 = (short)ag_clamp(px0, -4096, 4096);
        s->y0 = (short)ag_clamp(py0, -4096, 4096);
        s->x1 = (short)ag_clamp(px1, -4096, 4096);
        s->y1 = (short)ag_clamp(py1, -4096, 4096);
        s->hue = (unsigned short)t_hue;
        s->hdg = (short)t_hdg;
        s->pad = 0u;
    }
}

static void turtle_goto(i64 x, i64 y) {
    if (x > 2000LL) x = 2000LL;
    if (x < -2000LL) x = -2000LL;
    if (y > 2000LL) y = 2000LL;
    if (y < -2000LL) y = -2000LL;

    i64 old_x = t_x_fp;
    i64 old_y = t_y_fp;
    /* Classic Logo: +Y is UP, screen +Y is DOWN */
    i64 nx = x << Q16_SHIFT;
    i64 ny = (-y) << Q16_SHIFT;
    t_x_fp = nx;
    t_y_fp = ny;

    if (t_pen && t_segs && t_seg_count < TURTLE_SEG_MAX) {
        int px0 = (CANVAS_W / 2) + (int)vl_round_q16(old_x);
        int py0 = (CANVAS_H / 2) + (int)vl_round_q16(old_y);
        int px1 = (CANVAS_W / 2) + (int)vl_round_q16(nx);
        int py1 = (CANVAS_H / 2) + (int)vl_round_q16(ny);

        TurtleSeg *s = &t_segs[t_seg_count++];
        s->x0 = (short)ag_clamp(px0, -4096, 4096);
        s->y0 = (short)ag_clamp(py0, -4096, 4096);
        s->x1 = (short)ag_clamp(px1, -4096, 4096);
        s->y1 = (short)ag_clamp(py1, -4096, 4096);
        s->hue = (unsigned short)t_hue;
        s->hdg = (short)t_hdg;
        s->pad = 0u;
    }
}

/* Saturating additive RGB blend on the 380x308 Turtle Canvas */
static inline void tbuf_add_rgb(int x, int y, int ar, int ag, int ab) {
    if ((unsigned)x >= (unsigned)CANVAS_W || (unsigned)y >= (unsigned)CANVAS_H) return;
    unsigned *p = &turtle_fb[y * CANVAS_W + x];
    unsigned dst = *p;
    int r = ((int)(dst >> 16) & 255) + ar;
    int g = ((int)(dst >> 8) & 255) + ag;
    int b = ((int)dst & 255) + ab;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    *p = ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
}

/* Max-channel luminous core pixel on Turtle Canvas */
static inline void tbuf_core_rgb(int x, int y, int cr, int cg, int cb) {
    if ((unsigned)x >= (unsigned)CANVAS_W || (unsigned)y >= (unsigned)CANVAS_H) return;
    unsigned *p = &turtle_fb[y * CANVAS_W + x];
    unsigned dst = *p;
    int dr = (int)(dst >> 16) & 255;
    int dg = (int)(dst >> 8) & 255;
    int db = (int)dst & 255;
    /* Combine max brightness with slight hot-overlap bloom */
    int r = (cr > dr ? cr : dr) + (dr >> 3);
    int g = (cg > dg ? cg : dg) + (dg >> 3);
    int b = (cb > db ? cb : db) + (db >> 3);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    *p = ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
}

/* Cohen-Sutherland integer line clipping to [0..CANVAS_W-1, 0..CANVAS_H-1] */
static int clip_outcode(int x, int y) {
    int c = 0;
    if (x < 0) c |= 1;
    else if (x >= CANVAS_W) c |= 2;
    if (y < 0) c |= 4;
    else if (y >= CANVAS_H) c |= 8;
    return c;
}

static int clip_seg(int *x0, int *y0, int *x1, int *y1) {
    int c0 = clip_outcode(*x0, *y0);
    int c1 = clip_outcode(*x1, *y1);
    for (int iter = 0; iter < 12; ++iter) {
        if ((c0 | c1) == 0) return 1;
        if ((c0 & c1) != 0) return 0;
        int out = c0 ? c0 : c1;
        int nx = 0, ny = 0;
        int dx = *x1 - *x0;
        int dy = *y1 - *y0;
        if (out & 8) {
            ny = CANVAS_H - 1;
            nx = (dy != 0) ? (*x0 + (dx * (ny - *y0)) / dy) : *x0;
        } else if (out & 4) {
            ny = 0;
            nx = (dy != 0) ? (*x0 + (dx * (ny - *y0)) / dy) : *x0;
        } else if (out & 2) {
            nx = CANVAS_W - 1;
            ny = (dx != 0) ? (*y0 + (dy * (nx - *x0)) / dx) : *y0;
        } else {
            nx = 0;
            ny = (dx != 0) ? (*y0 + (dy * (nx - *x0)) / dx) : *y0;
        }
        if (out == c0) {
            *x0 = nx; *y0 = ny;
            c0 = clip_outcode(*x0, *y0);
        } else {
            *x1 = nx; *y1 = ny;
            c1 = clip_outcode(*x1, *y1);
        }
    }
    return ((c0 | c1) == 0);
}

static void raster_turtle_seg(const TurtleSeg *seg) {
    if (!turtle_fb) return;
    int x0 = (int)seg->x0;
    int y0 = (int)seg->y0;
    int x1 = (int)seg->x1;
    int y1 = (int)seg->y1;
    if (!clip_seg(&x0, &y0, &x1, &y1)) return;

    unsigned neon = ag_hsv((int)seg->hue, 225, 255);
    unsigned hot  = ag_blend(neon, 0xffffffu, 96);

    int hr = (int)(hot >> 16) & 255;
    int hg = (int)(hot >> 8) & 255;
    int hb = (int)hot & 255;

    int nr = (int)(neon >> 16) & 255;
    int ng = (int)(neon >> 8) & 255;
    int nb = (int)neon & 255;

    int r1 = nr / 4, g1 = ng / 4, b1 = nb / 4;
    int r2 = nr / 9, g2 = ng / 9, b2 = nb / 9;

    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;

    for (;;) {
        if (glow_on) {
            /* Outer diagonal glow */
            tbuf_add_rgb(x0 - 1, y0 - 1, r2, g2, b2);
            tbuf_add_rgb(x0 + 1, y0 - 1, r2, g2, b2);
            tbuf_add_rgb(x0 - 1, y0 + 1, r2, g2, b2);
            tbuf_add_rgb(x0 + 1, y0 + 1, r2, g2, b2);
            /* Cardinal inner glow */
            tbuf_add_rgb(x0 - 1, y0, r1, g1, b1);
            tbuf_add_rgb(x0 + 1, y0, r1, g1, b1);
            tbuf_add_rgb(x0, y0 - 1, r1, g1, b1);
            tbuf_add_rgb(x0, y0 + 1, r1, g1, b1);
            /* Crisp hot core */
            tbuf_core_rgb(x0, y0, hr, hg, hb);
        } else {
            if ((unsigned)x0 < (unsigned)CANVAS_W && (unsigned)y0 < (unsigned)CANVAS_H) {
                turtle_fb[y0 * CANVAS_W + x0] = neon;
            }
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void rerender_turtle_up_to(int count) {
    if (count < 0) count = 0;
    if (count > t_seg_count) count = t_seg_count;
    turtle_clear_canvas_bg();
    for (int i = 0; i < count; ++i) {
        raster_turtle_seg(&t_segs[i]);
    }
    anim_drawn = count;
}

static void advance_turtle_anim_to(int target) {
    if (target > t_seg_count) target = t_seg_count;
    if (target < anim_drawn) {
        rerender_turtle_up_to(target);
        return;
    }
    while (anim_drawn < target) {
        raster_turtle_seg(&t_segs[anim_drawn]);
        ++anim_drawn;
    }
}

/* =========================================================================
 * Lisp/Scheme Interpreter: Symbols, AST Nodes, Values, Lexical Environments
 * ========================================================================= */

enum ExprType {
    EXPR_NIL = 0,
    EXPR_INT,
    EXPR_BOOL,
    EXPR_SYM,
    EXPR_PAIR
};

typedef struct {
    int type;
    int a;       /* EXPR_SYM: sym_id, EXPR_BOOL: 0/1, EXPR_PAIR: car */
    i64 i;       /* EXPR_INT: 64-bit value, EXPR_PAIR: cdr in low 32 bits */
} Expr;

enum ValType {
    VAL_NIL = 0,
    VAL_INT,
    VAL_BOOL,
    VAL_BUILTIN,
    VAL_CLOSURE
};

typedef struct {
    int type;
    int id;      /* VAL_BUILTIN: builtin id, VAL_CLOSURE: closure index, VAL_BOOL: 0/1 */
    i64 i;       /* VAL_INT: 64-bit integer value */
} Val;

typedef struct {
    int params;  /* AST list of parameter symbol Exprs */
    int body;    /* AST list of body expressions */
    int env;     /* captured lexical EnvFrame index (-1 = global) */
    int arity;   /* parameter count */
} Closure;

typedef struct {
    int parent;     /* parent EnvFrame index (-1 = global) */
    int first_bind; /* head of EnvBind linked list (-1 = none) */
    int pad;
} EnvFrame;

typedef struct {
    int sym;
    int next;
    Val val;
} EnvBind;

typedef struct {
    int defined;
    int pad;
    Val val;
} GlobalSlot;

/* Built-in function IDs */
enum BuiltinId {
    BI_ADD = 0,
    BI_SUB,
    BI_MUL,
    BI_DIV,
    BI_MOD,
    BI_LT,
    BI_GT,
    BI_EQ,
    BI_LE,
    BI_GE,
    BI_NE,
    BI_NOT,
    BI_ABS,
    BI_SIN,
    BI_COS,
    BI_MIN,
    BI_MAX,
    BI_SQRT,
    /* Turtle graphics primitives */
    BI_FD,
    BI_BK,
    BI_RT,
    BI_LT_TURN,
    BI_PU,
    BI_PD,
    BI_HOME,
    BI_HUE,
    BI_CLEAR,
    BI_GOTO,
    BI_SETH,
    BI_COUNT
};

/* Symbol table & pre-interned special form IDs */
static char sym_names[SYM_MAX][SYM_NAME_MAX];
static int sym_count = 0;

static int SYM_DEFINE, SYM_FN, SYM_LAMBDA, SYM_LET, SYM_LETSTAR;
static int SYM_IF, SYM_COND, SYM_ELSE, SYM_BEGIN, SYM_REPEAT;
static int SYM_SET, SYM_AND, SYM_OR;

/* Dynamically allocated interpreter pools */
static Expr *expr_pool = (Expr *)0;
static int expr_top = 0;

static EnvFrame *env_frames = (EnvFrame *)0;
static int env_frame_top = 0;

static EnvBind *env_binds = (EnvBind *)0;
static int env_bind_top = 0;

static Closure *closures = (Closure *)0;
static int closure_top = 0;

static GlobalSlot globals[SYM_MAX];

/* Evaluator execution & error state */
static int eval_steps = 0;
static int eval_err = 0;
static char eval_err_msg[64];

static inline Val val_nil(void) {
    Val v; v.type = VAL_NIL; v.id = 0; v.i = 0; return v;
}

static inline Val val_int(i64 x) {
    Val v; v.type = VAL_INT; v.id = 0; v.i = x; return v;
}

static inline Val val_bool(int b) {
    Val v; v.type = VAL_BOOL; v.id = b ? 1 : 0; v.i = b ? 1 : 0; return v;
}

static inline Val val_builtin(int bid) {
    Val v; v.type = VAL_BUILTIN; v.id = bid; v.i = 0; return v;
}

static inline Val val_closure(int cid) {
    Val v; v.type = VAL_CLOSURE; v.id = cid; v.i = 0; return v;
}

static inline int val_truthy(Val v) {
    if (v.type == VAL_NIL) return 0;
    if (v.type == VAL_BOOL) return v.id != 0;
    if (v.type == VAL_INT) return v.i != 0;
    return 1;
}

static void set_eval_err(const char *msg) {
    if (!eval_err) {
        eval_err = 1;
        ag_scpy(eval_err_msg, msg, (int)sizeof(eval_err_msg));
    }
}

static void set_eval_err_sym(const char *prefix, int sym) {
    if (!eval_err) {
        eval_err = 1;
        ag_scpy(eval_err_msg, prefix, (int)sizeof(eval_err_msg));
        if (sym >= 0 && sym < sym_count) {
            str_cat(eval_err_msg, (int)sizeof(eval_err_msg), sym_names[sym]);
        }
    }
}

static int intern_sym_n(const char *s, int len) {
    if (len <= 0) return -1;
    if (len >= SYM_NAME_MAX) len = SYM_NAME_MAX - 1;
    for (int i = 0; i < sym_count; ++i) {
        int j = 0;
        while (j < len && sym_names[i][j] == s[j]) ++j;
        if (j == len && sym_names[i][j] == 0) return i;
    }
    if (sym_count >= SYM_MAX) {
        set_eval_err("symbol table full");
        return -1;
    }
    int id = sym_count++;
    for (int j = 0; j < len; ++j) sym_names[id][j] = s[j];
    sym_names[id][len] = 0;
    return id;
}

static int intern_sym(const char *s) {
    return intern_sym_n(s, ag_slen(s));
}

static void bind_global(const char *name, Val v) {
    int id = intern_sym(name);
    if (id >= 0 && id < SYM_MAX) {
        globals[id].defined = 1;
        globals[id].val = v;
    }
}

static void lisp_init_runtime(void) {
    sym_count = 0;
    expr_top = 0;
    env_frame_top = 0;
    env_bind_top = 0;
    closure_top = 0;
    eval_steps = 0;
    eval_err = 0;
    eval_err_msg[0] = 0;

    for (int i = 0; i < SYM_MAX; ++i) {
        globals[i].defined = 0;
        globals[i].pad = 0;
        globals[i].val = val_nil();
    }

    /* Pre-intern special forms */
    SYM_DEFINE  = intern_sym("define");
    SYM_FN      = intern_sym("fn");
    SYM_LAMBDA  = intern_sym("lambda");
    SYM_LET     = intern_sym("let");
    SYM_LETSTAR = intern_sym("let*");
    SYM_IF      = intern_sym("if");
    SYM_COND    = intern_sym("cond");
    SYM_ELSE    = intern_sym("else");
    SYM_BEGIN   = intern_sym("begin");
    SYM_REPEAT  = intern_sym("repeat");
    SYM_SET     = intern_sym("set!");
    SYM_AND     = intern_sym("and");
    SYM_OR      = intern_sym("or");

    /* Constants */
    bind_global("true",  val_bool(1));
    bind_global("false", val_bool(0));
    bind_global("nil",   val_nil());

    /* Math & Logic primitives */
    bind_global("+",    val_builtin(BI_ADD));
    bind_global("-",    val_builtin(BI_SUB));
    bind_global("*",    val_builtin(BI_MUL));
    bind_global("/",    val_builtin(BI_DIV));
    bind_global("%",    val_builtin(BI_MOD));
    bind_global("mod",  val_builtin(BI_MOD));
    bind_global("<",    val_builtin(BI_LT));
    bind_global(">",    val_builtin(BI_GT));
    bind_global("=",    val_builtin(BI_EQ));
    bind_global("<=",   val_builtin(BI_LE));
    bind_global(">=",   val_builtin(BI_GE));
    bind_global("!=",   val_builtin(BI_NE));
    bind_global("not",  val_builtin(BI_NOT));
    bind_global("abs",  val_builtin(BI_ABS));
    bind_global("sin",  val_builtin(BI_SIN));
    bind_global("cos",  val_builtin(BI_COS));
    bind_global("min",  val_builtin(BI_MIN));
    bind_global("max",  val_builtin(BI_MAX));
    bind_global("sqrt", val_builtin(BI_SQRT));

    /* Turtle graphics primitives & Logo aliases */
    bind_global("fd",      val_builtin(BI_FD));
    bind_global("forward", val_builtin(BI_FD));
    bind_global("bk",      val_builtin(BI_BK));
    bind_global("back",    val_builtin(BI_BK));
    bind_global("rt",      val_builtin(BI_RT));
    bind_global("right",   val_builtin(BI_RT));
    bind_global("lt",      val_builtin(BI_LT_TURN));
    bind_global("left",    val_builtin(BI_LT_TURN));
    bind_global("pu",      val_builtin(BI_PU));
    bind_global("penup",   val_builtin(BI_PU));
    bind_global("pd",      val_builtin(BI_PD));
    bind_global("pendown", val_builtin(BI_PD));
    bind_global("home",    val_builtin(BI_HOME));
    bind_global("hue",     val_builtin(BI_HUE));
    bind_global("clear",   val_builtin(BI_CLEAR));
    bind_global("cs",      val_builtin(BI_CLEAR));
    bind_global("goto",    val_builtin(BI_GOTO));
    bind_global("setxy",   val_builtin(BI_GOTO));
    bind_global("seth",    val_builtin(BI_SETH));
}

/* =========================================================================
 * AST Allocation & S-Expression Parser
 * ========================================================================= */

static int expr_alloc(int type, int a, i64 i) {
    if (!expr_pool || expr_top >= EXPR_POOL_MAX) {
        set_eval_err("AST memory full");
        return -1;
    }
    int idx = expr_top++;
    expr_pool[idx].type = type;
    expr_pool[idx].a = a;
    expr_pool[idx].i = i;
    return idx;
}

static inline int expr_car(int e) {
    return (e >= 0 && expr_pool[e].type == EXPR_PAIR) ? expr_pool[e].a : -1;
}

static inline int expr_cdr(int e) {
    return (e >= 0 && expr_pool[e].type == EXPR_PAIR) ? (int)expr_pool[e].i : -1;
}

typedef struct {
    const char *s;
    int pos;
    int depth;
} Parser;

static int is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int is_delim(char c) {
    return c == 0 || is_ws(c) || c == '(' || c == ')' || c == ';';
}

static void skip_ws_and_comments(Parser *p) {
    for (;;) {
        while (is_ws(p->s[p->pos])) ++p->pos;
        if (p->s[p->pos] == ';') {
            while (p->s[p->pos] && p->s[p->pos] != '\n') ++p->pos;
        } else {
            break;
        }
    }
}

static int parse_expr(Parser *p) {
    skip_ws_and_comments(p);
    char c = p->s[p->pos];
    if (c == 0) return -1;

    if (c == ')') {
        set_eval_err("unexpected ')'");
        return -1;
    }

    if (c == '(') {
        if (p->depth >= MAX_PARSE_DEPTH) {
            set_eval_err("nesting too deep");
            return -1;
        }
        ++p->pos;
        ++p->depth;

        int head = -1;
        int tail = -1;
        for (;;) {
            skip_ws_and_comments(p);
            if (p->s[p->pos] == 0) {
                set_eval_err("unclosed '('");
                --p->depth;
                return -1;
            }
            if (p->s[p->pos] == ')') {
                ++p->pos;
                break;
            }
            int item = parse_expr(p);
            if (eval_err || item < 0) {
                --p->depth;
                return -1;
            }
            int cell = expr_alloc(EXPR_PAIR, item, -1);
            if (cell < 0) {
                --p->depth;
                return -1;
            }
            if (head < 0) head = cell;
            else expr_pool[tail].i = (i64)cell;
            tail = cell;
        }
        --p->depth;
        if (head < 0) return expr_alloc(EXPR_NIL, 0, 0);
        return head;
    }

    /* Atom: number, #t/#f, or symbol */
    int start = p->pos;
    while (!is_delim(p->s[p->pos])) ++p->pos;
    int len = p->pos - start;
    const char *tok = p->s + start;

    /* Booleans #t / #f */
    if (len == 2 && tok[0] == '#') {
        if (tok[1] == 't' || tok[1] == 'T') return expr_alloc(EXPR_BOOL, 1, 0);
        if (tok[1] == 'f' || tok[1] == 'F') return expr_alloc(EXPR_BOOL, 0, 0);
    }

    /* Integer literal (optional leading + or - followed strictly by digits) */
    int idx = 0;
    int neg = 0;
    if ((tok[0] == '-' || tok[0] == '+') && len > 1) {
        neg = (tok[0] == '-');
        idx = 1;
    }
    int all_digits = (idx < len);
    for (int k = idx; k < len; ++k) {
        if (tok[k] < '0' || tok[k] > '9') { all_digits = 0; break; }
    }
    if (all_digits) {
        u64 val = 0;
        for (int k = idx; k < len; ++k) {
            val = val * 10ULL + (u64)(tok[k] - '0');
        }
        i64 sv = neg ? -(i64)val : (i64)val;
        return expr_alloc(EXPR_INT, 0, sv);
    }

    int sym = intern_sym_n(tok, len);
    if (sym < 0) return -1;
    return expr_alloc(EXPR_SYM, sym, 0);
}

/* =========================================================================
 * Lexical Environment Frames & Evaluator
 * ========================================================================= */

static int env_new_frame(int parent) {
    if (!env_frames || env_frame_top >= ENV_FRAME_MAX) {
        set_eval_err("env frame pool full");
        return -1;
    }
    int f = env_frame_top++;
    env_frames[f].parent = parent;
    env_frames[f].first_bind = -1;
    env_frames[f].pad = 0;
    return f;
}

static void env_define_in(int frame, int sym, Val v) {
    if (sym < 0 || sym >= SYM_MAX) {
        set_eval_err("invalid symbol");
        return;
    }
    if (frame < 0) {
        globals[sym].defined = 1;
        globals[sym].val = v;
        return;
    }
    /* Update existing binding in the same local frame if present */
    int b = env_frames[frame].first_bind;
    while (b >= 0) {
        if (env_binds[b].sym == sym) {
            env_binds[b].val = v;
            return;
        }
        b = env_binds[b].next;
    }
    if (!env_binds || env_bind_top >= ENV_BIND_MAX) {
        set_eval_err("env binding pool full");
        return;
    }
    int nb = env_bind_top++;
    env_binds[nb].sym = sym;
    env_binds[nb].val = v;
    env_binds[nb].next = env_frames[frame].first_bind;
    env_frames[frame].first_bind = nb;
}

static Val env_lookup(int frame, int sym) {
    int f = frame;
    while (f >= 0) {
        int b = env_frames[f].first_bind;
        while (b >= 0) {
            if (env_binds[b].sym == sym) return env_binds[b].val;
            b = env_binds[b].next;
        }
        f = env_frames[f].parent;
    }
    if (sym >= 0 && sym < SYM_MAX && globals[sym].defined) {
        return globals[sym].val;
    }
    set_eval_err_sym("unbound: ", sym);
    return val_nil();
}

static void env_set(int frame, int sym, Val v) {
    int f = frame;
    while (f >= 0) {
        int b = env_frames[f].first_bind;
        while (b >= 0) {
            if (env_binds[b].sym == sym) {
                env_binds[b].val = v;
                return;
            }
            b = env_binds[b].next;
        }
        f = env_frames[f].parent;
    }
    if (sym >= 0 && sym < SYM_MAX && globals[sym].defined) {
        globals[sym].val = v;
        return;
    }
    set_eval_err_sym("set! unbound: ", sym);
}

static i64 expect_int(Val v, const char *op) {
    if (v.type == VAL_INT) return v.i;
    if (v.type == VAL_BOOL) return v.id ? 1LL : 0LL;
    char msg[64];
    ag_scpy(msg, "expected int in ", (int)sizeof(msg));
    str_cat(msg, (int)sizeof(msg), op);
    set_eval_err(msg);
    return 0;
}

static Val apply_builtin(int bid, Val *args, int argc) {
    switch (bid) {
    case BI_ADD: {
        i64 sum = 0;
        for (int i = 0; i < argc; ++i) sum += expect_int(args[i], "+");
        return val_int(sum);
    }
    case BI_SUB: {
        if (argc < 1) { set_eval_err("- needs >=1 arg"); return val_nil(); }
        i64 acc = expect_int(args[0], "-");
        if (argc == 1) return val_int(-acc);
        for (int i = 1; i < argc; ++i) acc -= expect_int(args[i], "-");
        return val_int(acc);
    }
    case BI_MUL: {
        i64 prod = 1;
        for (int i = 0; i < argc; ++i) prod *= expect_int(args[i], "*");
        return val_int(prod);
    }
    case BI_DIV: {
        if (argc < 2) { set_eval_err("/ needs >=2 args"); return val_nil(); }
        i64 acc = expect_int(args[0], "/");
        for (int i = 1; i < argc; ++i) {
            i64 d = expect_int(args[i], "/");
            if (d == 0) { set_eval_err("division by zero"); return val_nil(); }
            acc /= d;
        }
        return val_int(acc);
    }
    case BI_MOD: {
        if (argc != 2) { set_eval_err("% needs 2 args"); return val_nil(); }
        i64 a = expect_int(args[0], "%");
        i64 b = expect_int(args[1], "%");
        if (b == 0) { set_eval_err("modulo by zero"); return val_nil(); }
        return val_int(a % b);
    }
    case BI_LT:
    case BI_GT:
    case BI_EQ:
    case BI_LE:
    case BI_GE:
    case BI_NE: {
        if (argc < 2) { set_eval_err("cmp needs >=2 args"); return val_nil(); }
        int ok = 1;
        for (int i = 0; i + 1 < argc; ++i) {
            i64 a = expect_int(args[i], "cmp");
            i64 b = expect_int(args[i + 1], "cmp");
            if (eval_err) return val_nil();
            if (bid == BI_LT && !(a < b)) ok = 0;
            else if (bid == BI_GT && !(a > b)) ok = 0;
            else if (bid == BI_EQ && !(a == b)) ok = 0;
            else if (bid == BI_LE && !(a <= b)) ok = 0;
            else if (bid == BI_GE && !(a >= b)) ok = 0;
            else if (bid == BI_NE && !(a != b)) ok = 0;
        }
        return val_bool(ok);
    }
    case BI_NOT:
        if (argc != 1) { set_eval_err("not needs 1 arg"); return val_nil(); }
        return val_bool(!val_truthy(args[0]));
    case BI_ABS: {
        if (argc != 1) { set_eval_err("abs needs 1 arg"); return val_nil(); }
        i64 v = expect_int(args[0], "abs");
        return val_int(v < 0 ? -v : v);
    }
    case BI_SIN: {
        if (argc != 1) { set_eval_err("sin needs 1 arg"); return val_nil(); }
        return val_int(vl_sin_milli(expect_int(args[0], "sin")));
    }
    case BI_COS: {
        if (argc != 1) { set_eval_err("cos needs 1 arg"); return val_nil(); }
        return val_int(vl_cos_milli(expect_int(args[0], "cos")));
    }
    case BI_MIN: {
        if (argc < 1) { set_eval_err("min needs >=1 arg"); return val_nil(); }
        i64 best = expect_int(args[0], "min");
        for (int i = 1; i < argc; ++i) {
            i64 v = expect_int(args[i], "min");
            if (v < best) best = v;
        }
        return val_int(best);
    }
    case BI_MAX: {
        if (argc < 1) { set_eval_err("max needs >=1 arg"); return val_nil(); }
        i64 best = expect_int(args[0], "max");
        for (int i = 1; i < argc; ++i) {
            i64 v = expect_int(args[i], "max");
            if (v > best) best = v;
        }
        return val_int(best);
    }
    case BI_SQRT: {
        if (argc != 1) { set_eval_err("sqrt needs 1 arg"); return val_nil(); }
        i64 v = expect_int(args[0], "sqrt");
        if (v < 0) { set_eval_err("sqrt of negative"); return val_nil(); }
        return val_int((i64)ag_isqrt((unsigned)v));
    }

    /* Turtle Graphics Primitives */
    case BI_FD: {
        if (argc != 1) { set_eval_err("fd needs 1 arg"); return val_nil(); }
        i64 n = expect_int(args[0], "fd");
        if (!eval_err) turtle_fd(n);
        return val_int(n);
    }
    case BI_BK: {
        if (argc != 1) { set_eval_err("bk needs 1 arg"); return val_nil(); }
        i64 n = expect_int(args[0], "bk");
        if (!eval_err) turtle_fd(-n);
        return val_int(n);
    }
    case BI_RT: {
        if (argc != 1) { set_eval_err("rt needs 1 arg"); return val_nil(); }
        i64 d = expect_int(args[0], "rt");
        if (!eval_err) t_hdg = vl_norm_deg((i64)t_hdg + d);
        return val_int((i64)t_hdg);
    }
    case BI_LT_TURN: {
        if (argc != 1) { set_eval_err("lt needs 1 arg"); return val_nil(); }
        i64 d = expect_int(args[0], "lt");
        if (!eval_err) t_hdg = vl_norm_deg((i64)t_hdg - d);
        return val_int((i64)t_hdg);
    }
    case BI_PU:
        t_pen = 0;
        return val_int(0);
    case BI_PD:
        t_pen = 1;
        return val_int(1);
    case BI_HOME:
        turtle_home();
        return val_int(0);
    case BI_HUE: {
        if (argc == 0) return val_int((i64)t_hue);
        if (argc != 1) { set_eval_err("hue needs 0 or 1 arg"); return val_nil(); }
        i64 h = expect_int(args[0], "hue");
        if (!eval_err) t_hue = vl_norm_deg(h);
        return val_int((i64)t_hue);
    }
    case BI_CLEAR:
        turtle_clear_all();
        return val_int(0);
    case BI_GOTO: {
        if (argc != 2) { set_eval_err("goto needs 2 args"); return val_nil(); }
        i64 x = expect_int(args[0], "goto");
        i64 y = expect_int(args[1], "goto");
        if (!eval_err) turtle_goto(x, y);
        return val_int(0);
    }
    case BI_SETH: {
        if (argc != 1) { set_eval_err("seth needs 1 arg"); return val_nil(); }
        i64 d = expect_int(args[0], "seth");
        if (!eval_err) t_hdg = vl_norm_deg(d);
        return val_int((i64)t_hdg);
    }
    default:
        set_eval_err("unknown builtin");
        return val_nil();
    }
}

static int make_closure(int params_list, int body_list, int env) {
    if (!closures || closure_top >= CLOSURE_MAX) {
        set_eval_err("closure pool full");
        return -1;
    }
    int arity = 0;
    int cur = params_list;
    if (cur >= 0 && expr_pool[cur].type != EXPR_NIL) {
        while (cur >= 0) {
            int p = expr_car(cur);
            if (p < 0 || expr_pool[p].type != EXPR_SYM) {
                set_eval_err("param must be symbol");
                return -1;
            }
            ++arity;
            if (arity > MAX_CALL_ARGS) {
                set_eval_err("too many params");
                return -1;
            }
            cur = expr_cdr(cur);
        }
    }
    int cid = closure_top++;
    closures[cid].params = params_list;
    closures[cid].body = body_list;
    closures[cid].env = env;
    closures[cid].arity = arity;
    return cid;
}

static Val eval_expr(int expr, int env, int depth) {
    if (eval_err) return val_nil();
    if (depth > MAX_RECURSION_DEPTH) {
        set_eval_err("max recursion depth");
        return val_nil();
    }

    /* Region-based local frame reclamation: if no closure is allocated during
     * this call, any local EnvFrame/EnvBind created inside cannot escape! */
    int saved_frame_top = env_frame_top;
    int saved_bind_top  = env_bind_top;
    int saved_clos_top  = closure_top;

    Val result = val_nil();

    for (;;) {
        if (eval_err) { result = val_nil(); break; }
        if (++eval_steps > MAX_EVAL_STEPS) {
            set_eval_err("step limit exceeded");
            result = val_nil();
            break;
        }
        if (expr < 0) { result = val_nil(); break; }

        int etype = expr_pool[expr].type;
        if (etype == EXPR_NIL)  { result = val_nil(); break; }
        if (etype == EXPR_INT)  { result = val_int(expr_pool[expr].i); break; }
        if (etype == EXPR_BOOL) { result = val_bool(expr_pool[expr].a); break; }
        if (etype == EXPR_SYM)  { result = env_lookup(env, expr_pool[expr].a); break; }

        /* Non-empty list form: (head arg1 arg2 ...) */
        int head = expr_car(expr);
        int rest = expr_cdr(expr);

        if (head >= 0 && expr_pool[head].type == EXPR_SYM) {
            int hsym = expr_pool[head].a;

            /* (define name val) or (define (name p1 p2...) body...) */
            if (hsym == SYM_DEFINE) {
                int target = expr_car(rest);
                int tail = expr_cdr(rest);
                if (target < 0) { set_eval_err("bad define"); break; }
                if (expr_pool[target].type == EXPR_SYM) {
                    int val_e = expr_car(tail);
                    Val v = eval_expr(val_e, env, depth + 1);
                    if (!eval_err) env_define_in(env, expr_pool[target].a, v);
                    result = v;
                    break;
                } else if (expr_pool[target].type == EXPR_PAIR) {
                    int fname = expr_car(target);
                    int params = expr_cdr(target);
                    if (fname < 0 || expr_pool[fname].type != EXPR_SYM) {
                        set_eval_err("define fn name must be sym");
                        break;
                    }
                    int cid = make_closure(params, tail, env);
                    if (cid >= 0) {
                        Val cv = val_closure(cid);
                        env_define_in(env, expr_pool[fname].a, cv);
                        result = cv;
                    }
                    break;
                }
                set_eval_err("invalid define form");
                break;
            }

            /* (fn (p...) body...) or (lambda (p...) body...) */
            if (hsym == SYM_FN || hsym == SYM_LAMBDA) {
                int params = expr_car(rest);
                int body = expr_cdr(rest);
                if (params < 0) { set_eval_err("lambda needs params"); break; }
                if (expr_pool[params].type != EXPR_NIL && expr_pool[params].type != EXPR_PAIR) {
                    set_eval_err("params must be list");
                    break;
                }
                int cid = make_closure(params, body, env);
                if (cid >= 0) result = val_closure(cid);
                break;
            }

            /* (let ((x e1) (y e2)...) body...) and (let* ...) */
            if (hsym == SYM_LET || hsym == SYM_LETSTAR) {
                int binds = expr_car(rest);
                int body = expr_cdr(rest);
                if (binds < 0) { set_eval_err("bad let"); break; }
                int new_env = env_new_frame(env);
                if (new_env < 0) break;

                if (hsym == SYM_LET) {
                    int syms[MAX_CALL_ARGS];
                    Val vals[MAX_CALL_ARGS];
                    int nb = 0;
                    int cur = (expr_pool[binds].type == EXPR_NIL) ? -1 : binds;
                    while (cur >= 0) {
                        int pair = expr_car(cur);
                        int vsym = expr_car(pair);
                        int vexp = expr_car(expr_cdr(pair));
                        if (vsym < 0 || expr_pool[vsym].type != EXPR_SYM || vexp < 0) {
                            set_eval_err("bad let binding");
                            break;
                        }
                        if (nb >= MAX_CALL_ARGS) {
                            set_eval_err("too many let bindings");
                            break;
                        }
                        syms[nb] = expr_pool[vsym].a;
                        vals[nb] = eval_expr(vexp, env, depth + 1);
                        if (eval_err) break;
                        ++nb;
                        cur = expr_cdr(cur);
                    }
                    if (eval_err) break;
                    for (int i = 0; i < nb; ++i) {
                        env_define_in(new_env, syms[i], vals[i]);
                    }
                } else {
                    /* let*: sequential binding */
                    int cur = (expr_pool[binds].type == EXPR_NIL) ? -1 : binds;
                    while (cur >= 0) {
                        int pair = expr_car(cur);
                        int vsym = expr_car(pair);
                        int vexp = expr_car(expr_cdr(pair));
                        if (vsym < 0 || expr_pool[vsym].type != EXPR_SYM || vexp < 0) {
                            set_eval_err("bad let* binding");
                            break;
                        }
                        Val v = eval_expr(vexp, new_env, depth + 1);
                        if (eval_err) break;
                        env_define_in(new_env, expr_pool[vsym].a, v);
                        cur = expr_cdr(cur);
                    }
                    if (eval_err) break;
                }

                if (body < 0) { result = val_nil(); break; }
                while (expr_cdr(body) >= 0) {
                    eval_expr(expr_car(body), new_env, depth + 1);
                    if (eval_err) break;
                    body = expr_cdr(body);
                }
                if (eval_err) break;
                env = new_env;
                expr = expr_car(body);
                continue; /* Tail call */
            }

            /* (if cond then [else]) */
            if (hsym == SYM_IF) {
                int cond_e = expr_car(rest);
                int r1 = expr_cdr(rest);
                int then_e = expr_car(r1);
                int r2 = expr_cdr(r1);
                int else_e = (r2 >= 0) ? expr_car(r2) : -1;
                if (cond_e < 0 || then_e < 0) { set_eval_err("bad if"); break; }
                Val cv = eval_expr(cond_e, env, depth + 1);
                if (eval_err) break;
                if (val_truthy(cv)) {
                    expr = then_e;
                    continue; /* Tail call */
                }
                if (else_e >= 0) {
                    expr = else_e;
                    continue; /* Tail call */
                }
                result = val_nil();
                break;
            }

            /* (cond (test body...) ... (else body...)) */
            if (hsym == SYM_COND) {
                int cur = rest;
                int matched = 0;
                while (cur >= 0) {
                    int clause = expr_car(cur);
                    int test_e = expr_car(clause);
                    int body = expr_cdr(clause);
                    int take = 0;
                    if (test_e >= 0 && expr_pool[test_e].type == EXPR_SYM &&
                        expr_pool[test_e].a == SYM_ELSE) {
                        take = 1;
                    } else {
                        Val tv = eval_expr(test_e, env, depth + 1);
                        if (eval_err) break;
                        take = val_truthy(tv);
                    }
                    if (take) {
                        matched = 1;
                        if (body < 0) { result = val_bool(1); break; }
                        while (expr_cdr(body) >= 0) {
                            eval_expr(expr_car(body), env, depth + 1);
                            if (eval_err) break;
                            body = expr_cdr(body);
                        }
                        if (!eval_err) {
                            expr = expr_car(body);
                            matched = 2; /* tail jump */
                        }
                        break;
                    }
                    cur = expr_cdr(cur);
                }
                if (matched == 2) continue;
                if (!matched) result = val_nil();
                break;
            }

            /* (begin e1 e2 ... en) */
            if (hsym == SYM_BEGIN) {
                if (rest < 0) { result = val_nil(); break; }
                while (expr_cdr(rest) >= 0) {
                    eval_expr(expr_car(rest), env, depth + 1);
                    if (eval_err) break;
                    rest = expr_cdr(rest);
                }
                if (eval_err) break;
                expr = expr_car(rest);
                continue; /* Tail call */
            }

            /* (repeat count body1 body2 ...) */
            if (hsym == SYM_REPEAT) {
                int cnt_e = expr_car(rest);
                int body = expr_cdr(rest);
                if (cnt_e < 0) { set_eval_err("bad repeat"); break; }
                Val cv = eval_expr(cnt_e, env, depth + 1);
                if (eval_err) break;
                i64 n = expect_int(cv, "repeat");
                if (eval_err) break;
                Val last = val_nil();
                for (i64 k = 0; k < n; ++k) {
                    if (++eval_steps > MAX_EVAL_STEPS) {
                        set_eval_err("step limit exceeded");
                        break;
                    }
                    int cur = body;
                    while (cur >= 0) {
                        last = eval_expr(expr_car(cur), env, depth + 1);
                        if (eval_err) break;
                        cur = expr_cdr(cur);
                    }
                    if (eval_err) break;
                }
                result = last;
                break;
            }

            /* (set! sym val) */
            if (hsym == SYM_SET) {
                int sym_e = expr_car(rest);
                int val_e = expr_car(expr_cdr(rest));
                if (sym_e < 0 || expr_pool[sym_e].type != EXPR_SYM || val_e < 0) {
                    set_eval_err("bad set!");
                    break;
                }
                Val v = eval_expr(val_e, env, depth + 1);
                if (!eval_err) env_set(env, expr_pool[sym_e].a, v);
                result = v;
                break;
            }

            /* (and e1 e2 ...) short-circuit */
            if (hsym == SYM_AND) {
                if (rest < 0) { result = val_bool(1); break; }
                while (expr_cdr(rest) >= 0) {
                    Val v = eval_expr(expr_car(rest), env, depth + 1);
                    if (eval_err) break;
                    if (!val_truthy(v)) { result = v; rest = -1; break; }
                    rest = expr_cdr(rest);
                }
                if (eval_err || rest < 0) break;
                expr = expr_car(rest);
                continue;
            }

            /* (or e1 e2 ...) short-circuit */
            if (hsym == SYM_OR) {
                if (rest < 0) { result = val_bool(0); break; }
                while (expr_cdr(rest) >= 0) {
                    Val v = eval_expr(expr_car(rest), env, depth + 1);
                    if (eval_err) break;
                    if (val_truthy(v)) { result = v; rest = -1; break; }
                    rest = expr_cdr(rest);
                }
                if (eval_err || rest < 0) break;
                expr = expr_car(rest);
                continue;
            }
        }

        /* Function application: evaluate operator & arguments */
        Val fn_val = eval_expr(head, env, depth + 1);
        if (eval_err) break;

        Val args[MAX_CALL_ARGS];
        int argc = 0;
        int cur = rest;
        while (cur >= 0) {
            if (argc >= MAX_CALL_ARGS) {
                set_eval_err("too many arguments");
                break;
            }
            args[argc++] = eval_expr(expr_car(cur), env, depth + 1);
            if (eval_err) break;
            cur = expr_cdr(cur);
        }
        if (eval_err) break;

        if (fn_val.type == VAL_BUILTIN) {
            result = apply_builtin(fn_val.id, args, argc);
            break;
        }

        if (fn_val.type == VAL_CLOSURE) {
            if (fn_val.id < 0 || fn_val.id >= closure_top) {
                set_eval_err("invalid closure");
                break;
            }
            Closure *cl = &closures[fn_val.id];
            if (argc != cl->arity) {
                set_eval_err("wrong argument count");
                break;
            }
            int call_env = env_new_frame(cl->env);
            if (call_env < 0) break;
            int pcur = (cl->params >= 0 && expr_pool[cl->params].type != EXPR_NIL)
                       ? cl->params : -1;
            for (int i = 0; i < argc && pcur >= 0; ++i) {
                int psym = expr_pool[expr_car(pcur)].a;
                env_define_in(call_env, psym, args[i]);
                pcur = expr_cdr(pcur);
            }
            if (eval_err) break;

            int body = cl->body;
            if (body < 0) { result = val_nil(); break; }
            while (expr_cdr(body) >= 0) {
                eval_expr(expr_car(body), call_env, depth + 1);
                if (eval_err) break;
                body = expr_cdr(body);
            }
            if (eval_err) break;
            /* Tail call into final body expression */
            env = call_env;
            expr = expr_car(body);
            continue;
        }

        set_eval_err("not a function");
        break;
    }

    /* Reclaim local environment frames if no closure escaped */
    if (closure_top == saved_clos_top) {
        env_frame_top = saved_frame_top;
        env_bind_top  = saved_bind_top;
    }

    return result;
}

static void format_val(Val v, char *out, int cap) {
    out[0] = 0;
    if (v.type == VAL_NIL) {
        ag_scpy(out, "nil", cap);
    } else if (v.type == VAL_INT) {
        str_cat_i64(out, cap, v.i);
    } else if (v.type == VAL_BOOL) {
        ag_scpy(out, v.id ? "#t" : "#f", cap);
    } else if (v.type == VAL_BUILTIN) {
        ag_scpy(out, "<builtin>", cap);
    } else if (v.type == VAL_CLOSURE) {
        ag_scpy(out, "<fn>", cap);
    } else {
        ag_scpy(out, "?", cap);
    }
}

/* Parse & evaluate all top-level expressions in src within current runtime */
static int eval_source(const char *src, Val *last_out) {
    eval_err = 0;
    eval_err_msg[0] = 0;
    eval_steps = 0;

    Parser p;
    p.s = src;
    p.pos = 0;
    p.depth = 0;

    Val last = val_nil();
    int forms = 0;

    for (;;) {
        skip_ws_and_comments(&p);
        if (p.s[p.pos] == 0) break;
        int e = parse_expr(&p);
        if (eval_err || e < 0) break;
        last = eval_expr(e, -1, 0);
        ++forms;
        if (eval_err) break;
    }

    if (last_out) *last_out = last;
    return eval_err ? -1 : forms;
}

/* =========================================================================
 * Application UI State, REPL History & Syntax Highlighter
 * ========================================================================= */

static int cur_prog = 0;
static int code_scroll = 0;
static int code_line_count = 0;
static const char *code_lines[MAX_SRC_LINES];
static int code_line_lens[MAX_SRC_LINES];

static int repl_focused = 0;
static char repl_buf[REPL_BUF_CAP];
static int repl_len = 0;
static int repl_cursor = 0;

static char repl_hist[REPL_HIST_MAX][REPL_BUF_CAP];
static int repl_hist_count = 0;
static int repl_hist_nav = -1;

static char repl_log[REPL_LOG_MAX][REPL_LOG_CAP];
static unsigned repl_log_col[REPL_LOG_MAX];
static int repl_log_count = 0;

static char toast_msg[64];
static unsigned toast_col = AG_ACCENT;
static unsigned long toast_until = 0;

static void set_toast(const char *msg, unsigned col, unsigned ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    toast_col = col;
    long now = vibe_clock_ms();
    toast_until = (now >= 0) ? ((unsigned long)now + (unsigned long)ms) : 0ul;
}

static void push_repl_log(const char *line, unsigned col) {
    if (repl_log_count < REPL_LOG_MAX) {
        ag_scpy(repl_log[repl_log_count], line, REPL_LOG_CAP);
        repl_log_col[repl_log_count] = col;
        ++repl_log_count;
    } else {
        for (int i = 0; i < REPL_LOG_MAX - 1; ++i) {
            ag_scpy(repl_log[i], repl_log[i + 1], REPL_LOG_CAP);
            repl_log_col[i] = repl_log_col[i + 1];
        }
        ag_scpy(repl_log[REPL_LOG_MAX - 1], line, REPL_LOG_CAP);
        repl_log_col[REPL_LOG_MAX - 1] = col;
    }
}

static void push_repl_hist(const char *expr) {
    if (!expr || !expr[0]) return;
    if (repl_hist_count > 0 && ag_streq(repl_hist[repl_hist_count - 1], expr)) {
        repl_hist_nav = -1;
        return;
    }
    if (repl_hist_count < REPL_HIST_MAX) {
        ag_scpy(repl_hist[repl_hist_count++], expr, REPL_BUF_CAP);
    } else {
        for (int i = 0; i < REPL_HIST_MAX - 1; ++i) {
            ag_scpy(repl_hist[i], repl_hist[i + 1], REPL_BUF_CAP);
        }
        ag_scpy(repl_hist[REPL_HIST_MAX - 1], expr, REPL_BUF_CAP);
    }
    repl_hist_nav = -1;
}

static void index_program_lines(const char *src) {
    code_line_count = 0;
    const char *p = src;
    while (*p && code_line_count < MAX_SRC_LINES) {
        const char *start = p;
        while (*p && *p != '\n') ++p;
        code_lines[code_line_count] = start;
        code_line_lens[code_line_count] = (int)(p - start);
        ++code_line_count;
        if (*p == '\n') ++p;
    }
    code_scroll = 0;
}

static void load_and_run_program(int prog_idx, int instant) {
    if (prog_idx < 0 || prog_idx >= PROG_COUNT) prog_idx = 0;
    cur_prog = prog_idx;
    index_program_lines(PROGRAMS[cur_prog].src);

    lisp_init_runtime();
    turtle_clear_all();

    Val res = val_nil();
    int rc = eval_source(PROGRAMS[cur_prog].src, &res);

    anim_paused = 0;
    anim_accum = 0;
    if (instant || anim_speed >= 100) {
        rerender_turtle_up_to(t_seg_count);
    } else {
        rerender_turtle_up_to(0);
    }

    char msg[REPL_LOG_CAP];
    if (rc < 0) {
        ag_scpy(msg, "ERR: ", REPL_LOG_CAP);
        str_cat(msg, REPL_LOG_CAP, eval_err_msg);
        push_repl_log(msg, AG_DANGER);
    } else {
        ag_scpy(msg, "Loaded ", REPL_LOG_CAP);
        str_cat(msg, REPL_LOG_CAP, PROGRAMS[cur_prog].tab_label);
        str_cat(msg, REPL_LOG_CAP, " (");
        str_cat_i64(msg, REPL_LOG_CAP, (i64)t_seg_count);
        str_cat(msg, REPL_LOG_CAP, " segs)");
        push_repl_log(msg, AG_ACCENT);
    }
}

static void eval_repl_command(const char *cmd) {
    if (!cmd || !cmd[0]) return;
    push_repl_hist(cmd);

    char echo[REPL_LOG_CAP];
    ag_scpy(echo, "> ", REPL_LOG_CAP);
    str_cat(echo, REPL_LOG_CAP, cmd);
    push_repl_log(echo, AG_MUTED);

    int prev_segs = t_seg_count;
    Val out = val_nil();
    int forms = eval_source(cmd, &out);

    char line[REPL_LOG_CAP];
    if (forms < 0) {
        ag_scpy(line, "ERR: ", REPL_LOG_CAP);
        str_cat(line, REPL_LOG_CAP, eval_err_msg);
        push_repl_log(line, AG_DANGER);
        set_toast(line, AG_DANGER, 2600);
        return;
    }

    /* If new segments were drawn (or canvas was cleared), animate them live */
    if (t_seg_count < prev_segs) {
        /* (clear) ran */
        if (anim_speed >= 100) rerender_turtle_up_to(t_seg_count);
        else rerender_turtle_up_to(0);
        anim_paused = 0;
    } else if (t_seg_count > prev_segs) {
        /* Appended new turtle strokes from REPL */
        if (anim_drawn < prev_segs) advance_turtle_anim_to(prev_segs);
        if (anim_speed >= 100) advance_turtle_anim_to(t_seg_count);
        anim_paused = 0;
    }

    char vbuf[28];
    format_val(out, vbuf, (int)sizeof(vbuf));
    ag_scpy(line, "=> ", REPL_LOG_CAP);
    str_cat(line, REPL_LOG_CAP, vbuf);
    if (t_seg_count > prev_segs) {
        str_cat(line, REPL_LOG_CAP, " (+");
        str_cat_i64(line, REPL_LOG_CAP, (i64)(t_seg_count - prev_segs));
        str_cat(line, REPL_LOG_CAP, " segs)");
    } else if (t_seg_count == 0 && prev_segs > 0) {
        str_cat(line, REPL_LOG_CAP, " (cleared)");
    }
    push_repl_log(line, AG_OK);
}

/* =========================================================================
 * File Export Helpers (.lisp & 24-bit BMP)
 * ========================================================================= */

static void export_lisp_file(void) {
    const char *src = PROGRAMS[cur_prog].src;
    unsigned len = (unsigned)ag_slen(src);
    char path[48];
    long rc = -VIBE_EEXIST;

    ag_scpy(path, "/home/user/turtle.lisp", (int)sizeof(path));
    rc = vibe_save_file(path, src, len);
    for (int n = 2; rc == -VIBE_EEXIST && n <= 9; ++n) {
        ag_scpy(path, "/home/user/turtle-", (int)sizeof(path));
        str_cat_i64(path, (int)sizeof(path), (i64)n);
        str_cat(path, (int)sizeof(path), ".lisp");
        rc = vibe_save_file(path, src, len);
    }

    char msg[64];
    if (rc >= 0) {
        ag_scpy(msg, "Saved ", (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), path);
        set_toast(msg, AG_OK, 3000);
        push_repl_log(msg, AG_ACCENT);
    } else {
        ag_scpy(msg, "Export .lisp failed", (int)sizeof(msg));
        set_toast(msg, AG_DANGER, 3000);
        push_repl_log(msg, AG_DANGER);
    }
}

static void export_bmp_file(void) {
    /* Ensure current turtle canvas is blitted into ag_fb before capture */
    for (int y = 0; y < CANVAS_H; ++y) {
        unsigned *dst = ag_fb + (CANVAS_Y + y) * AG_W + CANVAS_X;
        const unsigned *src = turtle_fb + y * CANVAS_W;
        for (int x = 0; x < CANVAS_W; ++x) dst[x] = src[x];
    }

    char path[48];
    ag_scpy(path, "/home/user/vibelisp.bmp", (int)sizeof(path));
    long rc = ag_save_bmp_region(path, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H);
    for (int n = 2; rc == -VIBE_EEXIST && n <= 9; ++n) {
        ag_scpy(path, "/home/user/vibelisp-", (int)sizeof(path));
        str_cat_i64(path, (int)sizeof(path), (i64)n);
        str_cat(path, (int)sizeof(path), ".bmp");
        rc = ag_save_bmp_region(path, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H);
    }

    char msg[64];
    if (rc >= 54) {
        ag_scpy(msg, "Saved ", (int)sizeof(msg));
        str_cat(msg, (int)sizeof(msg), path);
        set_toast(msg, AG_OK, 3000);
        push_repl_log(msg, AG_ACCENT);
    } else {
        ag_scpy(msg, "Export BMP failed", (int)sizeof(msg));
        set_toast(msg, AG_DANGER, 3000);
        push_repl_log(msg, AG_DANGER);
    }
}

/* =========================================================================
 * Lisp Syntax Colorizer for Code Pane
 * ========================================================================= */

static int tok_eq(const char *s, int len, const char *lit) {
    int i = 0;
    while (i < len && lit[i] && s[i] == lit[i]) ++i;
    return (i == len && lit[i] == 0);
}

static unsigned classify_lisp_token(const char *s, int len) {
    if (len <= 0) return COL_SYN_DEFAULT;
    if (len == 2 && s[0] == '#' &&
        (s[1] == 't' || s[1] == 'T' || s[1] == 'f' || s[1] == 'F')) {
        return COL_SYN_NUM;
    }
    /* Integer literal check */
    int idx = ((s[0] == '-' || s[0] == '+') && len > 1) ? 1 : 0;
    int is_num = (idx < len);
    for (int i = idx; i < len; ++i) {
        if (s[i] < '0' || s[i] > '9') { is_num = 0; break; }
    }
    if (is_num) return COL_SYN_NUM;

    /* Special forms */
    if (tok_eq(s, len, "define") || tok_eq(s, len, "fn") ||
        tok_eq(s, len, "lambda") || tok_eq(s, len, "let") ||
        tok_eq(s, len, "let*")   || tok_eq(s, len, "if") ||
        tok_eq(s, len, "cond")   || tok_eq(s, len, "else") ||
        tok_eq(s, len, "begin")  || tok_eq(s, len, "repeat") ||
        tok_eq(s, len, "set!")   || tok_eq(s, len, "and") ||
        tok_eq(s, len, "or")) {
        return COL_SYN_FORM;
    }

    /* Turtle graphics primitives */
    if (tok_eq(s, len, "fd")   || tok_eq(s, len, "bk") ||
        tok_eq(s, len, "rt")   || tok_eq(s, len, "lt") ||
        tok_eq(s, len, "pu")   || tok_eq(s, len, "pd") ||
        tok_eq(s, len, "home") || tok_eq(s, len, "hue") ||
        tok_eq(s, len, "clear")|| tok_eq(s, len, "goto") ||
        tok_eq(s, len, "seth")) {
        return COL_SYN_TURTLE;
    }

    /* Built-in operators & math */
    if (tok_eq(s, len, "+")   || tok_eq(s, len, "-") ||
        tok_eq(s, len, "*")   || tok_eq(s, len, "/") ||
        tok_eq(s, len, "%")   || tok_eq(s, len, "<") ||
        tok_eq(s, len, ">")   || tok_eq(s, len, "=") ||
        tok_eq(s, len, "<=")  || tok_eq(s, len, ">=") ||
        tok_eq(s, len, "!=")  || tok_eq(s, len, "not") ||
        tok_eq(s, len, "abs") || tok_eq(s, len, "sin") ||
        tok_eq(s, len, "cos") || tok_eq(s, len, "min") ||
        tok_eq(s, len, "max") || tok_eq(s, len, "sqrt")) {
        return COL_SYN_OP;
    }

    return COL_SYN_DEFAULT;
}

static void draw_syntax_code_pane(void) {
    ag_panel(LX, CODE_Y, LW, CODE_H, AG_WELL, AG_BORDER);
    ag_rect(LX + 1, CODE_Y + 1, CODE_GUTTER_W, CODE_H - 2, COL_GUTTER_BG);
    ag_rect(LX + 1 + CODE_GUTTER_W, CODE_Y + 1, 1, CODE_H - 2, AG_BORDER);

    /* Compute starting paren depth at code_scroll */
    int pdepth = 0;
    for (int ln = 0; ln < code_scroll && ln < code_line_count; ++ln) {
        const char *s = code_lines[ln];
        int len = code_line_lens[ln];
        for (int i = 0; i < len; ++i) {
            if (s[i] == ';') break;
            if (s[i] == '(') ++pdepth;
            else if (s[i] == ')' && pdepth > 0) --pdepth;
        }
    }

    for (int row = 0; row < CODE_VIS_LINES; ++row) {
        int ln = code_scroll + row;
        if (ln >= code_line_count) break;
        int y = CODE_Y + 4 + row * CODE_ROW_H;

        /* 2-digit line number in gutter */
        char lnum[4];
        int n1 = ln + 1;
        lnum[0] = (n1 >= 10) ? (char)('0' + (n1 / 10)) : ' ';
        lnum[1] = (char)('0' + (n1 % 10));
        lnum[2] = 0;
        ag_text(LX + 3, y, lnum, COL_GUTTER_FG);

        const char *s = code_lines[ln];
        int len = code_line_lens[ln];
        int col = 0;
        int i = 0;
        int tx_base = LX + CODE_GUTTER_W + 4;

        while (i < len) {
            if (s[i] == ';') {
                while (i < len) {
                    if (col < CODE_VIS_COLS) {
                        ag_char(tx_base + col * 6, y, s[i], COL_SYN_COMMENT, 1);
                    }
                    ++col;
                    ++i;
                }
                break;
            }
            if (s[i] == '(') {
                unsigned pc = PAREN_COLORS[pdepth & 3];
                ++pdepth;
                if (col < CODE_VIS_COLS) ag_char(tx_base + col * 6, y, '(', pc, 1);
                ++col;
                ++i;
                continue;
            }
            if (s[i] == ')') {
                if (pdepth > 0) --pdepth;
                unsigned pc = PAREN_COLORS[pdepth & 3];
                if (col < CODE_VIS_COLS) ag_char(tx_base + col * 6, y, ')', pc, 1);
                ++col;
                ++i;
                continue;
            }
            if (s[i] == ' ' || s[i] == '\t') {
                ++col;
                ++i;
                continue;
            }
            int st = i;
            while (i < len && s[i] != ' ' && s[i] != '\t' &&
                   s[i] != '(' && s[i] != ')' && s[i] != ';') {
                ++i;
            }
            unsigned tc = classify_lisp_token(s + st, i - st);
            for (int k = st; k < i; ++k) {
                if (col < CODE_VIS_COLS) {
                    ag_char(tx_base + col * 6, y, s[k], tc, 1);
                }
                ++col;
            }
        }
    }

    /* Subtle scroll thumb when code exceeds visible rows */
    if (code_line_count > CODE_VIS_LINES) {
        int track_h = CODE_H - 6;
        int thumb_h = ag_max(12, (track_h * CODE_VIS_LINES) / code_line_count);
        int max_sc = code_line_count - CODE_VIS_LINES;
        int thumb_y = CODE_Y + 3 + ((track_h - thumb_h) * code_scroll) / max_sc;
        ag_rect(LX + LW - 4, CODE_Y + 3, 2, track_h, AG_PANEL2);
        ag_rect(LX + LW - 4, thumb_y, 2, thumb_h, AG_ACCENT);
    }
}

/* =========================================================================
 * Live Turtle Cursor Avatar Overlay (Drawn on ag_fb Over Canvas)
 * ========================================================================= */

static void draw_turtle_avatar(int px, int py, int hdg, int hue) {
    if (px < 0 || px >= CANVAS_W || py < 0 || py >= CANVAS_H) return;
    int sx = CANVAS_X + px;
    int sy = CANVAS_Y + py;

    /* Chevron arrowhead oriented along heading (0 = North) */
    int tip_x = sx + (int)vl_round_q16(7LL * vl_sin16((i64)hdg));
    int tip_y = sy - (int)vl_round_q16(7LL * vl_cos16((i64)hdg));
    int lx    = sx + (int)vl_round_q16(5LL * vl_sin16((i64)(hdg - 140)));
    int ly    = sy - (int)vl_round_q16(5LL * vl_cos16((i64)(hdg - 140)));
    int rx    = sx + (int)vl_round_q16(5LL * vl_sin16((i64)(hdg + 140)));
    int ry    = sy - (int)vl_round_q16(5LL * vl_cos16((i64)(hdg + 140)));

    /* Clamp avatar drawing strictly within the 380x308 canvas bounds */
    if (tip_x < CANVAS_X + 1 || tip_x >= CANVAS_X + CANVAS_W - 1 ||
        tip_y < CANVAS_Y + 1 || tip_y >= CANVAS_Y + CANVAS_H - 1 ||
        lx    < CANVAS_X + 1 || lx    >= CANVAS_X + CANVAS_W - 1 ||
        ly    < CANVAS_Y + 1 || ly    >= CANVAS_Y + CANVAS_H - 1 ||
        rx    < CANVAS_X + 1 || rx    >= CANVAS_X + CANVAS_W - 1 ||
        ry    < CANVAS_Y + 1 || ry    >= CANVAS_Y + CANVAS_H - 1) {
        return;
    }

    unsigned fill = ag_hsv(hue, 200, 255);
    ag_tri(tip_x, tip_y, lx, ly, rx, ry, fill);
    ag_line(tip_x, tip_y, lx, ly, 0xffffffu);
    ag_line(tip_x, tip_y, rx, ry, 0xffffffu);
    ag_line(lx, ly, rx, ry, 0xffffffu);
}

/* =========================================================================
 * Full 640x360 Studio UI Rendering & Immediate-Mode Mouse Interaction
 * ========================================================================= */

static int render_studio(int clicked, int mx, int my, int caret_on, int *quit_out) {
    int interacted = 0;

    ag_clear(AG_BG);

    /* 1. Top Studio Bar (y = 0..23) */
    ag_grad_h(0, 0, AG_W, 24, 0x161d2bu, 0x1e2840u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, AG_ACCENT);
    ag_text(14, 8, "VibeLisp", AG_TEXT);
    ag_text(68, 8, "Lisp/Scheme + Logo Turtle", AG_MUTED);

    /* Dynamic status pill */
    char pill[36];
    pill[0] = 0;
    if (anim_drawn < t_seg_count && !anim_paused) {
        ag_scpy(pill, "DRAW ", (int)sizeof(pill));
    } else if (anim_paused && anim_drawn < t_seg_count) {
        ag_scpy(pill, "PAUSE ", (int)sizeof(pill));
    } else {
        ag_scpy(pill, "SEGS ", (int)sizeof(pill));
    }
    str_cat_i64(pill, (int)sizeof(pill), (i64)anim_drawn);
    str_cat(pill, (int)sizeof(pill), "/");
    str_cat_i64(pill, (int)sizeof(pill), (i64)t_seg_count);
    int pw = ag_slen(pill) * 6 + 10;
    int px = 594 - pw;
    ag_panel(px, 4, pw, 16, AG_WELL, AG_BORDER);
    ag_text(px + 5, 8, pill, (anim_drawn < t_seg_count) ? AG_WARN : AG_ACCENT);

    if (ag_button(598, 4, 38, 16, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        if (quit_out) *quit_out = 1;
        return 1;
    }

    /* 2. Left Code & Live Eval Pane (x = 3..251, y = 27..336) */
    ag_panel(LP_X, LP_Y, LP_W, LP_H, AG_PANEL, AG_BORDER);

    /* 2a. 6 Preloaded Program Tabs (2 rows x 3 cols) */
    for (int i = 0; i < PROG_COUNT; ++i) {
        int col = i % 3;
        int row = i / 3;
        int bx = LX + col * 82;
        int by = 30 + row * 18;
        if (ag_button(bx, by, 79, 16, PROGRAMS[i].tab_label,
                      (cur_prog == i), AG_ACCENT, clicked, mx, my)) {
            repl_focused = 0;
            load_and_run_program(i, 0);
            interacted = 1;
        }
    }

    /* 2b. Syntax-Colored Lisp Source Header & Viewer */
    ag_text_clip(LX + 1, 71, 156, PROGRAMS[cur_prog].title, AG_ACCENT);
    if (ag_button(166, 67, 16, 14, "^", 0, AG_ACCENT, clicked, mx, my)) {
        if (code_scroll > 0) --code_scroll;
        interacted = 1;
    }
    if (ag_button(184, 67, 16, 14, "v", 0, AG_ACCENT, clicked, mx, my)) {
        int max_sc = ag_max(0, code_line_count - CODE_VIS_LINES);
        if (code_scroll < max_sc) ++code_scroll;
        interacted = 1;
    }
    if (ag_button(203, 67, 46, 14, "Run", 0, AG_OK, clicked, mx, my)) {
        repl_focused = 0;
        load_and_run_program(cur_prog, 0);
        interacted = 1;
    }

    draw_syntax_code_pane();

    /* Clicking inside code pane unfocuses REPL cleanly */
    if (clicked && ag_hit(mx, my, LX, CODE_Y, LW, CODE_H)) {
        repl_focused = 0;
        interacted = 1;
    }

    /* 2c. Speed Slider & Playback / Export Controls */
    if (ag_slider(LX, 211, 145, 16, "Speed", &anim_speed, 1, 100, clicked, mx, my)) {
        if (anim_speed >= 100 && anim_drawn < t_seg_count) {
            advance_turtle_anim_to(t_seg_count);
        }
        interacted = 1;
    }
    const char *play_lbl = (anim_drawn >= t_seg_count) ? "Replay"
                         : (anim_paused ? "Play" : "Pause");
    if (ag_button(154, 211, 46, 16, play_lbl,
                  (!anim_paused && anim_drawn < t_seg_count), AG_ACCENT,
                  clicked, mx, my)) {
        if (anim_drawn >= t_seg_count) {
            rerender_turtle_up_to(0);
            anim_paused = 0;
        } else {
            anim_paused = !anim_paused;
        }
        interacted = 1;
    }
    if (ag_button(203, 211, 46, 16, "Rerun", 0, AG_WARN, clicked, mx, my)) {
        load_and_run_program(cur_prog, 0);
        interacted = 1;
    }

    if (ag_button(LX, 230, 46, 16, "Glow", glow_on, AG_ACCENT2, clicked, mx, my)) {
        glow_on = !glow_on;
        rerender_turtle_up_to(anim_drawn);
        interacted = 1;
    }
    if (ag_button(55, 230, 44, 16, "Grid", grid_on, AG_ACCENT, clicked, mx, my)) {
        grid_on = !grid_on;
        rerender_turtle_up_to(anim_drawn);
        interacted = 1;
    }
    if (ag_button(102, 230, 72, 16, "Lisp(e)", 0, AG_ACCENT2, clicked, mx, my)) {
        export_lisp_file();
        interacted = 1;
    }
    if (ag_button(177, 230, 72, 16, "BMP(s)", 0, AG_OK, clicked, mx, my)) {
        export_bmp_file();
        interacted = 1;
    }

    /* 2d. Live S-Expression REPL Section */
    ag_text(LX + 1, 254, "REPL", repl_focused ? AG_ACCENT : AG_MUTED);
    if (ag_button(40, 250, 68, 14, "Math Ex", 0, AG_ACCENT, clicked, mx, my)) {
        ag_scpy(repl_buf, "(+ 2 (* 3 4))", REPL_BUF_CAP);
        repl_len = ag_slen(repl_buf);
        repl_cursor = repl_len;
        eval_repl_command(repl_buf);
        interacted = 1;
    }
    if (ag_button(111, 250, 72, 14, "Star Ex", 0, AG_ACCENT2, clicked, mx, my)) {
        ag_scpy(repl_buf, "(repeat 36 (fd 40) (rt 170))", REPL_BUF_CAP);
        repl_len = ag_slen(repl_buf);
        repl_cursor = repl_len;
        eval_repl_command(repl_buf);
        interacted = 1;
    }
    if (ag_button(186, 250, 63, 14, "(clear)", 0, AG_WARN, clicked, mx, my)) {
        ag_scpy(repl_buf, "(clear)", REPL_BUF_CAP);
        repl_len = ag_slen(repl_buf);
        repl_cursor = repl_len;
        eval_repl_command(repl_buf);
        interacted = 1;
    }

    /* Editable REPL Input Box */
    unsigned repl_bd = repl_focused ? AG_ACCENT : AG_BORDER2;
    ag_panel(REPL_IN_X, REPL_IN_Y, REPL_IN_W, REPL_IN_H, AG_WELL, repl_bd);
    ag_text(REPL_IN_X + 4, REPL_IN_Y + 5, ">", AG_ACCENT);

    int vis_chars = 31;
    int view_start = 0;
    if (repl_cursor > vis_chars - 2) {
        view_start = repl_cursor - (vis_chars - 2);
    }
    if (repl_len == 0 && !repl_focused) {
        ag_text_clip(REPL_IN_X + 12, REPL_IN_Y + 5, REPL_IN_W - 16,
                     "Click or ( to eval Lisp...", 0x526480u);
    } else {
        ag_text_clip(REPL_IN_X + 12, REPL_IN_Y + 5, REPL_IN_W - 16,
                     repl_buf + view_start, AG_TEXT);
    }
    if (repl_focused && caret_on) {
        int cx = REPL_IN_X + 12 + (repl_cursor - view_start) * 6;
        if (cx >= REPL_IN_X + 12 && cx < REPL_IN_X + REPL_IN_W - 3) {
            ag_rect(cx, REPL_IN_Y + 3, 2, 11, AG_ACCENT);
        }
    }

    if (clicked && ag_hit(mx, my, REPL_IN_X, REPL_IN_Y, REPL_IN_W, REPL_IN_H)) {
        repl_focused = 1;
        int rel_col = (mx - (REPL_IN_X + 12) + 3) / 6;
        if (rel_col < 0) rel_col = 0;
        repl_cursor = ag_clamp(view_start + rel_col, 0, repl_len);
        interacted = 1;
    }

    if (ag_button(213, REPL_IN_Y, 36, REPL_IN_H, "Eval", repl_focused,
                  AG_ACCENT, clicked, mx, my)) {
        if (repl_len > 0) eval_repl_command(repl_buf);
        interacted = 1;
    }

    /* REPL Output Log */
    ag_panel(LX, REPL_LOG_Y, LW, REPL_LOG_H, 0x090d14u, AG_BORDER);
    for (int i = 0; i < repl_log_count && i < REPL_LOG_MAX; ++i) {
        ag_text_clip(LX + 4, REPL_LOG_Y + 4 + i * 10, LW - 8,
                     repl_log[i], repl_log_col[i]);
    }

    /* 3. Right 380x308 Glowing Neon Turtle Canvas */
    ag_frame(CANVAS_X - 1, CANVAS_Y - 1, CANVAS_W + 2, CANVAS_H + 2, AG_BORDER2);
    if (turtle_fb) {
        for (int y = 0; y < CANVAS_H; ++y) {
            unsigned *dst = ag_fb + (CANVAS_Y + y) * AG_W + CANVAS_X;
            const unsigned *src = turtle_fb + y * CANVAS_W;
            for (int x = 0; x < CANVAS_W; ++x) dst[x] = src[x];
        }
    }

    /* Clicking canvas unfocuses REPL cleanly */
    if (clicked && ag_hit(mx, my, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H)) {
        repl_focused = 0;
        interacted = 1;
    }

    /* Overlay Live Directional Turtle Avatar */
    int av_x = CANVAS_W / 2;
    int av_y = CANVAS_H / 2;
    int av_h = 0;
    int av_hue = t_hue;
    if (anim_drawn > 0 && anim_drawn < t_seg_count) {
        const TurtleSeg *cur = &t_segs[anim_drawn - 1];
        av_x = (int)cur->x1;
        av_y = (int)cur->y1;
        av_h = (int)cur->hdg;
        av_hue = (int)cur->hue;
    } else if (anim_drawn >= t_seg_count) {
        av_x = (CANVAS_W / 2) + (int)vl_round_q16(t_x_fp);
        av_y = (CANVAS_H / 2) + (int)vl_round_q16(t_y_fp);
        av_h = t_hdg;
        av_hue = t_hue;
    }
    draw_turtle_avatar(av_x, av_y, av_h, av_hue);

    /* 4. Bottom Status Bar (y = 342..359) */
    long now = vibe_clock_ms();
    int show_toast = (toast_msg[0] && now >= 0 && (unsigned long)now < toast_until);
    const char *left_bar = show_toast
        ? toast_msg
        : (repl_focused
            ? "REPL: Type S-expr + Enter to Eval | Tab:Shortcuts | Esc:Quit"
            : "1-6:Preset  (:REPL  Space:Play  R:Rerun  E:Lisp  S:BMP  Esc:Quit");

    char right_bar[36];
    ag_scpy(right_bar, "X:", (int)sizeof(right_bar));
    str_cat_i64(right_bar, (int)sizeof(right_bar), (i64)(av_x - CANVAS_W / 2));
    str_cat(right_bar, (int)sizeof(right_bar), " Y:");
    str_cat_i64(right_bar, (int)sizeof(right_bar), (i64)((CANVAS_H / 2) - av_y));
    str_cat(right_bar, (int)sizeof(right_bar), " H:");
    str_cat_i64(right_bar, (int)sizeof(right_bar), (i64)av_h);
    str_cat(right_bar, (int)sizeof(right_bar), " C:");
    str_cat_i64(right_bar, (int)sizeof(right_bar), (i64)av_hue);

    ag_statusbar(left_bar, right_bar);
    if (show_toast) {
        ag_rect(0, AG_H - 18, AG_W - 150, 18, 0x0d121bu);
        ag_rect(0, AG_H - 18, AG_W - 150, 1, AG_BORDER);
        ag_text_clip(8, AG_H - 12, AG_W - 160, toast_msg, toast_col);
    }

    return interacted;
}

/* =========================================================================
 * Keyboard Input Handling (REPL Editing + Studio Shortcuts)
 * ========================================================================= */

static void repl_insert_char(char ch) {
    if (repl_len >= REPL_BUF_CAP - 1) return;
    for (int i = repl_len; i > repl_cursor; --i) {
        repl_buf[i] = repl_buf[i - 1];
    }
    repl_buf[repl_cursor++] = ch;
    repl_buf[++repl_len] = 0;
}

static void repl_backspace(void) {
    if (repl_cursor <= 0) return;
    for (int i = repl_cursor - 1; i < repl_len; ++i) {
        repl_buf[i] = repl_buf[i + 1];
    }
    --repl_cursor;
    --repl_len;
}

static void repl_delete(void) {
    if (repl_cursor >= repl_len) return;
    for (int i = repl_cursor; i < repl_len; ++i) {
        repl_buf[i] = repl_buf[i + 1];
    }
    --repl_len;
}

/* Returns -1 to quit, 1 if UI needs redraw, 0 otherwise */
static int handle_key(int k) {
    /* Esc or Ctrl+C ALWAYS exits cleanly */
    if (k == 27 || k == 3) return -1;

    if (k == '\t') {
        repl_focused = !repl_focused;
        return 1;
    }

    if (repl_focused) {
        if (k == '\n' || k == '\r') {
            if (repl_len > 0) {
                eval_repl_command(repl_buf);
                repl_buf[0] = 0;
                repl_len = 0;
                repl_cursor = 0;
            }
            return 1;
        }
        if (k == '\b' || k == 127) {
            repl_backspace();
            return 1;
        }
        if (k == VL_KEY_DELETE || k == 4) {
            repl_delete();
            return 1;
        }
        if (k == VL_KEY_LEFT) {
            if (repl_cursor > 0) --repl_cursor;
            return 1;
        }
        if (k == VL_KEY_RIGHT) {
            if (repl_cursor < repl_len) ++repl_cursor;
            return 1;
        }
        if (k == VL_KEY_HOME || k == 1) {
            repl_cursor = 0;
            return 1;
        }
        if (k == VL_KEY_END || k == 5) {
            repl_cursor = repl_len;
            return 1;
        }
        if (k == 21) { /* Ctrl+U: clear REPL line */
            repl_buf[0] = 0;
            repl_len = 0;
            repl_cursor = 0;
            return 1;
        }
        if (k == VL_KEY_UP || k == 16) {
            if (repl_hist_count > 0) {
                if (repl_hist_nav < 0) repl_hist_nav = repl_hist_count - 1;
                else if (repl_hist_nav > 0) --repl_hist_nav;
                ag_scpy(repl_buf, repl_hist[repl_hist_nav], REPL_BUF_CAP);
                repl_len = ag_slen(repl_buf);
                repl_cursor = repl_len;
            }
            return 1;
        }
        if (k == VL_KEY_DOWN || k == 14) {
            if (repl_hist_nav >= 0) {
                if (repl_hist_nav + 1 < repl_hist_count) {
                    ++repl_hist_nav;
                    ag_scpy(repl_buf, repl_hist[repl_hist_nav], REPL_BUF_CAP);
                    repl_len = ag_slen(repl_buf);
                    repl_cursor = repl_len;
                } else {
                    repl_hist_nav = -1;
                    repl_buf[0] = 0;
                    repl_len = 0;
                    repl_cursor = 0;
                }
            }
            return 1;
        }
        if (k >= 32 && k <= 126) {
            repl_insert_char((char)k);
            return 1;
        }
        return 0;
    }

    /* Studio shortcut mode */
    if (k == 'q' || k == 'Q') return -1;
    if (k >= '1' && k <= '6') {
        load_and_run_program(k - '1', 0);
        return 1;
    }
    if (k == 'e' || k == 'E') {
        export_lisp_file();
        return 1;
    }
    if (k == 's' || k == 'S') {
        export_bmp_file();
        return 1;
    }
    if (k == 'r' || k == 'R') {
        load_and_run_program(cur_prog, 0);
        return 1;
    }
    if (k == ' ') {
        if (anim_drawn >= t_seg_count) {
            rerender_turtle_up_to(0);
            anim_paused = 0;
        } else {
            anim_paused = !anim_paused;
        }
        return 1;
    }
    if (k == '+' || k == '=') {
        anim_speed = ag_clamp(anim_speed + 10, 1, 100);
        if (anim_speed >= 100) advance_turtle_anim_to(t_seg_count);
        return 1;
    }
    if (k == '-' || k == '_') {
        anim_speed = ag_clamp(anim_speed - 10, 1, 100);
        return 1;
    }
    if (k == 'g' || k == 'G') {
        grid_on = !grid_on;
        rerender_turtle_up_to(anim_drawn);
        return 1;
    }
    if (k == 'n' || k == 'N') {
        glow_on = !glow_on;
        rerender_turtle_up_to(anim_drawn);
        return 1;
    }
    if (k == '[' || k == VL_KEY_UP) {
        if (code_scroll > 0) --code_scroll;
        return 1;
    }
    if (k == ']' || k == VL_KEY_DOWN) {
        int max_sc = ag_max(0, code_line_count - CODE_VIS_LINES);
        if (code_scroll < max_sc) ++code_scroll;
        return 1;
    }
    if (k == '(') {
        repl_focused = 1;
        repl_buf[0] = '(';
        repl_buf[1] = 0;
        repl_len = 1;
        repl_cursor = 1;
        return 1;
    }
    if (k == '/' || k == '\n' || k == '\r') {
        repl_focused = 1;
        return 1;
    }
    return 0;
}

/* =========================================================================
 * Memory Initialization, CLI Help & Comprehensive Self-Test
 * ========================================================================= */

static int alloc_all_buffers(int open_canvas) {
    if (open_canvas) {
        if (ag_init() < 0) return -1;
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

    if (!turtle_fb) {
        turtle_fb = (unsigned *)vibe_alloc((unsigned)(CANVAS_PIXELS * 4));
        if (!turtle_fb) return -VIBE_ENOMEM;
    }
    if (!t_segs) {
        t_segs = (TurtleSeg *)vibe_alloc((unsigned)(TURTLE_SEG_MAX * (int)sizeof(TurtleSeg)));
        if (!t_segs) return -VIBE_ENOMEM;
    }
    if (!expr_pool) {
        expr_pool = (Expr *)vibe_alloc((unsigned)(EXPR_POOL_MAX * (int)sizeof(Expr)));
        if (!expr_pool) return -VIBE_ENOMEM;
    }
    if (!env_frames) {
        env_frames = (EnvFrame *)vibe_alloc((unsigned)(ENV_FRAME_MAX * (int)sizeof(EnvFrame)));
        if (!env_frames) return -VIBE_ENOMEM;
    }
    if (!env_binds) {
        env_binds = (EnvBind *)vibe_alloc((unsigned)(ENV_BIND_MAX * (int)sizeof(EnvBind)));
        if (!env_binds) return -VIBE_ENOMEM;
    }
    if (!closures) {
        closures = (Closure *)vibe_alloc((unsigned)(CLOSURE_MAX * (int)sizeof(Closure)));
        if (!closures) return -VIBE_ENOMEM;
    }
    return 0;
}

static void print_help(void) {
    vibe_print("VibeLisp - Interactive Lisp/Scheme REPL & Logo Turtle Studio (640x360)\n");
    vibe_print("Usage: vibelisp [--help | --self-test]\n\n");
    vibe_print("Language forms:\n");
    vibe_print("  define, fn, lambda, let, let*, if, cond, begin, repeat, set!, and, or\n");
    vibe_print("Math & logic (pure integer; sin/cos return -1000..1000):\n");
    vibe_print("  +, -, *, /, %, <, >, =, <=, >=, !=, not, abs, sin, cos, min, max, sqrt\n");
    vibe_print("Logo Turtle primitives:\n");
    vibe_print("  fd N, bk N, rt DEG, lt DEG, pu, pd, home, hue H, clear, goto X Y\n");
    vibe_print("Interactive controls:\n");
    vibe_print("  1..6   Switch recursive Lisp+Turtle fractal presets\n");
    vibe_print("  ( / Tab Focus or unfocus the live S-expression REPL bar\n");
    vibe_print("  Space  Pause / resume / replay live turtle animation\n");
    vibe_print("  +/-    Adjust turtle step animation speed (1..100)\n");
    vibe_print("  e / s  Export /home/user/turtle.lisp and /home/user/vibelisp.bmp\n");
    vibe_print("  Esc    Exit cleanly\n");
}

static int run_self_test(void) {
    if (alloc_all_buffers(0) < 0) {
        vibe_print("vibelisp: FAIL alloc\n");
        return 1;
    }

    Val res = val_nil();

    /* 1. Recursive factorial (! 6) == 720 */
    lisp_init_runtime();
    if (eval_source("(define (! n) (if (< n 2) 1 (* n (! (- n 1))))) (! 6)", &res) < 0 ||
        res.type != VAL_INT || res.i != 720LL) {
        vibe_print("vibelisp: FAIL factorial (! 6) != 720\n");
        return 1;
    }

    /* 2. Recursive Fibonacci (fib 10) == 55 */
    lisp_init_runtime();
    if (eval_source("(define (fib n) (if (< n 2) n (+ (fib (- n 1)) (fib (- n 2))))) (fib 10)", &res) < 0 ||
        res.type != VAL_INT || res.i != 55LL) {
        vibe_print("vibelisp: FAIL fib (fib 10) != 55\n");
        return 1;
    }

    /* 3. Lexical closure lambda, fn, let, logic & integer trig */
    lisp_init_runtime();
    const char *closure_src =
        "(define (make-adder k) (lambda (x) (+ x k)))\n"
        "(define add10 (make-adder 10))\n"
        "(define add5  (make-adder 5))\n"
        "(define dbl   (fn (v) (* v 2)))\n"
        "(let ((a (add10 11)) (b (add5 7)))\n"
        "  (if (and (> a 20) (or (= b 0) (not (= b 0))))\n"
        "    (+ (dbl a) b (/ (sin 90) 1000) (/ (cos 0) 1000) (abs -4) (% 17 5))\n"
        "    0))\n";
    /* Expected: dbl(21)=42 + 12 + 1 + 1 + 4 + 2 = 62 */
    if (eval_source(closure_src, &res) < 0 || res.type != VAL_INT || res.i != 62LL) {
        vibe_print("vibelisp: FAIL lexical closure / lambda test\n");
        return 1;
    }

    /* 4. Recursion depth guard, step limit guard, and div-by-zero guard */
    lisp_init_runtime();
    if (eval_source("(define (bad x) (+ 1 (bad (+ x 1)))) (bad 0)", &res) >= 0) {
        vibe_print("vibelisp: FAIL recursion depth guard\n");
        return 1;
    }
    lisp_init_runtime();
    if (eval_source("(define (spin x) (spin (+ x 1))) (spin 0)", &res) >= 0) {
        vibe_print("vibelisp: FAIL step limit guard\n");
        return 1;
    }
    lisp_init_runtime();
    if (eval_source("(/ 42 0)", &res) >= 0) {
        vibe_print("vibelisp: FAIL div-by-zero guard\n");
        return 1;
    }

    /* 5. Verify Fractal Binary Tree (511 segs) & Koch Snowflake (768 segs)
     *    plus all remaining presets (Sierpinski, Spirograph, Dragon, Fib Spiral) */
    load_and_run_program(0, 1);
    if (eval_err || t_seg_count != 511) {
        vibe_print("vibelisp: FAIL Fractal Tree segment count\n");
        return 1;
    }

    load_and_run_program(1, 1);
    if (eval_err || t_seg_count != 768) {
        vibe_print("vibelisp: FAIL Koch Snowflake segment count\n");
        return 1;
    }

    load_and_run_program(2, 1);
    if (eval_err || t_seg_count != 729) {
        vibe_print("vibelisp: FAIL Sierpinski segment count\n");
        return 1;
    }

    load_and_run_program(3, 1);
    if (eval_err || t_seg_count != 210) {
        vibe_print("vibelisp: FAIL Spirograph segment count\n");
        return 1;
    }

    load_and_run_program(4, 1);
    if (eval_err || t_seg_count != 1024) {
        vibe_print("vibelisp: FAIL Dragon Curve segment count\n");
        return 1;
    }

    load_and_run_program(5, 1);
    if (eval_err || t_seg_count < 140) {
        vibe_print("vibelisp: FAIL Fibonacci Spiral segment count\n");
        return 1;
    }

    /* 6. Render Fractal Binary Tree studio frame & verify glowing pixels */
    load_and_run_program(0, 1);
    render_studio(0, 0, 0, 0, (int *)0);

    int lit = 0;
    for (int i = 0; i < CANVAS_PIXELS; ++i) {
        unsigned p = turtle_fb[i];
        int sum = ((int)(p >> 16) & 255) + ((int)(p >> 8) & 255) + ((int)p & 255);
        if (sum > 120) ++lit;
    }
    if (lit < 2000) {
        vibe_print("vibelisp: FAIL canvas neon pixel coverage\n");
        return 1;
    }

    /* 7. Export verified 24-bit BMP to /home/user/vibelisp-test.bmp */
    const char *bmp_path = "/home/user/vibelisp-test.bmp";
    long rc = ag_save_bmp_region(bmp_path, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(bmp_path);
        unsigned char hdr[2];
        hdr[0] = 0; hdr[1] = 0;
        long rd = vibe_pread_file(bmp_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibelisp: FAIL existing test bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibelisp: FAIL export vibelisp-test.bmp\n");
        return 1;
    }

    vibe_print("vibelisp: OK\n");
    return 0;
}

/* =========================================================================
 * Interactive Entry Point & Main Studio Event Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    (void)ag_sin_q;

    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibelisp: unknown argument\n");
        print_help();
        return 1;
    }

    if (alloc_all_buffers(1) < 0) {
        vibe_print("vibelisp: unable to open 640x360 canvas\n");
        return 1;
    }

    repl_buf[0] = 0;
    repl_len = 0;
    repl_cursor = 0;
    toast_msg[0] = 0;

    push_repl_log("Welcome to VibeLisp Studio!", AG_ACCENT);
    load_and_run_program(0, 0);

    int quit = 0;
    int dirty = 1;
    int last_caret = 1;
    int had_toast = 0;
    long last_anim_ms = vibe_clock_ms();
    if (last_anim_ms < 0) last_anim_ms = 0;

    while (!quit) {
        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            int act = handle_key((int)k);
            if (act < 0) { quit = 1; break; }
            if (act > 0) dirty = 1;
        }
        if (quit) break;

        /* 2. Drain mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            long mx = vibe_mouse_x();
            long my = vibe_mouse_y();
            if (mx < 0 || my < 0) { quit = 1; break; }
            if (render_studio(1, (int)mx, (int)my, last_caret, &quit)) {
                dirty = 1;
            }
            if (quit) break;
        }
        if (quit) break;

        /* 3. Time-stepped live Turtle step-animation */
        long now_ms = vibe_clock_ms();
        if (now_ms < 0) now_ms = last_anim_ms + 16;

        int caret_on = (((unsigned long)now_ms / 450ul) % 2ul == 0ul);
        if (repl_focused && caret_on != last_caret) {
            last_caret = caret_on;
            dirty = 1;
        }

        int toast_active = (toast_msg[0] && (unsigned long)now_ms < toast_until);
        if (had_toast && !toast_active) dirty = 1;
        had_toast = toast_active;

        if (!anim_paused && anim_drawn < t_seg_count) {
            long dt = now_ms - last_anim_ms;
            if (dt >= 16) {
                last_anim_ms = now_ms;
                if (anim_speed >= 100) {
                    advance_turtle_anim_to(t_seg_count);
                } else {
                    /* Smooth quadratic speed curve:
                     * speed 1  -> ~0.5 seg/frame (watch every single edge!)
                     * speed 50 -> ~9 segs/frame
                     * speed 90 -> ~34 segs/frame
                     * speed 100-> instant */
                    int rate_q4 = 8 + (anim_speed * anim_speed) / 14;
                    anim_accum += rate_q4;
                    int step = anim_accum >> 4;
                    anim_accum &= 15;
                    if (step > 0) {
                        advance_turtle_anim_to(anim_drawn + step);
                    }
                }
                dirty = 1;
            }
        } else {
            last_anim_ms = now_ms;
        }

        /* 4. Present updated studio frame */
        if (dirty) {
            render_studio(0, 0, 0, caret_on, (int *)0);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        if (vibe_sleep(16) < 0) break;
    }

    return 0;
}
