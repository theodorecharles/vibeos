/* AniCraft - 2D Pixel-Art & Sprite Animation Studio for VibeOS.
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Zero host libc; uses VibeOS syscalls and shared art_gfx.h primitives. */

#include "vibe_util.h"
#include "art_gfx.h"

#define NUM_FRAMES 8
#define SPR_W      32
#define SPR_H      32
#define SPR_PIXELS (SPR_W * SPR_H)
#define UNDO_MAX   16

/* 640x360 Studio Geometry */
#define LEFT_X     6
#define LEFT_Y     28
#define LEFT_W     184
#define LEFT_H     228

#define CANVAS_BOX_X 196
#define CANVAS_BOX_Y 28
#define CANVAS_BOX_W 228
#define CANVAS_BOX_H 228
#define CANVAS_X     198
#define CANVAS_Y     30
#define CANVAS_ZOOM  7
#define CANVAS_W     (SPR_W * CANVAS_ZOOM) /* 224 */
#define CANVAS_H     (SPR_H * CANVAS_ZOOM) /* 224 */

#define RIGHT_X    430
#define RIGHT_Y    28
#define RIGHT_W    204
#define RIGHT_H    228

#define TIME_X     6
#define TIME_Y     260
#define TIME_W     628
#define TIME_H     80

/* Exported 4x2 Sprite Sheet (128x64, 1:1 pixel-exact under 160x120 BMP cap) */
#define SHEET_COLS 4
#define SHEET_ROWS 2
#define SHEET_W    (SHEET_COLS * SPR_W) /* 128 */
#define SHEET_H    (SHEET_ROWS * SPR_H) /* 64 */

/* Tools */
enum {
    TOOL_PENCIL  = 0,
    TOOL_ERASER  = 1,
    TOOL_FILL    = 2,
    TOOL_DROPPER = 3
};

/* Presets */
enum {
    PRESET_ROBOT = 0,
    PRESET_STAR  = 1
};

/* Palette indices: 0 = transparent, 1..16 = palette colors */
enum {
    C_TRANS  = 0,
    C_INK    = 1,
    C_SLATE  = 2,
    C_STEEL  = 3,
    C_SILVER = 4,
    C_WHITE  = 5,
    C_RED    = 6,
    C_ORANGE = 7,
    C_GOLD   = 8,
    C_CREAM  = 9,
    C_GREEN  = 10,
    C_CYAN   = 11,
    C_BLUE   = 12,
    C_NAVY   = 13,
    C_VIOLET = 14,
    C_PINK   = 15,
    C_BRONZE = 16
};

static const unsigned palette_rgb[16] = {
    0x141824u, /* 1  Ink Black   */
    0x333c57u, /* 2  Slate Dark  */
    0x566c86u, /* 3  Steel Mid   */
    0x94b0c2u, /* 4  Silver      */
    0xf4f4f4u, /* 5  Pure White  */
    0xef3e5bu, /* 6  Ruby Red    */
    0xf97316u, /* 7  Flame Org   */
    0xfacc15u, /* 8  Sun Gold    */
    0xfef08au, /* 9  Star Cream  */
    0x38b764u, /* 10 Leaf Green  */
    0x73eff7u, /* 11 Neon Cyan   */
    0x3b82f6u, /* 12 Cobalt Blue */
    0x25408fu, /* 13 Deep Navy   */
    0xa855f7u, /* 14 Violet      */
    0xf472b6u, /* 15 Bubble Pink */
    0xb45309u  /* 16 Warm Bronze */
};

static const char *const palette_names[16] = {
    "Ink Black",   "Slate Dark",  "Steel Mid",   "Silver",
    "Pure White",  "Ruby Red",    "Flame Org",   "Sun Gold",
    "Star Cream",  "Leaf Green",  "Neon Cyan",   "Cobalt Blue",
    "Deep Navy",   "Violet",      "Bubble Pink", "Warm Bronze"
};

static const char *const tool_names[4] = {
    "Pencil", "Eraser", "Fill", "Dropper"
};

typedef struct {
    int frame_idx;
    unsigned char pixels[SPR_PIXELS];
} UndoEntry;

/* Heap-allocated buffers via vibe_alloc */
static unsigned char *spr_frames = (unsigned char *)0;
static UndoEntry *undo_ring = (UndoEntry *)0;
static unsigned char *spr_scratch = (unsigned char *)0;

/* Application state */
static int cur_frame   = 0;
static int play_frame  = 0;
static int playing     = 0;
static int fps         = 8;
static int onion_skin  = 1;
static int show_grid   = 1;
static int sym_h       = 0;
static int brush_size  = 1;
static int cur_tool    = TOOL_PENCIL;
static int cur_color   = C_CYAN;
static int cur_preset  = PRESET_ROBOT;
static int want_quit   = 0;
static int last_px     = -1;
static int last_py     = -1;

static int undo_head   = 0;
static int undo_count  = 0;

static char status_msg[96];
static char export_msg[48];
static int export_ok   = 0;
static int need_reblit = 0;

/* --- Small string builder helpers (freestanding, zero libc) --- */

static void str_cat(char *dst, int cap, const char *src) {
    int len = ag_slen(dst);
    int i = 0;
    while (src && src[i] && len + i < cap - 1) {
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

static void set_status(const char *msg) {
    ag_scpy(status_msg, msg, (int)sizeof(status_msg));
}

/* --- Frame buffer & Undo helpers --- */

static unsigned char *frame_ptr(int f) {
    if (f < 0 || f >= NUM_FRAMES) f = 0;
    return spr_frames + f * SPR_PIXELS;
}

static unsigned char frame_get(int f, int x, int y) {
    if ((unsigned)x >= (unsigned)SPR_W || (unsigned)y >= (unsigned)SPR_H)
        return C_TRANS;
    return frame_ptr(f)[y * SPR_W + x];
}

static void frame_set(int f, int x, int y, unsigned char c) {
    if ((unsigned)x >= (unsigned)SPR_W || (unsigned)y >= (unsigned)SPR_H)
        return;
    frame_ptr(f)[y * SPR_W + x] = c;
}

static void undo_clear(void) {
    undo_head = 0;
    undo_count = 0;
}

static void undo_push(int f) {
    if (!undo_ring || f < 0 || f >= NUM_FRAMES) return;
    undo_ring[undo_head].frame_idx = f;
    vu_memcpy(undo_ring[undo_head].pixels, frame_ptr(f), SPR_PIXELS);
    undo_head = (undo_head + 1) % UNDO_MAX;
    if (undo_count < UNDO_MAX) ++undo_count;
}

static int action_undo(void) {
    if (!undo_ring || undo_count <= 0) {
        set_status("Nothing to undo");
        return 0;
    }
    undo_head = (undo_head + UNDO_MAX - 1) % UNDO_MAX;
    --undo_count;
    int f = undo_ring[undo_head].frame_idx;
    if (f >= 0 && f < NUM_FRAMES) {
        vu_memcpy(frame_ptr(f), undo_ring[undo_head].pixels, SPR_PIXELS);
        cur_frame = f;
        play_frame = f;
        status_msg[0] = 0;
        str_cat(status_msg, (int)sizeof(status_msg), "Undid edit on F");
        str_cat_int(status_msg, (int)sizeof(status_msg), f + 1);
    }
    return 1;
}

/* --- Sprite-level integer drawing primitives (for presets) --- */

static void sp_px(unsigned char *buf, int x, int y, unsigned char c) {
    if ((unsigned)x < (unsigned)SPR_W && (unsigned)y < (unsigned)SPR_H)
        buf[y * SPR_W + x] = c;
}

static void sp_px_empty(unsigned char *buf, int x, int y, unsigned char c) {
    if ((unsigned)x < (unsigned)SPR_W && (unsigned)y < (unsigned)SPR_H) {
        if (buf[y * SPR_W + x] == C_TRANS)
            buf[y * SPR_W + x] = c;
    }
}

static void sp_rect(unsigned char *buf, int x, int y, int w, int h, unsigned char c) {
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i)
            sp_px(buf, x + i, y + j, c);
}

static void sp_rbox(unsigned char *buf, int x, int y, int w, int h, unsigned char c) {
    for (int j = 0; j < h; ++j) {
        for (int i = 0; i < w; ++i) {
            if ((i == 0 || i == w - 1) && (j == 0 || j == h - 1)) continue;
            sp_px(buf, x + i, y + j, c);
        }
    }
}

static void sp_line(unsigned char *buf, int x0, int y0, int x1, int y1,
                    int thick, unsigned char c) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        sp_px(buf, x0, y0, c);
        if (thick > 1) {
            sp_px(buf, x0 + 1, y0, c);
            sp_px(buf, x0, y0 + 1, c);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void sp_shadow(unsigned char *buf, int cx, int y, int rx) {
    if (rx < 2) rx = 2;
    for (int dx = -rx; dx <= rx; ++dx) {
        unsigned char c = (ag_abs(dx) <= rx - 2) ? C_INK : C_SLATE;
        sp_px_empty(buf, cx + dx, y, c);
    }
}

static void sp_tri(unsigned char *buf, int x0, int y0, int x1, int y1,
                   int x2, int y2, unsigned char c) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    for (int y = ag_max(y0, 0); y <= ag_min(y2, SPR_H - 1); ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        for (int x = ag_max(ax, 0); x <= ag_min(bx, SPR_W - 1); ++x)
            buf[y * SPR_W + x] = c;
    }
}

/* Crisp 1-pixel 4-connected outline pass around non-transparent silhouette */
static void sp_outline(unsigned char *buf, unsigned char outline_c) {
    vu_memcpy(spr_scratch, buf, SPR_PIXELS);
    for (int y = 0; y < SPR_H; ++y) {
        for (int x = 0; x < SPR_W; ++x) {
            if (spr_scratch[y * SPR_W + x] != C_TRANS) continue;
            int touch = 0;
            if (x > 0 && spr_scratch[y * SPR_W + (x - 1)] != C_TRANS) touch = 1;
            else if (x < SPR_W - 1 && spr_scratch[y * SPR_W + (x + 1)] != C_TRANS) touch = 1;
            else if (y > 0 && spr_scratch[(y - 1) * SPR_W + x] != C_TRANS) touch = 1;
            else if (y < SPR_H - 1 && spr_scratch[(y + 1) * SPR_W + x] != C_TRANS) touch = 1;
            if (touch) buf[y * SPR_W + x] = outline_c;
        }
    }
}

/* --- Preset 1: AstroBot (Charming 8-frame Walking Robot + Twinkling Star) --- */

static void load_preset_robot(void) {
    static const int bob[8]    = {  0, -1, -2, -1,  0, -1, -2, -1 };
    static const int legL_x[8] = { -2,  0,  2,  3,  2,  0, -2, -3 };
    static const int legL_y[8] = {  0, -1, -1,  0,  0,  0,  0, -1 };
    static const int legR_x[8] = {  2,  0, -2, -3, -2,  0,  2,  3 };
    static const int legR_y[8] = {  0,  0,  0, -1,  0, -1, -1,  0 };
    static const int armL_x[8] = {  2,  1, -1, -2, -1,  0,  1,  2 };
    static const int armL_y[8] = {  0, -1, -1,  0,  0,  1,  1,  0 };
    static const int armR_x[8] = { -2, -1,  1,  2,  1,  0, -1, -2 };
    static const int armR_y[8] = {  0,  1,  1,  0,  0, -1, -1,  0 };
    static const int ant_dx[8] = {  0,  1,  1,  0,  0, -1, -1,  0 };
    static const int star_y[8] = {  7,  6,  5,  6,  7,  8,  9,  8 };
    static const unsigned char ant_c[8] = {
        C_GOLD, C_CREAM, C_WHITE, C_CREAM, C_GOLD, C_ORANGE, C_GOLD, C_CREAM
    };

    for (int f = 0; f < NUM_FRAMES; ++f) {
        unsigned char *buf = frame_ptr(f);
        vu_memset(buf, C_TRANS, SPR_PIXELS);
        int by = bob[f];

        /* Back leg (right) */
        int rx_hip = 17, ry_hip = 22 + by;
        int rx_ft  = 17 + legR_x[f], ry_ft = 26 + legR_y[f];
        sp_line(buf, rx_hip, ry_hip, rx_ft, ry_ft, 2, C_SLATE);
        sp_rect(buf, rx_ft - 1, ry_ft + 1, 4, 2, C_RED);
        sp_px(buf, rx_ft + 2, ry_ft + 1, C_ORANGE);

        /* Front leg (left) */
        int lx_hip = 12, ly_hip = 22 + by;
        int lx_ft  = 12 + legL_x[f], ly_ft = 26 + legL_y[f];
        sp_line(buf, lx_hip, ly_hip, lx_ft, ly_ft, 2, C_STEEL);
        sp_px(buf, lx_hip, ly_hip + 1, C_SILVER);
        sp_rect(buf, lx_ft - 1, ly_ft + 1, 4, 2, C_RED);
        sp_px(buf, lx_ft + 2, ly_ft + 1, C_WHITE);
        sp_px(buf, lx_ft,     ly_ft + 1, C_ORANGE);

        /* Back arm (right side of torso) */
        int rax0 = 20, ray0 = 16 + by;
        int rax1 = 22 + armR_x[f], ray1 = 20 + by + armR_y[f];
        sp_line(buf, rax0, ray0, rax1, ray1, 2, C_SLATE);
        sp_rect(buf, rax1, ray1, 2, 2, C_RED);

        /* Torso */
        sp_rbox(buf, 10, 15 + by, 11, 8, C_BLUE);
        sp_rect(buf, 11, 15 + by, 8, 1, C_CYAN);     /* shoulder highlight */
        sp_rect(buf, 19, 16 + by, 2, 6, C_NAVY);     /* right side shade */
        sp_rect(buf, 10, 21 + by, 11, 2, C_SLATE);   /* belt */
        sp_rect(buf, 14, 21 + by, 3, 2, C_GOLD);     /* buckle */
        sp_px(buf, 15, 21 + by, C_CREAM);

        /* Chest energy display (3 chasing LEDs) */
        sp_rect(buf, 12, 17 + by, 7, 3, C_NAVY);
        int active_led = f % 3;
        for (int led = 0; led < 3; ++led) {
            unsigned char lc = C_SLATE;
            if (led == active_led) lc = (led == 0) ? C_CYAN : (led == 1 ? C_GREEN : C_GOLD);
            else if (led == (active_led + 2) % 3) lc = C_STEEL;
            sp_px(buf, 13 + led * 2, 18 + by, lc);
        }

        /* Front arm (left side of torso) */
        int lax0 = 9, lay0 = 16 + by;
        int lax1 = 7 + armL_x[f], lay1 = 20 + by + armL_y[f];
        sp_line(buf, lax0, lay0, lax1, lay1, 2, C_STEEL);
        sp_px(buf, lax0, lay0, C_SILVER);
        sp_rect(buf, lax1 - 1, lay1, 3, 2, C_RED);
        sp_px(buf, lax1, lay1, C_ORANGE);

        /* Neck */
        sp_rect(buf, 13, 15 + by, 5, 1, C_SLATE);

        /* Head (chunky rounded retro-bot helmet) */
        sp_rbox(buf, 8, 7 + by, 15, 8, C_STEEL);
        sp_rect(buf, 9, 7 + by, 13, 2, C_SILVER);    /* top metal sheen */
        sp_rect(buf, 10, 7 + by, 4, 1, C_WHITE);     /* bright specular glint */
        sp_rect(buf, 9, 14 + by, 13, 1, C_SLATE);    /* chin shadow */
        /* Ear bolts */
        sp_rect(buf, 7, 10 + by, 1, 2, C_RED);
        sp_rect(buf, 23, 10 + by, 1, 2, C_RED);
        sp_px(buf, 7, 10 + by, C_ORANGE);

        /* Dark Visor */
        sp_rect(buf, 10, 9 + by, 11, 5, C_NAVY);
        sp_rect(buf, 11, 9 + by, 9, 4, C_INK);

        /* Expressive Glowing Eyes */
        if (f == 6) {
            /* Cute blink frame */
            sp_rect(buf, 12, 11 + by, 3, 1, C_CYAN);
            sp_rect(buf, 17, 11 + by, 3, 1, C_CYAN);
        } else {
            sp_rect(buf, 12, 10 + by, 2, 3, C_CYAN);
            sp_rect(buf, 18, 10 + by, 2, 3, C_CYAN);
            sp_px(buf, 12, 10 + by, C_WHITE);
            sp_px(buf, 18, 10 + by, C_WHITE);
            /* Subtle happy visor smile on upbeat bounce frames */
            if (f == 2 || f == 3 || f == 7) {
                sp_px(buf, 15, 12 + by, C_CYAN);
                sp_px(buf, 16, 12 + by, C_CYAN);
            }
        }

        /* Springy Antenna */
        int ax = 15 + ant_dx[f];
        sp_line(buf, 15, 6 + by, ax, 5 + by, 1, C_SILVER);
        sp_rect(buf, ax, 3 + by, 2, 2, ant_c[f]);
        sp_px(buf, ax, 3 + by, C_WHITE);

        /* Crisp 1px pixel-art contour */
        sp_outline(buf, C_INK);

        /* Clean horizontal ground shadow */
        int sh_rx = (by == -2) ? 5 : (by == -1 ? 6 : 7);
        sp_shadow(buf, 15, 30, sh_rx);

        /* Floating companion twinkle star on the right */
        int sx = 27;
        int sy = star_y[f];
        if ((f & 1) == 0) {
            sp_px(buf, sx, sy, C_WHITE);
            sp_px(buf, sx - 1, sy, C_GOLD);
            sp_px(buf, sx + 1, sy, C_GOLD);
            sp_px(buf, sx, sy - 1, C_CREAM);
            sp_px(buf, sx, sy + 1, C_GOLD);
        } else {
            sp_px(buf, sx, sy, C_CREAM);
            sp_px(buf, sx - 1, sy - 1, C_GOLD);
            sp_px(buf, sx + 1, sy - 1, C_GOLD);
            sp_px(buf, sx - 1, sy + 1, C_ORANGE);
            sp_px(buf, sx + 1, sy + 1, C_ORANGE);
        }

        /* Tiny step dust puff behind pushing foot on contact frames */
        if (f == 0 || f == 4) {
            sp_px_empty(buf, 6, 28, C_SILVER);
            sp_px_empty(buf, 5, 29, C_STEEL);
        } else if (f == 1 || f == 5) {
            sp_px_empty(buf, 4, 27, C_STEEL);
        }
    }

    cur_preset = PRESET_ROBOT;
    cur_frame = 0;
    play_frame = 0;
    undo_clear();
    set_status("AstroBot (8-frame walk loop) - Space to Play");
}

/* --- Preset 2: Bouncing Star (8-frame Squash-and-Stretch Smiling Star) --- */

static void load_preset_star(void) {
    static const int y_off[8]   = {   5,   1,  -2,  -4,  -5,  -3,   0,   4 };
    static const int sx_pct[8]  = { 120,  94,  98, 102, 104,  98,  92, 115 };
    static const int sy_pct[8]  = {  78, 110, 104, 100,  96, 104, 110,  84 };
    static const int rot_deg[8] = {   0,  -8,  -4,   0,   4,   8,   4,   0 };

    for (int f = 0; f < NUM_FRAMES; ++f) {
        unsigned char *buf = frame_ptr(f);
        vu_memset(buf, C_TRANS, SPR_PIXELS);

        int cx = 16;
        int cy = 16 + y_off[f];
        int vx[10], vy[10];

        for (int k = 0; k < 10; ++k) {
            int ang = -90 + rot_deg[f] + k * 36;
            int rad = (k & 1) ? 58 : 104; /* plump classic star proportions (x10) */
            int dx = (ag_cos256(ang) * rad * sx_pct[f]) / (256 * 1000);
            int dy = (ag_sin256(ang) * rad * sy_pct[f]) / (256 * 1000);
            vx[k] = cx + dx;
            vy[k] = cy + dy;
        }

        /* Fill star body in Sun Gold */
        for (int k = 0; k < 10; ++k) {
            int n = (k + 1) % 10;
            sp_tri(buf, cx, cy, vx[k], vy[k], vx[n], vy[n], C_GOLD);
        }

        /* Add cel-shading (top-left cream highlight, bottom-right warm orange) */
        for (int y = 0; y < SPR_H; ++y) {
            for (int x = 0; x < SPR_W; ++x) {
                if (buf[y * SPR_W + x] != C_GOLD) continue;
                int dx = x - cx;
                int dy = y - cy;
                if (dx + dy <= -4) buf[y * SPR_W + x] = C_CREAM;
                else if (dx + dy >= 5) buf[y * SPR_W + x] = C_ORANGE;
            }
        }
        /* Top specular glint */
        sp_px(buf, cx - 1, cy - 5, C_WHITE);
        sp_px(buf, cx,     cy - 6, C_WHITE);

        /* Crisp dark outline around the star */
        sp_outline(buf, C_INK);

        /* Kawaii Face */
        if (f == 0 || f == 7) {
            /* Squished happy > < / ^ ^ bounce eyes */
            sp_px(buf, cx - 3, cy,     C_INK);
            sp_px(buf, cx - 2, cy - 1, C_INK);
            sp_px(buf, cx - 1, cy,     C_INK);
            sp_px(buf, cx + 1, cy,     C_INK);
            sp_px(buf, cx + 2, cy - 1, C_INK);
            sp_px(buf, cx + 3, cy,     C_INK);
        } else {
            /* Big shiny anime-style pixel eyes */
            sp_rect(buf, cx - 3, cy - 2, 2, 3, C_INK);
            sp_rect(buf, cx + 2, cy - 2, 2, 3, C_INK);
            sp_px(buf, cx - 3, cy - 2, C_WHITE);
            sp_px(buf, cx + 2, cy - 2, C_WHITE);
        }
        /* Rosy cheeks + tiny smile */
        sp_px(buf, cx - 4, cy + 1, C_PINK);
        sp_px(buf, cx + 4, cy + 1, C_PINK);
        sp_px(buf, cx,     cy + 2, C_BRONZE);
        if (f >= 2 && f <= 5) {
            sp_px(buf, cx - 1, cy + 1, C_BRONZE);
            sp_px(buf, cx + 1, cy + 1, C_BRONZE);
        }

        /* Ground shadow (wider on squash impact, small at peak) */
        int sh_rx = 7 + y_off[f] / 2;
        if (sh_rx < 3) sh_rx = 3;
        sp_shadow(buf, 16, 30, sh_rx);

        /* Impact dust puffs on frames 0 and 7 */
        if (f == 0 || f == 7) {
            sp_px_empty(buf, 5, 28, C_WHITE);
            sp_px_empty(buf, 4, 29, C_SILVER);
            sp_px_empty(buf, 27, 28, C_WHITE);
            sp_px_empty(buf, 28, 29, C_SILVER);
        }

        /* Orbiting magic sparkles */
        int s1x = 4 + ((f * 3) % 6);
        int s1y = 5 + ((f * 2) % 7);
        int s2x = 27 - ((f * 2) % 5);
        int s2y = 4 + (((f + 3) * 2) % 8);
        sp_px_empty(buf, s1x, s1y, (f & 1) ? C_WHITE : C_CYAN);
        sp_px_empty(buf, s2x, s2y, (f & 1) ? C_CREAM : C_PINK);
        if ((f & 1) == 0) {
            sp_px_empty(buf, s2x - 1, s2y, C_GOLD);
            sp_px_empty(buf, s2x + 1, s2y, C_GOLD);
            sp_px_empty(buf, s2x, s2y - 1, C_GOLD);
            sp_px_empty(buf, s2x, s2y + 1, C_GOLD);
        }
    }

    cur_preset = PRESET_STAR;
    cur_frame = 0;
    play_frame = 0;
    undo_clear();
    set_status("Bouncing Star (8-frame loop) - Space to Play");
}

/* --- Pixel Editing Tools & Frame Operations --- */

static void apply_brush_at(int f, int px, int py, unsigned char c) {
    int sz = (brush_size == 2) ? 2 : 1;
    for (int dy = 0; dy < sz; ++dy) {
        for (int dx = 0; dx < sz; ++dx) {
            int x = px + dx;
            int y = py + dy;
            frame_set(f, x, y, c);
            if (sym_h) frame_set(f, (SPR_W - 1) - x, y, c);
        }
    }
}

static int flood_fill_from(int f, int sx, int sy, unsigned char target, unsigned char rep) {
    if ((unsigned)sx >= (unsigned)SPR_W || (unsigned)sy >= (unsigned)SPR_H) return 0;
    if (target == rep) return 0;
    if (frame_get(f, sx, sy) != target) return 0;

    unsigned short queue[SPR_PIXELS];
    int head = 0, tail = 0;
    frame_set(f, sx, sy, rep);
    queue[tail++] = (unsigned short)((sy << 5) | sx);

    int filled = 0;
    while (head < tail) {
        unsigned short pos = queue[head++];
        int x = (int)(pos & 31u);
        int y = (int)(pos >> 5);
        ++filled;
        if (x > 0 && frame_get(f, x - 1, y) == target && tail < SPR_PIXELS) {
            frame_set(f, x - 1, y, rep);
            queue[tail++] = (unsigned short)((y << 5) | (x - 1));
        }
        if (x < SPR_W - 1 && frame_get(f, x + 1, y) == target && tail < SPR_PIXELS) {
            frame_set(f, x + 1, y, rep);
            queue[tail++] = (unsigned short)((y << 5) | (x + 1));
        }
        if (y > 0 && frame_get(f, x, y - 1) == target && tail < SPR_PIXELS) {
            frame_set(f, x, y - 1, rep);
            queue[tail++] = (unsigned short)(((y - 1) << 5) | x);
        }
        if (y < SPR_H - 1 && frame_get(f, x, y + 1) == target && tail < SPR_PIXELS) {
            frame_set(f, x, y + 1, rep);
            queue[tail++] = (unsigned short)(((y + 1) << 5) | x);
        }
    }
    return filled;
}

static void apply_canvas_click(int px, int py) {
    if ((unsigned)px >= (unsigned)SPR_W || (unsigned)py >= (unsigned)SPR_H) return;
    if (playing) {
        playing = 0;
        cur_frame = play_frame;
    }
    last_px = px;
    last_py = py;

    if (cur_tool == TOOL_PENCIL) {
        undo_push(cur_frame);
        apply_brush_at(cur_frame, px, py, (unsigned char)cur_color);
        status_msg[0] = 0;
        str_cat(status_msg, (int)sizeof(status_msg), "Painted (");
        str_cat_int(status_msg, (int)sizeof(status_msg), px);
        str_cat(status_msg, (int)sizeof(status_msg), ",");
        str_cat_int(status_msg, (int)sizeof(status_msg), py);
        str_cat(status_msg, (int)sizeof(status_msg), ") ");
        str_cat(status_msg, (int)sizeof(status_msg), palette_names[cur_color - 1]);
    } else if (cur_tool == TOOL_ERASER) {
        undo_push(cur_frame);
        apply_brush_at(cur_frame, px, py, C_TRANS);
        status_msg[0] = 0;
        str_cat(status_msg, (int)sizeof(status_msg), "Erased (");
        str_cat_int(status_msg, (int)sizeof(status_msg), px);
        str_cat(status_msg, (int)sizeof(status_msg), ",");
        str_cat_int(status_msg, (int)sizeof(status_msg), py);
        str_cat(status_msg, (int)sizeof(status_msg), ")");
    } else if (cur_tool == TOOL_FILL) {
        unsigned char target = frame_get(cur_frame, px, py);
        unsigned char rep = (unsigned char)cur_color;
        if (target == rep) {
            set_status("Fill: already that color");
            return;
        }
        undo_push(cur_frame);
        int n = flood_fill_from(cur_frame, px, py, target, rep);
        if (sym_h) {
            n += flood_fill_from(cur_frame, (SPR_W - 1) - px, py, target, rep);
        }
        status_msg[0] = 0;
        str_cat(status_msg, (int)sizeof(status_msg), "Flood filled ");
        str_cat_int(status_msg, (int)sizeof(status_msg), n);
        str_cat(status_msg, (int)sizeof(status_msg), " px");
    } else if (cur_tool == TOOL_DROPPER) {
        unsigned char c = frame_get(cur_frame, px, py);
        if (c >= 1 && c <= 16) {
            cur_color = (int)c;
            cur_tool = TOOL_PENCIL;
            status_msg[0] = 0;
            str_cat(status_msg, (int)sizeof(status_msg), "Picked #");
            str_cat_int(status_msg, (int)sizeof(status_msg), c);
            str_cat(status_msg, (int)sizeof(status_msg), " ");
            str_cat(status_msg, (int)sizeof(status_msg), palette_names[c - 1]);
        } else {
            set_status("Eyedropper: transparent pixel");
        }
    }
}

static void action_mirror_h(int f) {
    undo_push(f);
    unsigned char *buf = frame_ptr(f);
    for (int y = 0; y < SPR_H; ++y) {
        unsigned char *row = buf + y * SPR_W;
        for (int x = 0; x < SPR_W / 2; ++x) {
            unsigned char t = row[x];
            row[x] = row[SPR_W - 1 - x];
            row[SPR_W - 1 - x] = t;
        }
    }
    status_msg[0] = 0;
    str_cat(status_msg, (int)sizeof(status_msg), "Mirrored F");
    str_cat_int(status_msg, (int)sizeof(status_msg), f + 1);
    str_cat(status_msg, (int)sizeof(status_msg), " horizontally");
}

static void action_flip_v(int f) {
    undo_push(f);
    unsigned char *buf = frame_ptr(f);
    for (int y = 0; y < SPR_H / 2; ++y) {
        unsigned char *r0 = buf + y * SPR_W;
        unsigned char *r1 = buf + (SPR_H - 1 - y) * SPR_W;
        for (int x = 0; x < SPR_W; ++x) {
            unsigned char t = r0[x];
            r0[x] = r1[x];
            r1[x] = t;
        }
    }
    status_msg[0] = 0;
    str_cat(status_msg, (int)sizeof(status_msg), "Flipped F");
    str_cat_int(status_msg, (int)sizeof(status_msg), f + 1);
    str_cat(status_msg, (int)sizeof(status_msg), " vertically");
}

static void action_dup_frame(void) {
    int src = cur_frame;
    int dst = (cur_frame + 1) % NUM_FRAMES;
    undo_push(dst);
    vu_memcpy(frame_ptr(dst), frame_ptr(src), SPR_PIXELS);
    cur_frame = dst;
    play_frame = dst;
    status_msg[0] = 0;
    str_cat(status_msg, (int)sizeof(status_msg), "Duplicated F");
    str_cat_int(status_msg, (int)sizeof(status_msg), src + 1);
    str_cat(status_msg, (int)sizeof(status_msg), " -> F");
    str_cat_int(status_msg, (int)sizeof(status_msg), dst + 1);
}

static void action_clear_frame(int f) {
    undo_push(f);
    vu_memset(frame_ptr(f), C_TRANS, SPR_PIXELS);
    status_msg[0] = 0;
    str_cat(status_msg, (int)sizeof(status_msg), "Cleared F");
    str_cat_int(status_msg, (int)sizeof(status_msg), f + 1);
}

static void action_shift(int f, int dx, int dy) {
    undo_push(f);
    unsigned char *buf = frame_ptr(f);
    vu_memcpy(spr_scratch, buf, SPR_PIXELS);
    vu_memset(buf, C_TRANS, SPR_PIXELS);
    for (int y = 0; y < SPR_H; ++y) {
        int ny = y + dy;
        if ((unsigned)ny >= (unsigned)SPR_H) continue;
        for (int x = 0; x < SPR_W; ++x) {
            int nx = x + dx;
            if ((unsigned)nx >= (unsigned)SPR_W) continue;
            buf[ny * SPR_W + nx] = spr_scratch[y * SPR_W + x];
        }
    }
    set_status("Nudged frame 1px");
}

/* --- 4x2 Sprite Sheet Renderer & 24-bit BMP Exporter --- */

static void render_sprite_sheet(int ox, int oy) {
    for (int f = 0; f < NUM_FRAMES; ++f) {
        int col = f % SHEET_COLS;
        int row = f / SHEET_COLS;
        int bx = ox + col * SPR_W;
        int by = oy + row * SPR_H;
        unsigned bg = ((col + row) & 1) ? 0x161f30u : 0x101724u;
        const unsigned char *src = frame_ptr(f);
        for (int y = 0; y < SPR_H; ++y) {
            for (int x = 0; x < SPR_W; ++x) {
                unsigned char c = src[y * SPR_W + x];
                unsigned rgb = (c >= 1 && c <= 16) ? palette_rgb[c - 1] : bg;
                ag_px(bx + x, by + y, rgb);
            }
        }
    }
}

static long export_sprite_sheet_path(const char *path) {
    render_sprite_sheet(0, 0);
    return ag_save_bmp_region(path, 0, 0, SHEET_W, SHEET_H);
}

static void export_interactive(void) {
    char path[64];
    long rc = export_sprite_sheet_path("/home/user/spritesheet.bmp");
    if (rc >= 0) {
        ag_scpy(export_msg, "spritesheet.bmp (128x64)", (int)sizeof(export_msg));
        export_ok = 1;
        set_status("Exported 4x2 BMP -> /home/user/spritesheet.bmp");
        need_reblit = 1;
        return;
    }

    if (rc == -VIBE_EEXIST) {
        for (int idx = 2; idx <= 99; ++idx) {
            path[0] = 0;
            str_cat(path, (int)sizeof(path), "/home/user/spritesheet");
            str_cat_int(path, (int)sizeof(path), idx);
            str_cat(path, (int)sizeof(path), ".bmp");
            rc = export_sprite_sheet_path(path);
            if (rc >= 0) {
                export_msg[0] = 0;
                str_cat(export_msg, (int)sizeof(export_msg), "spritesheet");
                str_cat_int(export_msg, (int)sizeof(export_msg), idx);
                str_cat(export_msg, (int)sizeof(export_msg), ".bmp");
                export_ok = 1;
                status_msg[0] = 0;
                str_cat(status_msg, (int)sizeof(status_msg), "Exported 4x2 BMP -> ");
                str_cat(status_msg, (int)sizeof(status_msg), path);
                need_reblit = 1;
                return;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }

    export_ok = 0;
    export_msg[0] = 0;
    str_cat(export_msg, (int)sizeof(export_msg), "Export err ");
    str_cat_int(export_msg, (int)sizeof(export_msg), rc);
    status_msg[0] = 0;
    str_cat(status_msg, (int)sizeof(status_msg), "BMP export failed (code ");
    str_cat_int(status_msg, (int)sizeof(status_msg), rc);
    str_cat(status_msg, (int)sizeof(status_msg), ")");
    need_reblit = 1;
}

/* --- Studio UI Rendering & Immediate-Mode Interaction --- */

static void draw_sprite_scaled(int f, int ox, int oy, int scale, int checker_step) {
    const unsigned char *src = frame_ptr(f);
    for (int y = 0; y < SPR_H; ++y) {
        for (int x = 0; x < SPR_W; ++x) {
            unsigned char c = src[y * SPR_W + x];
            unsigned rgb;
            if (c >= 1 && c <= 16) {
                rgb = palette_rgb[c - 1];
            } else {
                int chk = ((x / checker_step) + (y / checker_step)) & 1;
                rgb = chk ? 0x182030u : 0x111724u;
            }
            if (scale == 1) {
                ag_px(ox + x, oy + y, rgb);
            } else {
                ag_rect(ox + x * scale, oy + y * scale, scale, scale, rgb);
            }
        }
    }
}

static unsigned compute_onion_bg(int px, int py, int active_f) {
    unsigned bg = ((px + py) & 1) ? 0x171f2eu : 0x101622u;
    if (!onion_skin || playing) return bg;

    int prev_f = (active_f + NUM_FRAMES - 1) % NUM_FRAMES;
    int next_f = (active_f + 1) % NUM_FRAMES;
    unsigned char pc = frame_get(prev_f, px, py);
    unsigned char nc = frame_get(next_f, px, py);

    if (pc >= 1 && pc <= 16) {
        unsigned ghost_b = ag_blend(palette_rgb[pc - 1], 0x2563ebu, 176);
        bg = ag_blend(bg, ghost_b, 112);
    }
    if (nc >= 1 && nc <= 16) {
        unsigned ghost_g = ag_blend(palette_rgb[nc - 1], 0x22c55eu, 176);
        bg = ag_blend(bg, ghost_g, 112);
    }
    return bg;
}

static int draw_canvas_editor(int clicked, int mx, int my) {
    int active_f = playing ? play_frame : cur_frame;
    unsigned border = playing ? AG_OK : (onion_skin ? AG_ACCENT : AG_BORDER2);

    ag_panel(CANVAS_BOX_X, CANVAS_BOX_Y, CANVAS_BOX_W, CANVAS_BOX_H, AG_WELL, border);
    ag_frame(CANVAS_BOX_X + 1, CANVAS_BOX_Y + 1, CANVAS_BOX_W - 2, CANVAS_BOX_H - 2, AG_WELL);

    for (int py = 0; py < SPR_H; ++py) {
        int sy = CANVAS_Y + py * CANVAS_ZOOM;
        for (int px = 0; px < SPR_W; ++px) {
            int sx = CANVAS_X + px * CANVAS_ZOOM;
            unsigned char c = frame_get(active_f, px, py);
            unsigned rgb;
            if (c >= 1 && c <= 16) {
                rgb = palette_rgb[c - 1];
            } else {
                rgb = compute_onion_bg(px, py, active_f);
            }
            ag_rect(sx, sy, CANVAS_ZOOM, CANVAS_ZOOM, rgb);

            if (show_grid) {
                unsigned gcol = ag_blend(rgb, 0x0b0f17u, 52);
                if (c == C_TRANS) gcol = ag_blend(rgb, 0x384a6eu, 45);
                ag_rect(sx + CANVAS_ZOOM - 1, sy, 1, CANVAS_ZOOM, gcol);
                ag_rect(sx, sy + CANVAS_ZOOM - 1, CANVAS_ZOOM, 1, gcol);
            }
        }
    }

    /* Subtle 8x8 tile crosshairs to aid sprite proportions */
    if (show_grid) {
        for (int q = 8; q < SPR_W; q += 8) {
            int gx = CANVAS_X + q * CANVAS_ZOOM - 1;
            int gy = CANVAS_Y + q * CANVAS_ZOOM - 1;
            for (int t = 0; t < CANVAS_H; t += 4) {
                ag_px_a(gx, CANVAS_Y + t, 0x64748bu, 90);
                ag_px_a(CANVAS_X + t, gy, 0x64748bu, 90);
            }
        }
    }

    /* Symmetry vertical guide when Mirror-Draw mode is active */
    if (sym_h) {
        int mid_x = CANVAS_X + (SPR_W / 2) * CANVAS_ZOOM;
        for (int y = CANVAS_Y; y < CANVAS_Y + CANVAS_H; y += 6) {
            ag_rect(mid_x - 1, y, 2, 3, AG_WARN);
        }
    }

    /* Subtle highlight around last clicked pixel */
    if (!playing && last_px >= 0 && last_py >= 0) {
        int hx = CANVAS_X + last_px * CANVAS_ZOOM;
        int hy = CANVAS_Y + last_py * CANVAS_ZOOM;
        ag_frame(hx, hy, CANVAS_ZOOM, CANVAS_ZOOM, AG_ACCENT);
    }

    if (clicked && ag_hit(mx, my, CANVAS_X, CANVAS_Y, CANVAS_W, CANVAS_H)) {
        int px = (mx - CANVAS_X) / CANVAS_ZOOM;
        int py = (my - CANVAS_Y) / CANVAS_ZOOM;
        apply_canvas_click(px, py);
        return 1;
    }
    return 0;
}

static int draw_left_panel(int clicked, int mx, int my) {
    int changed = 0;
    ag_panel(LEFT_X, LEFT_Y, LEFT_W, LEFT_H, AG_PANEL, AG_BORDER);

    int x0 = LEFT_X + 6;  /* 12 */
    int x1 = LEFT_X + 95; /* 101 */
    int bw = 83;

    /* Tools */
    ag_text(x0, LEFT_Y + 5, "TOOLS", AG_MUTED);
    if (ag_button(x0, LEFT_Y + 15, bw, 18, "1 Pencil", cur_tool == TOOL_PENCIL,
                  AG_ACCENT, clicked, mx, my)) {
        cur_tool = TOOL_PENCIL;
        set_status("Tool: Pencil");
        changed = 1;
    }
    if (ag_button(x1, LEFT_Y + 15, bw, 18, "2 Eraser", cur_tool == TOOL_ERASER,
                  AG_ACCENT, clicked, mx, my)) {
        cur_tool = TOOL_ERASER;
        set_status("Tool: Eraser");
        changed = 1;
    }
    if (ag_button(x0, LEFT_Y + 36, bw, 18, "3 Fill", cur_tool == TOOL_FILL,
                  AG_ACCENT, clicked, mx, my)) {
        cur_tool = TOOL_FILL;
        set_status("Tool: Flood Fill");
        changed = 1;
    }
    if (ag_button(x1, LEFT_Y + 36, bw, 18, "4 Dropper", cur_tool == TOOL_DROPPER,
                  AG_ACCENT, clicked, mx, my)) {
        cur_tool = TOOL_DROPPER;
        set_status("Tool: Eyedropper");
        changed = 1;
    }
    if (ag_button(x0, LEFT_Y + 57, bw, 18, sym_h ? "Sym H: ON" : "Sym H: OFF",
                  sym_h, AG_WARN, clicked, mx, my)) {
        sym_h = !sym_h;
        set_status(sym_h ? "Horizontal mirror brush ON" : "Horizontal mirror brush OFF");
        changed = 1;
    }
    if (ag_button(x1, LEFT_Y + 57, bw, 18, brush_size == 2 ? "Brush: 2px" : "Brush: 1px",
                  brush_size == 2, AG_ACCENT2, clicked, mx, my)) {
        brush_size = (brush_size == 1) ? 2 : 1;
        set_status(brush_size == 2 ? "Brush size: 2x2" : "Brush size: 1x1");
        changed = 1;
    }

    ag_rect(x0, LEFT_Y + 79, LEFT_W - 12, 1, AG_BORDER);

    /* Frame Actions */
    ag_text(x0, LEFT_Y + 83, "FRAME ACTIONS", AG_MUTED);
    if (ag_button(x0, LEFT_Y + 93, bw, 17, "Mirror H", 0, AG_ACCENT, clicked, mx, my)) {
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_mirror_h(cur_frame);
        changed = 1;
    }
    if (ag_button(x1, LEFT_Y + 93, bw, 17, "Flip V", 0, AG_ACCENT, clicked, mx, my)) {
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_flip_v(cur_frame);
        changed = 1;
    }
    if (ag_button(x0, LEFT_Y + 113, bw, 17, "Dup Frame", 0, AG_OK, clicked, mx, my)) {
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_dup_frame();
        changed = 1;
    }
    if (ag_button(x1, LEFT_Y + 113, bw, 17, "Clear Frm", 0, AG_DANGER, clicked, mx, my)) {
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_clear_frame(cur_frame);
        changed = 1;
    }

    ag_rect(x0, LEFT_Y + 134, LEFT_W - 12, 1, AG_BORDER);

    /* 16-Color Pixel-Art Palette (8x2 grid of 18x18 swatches, gap 4) */
    ag_text(x0, LEFT_Y + 138, "PALETTE (16)", AG_MUTED);
    int py0 = LEFT_Y + 149;
    for (int i = 0; i < 16; ++i) {
        int col = i & 7;
        int row = i >> 3;
        int sx = x0 + col * 22;
        int sy = py0 + row * 22;
        if (ag_swatch(sx, sy, 18, palette_rgb[i], cur_color == i + 1, clicked, mx, my)) {
            cur_color = i + 1;
            if (cur_tool == TOOL_ERASER || cur_tool == TOOL_DROPPER)
                cur_tool = TOOL_PENCIL;
            status_msg[0] = 0;
            str_cat(status_msg, (int)sizeof(status_msg), "Color #");
            str_cat_int(status_msg, (int)sizeof(status_msg), cur_color);
            str_cat(status_msg, (int)sizeof(status_msg), ": ");
            str_cat(status_msg, (int)sizeof(status_msg), palette_names[i]);
            changed = 1;
        }
    }

    /* Active Color Readout Card */
    int cy = LEFT_Y + 195;
    ag_panel(x0, cy, LEFT_W - 12, 27, AG_WELL, AG_BORDER);
    ag_rect(x0 + 4, cy + 4, 19, 19, palette_rgb[cur_color - 1]);
    ag_frame(x0 + 4, cy + 4, 19, 19, AG_BORDER2);

    char cbuf[32];
    cbuf[0] = '#'; cbuf[1] = 0;
    if (cur_color < 10) str_cat(cbuf, (int)sizeof(cbuf), "0");
    str_cat_int(cbuf, (int)sizeof(cbuf), cur_color);
    str_cat(cbuf, (int)sizeof(cbuf), " ");
    str_cat(cbuf, (int)sizeof(cbuf), palette_names[cur_color - 1]);
    ag_text_clip(x0 + 28, cy + 5, 138, cbuf, AG_TEXT);

    char tbuf[32];
    tbuf[0] = 0;
    str_cat(tbuf, (int)sizeof(tbuf), tool_names[cur_tool]);
    str_cat(tbuf, (int)sizeof(tbuf), brush_size == 2 ? "  2px" : "  1px");
    if (sym_h) str_cat(tbuf, (int)sizeof(tbuf), "  SYM");
    ag_text_clip(x0 + 28, cy + 16, 138, tbuf, AG_MUTED);

    return changed;
}

static int draw_right_panel(int clicked, int mx, int my) {
    int changed = 0;
    ag_panel(RIGHT_X, RIGHT_Y, RIGHT_W, RIGHT_H, AG_PANEL, AG_BORDER);

    int x0 = RIGHT_X + 8;   /* 438 */
    int iw = RIGHT_W - 16;  /* 188 */
    int pf = playing ? play_frame : cur_frame;

    /* Header + Play state badge */
    ag_text(x0, RIGHT_Y + 5, "LIVE PREVIEW", AG_MUTED);
    if (playing) {
        ag_panel(x0 + iw - 54, RIGHT_Y + 3, 54, 11, ag_blend(AG_WELL, AG_OK, 70), AG_OK);
        ag_text(x0 + iw - 48, RIGHT_Y + 5, "PLAYING", 0xffffffu);
    } else {
        ag_panel(x0 + iw - 48, RIGHT_Y + 3, 48, 11, AG_WELL, AG_BORDER);
        ag_text(x0 + iw - 42, RIGHT_Y + 5, "PAUSED", AG_WARN);
    }

    /* Preview Stage Box (2x 64x64 + 1:1 32x32) */
    int sy = RIGHT_Y + 16;
    ag_panel(x0, sy, iw, 84, AG_WELL, playing ? AG_OK : AG_BORDER);

    /* 2x Preview (64x64) */
    int p2x = x0 + 10;
    int p2y = sy + 6;
    draw_sprite_scaled(pf, p2x, p2y, 2, 4);
    ag_frame(p2x - 1, p2y - 1, 66, 66, AG_BORDER2);
    ag_text(p2x + 12, p2y + 67, "2x 64px", AG_MUTED);

    /* 1:1 Preview (32x32) */
    int p1x = x0 + 114;
    int p1y = sy + 10;
    draw_sprite_scaled(pf, p1x, p1y, 1, 4);
    ag_frame(p1x - 1, p1y - 1, 34, 34, AG_BORDER2);
    ag_text(p1x - 6, p1y + 37, "1:1 32px", AG_MUTED);

    /* Live frame & FPS telemetry inside preview stage */
    char fbuf[24];
    fbuf[0] = 0;
    str_cat(fbuf, (int)sizeof(fbuf), "F");
    str_cat_int(fbuf, (int)sizeof(fbuf), pf + 1);
    str_cat(fbuf, (int)sizeof(fbuf), "/8  ");
    str_cat_int(fbuf, (int)sizeof(fbuf), fps);
    str_cat(fbuf, (int)sizeof(fbuf), "FPS");
    ag_text(x0 + 96, sy + 67, fbuf, AG_ACCENT);

    /* Click preview box to toggle Play/Pause */
    if (clicked && ag_hit(mx, my, x0, sy, iw, 84)) {
        playing = !playing;
        play_frame = cur_frame;
        set_status(playing ? "Playing animation..." : "Paused");
        changed = 1;
    }

    /* Onion Skinning Legend & Quick Toggle */
    int oy = RIGHT_Y + 104;
    ag_panel(x0, oy, iw, 24,
             onion_skin ? ag_blend(AG_WELL, AG_ACCENT2, 45) : AG_WELL,
             onion_skin ? AG_ACCENT2 : AG_BORDER);
    ag_text(x0 + 6, oy + 4, onion_skin ? "ONION: ON" : "ONION: OFF",
            onion_skin ? 0xffffffu : AG_MUTED);
    /* Blue prev swatch */
    ag_rect(x0 + 78, oy + 4, 8, 8, 0x3b82f6u);
    ag_frame(x0 + 78, oy + 4, 8, 8, 0x93c5fdu);
    ag_text(x0 + 89, oy + 5, "Prev", 0x93c5fdu);
    /* Green next swatch */
    ag_rect(x0 + 126, oy + 4, 8, 8, 0x22c55eu);
    ag_frame(x0 + 126, oy + 4, 8, 8, 0x86efacu);
    ag_text(x0 + 137, oy + 5, "Next", 0x86efacu);
    ag_text(x0 + 6, oy + 14, "Press [O] or click to toggle", AG_MUTED);
    if (clicked && ag_hit(mx, my, x0, oy, iw, 24)) {
        onion_skin = !onion_skin;
        set_status(onion_skin ? "Onion Skin ON (Blue=Prev, Green=Next)" : "Onion Skin OFF");
        changed = 1;
    }

    /* Built-in Animated Sprite Presets */
    int pry = RIGHT_Y + 132;
    ag_text(x0, pry, "PRESET LOOP", AG_MUTED);
    if (ag_button(x0, pry + 10, 91, 18, "AstroBot", cur_preset == PRESET_ROBOT,
                  AG_ACCENT, clicked, mx, my)) {
        playing = 0;
        load_preset_robot();
        changed = 1;
    }
    if (ag_button(x0 + 97, pry + 10, 91, 18, "Bounce Star", cur_preset == PRESET_STAR,
                  AG_WARN, clicked, mx, my)) {
        playing = 0;
        load_preset_star();
        changed = 1;
    }

    /* Nudge 1px Helpers */
    int ny = RIGHT_Y + 164;
    if (ag_button(x0,       ny, 44, 16, "< Left", 0, AG_ACCENT, clicked, mx, my)) {
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_shift(cur_frame, -1, 0);
        changed = 1;
    }
    if (ag_button(x0 + 48,  ny, 44, 16, "Right>", 0, AG_ACCENT, clicked, mx, my)) {
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_shift(cur_frame, 1, 0);
        changed = 1;
    }
    if (ag_button(x0 + 96,  ny, 44, 16, "^ Up",   0, AG_ACCENT, clicked, mx, my)) {
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_shift(cur_frame, 0, -1);
        changed = 1;
    }
    if (ag_button(x0 + 144, ny, 44, 16, "v Down", 0, AG_ACCENT, clicked, mx, my)) {
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_shift(cur_frame, 0, 1);
        changed = 1;
    }

    /* Real File Export CTA */
    int ey = RIGHT_Y + 185;
    if (ag_button(x0, ey, iw, 22, "Export BMP Sheet [S]", 1, AG_OK, clicked, mx, my)) {
        export_interactive();
        changed = 1;
    }

    /* Export Path / Result Readout */
    ag_text_clip(x0 + 2, RIGHT_Y + 212, iw - 4,
                 export_msg[0] ? export_msg : "/home/user/spritesheet.bmp",
                 export_msg[0] ? (export_ok ? AG_OK : AG_DANGER) : AG_MUTED);

    return changed;
}

static int draw_timeline(int clicked, int mx, int my) {
    int changed = 0;
    ag_panel(TIME_X, TIME_Y, TIME_W, TIME_H, AG_PANEL, AG_BORDER);

    int cy = TIME_Y + 4; /* 264 */
    ag_text(TIME_X + 8, cy + 5, "TIMELINE", AG_MUTED);

    /* Play / Pause */
    if (ag_button(TIME_X + 62, cy, 66, 18, playing ? "|| Pause" : "> Play",
                  playing, AG_OK, clicked, mx, my)) {
        playing = !playing;
        if (playing) play_frame = cur_frame;
        else cur_frame = play_frame;
        set_status(playing ? "Playing animation..." : "Paused");
        changed = 1;
    }

    /* Step Prev / Next */
    if (ag_button(TIME_X + 132, cy, 24, 18, "<", 0, AG_ACCENT, clicked, mx, my)) {
        playing = 0;
        cur_frame = (cur_frame + NUM_FRAMES - 1) % NUM_FRAMES;
        play_frame = cur_frame;
        changed = 1;
    }
    if (ag_button(TIME_X + 160, cy, 24, 18, ">", 0, AG_ACCENT, clicked, mx, my)) {
        playing = 0;
        cur_frame = (cur_frame + 1) % NUM_FRAMES;
        play_frame = cur_frame;
        changed = 1;
    }

    /* Frame readout */
    char fstr[16];
    fstr[0] = 'F'; fstr[1] = 0;
    str_cat_int(fstr, (int)sizeof(fstr), (playing ? play_frame : cur_frame) + 1);
    str_cat(fstr, (int)sizeof(fstr), "/8");
    ag_text(TIME_X + 190, cy + 5, fstr, AG_TEXT);

    /* FPS Slider (2..20 FPS) */
    if (ag_slider(TIME_X + 226, cy, 152, 18, "FPS", &fps, 2, 20, clicked, mx, my)) {
        status_msg[0] = 0;
        str_cat(status_msg, (int)sizeof(status_msg), "Playback speed: ");
        str_cat_int(status_msg, (int)sizeof(status_msg), fps);
        str_cat(status_msg, (int)sizeof(status_msg), " FPS");
        changed = 1;
    }

    /* Onion Skin button */
    if (ag_button(TIME_X + 384, cy, 68, 18, "Onion [O]", onion_skin,
                  AG_ACCENT2, clicked, mx, my)) {
        onion_skin = !onion_skin;
        set_status(onion_skin ? "Onion Skin ON (Blue=Prev, Green=Next)" : "Onion Skin OFF");
        changed = 1;
    }

    /* Grid toggle */
    if (ag_button(TIME_X + 456, cy, 56, 18, "Grid [G]", show_grid,
                  AG_ACCENT, clicked, mx, my)) {
        show_grid = !show_grid;
        set_status(show_grid ? "Pixel grid ON" : "Pixel grid OFF");
        changed = 1;
    }

    /* Undo */
    if (ag_button(TIME_X + 516, cy, 52, 18, "Undo", undo_count > 0,
                  AG_WARN, clicked, mx, my)) {
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_undo();
        changed = 1;
    }

    /* Quit */
    if (ag_button(TIME_X + 572, cy, 48, 18, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
        changed = 1;
    }

    /* 8 Live Mini-Thumbnails */
    int active_f = playing ? play_frame : cur_frame;
    int prev_f = (cur_frame + NUM_FRAMES - 1) % NUM_FRAMES;
    int next_f = (cur_frame + 1) % NUM_FRAMES;

    int ty = TIME_Y + 26; /* 286 */
    for (int i = 0; i < NUM_FRAMES; ++i) {
        int tx = TIME_X + 8 + i * 77; /* 14 .. 553, each 72 wide -> ends at 625 */
        int is_act = (i == active_f);
        int is_prev = (onion_skin && !playing && i == prev_f);
        int is_next = (onion_skin && !playing && i == next_f);

        unsigned bd = AG_BORDER;
        unsigned bg = AG_WELL;
        if (is_act) {
            bd = playing ? AG_OK : AG_ACCENT;
            bg = ag_blend(AG_WELL, bd, 38);
        } else if (is_prev) {
            bd = 0x3b82f6u;
        } else if (is_next) {
            bd = 0x22c55eu;
        }

        ag_panel(tx, ty, 72, 49, bg, bd);
        if (is_act) {
            ag_rect(tx + 1, ty + 1, 70, 2, bd);
        } else if (is_prev) {
            ag_rect(tx + 1, ty + 1, 70, 2, 0x3b82f6u);
        } else if (is_next) {
            ag_rect(tx + 1, ty + 1, 70, 2, 0x22c55eu);
        }

        /* 1:1 32x32 live mini-thumbnail */
        draw_sprite_scaled(i, tx + 20, ty + 4, 1, 4);
        ag_frame(tx + 19, ty + 3, 34, 34, AG_BORDER);

        char lbl[12];
        lbl[0] = 'F'; lbl[1] = (char)('1' + i); lbl[2] = 0;
        ag_text(tx + 30, ty + 39, lbl, is_act ? 0xffffffu : AG_MUTED);
        if (is_prev) ag_rect(tx + 5, ty + 40, 5, 5, 0x3b82f6u);
        if (is_next) ag_rect(tx + 62, ty + 40, 5, 5, 0x22c55eu);

        if (clicked && ag_hit(mx, my, tx, ty, 72, 49)) {
            playing = 0;
            cur_frame = i;
            play_frame = i;
            status_msg[0] = 0;
            str_cat(status_msg, (int)sizeof(status_msg), "Selected Frame ");
            str_cat_int(status_msg, (int)sizeof(status_msg), i + 1);
            changed = 1;
        }
    }

    return changed;
}

static int render_and_interact(int clicked, int mx, int my) {
    ag_clear(AG_BG);

    /* Top Studio Bar */
    char badge[32];
    badge[0] = 0;
    str_cat(badge, (int)sizeof(badge), "32x32  F");
    str_cat_int(badge, (int)sizeof(badge), (playing ? play_frame : cur_frame) + 1);
    str_cat(badge, (int)sizeof(badge), "/8  ");
    str_cat_int(badge, (int)sizeof(badge), fps);
    str_cat(badge, (int)sizeof(badge), "FPS");
    ag_topbar("AniCraft", "2D Sprite Animation Studio", badge);

    int changed = 0;
    changed |= draw_left_panel(clicked, mx, my);
    changed |= draw_canvas_editor(clicked, mx, my);
    changed |= draw_right_panel(clicked, mx, my);
    changed |= draw_timeline(clicked, mx, my);

    /* Bottom Status Bar (non-overlapping left status + right key legend) */
    const char *hints = "Space:Play  [/]:Step  O:Onion  S:BMP  Q:Quit";
    int hw = ag_slen(hints) * 6;
    ag_rect(0, AG_H - 18, AG_W, 18, 0x0d121bu);
    ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);
    ag_text_clip(8, AG_H - 12, AG_W - hw - 24, status_msg, AG_MUTED);
    ag_text(AG_W - hw - 8, AG_H - 12, hints, AG_TEXT);
    return changed;
}

/* --- Keyboard Controls --- */

static int handle_key(int k) {
    switch (k) {
    case 'q': case 'Q': case 27:
        want_quit = 1;
        return 1;
    case ' ':
        playing = !playing;
        if (playing) play_frame = cur_frame;
        else cur_frame = play_frame;
        set_status(playing ? "Playing animation..." : "Paused");
        return 1;
    case '[': case ',':
        playing = 0;
        cur_frame = (cur_frame + NUM_FRAMES - 1) % NUM_FRAMES;
        play_frame = cur_frame;
        return 1;
    case ']': case '.':
        playing = 0;
        cur_frame = (cur_frame + 1) % NUM_FRAMES;
        play_frame = cur_frame;
        return 1;
    case 'o': case 'O':
        onion_skin = !onion_skin;
        set_status(onion_skin ? "Onion Skin ON (Blue=Prev, Green=Next)" : "Onion Skin OFF");
        return 1;
    case 'g': case 'G':
        show_grid = !show_grid;
        set_status(show_grid ? "Pixel grid ON" : "Pixel grid OFF");
        return 1;
    case 'b': case 'B':
        brush_size = (brush_size == 1) ? 2 : 1;
        set_status(brush_size == 2 ? "Brush size: 2x2" : "Brush size: 1x1");
        return 1;
    case 'x': case 'X':
        sym_h = !sym_h;
        set_status(sym_h ? "Horizontal mirror brush ON" : "Horizontal mirror brush OFF");
        return 1;
    case '1': case 'p': case 'P':
        cur_tool = TOOL_PENCIL;
        set_status("Tool: Pencil");
        return 1;
    case '2': case 'e': case 'E':
        cur_tool = TOOL_ERASER;
        set_status("Tool: Eraser");
        return 1;
    case '3': case 'f': case 'F':
        cur_tool = TOOL_FILL;
        set_status("Tool: Flood Fill");
        return 1;
    case '4': case 'i': case 'I':
        cur_tool = TOOL_DROPPER;
        set_status("Tool: Eyedropper");
        return 1;
    case 'm': case 'M':
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_mirror_h(cur_frame);
        return 1;
    case 'v': case 'V':
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_flip_v(cur_frame);
        return 1;
    case 'd': case 'D':
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_dup_frame();
        return 1;
    case 'c': case 'C':
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_clear_frame(cur_frame);
        return 1;
    case 'z': case 'Z': case 'u': case 'U':
        if (playing) { playing = 0; cur_frame = play_frame; }
        action_undo();
        return 1;
    case 's': case 'S':
        export_interactive();
        return 1;
    case '+': case '=':
        if (fps < 20) ++fps;
        status_msg[0] = 0;
        str_cat(status_msg, (int)sizeof(status_msg), "Playback speed: ");
        str_cat_int(status_msg, (int)sizeof(status_msg), fps);
        str_cat(status_msg, (int)sizeof(status_msg), " FPS");
        return 1;
    case '-': case '_':
        if (fps > 2) --fps;
        status_msg[0] = 0;
        str_cat(status_msg, (int)sizeof(status_msg), "Playback speed: ");
        str_cat_int(status_msg, (int)sizeof(status_msg), fps);
        str_cat(status_msg, (int)sizeof(status_msg), " FPS");
        return 1;
    default:
        return 0;
    }
}

/* --- Heap Setup --- */

static int alloc_studio_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!spr_frames) {
        spr_frames = (unsigned char *)vibe_alloc(NUM_FRAMES * SPR_PIXELS);
        if (!spr_frames) return -VIBE_ENOMEM;
    }
    if (!undo_ring) {
        undo_ring = (UndoEntry *)vibe_alloc((unsigned)(UNDO_MAX * sizeof(UndoEntry)));
        if (!undo_ring) return -VIBE_ENOMEM;
    }
    if (!spr_scratch) {
        spr_scratch = (unsigned char *)vibe_alloc(SPR_PIXELS);
        if (!spr_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

/* --- CLI Modes (--help & --self-test) --- */

static void print_help(void) {
    vibe_print("AniCraft - 2D Pixel-Art & Sprite Animation Studio (VibeOS)\n");
    vibe_print("Usage: anicraft [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 sprite studio\n");
    vibe_print("  --help       Print this usage guide\n");
    vibe_print("  --self-test  Render 8-frame sprite sheet offscreen to /home/user/anicraft-test.bmp\n\n");
    vibe_print("Shortcuts:\n");
    vibe_print("  Space        Play / Pause animation\n");
    vibe_print("  [ / ]        Previous / Next frame\n");
    vibe_print("  O / G        Toggle Onion Skinning / Pixel Grid\n");
    vibe_print("  1/2/3/4      Pencil / Eraser / Flood Fill / Eyedropper\n");
    vibe_print("  M / V / X    Mirror H / Flip V / Symmetry brush\n");
    vibe_print("  D / C / Z    Duplicate Frame / Clear Frame / Undo\n");
    vibe_print("  B / - / +    Brush size (1px/2px) / FPS (2..20)\n");
    vibe_print("  S            Export 4x2 BMP to /home/user/spritesheet.bmp\n");
    vibe_print("  Q / Esc      Quit\n");
}

static int run_self_test(void) {
    if (alloc_studio_buffers() < 0) {
        vibe_print("anicraft: FAIL (alloc)\n");
        return 1;
    }

    /* Verify both presets populate all 8 frames with distinct animation frames */
    load_preset_star();
    for (int f = 0; f < NUM_FRAMES; ++f) {
        int nonzero = 0;
        const unsigned char *p = frame_ptr(f);
        for (int i = 0; i < SPR_PIXELS; ++i)
            if (p[i] != C_TRANS) ++nonzero;
        if (nonzero < 40) {
            vibe_print("anicraft: FAIL (star preset)\n");
            return 1;
        }
    }

    load_preset_robot();
    int diff_pairs = 0;
    for (int f = 0; f < NUM_FRAMES; ++f) {
        int nonzero = 0;
        const unsigned char *p = frame_ptr(f);
        for (int i = 0; i < SPR_PIXELS; ++i)
            if (p[i] != C_TRANS) ++nonzero;
        if (nonzero < 60) {
            vibe_print("anicraft: FAIL (robot preset)\n");
            return 1;
        }
        if (vu_memcmp(frame_ptr(f), frame_ptr((f + 1) % NUM_FRAMES), SPR_PIXELS) != 0)
            ++diff_pairs;
    }
    if (diff_pairs < NUM_FRAMES) {
        vibe_print("anicraft: FAIL (static frames)\n");
        return 1;
    }

    /* Verify Mirror H involution, Flood Fill, Clear, and Undo on frame 0 */
    unsigned char backup[SPR_PIXELS];
    vu_memcpy(backup, frame_ptr(0), SPR_PIXELS);
    action_mirror_h(0);
    action_mirror_h(0);
    if (vu_memcmp(backup, frame_ptr(0), SPR_PIXELS) != 0) {
        vibe_print("anicraft: FAIL (mirror)\n");
        return 1;
    }

    action_clear_frame(0);
    int filled = flood_fill_from(0, 0, 0, C_TRANS, C_CYAN);
    if (filled != SPR_PIXELS) {
        vibe_print("anicraft: FAIL (flood fill)\n");
        return 1;
    }
    if (!action_undo() || vu_memcmp(backup, frame_ptr(0), SPR_PIXELS) != 0) {
        vibe_print("anicraft: FAIL (undo)\n");
        return 1;
    }

    /* Render full studio UI offscreen once to verify Onion Skin & widgets */
    onion_skin = 1;
    playing = 0;
    render_and_interact(0, 0, 0);

    /* Render 8-frame 4x2 Sprite Sheet offscreen and export BMP */
    const char *test_path = "/home/user/anicraft-test.bmp";
    long rc = export_sprite_sheet_path(test_path);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("anicraft: FAIL (export bmp ");
        vu_print_i64(rc);
        vibe_print(")\n");
        return 1;
    }

    /* Verify valid 24-bit 128x64 BMP on disk */
    long got = vibe_read_file(test_path, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != (unsigned)SHEET_W ||
        ag_rd32(ag_io_scratch + 22) != (unsigned)SHEET_H ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("anicraft: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("anicraft: OK\n");
    return 0;
}

/* --- Main Entry Point --- */

int main(int argc, char **argv) {
    if (argc >= 2) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("anicraft: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (alloc_studio_buffers() < 0) {
        vibe_print("anicraft: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("anicraft: failed to open 640x360 canvas\n");
        return 1;
    }

    load_preset_robot();
    export_msg[0] = 0;

    unsigned long last_anim_ms = (unsigned long)vibe_clock_ms();
    int dirty = 1;

    while (!want_quit) {
        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) return 0;
            if (k == 0) break;
            if (handle_key((int)k)) dirty = 1;
            if (want_quit) return 0;
        }

        /* 2. Step live animation playback */
        if (playing) {
            unsigned long now = (unsigned long)vibe_clock_ms();
            unsigned long interval = (unsigned long)(1000 / ag_clamp(fps, 2, 20));
            if (now - last_anim_ms >= interval) {
                last_anim_ms = now;
                play_frame = (play_frame + 1) % NUM_FRAMES;
                dirty = 1;
            }
        }

        /* 3. Poll discrete canvas click */
        long clk = vibe_click();
        if (clk < 0) return 0;
        int clicked = (clk > 0);
        int mx = 0, my = 0;
        if (clicked) {
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            dirty = 1;
        }

        /* 4. Render & present */
        if (dirty) {
            int state_changed = render_and_interact(clicked, mx, my);
            if (want_quit) return 0;
            if (state_changed || need_reblit) {
                /* Re-render once with updated state so zero 1-frame lag or BMP overwrite */
                need_reblit = 0;
                render_and_interact(0, 0, 0);
            }
            if (ag_present() < 0) return 0;
            dirty = 0;
            if (!playing) last_anim_ms = (unsigned long)vibe_clock_ms();
        }

        vibe_sleep(16);
    }

    return 0;
}
