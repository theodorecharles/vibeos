/* VibePlan -- Interactive Architectural 2D Floorplan & Blueprint Designer
 * Studio for VibeOS (640x360).
 *
 * Native freestanding x86-64 ELF64 graphical application using art_gfx.h and
 * vibe_util.h with zero host libc dependencies and pure integer math.
 *
 * Features:
 *   - Crisp 32x22 architectural grid (1 cell = 1 ft, 14px/ft = 448x308 viewport)
 *   - Switchable Classic Blueprint Blue (#0d2a52 + crisp white/cyan lines &
 *     dimension callouts) and Dark Architectural CAD visual styles
 *   - 10 architectural tools:
 *       1. Wall (auto-joining poché walls; 1x1 or 2-click straight LINE mode)
 *       2. Door (auto-orienting + 4-way rotatable leaf with 90-deg swing arc)
 *       3. Window (auto-orienting H/V triple-line glazing symbol)
 *       4. Desk / Workstation (dual monitors, keyboard & chair)
 *       5. Server Rack (42U cabinet with X-brace & front LED status strip)
 *       6. Sofa (backrest, armrests, cushions; auto-joins adjacent sofas)
 *       7. Table (chamfered conference/coffee table; auto-joins adjacent)
 *       8. Plant (circular planter with radial architectural foliage leaves)
 *       9. Erase
 *      10. Measure Tape (live distance in feet & meters between 2 clicks)
 *   - Preloaded "VibeOS Engineering Loft" (Main Dev Lab, Server Room, Lounge,
 *     Entrance) with automatic outer dimension lines, room area callouts,
 *     and live Enclosed Floor Area (sq ft & m^2), Wall Length (ft), Perimeter,
 *     Room Count, and Fixture Count telemetry.
 *   - Real VibeFS file I/O: Save/Load /home/user/floorplan.plan (s/o),
 *     Export 24-bit Blueprint BMP /home/user/vibeplan.bmp (e), 16-level Undo.
 *   - CLI modes: --help, --self-test, or <path.plan>.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants, Viewport Geometry & Data Types
 * ========================================================================= */

#define GRID_W          32
#define GRID_H          22
#define CELL_PX         14

#define TOP_H           24
#define STAT_H          18
#define LEFT_W          90
#define RIGHT_W         94

#define VP_X            94
#define VP_Y            29
#define VP_W            (GRID_W * CELL_PX)          /* 448 */
#define VP_H            (GRID_H * CELL_PX)          /* 308 */
#define VP_R            (VP_X + VP_W)               /* 542 */
#define VP_B            (VP_Y + VP_H)               /* 337 */

#define RIGHT_X         (AG_W - RIGHT_W)            /* 546 */

#define TITLE_MAX       40
#define ROOM_NAME_MAX   16
#define MAX_ROOM_LABELS 8
#define MAX_ROOMS       32
#define UNDO_MAX        16

enum CellType {
    CELL_EMPTY  = 0,
    CELL_WALL   = 1,
    CELL_DOOR   = 2,
    CELL_WINDOW = 3,
    CELL_DESK   = 4,
    CELL_RACK   = 5,
    CELL_SOFA   = 6,
    CELL_TABLE  = 7,
    CELL_PLANT  = 8,
    CELL_TYPE_COUNT = 9
};

enum ToolId {
    TOOL_WALL    = 0,
    TOOL_DOOR    = 1,
    TOOL_WINDOW  = 2,
    TOOL_DESK    = 3,
    TOOL_RACK    = 4,
    TOOL_SOFA    = 5,
    TOOL_TABLE   = 6,
    TOOL_PLANT   = 7,
    TOOL_ERASE   = 8,
    TOOL_MEASURE = 9,
    TOOL_COUNT   = 10
};

enum PlanStyle {
    STYLE_BLUEPRINT = 0,
    STYLE_DARK_CAD  = 1
};

struct Cell {
    unsigned char type; /* enum CellType */
    unsigned char rot;  /* 0=N, 1=E, 2=S, 3=W */
};

struct RoomLabel {
    int gx;
    int gy;
    char name[ROOM_NAME_MAX];
};

struct FloorPlan {
    char title[TITLE_MAX];
    int style;
    struct Cell grid[GRID_H][GRID_W];
    int n_labels;
    struct RoomLabel labels[MAX_ROOM_LABELS];
};

struct RoomInfo {
    int area_sqft;
    int min_x, max_x;
    int min_y, max_y;
    int label_x, label_y;
    int label_idx; /* index into FloorPlan.labels or -1 */
};

struct PlanMetrics {
    int enclosed_sqft;
    int m2_tenths;       /* enclosed area in 0.1 m^2 units */
    int wall_ft;         /* linear wall cell count */
    int perim_ft;        /* exact outer building envelope perimeter (ft) */
    int n_doors;
    int n_windows;
    int n_desks;
    int n_racks;
    int n_sofas;
    int n_tables;
    int n_plants;
    int fixture_count;
    int struct_count;
    int has_bbox;
    int min_x, max_x;
    int min_y, max_y;
    int n_rooms;
    struct RoomInfo rooms[MAX_ROOMS];
    unsigned char cell_zone[GRID_H][GRID_W]; /* 0=outside, 1=interior, 2=structural */
    unsigned char cell_room[GRID_H][GRID_W]; /* 1..n_rooms or 0 */
};

struct ThemePalette {
    unsigned chrome_bg;
    unsigned chrome_panel;
    unsigned chrome_panel2;
    unsigned chrome_well;
    unsigned chrome_border;
    unsigned chrome_text;
    unsigned chrome_muted;
    unsigned chrome_accent;
    unsigned vp_bg;
    unsigned vp_interior;
    unsigned vp_bezel;
    unsigned grid_minor;
    unsigned grid_major;
    unsigned wall_fill;
    unsigned wall_hatch;
    unsigned wall_stroke;
    unsigned door_leaf;
    unsigned door_arc;
    unsigned win_frame;
    unsigned win_glass;
    unsigned desk_fill;
    unsigned desk_line;
    unsigned desk_accent;
    unsigned rack_fill;
    unsigned rack_line;
    unsigned rack_led;
    unsigned sofa_fill;
    unsigned sofa_line;
    unsigned table_fill;
    unsigned table_line;
    unsigned plant_fill;
    unsigned plant_line;
    unsigned dim_line;
    unsigned dim_tick;
    unsigned dim_bg;
    unsigned dim_text;
    unsigned room_text;
    unsigned room_sub;
    unsigned tape_line;
    unsigned tape_leg;
    unsigned tape_bg;
    unsigned hover_col;
};

struct Rect {
    int x, y, w, h;
};

/* =========================================================================
 * Global Studio State
 * ========================================================================= */

static struct FloorPlan g_plan;
static struct PlanMetrics g_metrics;

static struct Cell g_undo_stack[UNDO_MAX][GRID_H][GRID_W];
static int g_undo_count = 0;

static int g_tool = TOOL_WALL;
static int g_rot = 0;            /* 0=N, 1=E, 2=S, 3=W */
static int g_show_grid = 1;
static int g_show_dims = 1;
static int g_wall_line_mode = 0; /* 0=1x1 click, 1=2-click straight wall */
static int g_wall_anchor = 0;
static int g_wall_ax = 0, g_wall_ay = 0;

/* Measure tape state: 0=idle, 1=anchor A set, 2=A & B measured */
static int g_meas_state = 0;
static int g_meas_ax = 0, g_meas_ay = 0;
static int g_meas_bx = 0, g_meas_by = 0;

static int g_hover_x = -1, g_hover_y = -1;
static int g_last_gx = 11, g_last_gy = 7;

static char g_status[112];
static char g_last_plan_path[72] = "/home/user/floorplan.plan";
static char g_plan_io[8192];

/* BFS scratch queue (static BSS, zero heap churn) */
static short g_bfs_q[GRID_W * GRID_H];

/* UI Hit Rectangles */
static const struct Rect r_style     = {  68, 4, 66, 16 };
static const struct Rect r_dims      = { 138, 4, 34, 16 };
static const struct Rect r_grid      = { 176, 4, 34, 16 };
static const struct Rect r_rot       = { 214, 4, 42, 16 };
static const struct Rect r_loft      = { 264, 4, 36, 16 };
static const struct Rect r_clear     = { 304, 4, 42, 16 };
static const struct Rect r_undo      = { 350, 4, 36, 16 };
static const struct Rect r_save      = { 496, 4, 42, 16 };
static const struct Rect r_load      = { 542, 4, 42, 16 };
static const struct Rect r_bmp       = { 588, 4, 46, 16 };

static const struct Rect r_wall_mode = { 4, 294, 82, 19 };
static const struct Rect r_rot_box   = { 4, 316, 82, 22 };

static const char *const g_tool_names[TOOL_COUNT] = {
    "Wall", "Door", "Window", "Desk", "Server",
    "Sofa", "Table", "Plant", "Erase", "Tape"
};

static const char g_tool_keys[TOOL_COUNT] = {
    '1', '2', '3', '4', '5', '6', '7', '8', '9', '0'
};

static const char *const g_dir_short[4] = { "N", "E", "S", "W" };
static const char *const g_dir_long[4]  = { "NORTH", "EAST", "SOUTH", "WEST" };

static const char *const g_cell_names[CELL_TYPE_COUNT] = {
    "Floor", "Wall", "Door", "Window", "Desk",
    "Rack", "Sofa", "Table", "Plant"
};

static const struct ThemePalette g_themes[2] = {
    /* 0: Classic Blueprint Blue (#0d2a52 + crisp white/cyan technical lines) */
    {
        .chrome_bg     = 0x071934u,
        .chrome_panel  = 0x0b2244u,
        .chrome_panel2 = 0x112f5cu,
        .chrome_well   = 0x06142au,
        .chrome_border = 0x224c85u,
        .chrome_text   = 0xe6f3ffu,
        .chrome_muted  = 0x7ea8d9u,
        .chrome_accent = 0x38bdf8u,
        .vp_bg         = 0x0d2a52u,
        .vp_interior   = 0x103363u,
        .vp_bezel      = 0x081e3cu,
        .grid_minor    = 0x153d73u,
        .grid_major    = 0x215596u,
        .wall_fill     = 0x194782u,
        .wall_hatch    = 0x4cc3ffu,
        .wall_stroke   = 0xf0f8ffu,
        .door_leaf     = 0xffffffu,
        .door_arc      = 0x5ce1e6u,
        .win_frame     = 0xe8f4ffu,
        .win_glass     = 0x7dd3fcu,
        .desk_fill     = 0x143e75u,
        .desk_line     = 0xdbeffeu,
        .desk_accent   = 0x67e8f9u,
        .rack_fill     = 0x113669u,
        .rack_line     = 0xe0f2feu,
        .rack_led      = 0x5eead4u,
        .sofa_fill     = 0x17447du,
        .sofa_line     = 0xdbeffeu,
        .table_fill    = 0x154078u,
        .table_line    = 0xc7e6ffu,
        .plant_fill    = 0x12426bu,
        .plant_line    = 0x86efacu,
        .dim_line      = 0x7dd3fcu,
        .dim_tick      = 0xffffffu,
        .dim_bg        = 0x092040u,
        .dim_text      = 0xf0f9ffu,
        .room_text     = 0xbbe0ffu,
        .room_sub      = 0x67b7f5u,
        .tape_line     = 0xfde047u,
        .tape_leg      = 0x93c5fdu,
        .tape_bg       = 0x081c38u,
        .hover_col     = 0x67e8f9u
    },
    /* 1: Dark Architectural CAD */
    {
        .chrome_bg     = AG_BG,
        .chrome_panel  = AG_PANEL,
        .chrome_panel2 = AG_PANEL2,
        .chrome_well   = AG_WELL,
        .chrome_border = AG_BORDER,
        .chrome_text   = AG_TEXT,
        .chrome_muted  = AG_MUTED,
        .chrome_accent = AG_ACCENT,
        .vp_bg         = 0x0b1018u,
        .vp_interior   = 0x101826u,
        .vp_bezel      = 0x070a10u,
        .grid_minor    = 0x141d2cu,
        .grid_major    = 0x202f46u,
        .wall_fill     = 0x28354bu,
        .wall_hatch    = 0x516687u,
        .wall_stroke   = 0xe2ecffu,
        .door_leaf     = 0xfbbf24u,
        .door_arc      = 0xf59e0bu,
        .win_frame     = 0xcbd5e1u,
        .win_glass     = 0x38bdf8u,
        .desk_fill     = 0x172942u,
        .desk_line     = 0x60a5fau,
        .desk_accent   = 0x38bdf8u,
        .rack_fill     = 0x102c28u,
        .rack_line     = 0x34d399u,
        .rack_led      = 0x4ade80u,
        .sofa_fill     = 0x2a1b3du,
        .sofa_line     = 0xc084fcu,
        .table_fill    = 0x2e2116u,
        .table_line    = 0xfb923cu,
        .plant_fill    = 0x122d1eu,
        .plant_line    = 0x22c55eu,
        .dim_line      = 0x38bdf8u,
        .dim_tick      = 0xe2e8f0u,
        .dim_bg        = 0x0d1420u,
        .dim_text      = 0xe0f2feu,
        .room_text     = 0x94a3b8u,
        .room_sub      = 0x64748bu,
        .tape_line     = 0xfacc15u,
        .tape_leg      = 0x64748bu,
        .tape_bg       = 0x0a0f18u,
        .hover_col     = 0x38bdf8u
    }
};

/* =========================================================================
 * String & Integer Formatting Helpers (Zero libc, Pure Integer Math)
 * ========================================================================= */

static void str_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int i = ag_slen(dst);
    int j = 0;
    while (src[j] && i < cap - 1) dst[i++] = src[j++];
    dst[i] = 0;
}

static void str_cat_ch(char *dst, int cap, char c) {
    if (!dst || cap <= 0) return;
    int i = ag_slen(dst);
    if (i < cap - 1) {
        dst[i] = c;
        dst[i + 1] = 0;
    }
}

static void str_cat_int(char *dst, int cap, long v) {
    char buf[24];
    ag_int_str(buf, v);
    str_cat(dst, cap, buf);
}

/* Append fixed-point value with 1 decimal place (val_10 = v * 10) */
static void str_cat_fix1(char *dst, int cap, int val_10) {
    if (val_10 < 0) {
        str_cat_ch(dst, cap, '-');
        val_10 = -val_10;
    }
    str_cat_int(dst, cap, val_10 / 10);
    str_cat_ch(dst, cap, '.');
    str_cat_ch(dst, cap, (char)('0' + (val_10 % 10)));
}

/* Append fixed-point value with 2 decimal places (val_100 = v * 100) */
static void str_cat_fix2(char *dst, int cap, int val_100) {
    if (val_100 < 0) {
        str_cat_ch(dst, cap, '-');
        val_100 = -val_100;
    }
    str_cat_int(dst, cap, val_100 / 100);
    str_cat_ch(dst, cap, '.');
    int frac = val_100 % 100;
    str_cat_ch(dst, cap, (char)('0' + (frac / 10)));
    str_cat_ch(dst, cap, (char)('0' + (frac % 10)));
}

static void set_status(const char *msg) {
    ag_scpy(g_status, msg, (int)sizeof(g_status));
}

static int hit_rect(int mx, int my, struct Rect r) {
    return ag_hit(mx, my, r.x, r.y, r.w, r.h);
}

static struct Rect tool_btn_rect(int idx) {
    struct Rect r;
    r.x = 4;
    r.y = 40 + idx * 25;
    r.w = 82;
    r.h = 23;
    return r;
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

/* =========================================================================
 * Viewport-Clipped Architectural Drawing Primitives
 * ========================================================================= */

static void vp_px(int x, int y, unsigned rgb) {
    if (x >= VP_X && x < VP_R && y >= VP_Y && y < VP_B) {
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
    }
}

static void vp_px_a(int x, int y, unsigned rgb, int a) {
    if (x >= VP_X && x < VP_R && y >= VP_Y && y < VP_B) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void vp_rect(int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, VP_X), y0 = ag_max(y, VP_Y);
    int x1 = ag_min(x + w, VP_R), y1 = ag_min(y + h, VP_B);
    if (x0 >= x1 || y0 >= y1) return;
    rgb &= 0xffffffu;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = rgb;
    }
}

static void vp_rect_a(int x, int y, int w, int h, unsigned rgb, int a) {
    if (w <= 0 || h <= 0 || a <= 0) return;
    int x0 = ag_max(x, VP_X), y0 = ag_max(y, VP_Y);
    int x1 = ag_min(x + w, VP_R), y1 = ag_min(y + h, VP_B);
    if (x0 >= x1 || y0 >= y1) return;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = ag_fb + j * AG_W;
        for (int i = x0; i < x1; ++i) row[i] = ag_blend(row[i], rgb, a);
    }
}

static void vp_frame(int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    vp_rect(x, y, w, 1, rgb);
    vp_rect(x, y + h - 1, w, 1, rgb);
    vp_rect(x, y, 1, h, rgb);
    vp_rect(x + w - 1, y, 1, h, rgb);
}

static void vp_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vp_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_dashed_line(int x0, int y0, int x1, int y1, unsigned rgb, int on_len, int off_len) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int step = 0;
    int period = ag_max(on_len + off_len, 1);
    for (;;) {
        if ((step % period) < on_len) vp_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        step++;
    }
}

static void vp_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { vp_px(cx, cy, rgb); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        vp_px(cx + x, cy + y, rgb); vp_px(cx + y, cy + x, rgb);
        vp_px(cx - y, cy + x, rgb); vp_px(cx - x, cy + y, rgb);
        vp_px(cx - x, cy - y, rgb); vp_px(cx - y, cy - x, rgb);
        vp_px(cx + y, cy - x, rgb); vp_px(cx + x, cy - y, rgb);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void vp_fill_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { vp_px(cx, cy, rgb); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < VP_Y || y >= VP_B) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, VP_X);
        int x1 = ag_min(cx + dx, VP_R - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) row[x] = rgb & 0xffffffu;
    }
}

static void vp_char(int x, int y, char ch, unsigned rgb) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126) return;
    const unsigned char *col = ag_font5x7[c - 32];
    for (int i = 0; i < 5; ++i) {
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) vp_px(x + i, y + j, rgb);
        }
    }
}

static void vp_text(int x, int y, const char *s, unsigned rgb) {
    if (!s) return;
    while (*s) {
        vp_char(x, y, *s++, rgb);
        x += 6;
    }
}

/* Quarter-circle dashed architectural swing arc from 0..90 deg */
static void vp_door_arc(int hx, int hy, int r, int sx, int sy, unsigned rgb) {
    int prev_x = -9999, prev_y = -9999;
    for (int deg = 0; deg <= 90; deg += 2) {
        int c = ag_cos256(deg);
        int s = ag_sin256(deg);
        int px = hx + sx * ((r * c + 128) >> 8);
        int py = hy + sy * ((r * s + 128) >> 8);
        if (px != prev_x || py != prev_y) {
            if ((deg % 14) < 9 || deg == 0 || deg == 90) {
                vp_px(px, py, rgb);
            } else {
                vp_px_a(px, py, rgb, 90);
            }
            prev_x = px;
            prev_y = py;
        }
    }
}

/* =========================================================================
 * Architectural Grid Helpers, Area/Perimeter/Room Telemetry & Math
 * ========================================================================= */

static int is_structural(unsigned char t) {
    return t == CELL_WALL || t == CELL_DOOR || t == CELL_WINDOW;
}

static int cell_in_bounds(int x, int y) {
    return x >= 0 && x < GRID_W && y >= 0 && y < GRID_H;
}

static void plan_clear(struct FloorPlan *p, const char *title, int style) {
    vu_memset(p, 0, sizeof(*p));
    ag_scpy(p->title, title ? title : "Custom Blueprint", TITLE_MAX);
    p->style = style;
}

static void plan_set(struct FloorPlan *p, int x, int y, unsigned char type, unsigned char rot) {
    if (!cell_in_bounds(x, y)) return;
    p->grid[y][x].type = type;
    p->grid[y][x].rot = (unsigned char)(rot & 3u);
}

static void plan_wall_line(struct FloorPlan *p, int x0, int y0, int x1, int y1) {
    if (ag_abs(x1 - x0) >= ag_abs(y1 - y0)) {
        int a = ag_min(x0, x1), b = ag_max(x0, x1);
        for (int x = a; x <= b; ++x) plan_set(p, x, y0, CELL_WALL, 0);
    } else {
        int a = ag_min(y0, y1), b = ag_max(y0, y1);
        for (int y = a; y <= b; ++y) plan_set(p, x0, y, CELL_WALL, 0);
    }
}

static void plan_add_label(struct FloorPlan *p, int gx, int gy, const char *name) {
    if (p->n_labels >= MAX_ROOM_LABELS || !name || !name[0]) return;
    struct RoomLabel *rl = &p->labels[p->n_labels++];
    rl->gx = ag_clamp(gx, 0, GRID_W - 1);
    rl->gy = ag_clamp(gy, 0, GRID_H - 1);
    ag_scpy(rl->name, name, ROOM_NAME_MAX);
}

static void undo_push(void) {
    if (g_undo_count >= UNDO_MAX) {
        for (int i = 1; i < UNDO_MAX; ++i) {
            vu_memcpy(g_undo_stack[i - 1], g_undo_stack[i], sizeof(g_undo_stack[0]));
        }
        g_undo_count = UNDO_MAX - 1;
    }
    vu_memcpy(g_undo_stack[g_undo_count], g_plan.grid, sizeof(g_plan.grid));
    g_undo_count++;
}

/* Measure exact distance in hundredths of a foot and hundredths of a meter */
static void compute_measure_dist(int ax, int ay, int bx, int by,
                                 int *dx_out, int *dy_out,
                                 int *ft_100_out, int *m_100_out) {
    int dx = ag_abs(bx - ax);
    int dy = ag_abs(by - ay);
    unsigned d2 = (unsigned)(dx * dx + dy * dy);
    /* Rounded 0.01 ft: round(sqrt(d2) * 100) = (isqrt(d2 * 40000) + 1) >> 1 */
    int ft_100 = (int)((ag_isqrt(d2 * 40000u) + 1u) >> 1);
    /* 1 ft = 0.3048 m => m_100 = round(ft_100 * 3048 / 10000) */
    int m_100 = (ft_100 * 3048 + 5000) / 10000;
    if (dx_out) *dx_out = dx;
    if (dy_out) *dy_out = dy;
    if (ft_100_out) *ft_100_out = ft_100;
    if (m_100_out) *m_100_out = m_100;
}

/* Compute live enclosed floor area (sq ft & m^2), outer perimeter (ft),
 * wall length (ft), fixture breakdown, bounding box, and connected rooms. */
static void compute_metrics(const struct FloorPlan *p, struct PlanMetrics *m) {
    vu_memset(m, 0, sizeof(*m));
    m->min_x = GRID_W;
    m->min_y = GRID_H;
    m->max_x = -1;
    m->max_y = -1;

    /* 1. Count structural cells, fixtures, and structural bounding box */
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            unsigned char t = p->grid[y][x].type;
            if (is_structural(t)) {
                m->cell_zone[y][x] = 2; /* structural barrier */
                m->struct_count++;
                if (x < m->min_x) m->min_x = x;
                if (x > m->max_x) m->max_x = x;
                if (y < m->min_y) m->min_y = y;
                if (y > m->max_y) m->max_y = y;
                if (t == CELL_WALL)        m->wall_ft++;
                else if (t == CELL_DOOR)   m->n_doors++;
                else if (t == CELL_WINDOW) m->n_windows++;
            } else {
                m->cell_zone[y][x] = 1; /* provisionally interior until BFS reaches */
                if (t == CELL_DESK)       m->n_desks++;
                else if (t == CELL_RACK)  m->n_racks++;
                else if (t == CELL_SOFA)  m->n_sofas++;
                else if (t == CELL_TABLE) m->n_tables++;
                else if (t == CELL_PLANT) m->n_plants++;
            }
        }
    }
    m->fixture_count = m->n_desks + m->n_racks + m->n_sofas + m->n_tables + m->n_plants;
    m->has_bbox = (m->struct_count > 0);

    /* 2. Flood-fill EXTERIOR from all non-structural cells on the 4 grid edges */
    int qh = 0, qt = 0;
    for (int x = 0; x < GRID_W; ++x) {
        if (m->cell_zone[0][x] == 1) {
            m->cell_zone[0][x] = 0;
            g_bfs_q[qt++] = (short)(0 * GRID_W + x);
        }
        if (m->cell_zone[GRID_H - 1][x] == 1) {
            m->cell_zone[GRID_H - 1][x] = 0;
            g_bfs_q[qt++] = (short)((GRID_H - 1) * GRID_W + x);
        }
    }
    for (int y = 1; y < GRID_H - 1; ++y) {
        if (m->cell_zone[y][0] == 1) {
            m->cell_zone[y][0] = 0;
            g_bfs_q[qt++] = (short)(y * GRID_W + 0);
        }
        if (m->cell_zone[y][GRID_W - 1] == 1) {
            m->cell_zone[y][GRID_W - 1] = 0;
            g_bfs_q[qt++] = (short)(y * GRID_W + (GRID_W - 1));
        }
    }

    static const int dx4[4] = { 0, 1, 0, -1 };
    static const int dy4[4] = { -1, 0, 1, 0 };

    while (qh < qt) {
        int idx = (int)g_bfs_q[qh++];
        int cx = idx % GRID_W;
        int cy = idx / GRID_W;
        for (int d = 0; d < 4; ++d) {
            int nx = cx + dx4[d];
            int ny = cy + dy4[d];
            if (cell_in_bounds(nx, ny) && m->cell_zone[ny][nx] == 1) {
                m->cell_zone[ny][nx] = 0;
                g_bfs_q[qt++] = (short)(ny * GRID_W + nx);
            }
        }
    }

    /* 3. Compute exact enclosed floor area (sq ft & m^2) and outer perimeter (ft) */
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            unsigned char z = m->cell_zone[y][x];
            if (z == 1) {
                m->enclosed_sqft++;
            }
            /* Any cell in building footprint (interior or structural) contributes
             * 1 ft of outer perimeter for every cardinal edge bordering outside. */
            if (z != 0) {
                for (int d = 0; d < 4; ++d) {
                    int nx = x + dx4[d];
                    int ny = y + dy4[d];
                    if (!cell_in_bounds(nx, ny) || m->cell_zone[ny][nx] == 0) {
                        m->perim_ft++;
                    }
                }
            }
        }
    }

    /* 1 sq ft = 0.09290304 m^2 -> rounded tenths of m^2 */
    m->m2_tenths = (m->enclosed_sqft * 92903 + 50000) / 100000;

    /* 4. Connected-component Room detection among enclosed interior cells */
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (m->cell_zone[y][x] != 1 || m->cell_room[y][x] != 0) continue;
            if (m->n_rooms >= MAX_ROOMS) break;
            int rid = m->n_rooms + 1;
            struct RoomInfo *rm = &m->rooms[m->n_rooms++];
            rm->area_sqft = 0;
            rm->min_x = x; rm->max_x = x;
            rm->min_y = y; rm->max_y = y;
            rm->label_idx = -1;

            int sum_x = 0, sum_y = 0;
            qh = 0; qt = 0;
            m->cell_room[y][x] = (unsigned char)rid;
            g_bfs_q[qt++] = (short)(y * GRID_W + x);

            while (qh < qt) {
                int idx = (int)g_bfs_q[qh++];
                int cx = idx % GRID_W;
                int cy = idx / GRID_W;
                rm->area_sqft++;
                sum_x += cx;
                sum_y += cy;
                if (cx < rm->min_x) rm->min_x = cx;
                if (cx > rm->max_x) rm->max_x = cx;
                if (cy < rm->min_y) rm->min_y = cy;
                if (cy > rm->max_y) rm->max_y = cy;
                for (int d = 0; d < 4; ++d) {
                    int nx = cx + dx4[d];
                    int ny = cy + dy4[d];
                    if (cell_in_bounds(nx, ny) &&
                        m->cell_zone[ny][nx] == 1 &&
                        m->cell_room[ny][nx] == 0) {
                        m->cell_room[ny][nx] = (unsigned char)rid;
                        g_bfs_q[qt++] = (short)(ny * GRID_W + nx);
                    }
                }
            }
            rm->label_x = sum_x / ag_max(rm->area_sqft, 1);
            rm->label_y = sum_y / ag_max(rm->area_sqft, 1);

            /* Match any stored RoomLabel falling inside this room */
            for (int li = 0; li < p->n_labels; ++li) {
                int lx = p->labels[li].gx;
                int ly = p->labels[li].gy;
                if (cell_in_bounds(lx, ly) && m->cell_room[ly][lx] == (unsigned char)rid) {
                    rm->label_idx = li;
                    rm->label_x = lx;
                    rm->label_y = ly;
                    break;
                }
            }
        }
    }
}

/* =========================================================================
 * Preloaded "VibeOS Engineering Loft" Architectural Floorplan
 * ========================================================================= */

static void build_engineering_loft(struct FloorPlan *p, int style) {
    plan_clear(p, "VibeOS Engineering Loft", style);

    /* Outer building envelope: x = 3..28 (26 ft), y = 3..18 (16 ft) -> Perim = 84 ft */
    plan_wall_line(p, 3, 3, 28, 3);
    plan_wall_line(p, 3, 18, 28, 18);
    plan_wall_line(p, 3, 3, 3, 18);
    plan_wall_line(p, 28, 3, 28, 18);

    /* Interior partitions:
     *   - Horizontal divider y = 12 separating Main Dev Lab / Server Room from Entrance / Lounge
     *   - Vertical divider x = 19 (y = 4..11) separating Main Dev Lab (15x8) and Server Room (8x8)
     *   - Vertical divider x = 12 (y = 13..17) separating Entrance (8x5) and Lounge (15x5) */
    plan_wall_line(p, 4, 12, 27, 12);
    plan_wall_line(p, 19, 4, 19, 11);
    plan_wall_line(p, 12, 13, 12, 17);

    /* Exterior Panoramic Windows (14 ft total glazing) */
    plan_set(p,  6, 3, CELL_WINDOW, 0);
    plan_set(p,  7, 3, CELL_WINDOW, 0);
    plan_set(p,  8, 3, CELL_WINDOW, 0);
    plan_set(p, 13, 3, CELL_WINDOW, 0);
    plan_set(p, 14, 3, CELL_WINDOW, 0);
    plan_set(p, 15, 3, CELL_WINDOW, 0);
    plan_set(p,  3, 6, CELL_WINDOW, 1);
    plan_set(p,  3, 7, CELL_WINDOW, 1);
    plan_set(p, 16, 18, CELL_WINDOW, 0);
    plan_set(p, 17, 18, CELL_WINDOW, 0);
    plan_set(p, 18, 18, CELL_WINDOW, 0);
    plan_set(p, 23, 18, CELL_WINDOW, 0);
    plan_set(p, 24, 18, CELL_WINDOW, 0);
    plan_set(p, 28, 15, CELL_WINDOW, 1);

    /* Architectural Doors with clear 90-deg swing arcs (5 doors) */
    plan_set(p,  7, 18, CELL_DOOR, 0); /* Main Entrance -> swings North into foyer */
    plan_set(p,  8, 12, CELL_DOOR, 0); /* Entrance -> Main Dev Lab (swings North) */
    plan_set(p, 12, 15, CELL_DOOR, 1); /* Entrance -> Lounge (swings East) */
    plan_set(p, 16, 12, CELL_DOOR, 2); /* Main Dev Lab -> Lounge (swings South) */
    plan_set(p, 19,  9, CELL_DOOR, 1); /* Main Dev Lab -> Server Room (swings East) */

    /* MAIN DEV LAB fixtures: 4 dev workstations, 2-cell conf table, corner plant */
    plan_set(p,  5, 5, CELL_DESK,  0);
    plan_set(p,  7, 5, CELL_DESK,  0);
    plan_set(p, 13, 5, CELL_DESK,  0);
    plan_set(p, 15, 5, CELL_DESK,  0);
    plan_set(p,  9, 9, CELL_TABLE, 0);
    plan_set(p, 10, 9, CELL_TABLE, 0);
    plan_set(p, 17, 5, CELL_PLANT, 0);

    /* SERVER ROOM hardware: 4 42U server racks in cold-aisle layout */
    plan_set(p, 22, 5, CELL_RACK,  2);
    plan_set(p, 24, 5, CELL_RACK,  2);
    plan_set(p, 26, 5, CELL_RACK,  2);
    plan_set(p, 26, 9, CELL_RACK,  3);

    /* ENTRANCE foyer fixtures: reception desk + flanking potted plants */
    plan_set(p,  4, 14, CELL_DESK,  1);
    plan_set(p,  4, 17, CELL_PLANT, 0);
    plan_set(p, 10, 17, CELL_PLANT, 0);

    /* LOUNGE fixtures: paired sofa + side sofa, coffee table, plants */
    plan_set(p, 20, 14, CELL_SOFA,  2);
    plan_set(p, 21, 14, CELL_SOFA,  2);
    plan_set(p, 25, 15, CELL_SOFA,  3);
    plan_set(p, 20, 16, CELL_TABLE, 0);
    plan_set(p, 21, 16, CELL_TABLE, 0);
    plan_set(p, 27, 13, CELL_PLANT, 0);
    plan_set(p, 13, 17, CELL_PLANT, 0);

    /* Architectural Room Name Anchors */
    plan_add_label(p, 11,  7, "MAIN DEV LAB");
    plan_add_label(p, 23,  7, "SERVER ROOM");
    plan_add_label(p,  8, 15, "ENTRANCE");
    plan_add_label(p, 16, 15, "LOUNGE");
}

/* =========================================================================
 * .plan File Serialization & Deserialization
 * ========================================================================= */

static char cell_type_to_char(unsigned char t) {
    switch (t) {
    case CELL_WALL:   return '#';
    case CELL_DOOR:   return 'D';
    case CELL_WINDOW: return 'W';
    case CELL_DESK:   return 'K';
    case CELL_RACK:   return 'S';
    case CELL_SOFA:   return 'F';
    case CELL_TABLE:  return 'T';
    case CELL_PLANT:  return 'P';
    default:          return '.';
    }
}

static int char_to_cell_type(char c) {
    switch (c) {
    case '.': return CELL_EMPTY;
    case '#': return CELL_WALL;
    case 'D': return CELL_DOOR;
    case 'W': return CELL_WINDOW;
    case 'K': return CELL_DESK;
    case 'S': return CELL_RACK;
    case 'F': return CELL_SOFA;
    case 'T': return CELL_TABLE;
    case 'P': return CELL_PLANT;
    default:  return -1;
    }
}

static int serialize_plan(const struct FloorPlan *p, char *out, int cap) {
    if (!p || !out || cap < 64) return -1;
    out[0] = 0;
    str_cat(out, cap, "VIBEPLAN 1\n");
    str_cat(out, cap, "TITLE ");
    str_cat(out, cap, p->title[0] ? p->title : "VibePlan Blueprint");
    str_cat_ch(out, cap, '\n');
    str_cat(out, cap, "STYLE ");
    str_cat_int(out, cap, p->style);
    str_cat_ch(out, cap, '\n');
    str_cat(out, cap, "GRID 32 22\n");

    for (int i = 0; i < p->n_labels; ++i) {
        str_cat(out, cap, "ROOM ");
        str_cat_int(out, cap, p->labels[i].gx);
        str_cat_ch(out, cap, ' ');
        str_cat_int(out, cap, p->labels[i].gy);
        str_cat_ch(out, cap, ' ');
        str_cat(out, cap, p->labels[i].name);
        str_cat_ch(out, cap, '\n');
    }

    str_cat(out, cap, "CELLS\n");
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            unsigned char t = p->grid[y][x].type;
            unsigned char r = p->grid[y][x].rot & 3u;
            str_cat_ch(out, cap, cell_type_to_char(t));
            str_cat_ch(out, cap, (t == CELL_EMPTY || t == CELL_WALL) ? '.' : (char)('0' + r));
        }
        str_cat_ch(out, cap, '\n');
    }
    str_cat(out, cap, "END\n");
    return ag_slen(out);
}

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

static int next_int_tok(const char **pp, int *out_val) {
    const char *p = skip_ws(*pp);
    if (!*p) return 0;
    int neg = 0;
    if (*p == '-') { neg = 1; ++p; }
    else if (*p == '+') ++p;
    if (*p < '0' || *p > '9') return 0;
    int v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10 + (*p - '0');
        ++p;
    }
    *out_val = neg ? -v : v;
    *pp = p;
    return 1;
}

static int parse_plan(const char *src, struct FloorPlan *out) {
    if (!src || !out) return 0;
    struct FloorPlan tmp;
    plan_clear(&tmp, "Loaded Blueprint", STYLE_BLUEPRINT);

    int saw_header = 0;
    int in_cells = 0;
    int row_y = 0;

    const char *p = src;
    while (*p) {
        char line[160];
        int li = 0;
        while (*p && *p != '\n' && *p != '\r') {
            if (li < (int)sizeof(line) - 1) line[li++] = *p;
            ++p;
        }
        line[li] = 0;
        while (*p == '\n' || *p == '\r') ++p;

        if (in_cells) {
            if (vu_strcmp(line, "END") == 0) {
                in_cells = 0;
                break;
            }
            if (row_y >= GRID_H || li < GRID_W * 2) return 0;
            for (int x = 0; x < GRID_W; ++x) {
                int ct = char_to_cell_type(line[x * 2]);
                if (ct < 0) return 0;
                char rc = line[x * 2 + 1];
                unsigned char rot = 0;
                if (rc >= '0' && rc <= '3') rot = (unsigned char)(rc - '0');
                else if (rc != '.') return 0;
                tmp.grid[row_y][x].type = (unsigned char)ct;
                tmp.grid[row_y][x].rot = rot;
            }
            row_y++;
            continue;
        }

        const char *q = skip_ws(line);
        if (*q == 0 || *q == ';') continue;

        if (vu_strncmp(q, "VIBEPLAN ", 9) == 0) {
            saw_header = 1;
        } else if (vu_strncmp(q, "TITLE ", 6) == 0) {
            ag_scpy(tmp.title, skip_ws(q + 6), TITLE_MAX);
        } else if (vu_strncmp(q, "STYLE ", 6) == 0) {
            const char *r = q + 6;
            int st = 0;
            if (next_int_tok(&r, &st)) tmp.style = (st != 0) ? STYLE_DARK_CAD : STYLE_BLUEPRINT;
        } else if (vu_strncmp(q, "GRID ", 5) == 0) {
            const char *r = q + 5;
            int gw = 0, gh = 0;
            if (!next_int_tok(&r, &gw) || !next_int_tok(&r, &gh) || gw != GRID_W || gh != GRID_H)
                return 0;
        } else if (vu_strncmp(q, "ROOM ", 5) == 0) {
            const char *r = q + 5;
            int gx = 0, gy = 0;
            if (next_int_tok(&r, &gx) && next_int_tok(&r, &gy)) {
                r = skip_ws(r);
                if (*r) plan_add_label(&tmp, gx, gy, r);
            }
        } else if (vu_strcmp(q, "CELLS") == 0) {
            in_cells = 1;
            row_y = 0;
        } else if (vu_strcmp(q, "END") == 0) {
            break;
        }
    }

    if (!saw_header || row_y != GRID_H) return 0;
    vu_memcpy(out, &tmp, sizeof(*out));
    return 1;
}

static long save_file_unique(const char *base_no_ext, const char *ext,
                             const void *data, unsigned len,
                             char *saved_path, int path_cap) {
    char path[72];
    path[0] = 0;
    str_cat(path, (int)sizeof(path), base_no_ext);
    str_cat(path, (int)sizeof(path), ext);
    long rc = vibe_save_file(path, data, len);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, path, path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        path[0] = 0;
        str_cat(path, (int)sizeof(path), base_no_ext);
        str_cat_ch(path, (int)sizeof(path), '-');
        str_cat_int(path, (int)sizeof(path), n);
        str_cat(path, (int)sizeof(path), ext);
        rc = vibe_save_file(path, data, len);
        if (rc >= 0) {
            if (saved_path) ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long save_bmp_unique(const char *base_no_ext, char *saved_path, int path_cap) {
    char path[72];
    path[0] = 0;
    str_cat(path, (int)sizeof(path), base_no_ext);
    str_cat(path, (int)sizeof(path), ".bmp");
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, path, path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        path[0] = 0;
        str_cat(path, (int)sizeof(path), base_no_ext);
        str_cat_ch(path, (int)sizeof(path), '-');
        str_cat_int(path, (int)sizeof(path), n);
        str_cat(path, (int)sizeof(path), ".bmp");
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            if (saved_path) ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* =========================================================================
 * Architectural Symbol Rendering (Walls, Doors, Windows, Fixtures)
 * ========================================================================= */

static const struct ThemePalette *cur_theme(void) {
    return &g_themes[g_plan.style ? 1 : 0];
}

static int wall_local_inside(int lx, int ly, int n, int s, int w, int e) {
    if (lx < 0)  return w && ly >= 4 && ly <= 9;
    if (lx > 13) return e && ly >= 4 && ly <= 9;
    if (ly < 0)  return n && lx >= 4 && lx <= 9;
    if (ly > 13) return s && lx >= 4 && lx <= 9;
    if (lx >= 4 && lx <= 9 && ly >= 4 && ly <= 9) return 1;
    if (n && lx >= 4 && lx <= 9 && ly < 4) return 1;
    if (s && lx >= 4 && lx <= 9 && ly > 9) return 1;
    if (w && ly >= 4 && ly <= 9 && lx < 4) return 1;
    if (e && ly >= 4 && ly <= 9 && lx > 9) return 1;
    return 0;
}

static void draw_wall_cell(int gx, int gy, const struct ThemePalette *th) {
    int x0 = VP_X + gx * CELL_PX;
    int y0 = VP_Y + gy * CELL_PX;
    int n = (gy > 0)          && is_structural(g_plan.grid[gy - 1][gx].type);
    int s = (gy < GRID_H - 1) && is_structural(g_plan.grid[gy + 1][gx].type);
    int w = (gx > 0)          && is_structural(g_plan.grid[gy][gx - 1].type);
    int e = (gx < GRID_W - 1) && is_structural(g_plan.grid[gy][gx + 1].type);

    for (int ly = 0; ly < CELL_PX; ++ly) {
        for (int lx = 0; lx < CELL_PX; ++lx) {
            if (!wall_local_inside(lx, ly, n, s, w, e)) continue;
            int border = 0;
            for (int dy = -1; dy <= 1 && !border; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0) continue;
                    if (!wall_local_inside(lx + dx, ly + dy, n, s, w, e)) {
                        border = 1;
                        break;
                    }
                }
            }
            int px = x0 + lx;
            int py = y0 + ly;
            if (border) {
                vp_px(px, py, th->wall_stroke);
            } else {
                /* Crisp 45-degree architectural wall poché hatching */
                unsigned col = (((px + py) & 3) == 0) ? th->wall_hatch : th->wall_fill;
                vp_px(px, py, col);
            }
        }
    }
}

static void draw_window_cell(int gx, int gy, unsigned char rot, const struct ThemePalette *th) {
    int x0 = VP_X + gx * CELL_PX;
    int y0 = VP_Y + gy * CELL_PX;
    int horiz = ((rot & 1u) == 0);

    if (horiz) {
        /* Flush wall jamb stubs left & right */
        vp_rect(x0, y0 + 4, 2, 6, th->win_frame);
        vp_rect(x0 + 12, y0 + 4, 2, 6, th->win_frame);
        /* Recessed sill box */
        vp_rect(x0 + 2, y0 + 4, 10, 6, th->vp_bg);
        vp_rect(x0 + 2, y0 + 4, 10, 1, th->win_frame);
        vp_rect(x0 + 2, y0 + 9, 10, 1, th->win_frame);
        /* Triple architectural glazing lines + center mullion */
        vp_rect(x0 + 2, y0 + 6, 10, 1, th->win_glass);
        vp_rect(x0 + 2, y0 + 7, 10, 1, ag_blend(th->win_glass, th->vp_bg, 90));
        vp_rect(x0 + 6, y0 + 5, 2, 4, th->win_frame);
    } else {
        vp_rect(x0 + 4, y0, 6, 2, th->win_frame);
        vp_rect(x0 + 4, y0 + 12, 6, 2, th->win_frame);
        vp_rect(x0 + 4, y0 + 2, 6, 10, th->vp_bg);
        vp_rect(x0 + 4, y0 + 2, 1, 10, th->win_frame);
        vp_rect(x0 + 9, y0 + 2, 1, 10, th->win_frame);
        vp_rect(x0 + 6, y0 + 2, 1, 10, th->win_glass);
        vp_rect(x0 + 7, y0 + 2, 1, 10, ag_blend(th->win_glass, th->vp_bg, 90));
        vp_rect(x0 + 5, y0 + 6, 4, 2, th->win_frame);
    }
}

static void draw_door_cell(int gx, int gy, unsigned char rot, const struct ThemePalette *th) {
    int x0 = VP_X + gx * CELL_PX;
    int y0 = VP_Y + gy * CELL_PX;
    int r = 10;
    unsigned stroke = th->wall_stroke;

    if (rot == 0 || rot == 2) {
        /* Horizontal wall W-E: jamb stubs on W and E */
        vp_rect(x0, y0 + 4, 2, 6, stroke);
        vp_rect(x0 + 12, y0 + 4, 2, 6, stroke);
        /* Subtle threshold sill line */
        vp_dashed_line(x0 + 2, y0 + 6, x0 + 11, y0 + 6,
                       ag_blend(th->door_arc, th->vp_bg, 140), 2, 2);
        if (rot == 0) {
            /* Swings NORTH (up) from left jamb */
            int hx = x0 + 2, hy = y0 + 4;
            vp_door_arc(hx, hy, r, 1, -1, th->door_arc);
            vp_rect(hx, hy - r, 2, r + 1, th->door_leaf);
            vp_px(hx, hy, th->door_arc);
        } else {
            /* Swings SOUTH (down) from left jamb */
            int hx = x0 + 2, hy = y0 + 9;
            vp_door_arc(hx, hy, r, 1, 1, th->door_arc);
            vp_rect(hx, hy, 2, r + 1, th->door_leaf);
            vp_px(hx, hy, th->door_arc);
        }
    } else {
        /* Vertical wall N-S: jamb stubs on N and S */
        vp_rect(x0 + 4, y0, 6, 2, stroke);
        vp_rect(x0 + 4, y0 + 12, 6, 2, stroke);
        vp_dashed_line(x0 + 6, y0 + 2, x0 + 6, y0 + 11,
                       ag_blend(th->door_arc, th->vp_bg, 140), 2, 2);
        if (rot == 1) {
            /* Swings EAST (right) from top jamb */
            int hx = x0 + 9, hy = y0 + 2;
            vp_door_arc(hx, hy, r, 1, 1, th->door_arc);
            vp_rect(hx, hy, r + 1, 2, th->door_leaf);
            vp_px(hx, hy, th->door_arc);
        } else {
            /* Swings WEST (left) from top jamb */
            int hx = x0 + 4, hy = y0 + 2;
            vp_door_arc(hx, hy, r, -1, 1, th->door_arc);
            vp_rect(hx - r, hy, r + 1, 2, th->door_leaf);
            vp_px(hx, hy, th->door_arc);
        }
    }
}

static void draw_desk_cell(int x0, int y0, unsigned char rot, const struct ThemePalette *th) {
    /* Top-down Workstation: rectangular desk + dual monitor bar + keyboard + chair */
    if (rot == 0) {
        /* Facing North (monitors along top, chair at bottom) */
        vp_rect(x0 + 1, y0 + 1, 12, 7, th->desk_fill);
        vp_frame(x0 + 1, y0 + 1, 12, 7, th->desk_line);
        vp_rect(x0 + 3, y0 + 2, 3, 2, th->desk_accent);
        vp_rect(x0 + 8, y0 + 2, 3, 2, th->desk_accent);
        vp_rect(x0 + 4, y0 + 5, 6, 1, th->desk_line);
        vp_fill_circle(x0 + 7, y0 + 10, 2, th->desk_fill);
        vp_circle(x0 + 7, y0 + 10, 2, th->desk_line);
    } else if (rot == 2) {
        /* Facing South (monitors along bottom, chair at top) */
        vp_rect(x0 + 1, y0 + 6, 12, 7, th->desk_fill);
        vp_frame(x0 + 1, y0 + 6, 12, 7, th->desk_line);
        vp_rect(x0 + 3, y0 + 10, 3, 2, th->desk_accent);
        vp_rect(x0 + 8, y0 + 10, 3, 2, th->desk_accent);
        vp_rect(x0 + 4, y0 + 8, 6, 1, th->desk_line);
        vp_fill_circle(x0 + 7, y0 + 3, 2, th->desk_fill);
        vp_circle(x0 + 7, y0 + 3, 2, th->desk_line);
    } else if (rot == 1) {
        /* Facing East (monitors along right, chair at left) */
        vp_rect(x0 + 6, y0 + 1, 7, 12, th->desk_fill);
        vp_frame(x0 + 6, y0 + 1, 7, 12, th->desk_line);
        vp_rect(x0 + 10, y0 + 3, 2, 3, th->desk_accent);
        vp_rect(x0 + 10, y0 + 8, 2, 3, th->desk_accent);
        vp_rect(x0 + 8, y0 + 4, 1, 6, th->desk_line);
        vp_fill_circle(x0 + 3, y0 + 7, 2, th->desk_fill);
        vp_circle(x0 + 3, y0 + 7, 2, th->desk_line);
    } else {
        /* Facing West (monitors along left, chair at right) */
        vp_rect(x0 + 1, y0 + 1, 7, 12, th->desk_fill);
        vp_frame(x0 + 1, y0 + 1, 7, 12, th->desk_line);
        vp_rect(x0 + 2, y0 + 3, 2, 3, th->desk_accent);
        vp_rect(x0 + 2, y0 + 8, 2, 3, th->desk_accent);
        vp_rect(x0 + 5, y0 + 4, 1, 6, th->desk_line);
        vp_fill_circle(x0 + 10, y0 + 7, 2, th->desk_fill);
        vp_circle(x0 + 10, y0 + 7, 2, th->desk_line);
    }
}

static void draw_rack_cell(int x0, int y0, unsigned char rot, const struct ThemePalette *th) {
    /* Top-down 42U Server Rack cabinet with architectural X-brace & front LED strip */
    vp_rect(x0 + 1, y0 + 1, 12, 12, th->rack_fill);
    vp_frame(x0 + 1, y0 + 1, 12, 12, th->rack_line);
    /* Architectural equipment X-brace */
    unsigned brace = ag_blend(th->rack_line, th->rack_fill, 115);
    vp_line(x0 + 3, y0 + 3, x0 + 10, y0 + 10, brace);
    vp_line(x0 + 10, y0 + 3, x0 + 3, y0 + 10, brace);
    /* Front bezel & status LED dots on facing edge */
    if (rot == 0) {
        vp_rect(x0 + 2, y0 + 2, 10, 2, ag_blend(th->rack_line, th->rack_fill, 80));
        vp_px(x0 + 4, y0 + 2, th->rack_led);
        vp_px(x0 + 7, y0 + 2, th->rack_led);
        vp_px(x0 + 10, y0 + 2, th->desk_accent);
    } else if (rot == 2) {
        vp_rect(x0 + 2, y0 + 10, 10, 2, ag_blend(th->rack_line, th->rack_fill, 80));
        vp_px(x0 + 4, y0 + 11, th->rack_led);
        vp_px(x0 + 7, y0 + 11, th->rack_led);
        vp_px(x0 + 10, y0 + 11, th->desk_accent);
    } else if (rot == 1) {
        vp_rect(x0 + 10, y0 + 2, 2, 10, ag_blend(th->rack_line, th->rack_fill, 80));
        vp_px(x0 + 11, y0 + 4, th->rack_led);
        vp_px(x0 + 11, y0 + 7, th->rack_led);
        vp_px(x0 + 11, y0 + 10, th->desk_accent);
    } else {
        vp_rect(x0 + 2, y0 + 2, 2, 10, ag_blend(th->rack_line, th->rack_fill, 80));
        vp_px(x0 + 2, y0 + 4, th->rack_led);
        vp_px(x0 + 2, y0 + 7, th->rack_led);
        vp_px(x0 + 2, y0 + 10, th->desk_accent);
    }
}

static void draw_sofa_cell(int gx, int gy, unsigned char rot, const struct ThemePalette *th) {
    int x0 = VP_X + gx * CELL_PX;
    int y0 = VP_Y + gy * CELL_PX;
    /* Check if adjacent sofa shares orientation so multi-cell sectionals merge cleanly */
    int join_l = (gx > 0) && g_plan.grid[gy][gx - 1].type == CELL_SOFA &&
                 g_plan.grid[gy][gx - 1].rot == rot;
    int join_r = (gx < GRID_W - 1) && g_plan.grid[gy][gx + 1].type == CELL_SOFA &&
                 g_plan.grid[gy][gx + 1].rot == rot;
    int join_u = (gy > 0) && g_plan.grid[gy - 1][gx].type == CELL_SOFA &&
                 g_plan.grid[gy - 1][gx].rot == rot;
    int join_d = (gy < GRID_H - 1) && g_plan.grid[gy + 1][gx].type == CELL_SOFA &&
                 g_plan.grid[gy + 1][gx].rot == rot;

    unsigned back_col = ag_blend(th->sofa_fill, th->sofa_line, 65);
    if (rot == 0 || rot == 2) {
        int lx = join_l ? x0 : (x0 + 1);
        int rx = join_r ? (x0 + 13) : (x0 + 12);
        int w = rx - lx + 1;
        vp_rect(lx, y0 + 2, w, 10, th->sofa_fill);
        /* Backrest cushion */
        int by = (rot == 2) ? (y0 + 2) : (y0 + 9);
        vp_rect(lx, by, w, 3, back_col);
        vp_rect(lx, y0 + 2, w, 1, th->sofa_line);
        vp_rect(lx, y0 + 11, w, 1, th->sofa_line);
        vp_rect(lx, (rot == 2) ? (y0 + 5) : (y0 + 8), w, 1, th->sofa_line);
        /* Armrests on unjoined ends */
        if (!join_l) {
            vp_rect(lx, y0 + 2, 2, 10, back_col);
            vp_rect(lx, y0 + 2, 1, 10, th->sofa_line);
        }
        if (!join_r) {
            vp_rect(rx - 1, y0 + 2, 2, 10, back_col);
            vp_rect(rx, y0 + 2, 1, 10, th->sofa_line);
        }
        /* Subtle cushion seam */
        vp_rect(x0 + 7, y0 + 5, 1, 4, ag_blend(th->sofa_line, th->sofa_fill, 130));
    } else {
        int ty = join_u ? y0 : (y0 + 1);
        int by = join_d ? (y0 + 13) : (y0 + 12);
        int h = by - ty + 1;
        vp_rect(x0 + 2, ty, 10, h, th->sofa_fill);
        int bx = (rot == 1) ? (x0 + 2) : (x0 + 9);
        vp_rect(bx, ty, 3, h, back_col);
        vp_rect(x0 + 2, ty, 1, h, th->sofa_line);
        vp_rect(x0 + 11, ty, 1, h, th->sofa_line);
        vp_rect((rot == 1) ? (x0 + 5) : (x0 + 8), ty, 1, h, th->sofa_line);
        if (!join_u) {
            vp_rect(x0 + 2, ty, 10, 2, back_col);
            vp_rect(x0 + 2, ty, 10, 1, th->sofa_line);
        }
        if (!join_d) {
            vp_rect(x0 + 2, by - 1, 10, 2, back_col);
            vp_rect(x0 + 2, by, 10, 1, th->sofa_line);
        }
        vp_rect(x0 + 5, y0 + 7, 4, 1, ag_blend(th->sofa_line, th->sofa_fill, 130));
    }
}

static void draw_table_cell(int gx, int gy, const struct ThemePalette *th) {
    int x0 = VP_X + gx * CELL_PX;
    int y0 = VP_Y + gy * CELL_PX;
    int jl = (gx > 0)          && g_plan.grid[gy][gx - 1].type == CELL_TABLE;
    int jr = (gx < GRID_W - 1) && g_plan.grid[gy][gx + 1].type == CELL_TABLE;
    int ju = (gy > 0)          && g_plan.grid[gy - 1][gx].type == CELL_TABLE;
    int jd = (gy < GRID_H - 1) && g_plan.grid[gy + 1][gx].type == CELL_TABLE;

    int lx = jl ? x0 : (x0 + 2);
    int rx = jr ? (x0 + 13) : (x0 + 11);
    int ty = ju ? y0 : (y0 + 2);
    int by = jd ? (y0 + 13) : (y0 + 11);
    int w = rx - lx + 1;
    int h = by - ty + 1;

    vp_rect(lx, ty, w, h, th->table_fill);
    if (!ju) vp_rect(lx, ty, w, 1, th->table_line);
    if (!jd) vp_rect(lx, by, w, 1, th->table_line);
    if (!jl) vp_rect(lx, ty, 1, h, th->table_line);
    if (!jr) vp_rect(rx, ty, 1, h, th->table_line);

    /* Architectural bevel inset */
    unsigned inset = ag_blend(th->table_line, th->table_fill, 135);
    vp_frame(lx + 2, ty + 2, ag_max(w - 4, 1), ag_max(h - 4, 1), inset);
}

static void draw_plant_cell(int x0, int y0, const struct ThemePalette *th) {
    int cx = x0 + 7;
    int cy = y0 + 7;
    /* Circular planter pot + 8 radial architectural botanical fronds */
    vp_fill_circle(cx, cy, 4, th->plant_fill);
    vp_circle(cx, cy, 4, ag_blend(th->plant_line, th->plant_fill, 110));
    static const int ldx[8] = { 0,  4, 5,  4, 0, -4, -5, -4 };
    static const int ldy[8] = { -5, -4, 0,  4, 5,  4,  0, -4 };
    for (int i = 0; i < 8; ++i) {
        vp_line(cx, cy, cx + ldx[i], cy + ldy[i], th->plant_line);
    }
    vp_fill_circle(cx, cy, 1, 0xffffffu);
}

/* Draw mini 14x14 tool preview icon in left toolbar (uses ag_* directly) */
static void draw_tool_icon(int ix, int iy, int tool, const struct ThemePalette *th) {
    unsigned stroke = th->wall_stroke;
    if (tool == TOOL_WALL) {
        ag_rect(ix + 1, iy + 4, 12, 6, th->wall_fill);
        ag_frame(ix + 1, iy + 4, 12, 6, stroke);
        ag_line(ix + 3, iy + 8, ix + 6, iy + 5, th->wall_hatch);
        ag_line(ix + 7, iy + 8, ix + 10, iy + 5, th->wall_hatch);
    } else if (tool == TOOL_DOOR) {
        ag_rect(ix + 1, iy + 9, 2, 4, stroke);
        ag_rect(ix + 11, iy + 9, 2, 4, stroke);
        ag_rect(ix + 3, iy + 2, 2, 9, th->door_leaf);
        for (int d = 0; d <= 90; d += 10) {
            int px = ix + 3 + ((8 * ag_cos256(d) + 128) >> 8);
            int py = iy + 10 - ((8 * ag_sin256(d) + 128) >> 8);
            ag_px(px, py, th->door_arc);
        }
    } else if (tool == TOOL_WINDOW) {
        ag_rect(ix + 1, iy + 4, 12, 6, th->vp_bg);
        ag_frame(ix + 1, iy + 4, 12, 6, th->win_frame);
        ag_rect(ix + 2, iy + 6, 10, 2, th->win_glass);
        ag_rect(ix + 6, iy + 5, 2, 4, th->win_frame);
    } else if (tool == TOOL_DESK) {
        ag_rect(ix + 1, iy + 2, 12, 6, th->desk_fill);
        ag_frame(ix + 1, iy + 2, 12, 6, th->desk_line);
        ag_rect(ix + 3, iy + 3, 3, 2, th->desk_accent);
        ag_rect(ix + 8, iy + 3, 3, 2, th->desk_accent);
        ag_circle(ix + 7, iy + 10, 2, th->desk_line);
    } else if (tool == TOOL_RACK) {
        ag_rect(ix + 2, iy + 1, 10, 12, th->rack_fill);
        ag_frame(ix + 2, iy + 1, 10, 12, th->rack_line);
        ag_line(ix + 4, iy + 3, ix + 9, iy + 10, ag_blend(th->rack_line, th->rack_fill, 120));
        ag_line(ix + 9, iy + 3, ix + 4, iy + 10, ag_blend(th->rack_line, th->rack_fill, 120));
        ag_px(ix + 4, iy + 2, th->rack_led);
        ag_px(ix + 7, iy + 2, th->rack_led);
        ag_px(ix + 9, iy + 2, th->desk_accent);
    } else if (tool == TOOL_SOFA) {
        ag_rect(ix + 1, iy + 3, 12, 8, th->sofa_fill);
        ag_rect(ix + 1, iy + 3, 12, 3, ag_blend(th->sofa_fill, th->sofa_line, 80));
        ag_frame(ix + 1, iy + 3, 12, 8, th->sofa_line);
        ag_line(ix + 7, iy + 6, ix + 7, iy + 10, th->sofa_line);
    } else if (tool == TOOL_TABLE) {
        ag_rect(ix + 2, iy + 3, 10, 8, th->table_fill);
        ag_frame(ix + 2, iy + 3, 10, 8, th->table_line);
        ag_frame(ix + 4, iy + 5, 6, 4, ag_blend(th->table_line, th->table_fill, 120));
    } else if (tool == TOOL_PLANT) {
        ag_fill_circle(ix + 7, iy + 7, 4, th->plant_fill);
        ag_line(ix + 7, iy + 2, ix + 7, iy + 12, th->plant_line);
        ag_line(ix + 2, iy + 7, ix + 12, iy + 7, th->plant_line);
        ag_line(ix + 3, iy + 3, ix + 11, iy + 11, th->plant_line);
        ag_line(ix + 11, iy + 3, ix + 3, iy + 11, th->plant_line);
        ag_px(ix + 7, iy + 7, 0xffffffu);
    } else if (tool == TOOL_ERASE) {
        ag_line(ix + 3, iy + 3, ix + 11, iy + 11, AG_DANGER);
        ag_line(ix + 11, iy + 3, ix + 3, iy + 11, AG_DANGER);
        ag_line(ix + 3, iy + 4, ix + 10, iy + 11, AG_DANGER);
        ag_line(ix + 10, iy + 3, ix + 3, iy + 10, AG_DANGER);
    } else {
        /* Measure Tape icon */
        ag_line(ix + 2, iy + 11, ix + 11, iy + 2, th->tape_line);
        ag_line(ix + 1, iy + 9, ix + 4, iy + 12, th->tape_line);
        ag_line(ix + 9, iy + 1, ix + 12, iy + 4, th->tape_line);
    }
}

/* =========================================================================
 * Blueprint Annotations: Room Labels, Outer Dimension Lines & Measure Tape
 * ========================================================================= */

static void draw_room_labels(const struct ThemePalette *th) {
    if (!g_show_dims) return;

    for (int i = 0; i < g_metrics.n_rooms; ++i) {
        const struct RoomInfo *rm = &g_metrics.rooms[i];
        int rw = rm->max_x - rm->min_x + 1;
        int rh = rm->max_y - rm->min_y + 1;
        if (rm->area_sqft < 9 || rw < 4 || rh < 3) continue;

        char name[ROOM_NAME_MAX];
        if (rm->label_idx >= 0 && rm->label_idx < g_plan.n_labels) {
            ag_scpy(name, g_plan.labels[rm->label_idx].name, ROOM_NAME_MAX);
        } else {
            name[0] = 0;
            str_cat(name, ROOM_NAME_MAX, "ROOM ");
            str_cat_int(name, ROOM_NAME_MAX, i + 1);
        }

        char sub[16];
        sub[0] = 0;
        str_cat_int(sub, (int)sizeof(sub), rm->area_sqft);
        str_cat(sub, (int)sizeof(sub), " SF");

        int cx = VP_X + rm->label_x * CELL_PX + CELL_PX / 2;
        int cy = VP_Y + rm->label_y * CELL_PX + CELL_PX / 2;

        int nw = ag_slen(name) * 6;
        int sw = ag_slen(sub) * 6;
        int pw = ag_max(nw, sw) + 6;
        int room_px_w = rw * CELL_PX;
        if (pw > room_px_w - 4) {
            /* Compact fallback if room is narrow */
            pw = sw + 6;
            vp_rect_a(cx - pw / 2, cy - 5, pw, 11, th->vp_bg, 170);
            vp_text(cx - sw / 2, cy - 3, sub, th->room_sub);
        } else {
            vp_rect_a(cx - pw / 2, cy - 9, pw, 19, th->vp_bg, 165);
            vp_text(cx - nw / 2, cy - 7, name, th->room_text);
            vp_text(cx - sw / 2, cy + 2, sub, th->room_sub);
        }
    }
}

static void draw_outer_dimensions(const struct ThemePalette *th) {
    if (!g_show_dims || !g_metrics.has_bbox) return;

    int bw_ft = g_metrics.max_x - g_metrics.min_x + 1;
    int bh_ft = g_metrics.max_y - g_metrics.min_y + 1;

    /* Outer wall faces in viewport pixel space */
    int bx0 = VP_X + g_metrics.min_x * CELL_PX + 4;
    int bx1 = VP_X + g_metrics.max_x * CELL_PX + 9;
    int by0 = VP_Y + g_metrics.min_y * CELL_PX + 4;
    int by1 = VP_Y + g_metrics.max_y * CELL_PX + 9;

    /* 1. Top Horizontal Dimension Line */
    int dy = ag_max(VP_Y + 11, by0 - 18);
    if (by0 - dy >= 6) {
        vp_line(bx0, by0 - 3, bx0, dy - 4, th->dim_line);
        vp_line(bx1, by0 - 3, bx1, dy - 4, th->dim_line);
    }
    vp_line(bx0 - 3, dy, bx1 + 3, dy, th->dim_line);
    /* Architectural 45-degree tick slashes */
    vp_line(bx0 - 3, dy + 3, bx0 + 3, dy - 3, th->dim_tick);
    vp_line(bx1 - 3, dy + 3, bx1 + 3, dy - 3, th->dim_tick);

    char hlbl[24];
    hlbl[0] = 0;
    str_cat_int(hlbl, (int)sizeof(hlbl), bw_ft);
    str_cat(hlbl, (int)sizeof(hlbl), "'-0\" (");
    int wm_10 = (bw_ft * 3048 + 500) / 1000; /* tenths of meter */
    str_cat_fix1(hlbl, (int)sizeof(hlbl), wm_10);
    str_cat(hlbl, (int)sizeof(hlbl), "m)");
    int hlw = ag_slen(hlbl) * 6;
    int hmx = (bx0 + bx1) / 2;
    vp_rect(hmx - hlw / 2 - 4, dy - 5, hlw + 8, 11, th->dim_bg);
    vp_frame(hmx - hlw / 2 - 4, dy - 5, hlw + 8, 11, th->dim_line);
    vp_text(hmx - hlw / 2, dy - 3, hlbl, th->dim_text);

    /* 2. Left Vertical Dimension Line */
    int dx = ag_max(VP_X + 16, bx0 - 18);
    if (bx0 - dx >= 6) {
        vp_line(bx0 - 3, by0, dx - 4, by0, th->dim_line);
        vp_line(bx0 - 3, by1, dx - 4, by1, th->dim_line);
    }
    vp_line(dx, by0 - 3, dx, by1 + 3, th->dim_line);
    vp_line(dx - 3, by0 + 3, dx + 3, by0 - 3, th->dim_tick);
    vp_line(dx - 3, by1 + 3, dx + 3, by1 - 3, th->dim_tick);

    char vlbl[12];
    vlbl[0] = 0;
    str_cat_int(vlbl, (int)sizeof(vlbl), bh_ft);
    str_cat(vlbl, (int)sizeof(vlbl), "'");
    int vlw = ag_slen(vlbl) * 6;
    int vmy = (by0 + by1) / 2;
    int vpx = ag_clamp(dx - vlw / 2 - 3, VP_X + 2, VP_R - vlw - 8);
    vp_rect(vpx, vmy - 5, vlw + 6, 11, th->dim_bg);
    vp_frame(vpx, vmy - 5, vlw + 6, 11, th->dim_line);
    vp_text(vpx + 3, vmy - 3, vlbl, th->dim_text);

    /* 3. Subtle Bottom Blueprint Title Block & North Compass Stamp */
    int cx = VP_X + 14;
    int cy = VP_B - 14;
    vp_circle(cx, cy, 8, th->dim_line);
    vp_line(cx, cy + 5, cx, cy - 6, th->dim_tick);
    vp_line(cx, cy - 6, cx - 3, cy - 2, th->dim_tick);
    vp_line(cx, cy - 6, cx + 3, cy - 2, th->dim_tick);
    vp_char(cx + 11, cy - 3, 'N', th->dim_text);

    char stamp[48];
    stamp[0] = 0;
    str_cat(stamp, (int)sizeof(stamp), g_plan.title[0] ? g_plan.title : "VIBEPLAN");
    str_cat(stamp, (int)sizeof(stamp), " | ");
    str_cat_int(stamp, (int)sizeof(stamp), g_metrics.enclosed_sqft);
    str_cat(stamp, (int)sizeof(stamp), " SF");
    int stw = ag_slen(stamp) * 6 + 10;
    int stx = VP_R - stw - 5;
    int sty = VP_B - 17;
    vp_rect_a(stx, sty, stw, 13, th->dim_bg, 220);
    vp_frame(stx, sty, stw, 13, th->dim_line);
    vp_text(stx + 5, sty + 3, stamp, th->dim_text);
}

static void draw_measure_overlay(const struct ThemePalette *th) {
    if (g_meas_state == 0) return;

    int ax = VP_X + g_meas_ax * CELL_PX + CELL_PX / 2;
    int ay = VP_Y + g_meas_ay * CELL_PX + CELL_PX / 2;

    int has_b = 0;
    int tbx = g_meas_bx, tby = g_meas_by;
    if (g_meas_state == 2) {
        has_b = 1;
    } else if (g_meas_state == 1 && g_tool == TOOL_MEASURE &&
               g_hover_x >= 0 && g_hover_y >= 0 &&
               (g_hover_x != g_meas_ax || g_hover_y != g_meas_ay)) {
        tbx = g_hover_x;
        tby = g_hover_y;
        has_b = 1;
    }

    if (has_b) {
        int bx = VP_X + tbx * CELL_PX + CELL_PX / 2;
        int by = VP_Y + tby * CELL_PX + CELL_PX / 2;

        /* Dashed dX / dY right-triangle projection legs when diagonal */
        if (tbx != g_meas_ax && tby != g_meas_ay) {
            vp_dashed_line(ax, ay, bx, ay, th->tape_leg, 2, 2);
            vp_dashed_line(bx, ay, bx, by, th->tape_leg, 2, 2);
        }

        /* Bright tape line */
        vp_line(ax, ay, bx, by, th->tape_line);
        vp_circle(bx, by, 3, th->tape_line);
        vp_px(bx, by, 0xffffffu);

        int dx, dy, ft100, m100;
        compute_measure_dist(g_meas_ax, g_meas_ay, tbx, tby, &dx, &dy, &ft100, &m100);
        char badge[32];
        badge[0] = 0;
        str_cat_fix2(badge, (int)sizeof(badge), ft100);
        str_cat(badge, (int)sizeof(badge), "ft / ");
        str_cat_fix2(badge, (int)sizeof(badge), m100);
        str_cat(badge, (int)sizeof(badge), "m");

        int bw = ag_slen(badge) * 6 + 8;
        int mx = ag_clamp((ax + bx) / 2 - bw / 2, VP_X + 4, VP_R - bw - 4);
        int my = ag_clamp((ay + by) / 2 - 14, VP_Y + 4, VP_B - 16);
        vp_rect(mx, my, bw, 13, th->tape_bg);
        vp_frame(mx, my, bw, 13, th->tape_line);
        vp_text(mx + 4, my + 3, badge, th->tape_line);
    }

    /* Anchor A crosshair pin */
    vp_circle(ax, ay, 3, th->tape_line);
    vp_line(ax - 5, ay, ax + 5, ay, th->tape_line);
    vp_line(ax, ay - 5, ax, ay + 5, th->tape_line);
}

static void draw_hover_preview(const struct ThemePalette *th) {
    /* Clear start-point anchor marker when drawing a 2-click LINE wall */
    if (g_tool == TOOL_WALL && g_wall_line_mode && g_wall_anchor) {
        int ax = VP_X + g_wall_ax * CELL_PX;
        int ay = VP_Y + g_wall_ay * CELL_PX;
        vp_rect_a(ax + 1, ay + 1, CELL_PX - 2, CELL_PX - 2, AG_WARN, 90);
        vp_frame(ax, ay, CELL_PX, CELL_PX, AG_WARN);
        vp_line(ax + 3, ay + 7, ax + 10, ay + 7, 0xffffffu);
        vp_line(ax + 7, ay + 3, ax + 7, ay + 10, 0xffffffu);
    }

    if (g_hover_x < 0 || g_hover_y < 0) return;

    int px = VP_X + g_hover_x * CELL_PX;
    int py = VP_Y + g_hover_y * CELL_PX;
    unsigned hc = (g_tool == TOOL_ERASE)   ? AG_DANGER
                : (g_tool == TOOL_MEASURE) ? th->tape_line
                                           : th->hover_col;
    /* Crisp architectural corner reticle around active/last cell */
    vp_rect(px, py, 4, 1, hc);
    vp_rect(px, py, 1, 4, hc);
    vp_rect(px + CELL_PX - 4, py, 4, 1, hc);
    vp_rect(px + CELL_PX - 1, py, 1, 4, hc);
    vp_rect(px, py + CELL_PX - 1, 4, 1, hc);
    vp_rect(px, py + CELL_PX - 4, 1, 4, hc);
    vp_rect(px + CELL_PX - 4, py + CELL_PX - 1, 4, 1, hc);
    vp_rect(px + CELL_PX - 1, py + CELL_PX - 4, 1, 4, hc);
}

/* =========================================================================
 * Studio UI Chrome Rendering (Top Bar, Left Tool Palette, Right Telemetry)
 * ========================================================================= */

static void draw_top_btn(struct Rect r, const char *label, int active,
                         unsigned accent, const struct ThemePalette *th) {
    unsigned bg = active ? ag_blend(th->chrome_panel2, accent, 85) : th->chrome_panel2;
    unsigned bd = active ? accent : th->chrome_border;
    unsigned fg = active ? 0xffffffu : th->chrome_text;
    ag_panel(r.x, r.y, r.w, r.h, bg, bd);
    if (active) ag_rect(r.x + 1, r.y + 1, r.w - 2, 1, accent);
    int lw = ag_slen(label) * 6;
    int tx = r.x + (r.w - lw) / 2;
    if (tx < r.x + 2) tx = r.x + 2;
    ag_text_clip(tx, r.y + 5, r.w - 4, label, fg);
}

static void draw_topbar(const struct ThemePalette *th) {
    ag_grad_h(0, 0, AG_W, TOP_H, th->chrome_bg, th->chrome_panel);
    ag_rect(0, TOP_H - 1, AG_W, 1, th->chrome_border);
    ag_rect(5, 5, 4, 14, th->chrome_accent);
    ag_text(13, 8, "VibePlan", th->chrome_text);

    draw_top_btn(r_style,
                 g_plan.style == STYLE_BLUEPRINT ? "BLUEPRINT" : "DARK CAD",
                 1, g_plan.style == STYLE_BLUEPRINT ? 0x38bdf8u : AG_ACCENT2, th);
    draw_top_btn(r_dims, "DIMS", g_show_dims, th->chrome_accent, th);
    draw_top_btn(r_grid, "GRID", g_show_grid, th->chrome_accent, th);

    char rlbl[10];
    rlbl[0] = 0;
    str_cat(rlbl, (int)sizeof(rlbl), "ROT:");
    str_cat(rlbl, (int)sizeof(rlbl), g_dir_short[g_rot & 3]);
    draw_top_btn(r_rot, rlbl, 0, th->chrome_accent, th);

    draw_top_btn(r_loft,  "LOFT",  0, AG_OK, th);
    draw_top_btn(r_clear, "CLEAR", 0, AG_WARN, th);
    draw_top_btn(r_undo,  "UNDO",  g_undo_count > 0, th->chrome_accent, th);

    /* Architectural scale badge */
    ag_panel(396, 4, 70, 16, th->chrome_well, th->chrome_border);
    ag_text(404, 8, "1 CELL=1'", th->chrome_muted);

    draw_top_btn(r_save, "SAVE", 0, AG_OK, th);
    draw_top_btn(r_load, "LOAD", 0, th->chrome_accent, th);
    draw_top_btn(r_bmp,  "BMP",  0, AG_ACCENT2, th);
}

static void draw_left_sidebar(const struct ThemePalette *th) {
    ag_rect(0, TOP_H, LEFT_W, AG_H - TOP_H - STAT_H, th->chrome_panel);
    ag_rect(LEFT_W - 1, TOP_H, 1, AG_H - TOP_H - STAT_H, th->chrome_border);
    ag_text(7, 29, "TOOLS", th->chrome_muted);
    ag_text(53, 29, "1..0", th->chrome_border);

    for (int i = 0; i < TOOL_COUNT; ++i) {
        struct Rect r = tool_btn_rect(i);
        int active = (g_tool == i);
        unsigned acc = (i == TOOL_ERASE)   ? AG_DANGER
                     : (i == TOOL_MEASURE) ? th->tape_line
                                           : th->chrome_accent;
        unsigned bg = active ? ag_blend(th->chrome_panel2, acc, 72) : th->chrome_well;
        unsigned bd = active ? acc : th->chrome_border;
        unsigned fg = active ? 0xffffffu : th->chrome_text;
        ag_panel(r.x, r.y, r.w, r.h, bg, bd);
        if (active) ag_rect(r.x + 1, r.y + 1, 2, r.h - 2, acc);
        draw_tool_icon(r.x + 4, r.y + 4, i, th);
        ag_text(r.x + 21, r.y + 8, g_tool_names[i], fg);
        char hk[2];
        hk[0] = g_tool_keys[i];
        hk[1] = 0;
        ag_text(r.x + r.w - 9, r.y + 8, hk, active ? acc : th->chrome_muted);
    }

    /* Wall Mode toggle (1x1 vs LINE) */
    draw_top_btn(r_wall_mode,
                 g_wall_line_mode ? "WALL: LINE" : "WALL: 1x1",
                 g_wall_line_mode, AG_WARN, th);

    /* Orientation Compass box */
    ag_panel(r_rot_box.x, r_rot_box.y, r_rot_box.w, r_rot_box.h,
             th->chrome_well, th->chrome_border);
    ag_text(r_rot_box.x + 5, r_rot_box.y + 4, "FACING", th->chrome_muted);
    ag_text(r_rot_box.x + 5, r_rot_box.y + 13, g_dir_long[g_rot & 3], th->chrome_accent);
    /* Tiny compass arrow showing active rotation */
    int ax = r_rot_box.x + 67;
    int ay = r_rot_box.y + 11;
    ag_circle(ax, ay, 7, th->chrome_border);
    static const int adx[4] = { 0, 5, 0, -5 };
    static const int ady[4] = { -5, 0, 5, 0 };
    ag_line(ax, ay, ax + adx[g_rot & 3], ay + ady[g_rot & 3], th->chrome_accent);
    ag_fill_circle(ax + adx[g_rot & 3], ay + ady[g_rot & 3], 1, 0xffffffu);
}

static void draw_right_telemetry(const struct ThemePalette *th) {
    int rx = RIGHT_X;
    ag_rect(rx, TOP_H, RIGHT_W, AG_H - TOP_H - STAT_H, th->chrome_panel);
    ag_rect(rx, TOP_H, 1, AG_H - TOP_H - STAT_H, th->chrome_border);

    int cx = rx + 4;
    int cw = RIGHT_W - 8; /* 86px */

    /* Card 1: FLOOR AREA (sq ft & m^2 & Rooms) */
    ag_panel(cx, 28, cw, 64, th->chrome_well, th->chrome_border);
    ag_rect(cx + 1, 29, cw - 2, 2, th->chrome_accent);
    ag_text(cx + 5, 34, "FLOOR AREA", th->chrome_muted);

    char sf_buf[16];
    sf_buf[0] = 0;
    str_cat_int(sf_buf, (int)sizeof(sf_buf), g_metrics.enclosed_sqft);
    str_cat(sf_buf, (int)sizeof(sf_buf), " sq ft");
    ag_text(cx + 5, 46, sf_buf, 0xffffffu);

    char m2_buf[16];
    m2_buf[0] = 0;
    str_cat_fix1(m2_buf, (int)sizeof(m2_buf), g_metrics.m2_tenths);
    str_cat(m2_buf, (int)sizeof(m2_buf), " m^2");
    ag_text(cx + 5, 58, m2_buf, th->chrome_accent);

    char rm_buf[16];
    rm_buf[0] = 0;
    str_cat(rm_buf, (int)sizeof(rm_buf), "ROOMS: ");
    str_cat_int(rm_buf, (int)sizeof(rm_buf), g_metrics.n_rooms);
    ag_text(cx + 5, 70, rm_buf, th->chrome_text);

    /* Floor utilization bar (enclosed / total sheet area) */
    int bar_w = cw - 10;
    int fill_w = (g_metrics.enclosed_sqft * bar_w) / (GRID_W * GRID_H);
    ag_rect(cx + 5, 82, bar_w, 5, th->chrome_panel2);
    if (fill_w > 0) ag_rect(cx + 5, 82, ag_min(fill_w, bar_w), 5, th->chrome_accent);

    /* Card 2: STRUCTURE (Wall Length, Outer Perimeter, Doors, Windows) */
    ag_panel(cx, 96, cw, 60, th->chrome_well, th->chrome_border);
    ag_text(cx + 5, 100, "STRUCTURE", th->chrome_muted);

    char line[20];
    line[0] = 0;
    str_cat(line, (int)sizeof(line), "WALL: ");
    str_cat_int(line, (int)sizeof(line), g_metrics.wall_ft);
    str_cat(line, (int)sizeof(line), " ft");
    ag_text(cx + 5, 112, line, th->chrome_text);

    line[0] = 0;
    str_cat(line, (int)sizeof(line), "PERM: ");
    str_cat_int(line, (int)sizeof(line), g_metrics.perim_ft);
    str_cat(line, (int)sizeof(line), " ft");
    ag_text(cx + 5, 123, line, th->chrome_text);

    line[0] = 0;
    str_cat(line, (int)sizeof(line), "DOORS: ");
    str_cat_int(line, (int)sizeof(line), g_metrics.n_doors);
    ag_text(cx + 5, 134, line, th->door_arc);

    line[0] = 0;
    str_cat(line, (int)sizeof(line), "WINDS: ");
    str_cat_int(line, (int)sizeof(line), g_metrics.n_windows);
    ag_text(cx + 5, 145, line, th->win_glass);

    /* Card 3: FIXTURES Breakdown */
    ag_panel(cx, 160, cw, 78, th->chrome_well, th->chrome_border);
    ag_text(cx + 5, 164, "FIXTURES", th->chrome_muted);
    char ftot[8];
    ag_int_str(ftot, g_metrics.fixture_count);
    ag_text(cx + cw - ag_slen(ftot) * 6 - 5, 164, ftot, 0xffffffu);

    const unsigned fcols[5] = {
        th->desk_line, th->rack_line, th->sofa_line, th->table_line, th->plant_line
    };
    const char *const flbls[5] = { "Desks:", "Racks:", "Sofas:", "Table:", "Plant:" };
    const int fcnts[5] = {
        g_metrics.n_desks, g_metrics.n_racks, g_metrics.n_sofas,
        g_metrics.n_tables, g_metrics.n_plants
    };
    for (int i = 0; i < 5; ++i) {
        int fy = 177 + i * 12;
        ag_rect(cx + 5, fy + 1, 4, 5, fcols[i]);
        ag_text(cx + 12, fy, flbls[i], th->chrome_text);
        char nb[8];
        ag_int_str(nb, fcnts[i]);
        ag_text(cx + cw - ag_slen(nb) * 6 - 5, fy, nb, th->chrome_accent);
    }

    /* Card 4: MEASURE TAPE / CELL INSPECTOR */
    ag_panel(cx, 242, cw, 60, th->chrome_well,
             g_meas_state ? th->tape_line : th->chrome_border);
    if (g_meas_state != 0) {
        ag_text(cx + 5, 246, "TAPE MEASURE", th->tape_line);
        int tbx = (g_meas_state == 2) ? g_meas_bx : ((g_hover_x >= 0) ? g_hover_x : g_meas_ax);
        int tby = (g_meas_state == 2) ? g_meas_by : ((g_hover_y >= 0) ? g_hover_y : g_meas_ay);
        int dx, dy, ft100, m100;
        compute_measure_dist(g_meas_ax, g_meas_ay, tbx, tby, &dx, &dy, &ft100, &m100);

        line[0] = 0;
        str_cat_fix2(line, (int)sizeof(line), ft100);
        str_cat(line, (int)sizeof(line), " ft");
        ag_text(cx + 5, 259, line, 0xffffffu);

        line[0] = 0;
        str_cat_fix2(line, (int)sizeof(line), m100);
        str_cat(line, (int)sizeof(line), " m");
        ag_text(cx + 5, 272, line, th->chrome_accent);

        line[0] = 0;
        str_cat(line, (int)sizeof(line), "dX:");
        str_cat_int(line, (int)sizeof(line), dx);
        str_cat(line, (int)sizeof(line), " dY:");
        str_cat_int(line, (int)sizeof(line), dy);
        ag_text(cx + 5, 286, line, th->chrome_muted);
    } else {
        ag_text(cx + 5, 246, "INSPECTOR", th->chrome_muted);
        int gx = (g_hover_x >= 0) ? g_hover_x : g_last_gx;
        int gy = (g_hover_y >= 0) ? g_hover_y : g_last_gy;
        gx = ag_clamp(gx, 0, GRID_W - 1);
        gy = ag_clamp(gy, 0, GRID_H - 1);

        line[0] = 0;
        str_cat(line, (int)sizeof(line), "XY: ");
        str_cat_int(line, (int)sizeof(line), gx);
        str_cat_ch(line, (int)sizeof(line), ',');
        str_cat_int(line, (int)sizeof(line), gy);
        ag_text(cx + 5, 259, line, 0xffffffu);

        struct Cell c = g_plan.grid[gy][gx];
        line[0] = 0;
        str_cat(line, (int)sizeof(line),
                c.type < CELL_TYPE_COUNT ? g_cell_names[c.type] : "Floor");
        if (c.type != CELL_EMPTY && c.type != CELL_WALL && c.type != CELL_PLANT && c.type != CELL_TABLE) {
            str_cat_ch(line, (int)sizeof(line), ' ');
            str_cat(line, (int)sizeof(line), g_dir_short[c.rot & 3]);
        }
        ag_text(cx + 5, 272, line, th->chrome_accent);

        unsigned char z = g_metrics.cell_zone[gy][gx];
        const char *zstr = (z == 2) ? "STRUCTURE" : ((z == 1) ? "ENCLOSED" : "EXTERIOR");
        ag_text(cx + 5, 286, zstr, th->chrome_muted);
    }

    /* Card 5: Architectural Sheet Stamp */
    ag_panel(cx, 306, cw, 32, th->chrome_well, th->chrome_border);
    ag_text(cx + 5, 310, "32x22 GRID", th->chrome_text);
    ag_text(cx + 5, 320, "14px = 1 FT", th->chrome_muted);
    ag_text(cx + 5, 329, g_plan.style == STYLE_BLUEPRINT ? "CYANOTYPE" : "DARK CAD",
            th->chrome_accent);
}

static void draw_viewport(const struct ThemePalette *th) {
    /* Outer bezel around 448x308 blueprint sheet */
    ag_rect(LEFT_W, TOP_H, RIGHT_X - LEFT_W, AG_H - TOP_H - STAT_H, th->vp_bezel);
    ag_frame(VP_X - 2, VP_Y - 2, VP_W + 4, VP_H + 4, th->chrome_border);
    ag_frame(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2,
             g_plan.style == STYLE_BLUEPRINT ? 0x67b7f5u : th->chrome_border);

    /* 1. Blueprint Sheet Background */
    vp_rect(VP_X, VP_Y, VP_W, VP_H, th->vp_bg);

    /* 2. Subtle interior floor shading for enclosed rooms */
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (g_metrics.cell_zone[y][x] == 1) {
                vp_rect(VP_X + x * CELL_PX, VP_Y + y * CELL_PX,
                        CELL_PX, CELL_PX, th->vp_interior);
            }
        }
    }

    /* 3. Crisp Architectural Engineering Grid (1-ft minor, 4-ft major) */
    if (g_show_grid) {
        for (int x = 1; x < GRID_W; ++x) {
            int px = VP_X + x * CELL_PX;
            unsigned col = ((x & 3) == 0) ? th->grid_major : th->grid_minor;
            vp_rect(px, VP_Y, 1, VP_H, col);
        }
        for (int y = 1; y < GRID_H; ++y) {
            int py = VP_Y + y * CELL_PX;
            unsigned col = ((y & 3) == 0) ? th->grid_major : th->grid_minor;
            vp_rect(VP_X, py, VP_W, 1, col);
        }
    }

    /* 4. Layer 1: Walls & Windows */
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            struct Cell c = g_plan.grid[y][x];
            if (c.type == CELL_WALL) {
                draw_wall_cell(x, y, th);
            } else if (c.type == CELL_WINDOW) {
                draw_window_cell(x, y, c.rot, th);
            }
        }
    }

    /* 5. Layer 2: Furniture & Hardware Stamps */
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            struct Cell c = g_plan.grid[y][x];
            int px = VP_X + x * CELL_PX;
            int py = VP_Y + y * CELL_PX;
            if (c.type == CELL_DESK)       draw_desk_cell(px, py, c.rot, th);
            else if (c.type == CELL_RACK)  draw_rack_cell(px, py, c.rot, th);
            else if (c.type == CELL_SOFA)  draw_sofa_cell(x, y, c.rot, th);
            else if (c.type == CELL_TABLE) draw_table_cell(x, y, th);
            else if (c.type == CELL_PLANT) draw_plant_cell(px, py, th);
        }
    }

    /* 6. Layer 3: Doors & 90-deg Swing Arcs (on top of floor/grid) */
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            struct Cell c = g_plan.grid[y][x];
            if (c.type == CELL_DOOR) {
                draw_door_cell(x, y, c.rot, th);
            }
        }
    }

    /* 7. Layer 4: Room Labels, Outer Dimension Lines, Measure Tape & Hover */
    draw_room_labels(th);
    draw_outer_dimensions(th);
    draw_measure_overlay(th);
    draw_hover_preview(th);
}

static void render_frame(void) {
    const struct ThemePalette *th = cur_theme();
    draw_topbar(th);
    draw_left_sidebar(th);
    draw_viewport(th);
    draw_right_telemetry(th);

    /* Bottom status bar styled to match active theme */
    ag_rect(0, AG_H - STAT_H, AG_W, STAT_H, th->chrome_well);
    ag_rect(0, AG_H - STAT_H, AG_W, 1, th->chrome_border);
    ag_text_clip(8, AG_H - 12, AG_W - 210, g_status, th->chrome_text);
    const char *rhint = "1-0:Tool R:Rot T:Style S/O/E Q";
    int rw = ag_slen(rhint) * 6;
    ag_text(AG_W - rw - 8, AG_H - 12, rhint, th->chrome_muted);
}

/* =========================================================================
 * Interactive Actions: Placement, Smart Orientation, File Save/Load/Export
 * ========================================================================= */

static unsigned char smart_wall_orient(int gx, int gy, int is_door) {
    int n = (gy > 0)          && is_structural(g_plan.grid[gy - 1][gx].type);
    int s = (gy < GRID_H - 1) && is_structural(g_plan.grid[gy + 1][gx].type);
    int w = (gx > 0)          && is_structural(g_plan.grid[gy][gx - 1].type);
    int e = (gx < GRID_W - 1) && is_structural(g_plan.grid[gy][gx + 1].type);
    int vert = (n || s) && !(w || e);
    int horiz = (w || e) && !(n || s);
    if (!is_door) {
        if (vert) return 1;
        if (horiz) return 0;
        return (unsigned char)(g_rot & 1);
    }
    if (vert) {
        /* Vertical wall: swing East (1) or West (3) */
        if (g_rot == 1 || g_rot == 3) return (unsigned char)g_rot;
        return 1;
    }
    if (horiz) {
        /* Horizontal wall: swing North (0) or South (2) */
        if (g_rot == 0 || g_rot == 2) return (unsigned char)g_rot;
        return 0;
    }
    return (unsigned char)(g_rot & 3);
}

static void action_save_plan(void) {
    int len = serialize_plan(&g_plan, g_plan_io, (int)sizeof(g_plan_io));
    if (len <= 0) {
        set_status("Save failed: serialization error");
        return;
    }
    char saved[72];
    long rc = save_file_unique("/home/user/floorplan", ".plan",
                               g_plan_io, (unsigned)len,
                               saved, (int)sizeof(saved));
    if (rc >= 0) {
        ag_scpy(g_last_plan_path, saved, (int)sizeof(g_last_plan_path));
        char msg[112];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Saved ");
        str_cat(msg, (int)sizeof(msg), saved);
        str_cat(msg, (int)sizeof(msg), " (");
        str_cat_int(msg, (int)sizeof(msg), g_metrics.enclosed_sqft);
        str_cat(msg, (int)sizeof(msg), " sq ft)");
        set_status(msg);
    } else {
        set_status("Save failed (/home/user/floorplan.plan)");
    }
}

static int load_plan_from_path(const char *path) {
    long n = vibe_read_file(path, g_plan_io, (unsigned)(sizeof(g_plan_io) - 1u));
    if (n <= 0) return 0;
    g_plan_io[n] = 0;
    if (!parse_plan(g_plan_io, &g_plan)) return 0;
    g_undo_count = 0;
    g_wall_anchor = 0;
    g_meas_state = 0;
    compute_metrics(&g_plan, &g_metrics);
    return 1;
}

static void action_load_plan(void) {
    const char *path = g_last_plan_path[0] ? g_last_plan_path : "/home/user/floorplan.plan";
    if (!load_plan_from_path(path)) {
        if (vu_strcmp(path, "/home/user/floorplan.plan") != 0 &&
            load_plan_from_path("/home/user/floorplan.plan")) {
            path = "/home/user/floorplan.plan";
        } else {
            set_status("Load failed: save /home/user/floorplan.plan first (S)");
            return;
        }
    }
    char msg[112];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Loaded ");
    str_cat(msg, (int)sizeof(msg), path);
    str_cat(msg, (int)sizeof(msg), " (");
    str_cat_int(msg, (int)sizeof(msg), g_metrics.enclosed_sqft);
    str_cat(msg, (int)sizeof(msg), " SF)");
    set_status(msg);
}

static void action_export_bmp(void) {
    /* Temporarily hide hover box so exported blueprint BMP is super clean */
    int hx = g_hover_x, hy = g_hover_y;
    g_hover_x = -1; g_hover_y = -1;
    render_frame();
    g_hover_x = hx; g_hover_y = hy;

    char saved[72];
    long rc = save_bmp_unique("/home/user/vibeplan", saved, (int)sizeof(saved));
    if (rc >= 0) {
        char msg[112];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Exported Blueprint BMP: ");
        str_cat(msg, (int)sizeof(msg), saved);
        set_status(msg);
    } else {
        set_status("BMP export failed");
    }
}

static void action_undo(void) {
    if (g_undo_count <= 0) {
        set_status("Nothing to undo");
        return;
    }
    g_undo_count--;
    vu_memcpy(g_plan.grid, g_undo_stack[g_undo_count], sizeof(g_plan.grid));
    g_wall_anchor = 0;
    compute_metrics(&g_plan, &g_metrics);
    set_status("Undid last architectural edit");
}

static void handle_grid_click(int gx, int gy) {
    if (!cell_in_bounds(gx, gy)) return;
    g_last_gx = gx;
    g_last_gy = gy;
    g_hover_x = gx;
    g_hover_y = gy;

    /* 1. Measure Tape Tool */
    if (g_tool == TOOL_MEASURE) {
        if (g_meas_state == 0 || g_meas_state == 2) {
            g_meas_ax = gx;
            g_meas_ay = gy;
            g_meas_state = 1;
            char msg[96];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Tape start (");
            str_cat_int(msg, (int)sizeof(msg), gx);
            str_cat_ch(msg, (int)sizeof(msg), ',');
            str_cat_int(msg, (int)sizeof(msg), gy);
            str_cat(msg, (int)sizeof(msg), ") - click destination cell");
            set_status(msg);
        } else {
            g_meas_bx = gx;
            g_meas_by = gy;
            g_meas_state = 2;
            int dx, dy, ft100, m100;
            compute_measure_dist(g_meas_ax, g_meas_ay, g_meas_bx, g_meas_by,
                                 &dx, &dy, &ft100, &m100);
            char msg[104];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Measure: ");
            str_cat_fix2(msg, (int)sizeof(msg), ft100);
            str_cat(msg, (int)sizeof(msg), " ft (");
            str_cat_fix2(msg, (int)sizeof(msg), m100);
            str_cat(msg, (int)sizeof(msg), " m)  [dX=");
            str_cat_int(msg, (int)sizeof(msg), dx);
            str_cat(msg, (int)sizeof(msg), " dY=");
            str_cat_int(msg, (int)sizeof(msg), dy);
            str_cat_ch(msg, (int)sizeof(msg), ']');
            set_status(msg);
        }
        return;
    }

    /* 2. Erase Tool */
    if (g_tool == TOOL_ERASE) {
        if (g_plan.grid[gy][gx].type == CELL_EMPTY) {
            set_status("Cell already empty");
            return;
        }
        undo_push();
        plan_set(&g_plan, gx, gy, CELL_EMPTY, 0);
        compute_metrics(&g_plan, &g_metrics);
        char msg[80];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Erased cell (");
        str_cat_int(msg, (int)sizeof(msg), gx);
        str_cat_ch(msg, (int)sizeof(msg), ',');
        str_cat_int(msg, (int)sizeof(msg), gy);
        str_cat(msg, (int)sizeof(msg), ") -> ");
        str_cat_int(msg, (int)sizeof(msg), g_metrics.enclosed_sqft);
        str_cat(msg, (int)sizeof(msg), " SF");
        set_status(msg);
        return;
    }

    /* 3. Wall Tool (Single 1x1 or 2-Click Straight Line) */
    if (g_tool == TOOL_WALL) {
        if (g_wall_line_mode) {
            if (!g_wall_anchor) {
                g_wall_ax = gx;
                g_wall_ay = gy;
                g_wall_anchor = 1;
                char msg[80];
                msg[0] = 0;
                str_cat(msg, (int)sizeof(msg), "Wall start (");
                str_cat_int(msg, (int)sizeof(msg), gx);
                str_cat_ch(msg, (int)sizeof(msg), ',');
                str_cat_int(msg, (int)sizeof(msg), gy);
                str_cat(msg, (int)sizeof(msg), ") - click wall end cell");
                set_status(msg);
                return;
            }
            undo_push();
            plan_wall_line(&g_plan, g_wall_ax, g_wall_ay, gx, gy);
            g_wall_anchor = 0;
            compute_metrics(&g_plan, &g_metrics);
            char msg[96];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Drew wall span -> ");
            str_cat_int(msg, (int)sizeof(msg), g_metrics.wall_ft);
            str_cat(msg, (int)sizeof(msg), " ft wall, ");
            str_cat_int(msg, (int)sizeof(msg), g_metrics.enclosed_sqft);
            str_cat(msg, (int)sizeof(msg), " SF");
            set_status(msg);
            return;
        }
        undo_push();
        plan_set(&g_plan, gx, gy, CELL_WALL, 0);
        compute_metrics(&g_plan, &g_metrics);
        char msg[80];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Wall at (");
        str_cat_int(msg, (int)sizeof(msg), gx);
        str_cat_ch(msg, (int)sizeof(msg), ',');
        str_cat_int(msg, (int)sizeof(msg), gy);
        str_cat(msg, (int)sizeof(msg), ")  Area=");
        str_cat_int(msg, (int)sizeof(msg), g_metrics.enclosed_sqft);
        str_cat(msg, (int)sizeof(msg), " SF");
        set_status(msg);
        return;
    }

    /* 4. Door, Window & Furniture/Hardware Stamps */
    static const unsigned char tool_to_cell[8] = {
        CELL_WALL, CELL_DOOR, CELL_WINDOW, CELL_DESK,
        CELL_RACK, CELL_SOFA, CELL_TABLE, CELL_PLANT
    };
    unsigned char ct = tool_to_cell[g_tool];
    struct Cell cur = g_plan.grid[gy][gx];
    undo_push();

    unsigned char new_rot = (unsigned char)(g_rot & 3);
    if (cur.type == ct) {
        /* Clicking an existing item with its own tool rotates it 90 deg CW */
        if (ct == CELL_WINDOW) new_rot = (unsigned char)((cur.rot + 1) & 1);
        else new_rot = (unsigned char)((cur.rot + 1) & 3);
    } else if (ct == CELL_DOOR) {
        new_rot = smart_wall_orient(gx, gy, 1);
    } else if (ct == CELL_WINDOW) {
        new_rot = smart_wall_orient(gx, gy, 0);
    }

    plan_set(&g_plan, gx, gy, ct, new_rot);
    compute_metrics(&g_plan, &g_metrics);

    char msg[96];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), cur.type == ct ? "Rotated " : "Placed ");
    str_cat(msg, (int)sizeof(msg), g_cell_names[ct]);
    if (ct == CELL_DOOR) {
        str_cat(msg, (int)sizeof(msg), " (Swing ");
        str_cat(msg, (int)sizeof(msg), g_dir_short[new_rot]);
        str_cat_ch(msg, (int)sizeof(msg), ')');
    } else if (ct == CELL_WINDOW) {
        str_cat(msg, (int)sizeof(msg), (new_rot & 1) ? " (Vert)" : " (Horiz)");
    } else if (ct != CELL_TABLE && ct != CELL_PLANT) {
        str_cat(msg, (int)sizeof(msg), " (");
        str_cat(msg, (int)sizeof(msg), g_dir_short[new_rot]);
        str_cat_ch(msg, (int)sizeof(msg), ')');
    }
    str_cat(msg, (int)sizeof(msg), " at (");
    str_cat_int(msg, (int)sizeof(msg), gx);
    str_cat_ch(msg, (int)sizeof(msg), ',');
    str_cat_int(msg, (int)sizeof(msg), gy);
    str_cat_ch(msg, (int)sizeof(msg), ')');
    set_status(msg);
}

static void select_tool(int t) {
    if (t < 0 || t >= TOOL_COUNT) return;
    g_tool = t;
    g_wall_anchor = 0;
    if (t != TOOL_MEASURE && g_meas_state == 1) g_meas_state = 0;
    char msg[88];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Tool: ");
    str_cat(msg, (int)sizeof(msg), g_tool_names[t]);
    if (t == TOOL_DOOR) {
        str_cat(msg, (int)sizeof(msg), " (click wall to place, click again to flip swing)");
    } else if (t == TOOL_MEASURE) {
        str_cat(msg, (int)sizeof(msg), " (click 2 grid cells to measure ft & m)");
    } else if (t == TOOL_WALL) {
        str_cat(msg, (int)sizeof(msg), g_wall_line_mode ? " [LINE mode: click start -> end]" : " [1x1 mode, press L for LINE]");
    } else if (t != TOOL_ERASE) {
        str_cat(msg, (int)sizeof(msg), " (press R to rotate orientation)");
    }
    set_status(msg);
}

static void handle_click(int mx, int my) {
    /* 1. Topbar Buttons */
    if (hit_rect(mx, my, r_style)) {
        g_plan.style = (g_plan.style == STYLE_BLUEPRINT) ? STYLE_DARK_CAD : STYLE_BLUEPRINT;
        set_status(g_plan.style == STYLE_BLUEPRINT
                   ? "Style: Classic Blueprint Blue (#0d2a52)"
                   : "Style: Dark Architectural CAD");
        return;
    }
    if (hit_rect(mx, my, r_dims)) {
        g_show_dims = !g_show_dims;
        set_status(g_show_dims ? "Outer dimensions & room labels ON"
                               : "Outer dimensions & room labels OFF");
        return;
    }
    if (hit_rect(mx, my, r_grid)) {
        g_show_grid = !g_show_grid;
        set_status(g_show_grid ? "Architectural 1-ft grid ON" : "Architectural grid OFF");
        return;
    }
    if (hit_rect(mx, my, r_rot) || hit_rect(mx, my, r_rot_box)) {
        g_rot = (g_rot + 1) & 3;
        char msg[64];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Placement facing: ");
        str_cat(msg, (int)sizeof(msg), g_dir_long[g_rot]);
        set_status(msg);
        return;
    }
    if (hit_rect(mx, my, r_loft)) {
        undo_push();
        build_engineering_loft(&g_plan, g_plan.style);
        g_wall_anchor = 0;
        g_meas_state = 0;
        compute_metrics(&g_plan, &g_metrics);
        set_status("Loaded preset: VibeOS Engineering Loft (299 sq ft)");
        return;
    }
    if (hit_rect(mx, my, r_clear)) {
        undo_push();
        plan_clear(&g_plan, "Custom Blueprint", g_plan.style);
        g_wall_anchor = 0;
        g_meas_state = 0;
        compute_metrics(&g_plan, &g_metrics);
        set_status("Cleared blueprint sheet - draw walls to enclose rooms");
        return;
    }
    if (hit_rect(mx, my, r_undo)) {
        action_undo();
        return;
    }
    if (hit_rect(mx, my, r_save)) {
        action_save_plan();
        return;
    }
    if (hit_rect(mx, my, r_load)) {
        action_load_plan();
        return;
    }
    if (hit_rect(mx, my, r_bmp)) {
        action_export_bmp();
        return;
    }

    /* 2. Left Tool Palette */
    for (int i = 0; i < TOOL_COUNT; ++i) {
        if (hit_rect(mx, my, tool_btn_rect(i))) {
            select_tool(i);
            return;
        }
    }
    if (hit_rect(mx, my, r_wall_mode)) {
        g_wall_line_mode = !g_wall_line_mode;
        g_wall_anchor = 0;
        g_tool = TOOL_WALL;
        set_status(g_wall_line_mode ? "Wall draw mode: 2-click LINE span"
                                    : "Wall draw mode: 1x1 single cell");
        return;
    }

    /* 3. Center 32x22 Blueprint Viewport */
    if (mx >= VP_X && mx < VP_R && my >= VP_Y && my < VP_B) {
        int gx = (mx - VP_X) / CELL_PX;
        int gy = (my - VP_Y) / CELL_PX;
        handle_grid_click(gx, gy);
    }
}

/* Returns 1 to quit cleanly, 0 to continue. */
static int handle_key(int k) {
    if (k == 'q' || k == 'Q' || k == 27) return 1;

    if (k >= '1' && k <= '9') {
        select_tool(k - '1');
        return 0;
    }
    if (k == '0' || k == 'm' || k == 'M') {
        select_tool(TOOL_MEASURE);
        return 0;
    }
    if (k == 'r' || k == 'R') {
        g_rot = (g_rot + 1) & 3;
        char msg[64];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Placement facing: ");
        str_cat(msg, (int)sizeof(msg), g_dir_long[g_rot]);
        set_status(msg);
        return 0;
    }
    if (k == 't' || k == 'T' || k == 'b' || k == 'B') {
        g_plan.style = (g_plan.style == STYLE_BLUEPRINT) ? STYLE_DARK_CAD : STYLE_BLUEPRINT;
        set_status(g_plan.style == STYLE_BLUEPRINT
                   ? "Style: Classic Blueprint Blue (#0d2a52)"
                   : "Style: Dark Architectural CAD");
        return 0;
    }
    if (k == 'g' || k == 'G') {
        g_show_grid = !g_show_grid;
        set_status(g_show_grid ? "Architectural 1-ft grid ON" : "Architectural grid OFF");
        return 0;
    }
    if (k == 'd' || k == 'D') {
        g_show_dims = !g_show_dims;
        set_status(g_show_dims ? "Outer dimensions & room labels ON"
                               : "Outer dimensions & room labels OFF");
        return 0;
    }
    if (k == 'l' || k == 'L') {
        g_wall_line_mode = !g_wall_line_mode;
        g_wall_anchor = 0;
        g_tool = TOOL_WALL;
        set_status(g_wall_line_mode ? "Wall draw mode: 2-click LINE span"
                                    : "Wall draw mode: 1x1 single cell");
        return 0;
    }
    if (k == 'p' || k == 'P') {
        undo_push();
        build_engineering_loft(&g_plan, g_plan.style);
        g_wall_anchor = 0;
        g_meas_state = 0;
        compute_metrics(&g_plan, &g_metrics);
        set_status("Loaded preset: VibeOS Engineering Loft (299 sq ft)");
        return 0;
    }
    if (k == 'n' || k == 'N') {
        undo_push();
        plan_clear(&g_plan, "Custom Blueprint", g_plan.style);
        g_wall_anchor = 0;
        g_meas_state = 0;
        compute_metrics(&g_plan, &g_metrics);
        set_status("Cleared blueprint sheet");
        return 0;
    }
    if (k == 'c' || k == 'C') {
        g_meas_state = 0;
        g_wall_anchor = 0;
        set_status("Cleared measure tape");
        return 0;
    }
    if (k == 'u' || k == 'U' || k == 'z' || k == 'Z') {
        action_undo();
        return 0;
    }
    if (k == 's' || k == 'S') {
        action_save_plan();
        return 0;
    }
    if (k == 'o' || k == 'O') {
        action_load_plan();
        return 0;
    }
    if (k == 'e' || k == 'E') {
        action_export_bmp();
        return 0;
    }
    return 0;
}

/* =========================================================================
 * CLI Usage & Automated Self-Test
 * ========================================================================= */

static void print_help(void) {
    vibe_print("VibePlan -- Architectural 2D Floorplan & Blueprint Designer Studio\n");
    vibe_print("Usage:\n");
    vibe_print("  vibeplan               Launch interactive 640x360 blueprint studio\n");
    vibe_print("  vibeplan <file.plan>   Open a saved .plan floorplan\n");
    vibe_print("  vibeplan --self-test   Verify area/perimeter, .plan I/O & BMP export\n");
    vibe_print("  vibeplan --help        Show this help text\n\n");
    vibe_print("Controls:\n");
    vibe_print("  1..9,0   Select tool (Wall/Door/Win/Desk/Rack/Sofa/Table/Plant/Erase/Tape)\n");
    vibe_print("  M        Measure Tape (2 clicks -> distance in ft & m)\n");
    vibe_print("  R        Rotate placement orientation (N/E/S/W)\n");
    vibe_print("  L        Toggle Wall draw mode (1x1 cell vs 2-click straight LINE)\n");
    vibe_print("  T / B    Switch Classic Blueprint Blue vs Dark Architectural CAD\n");
    vibe_print("  G / D    Toggle Grid lines / Outer Dimensions & Room Labels\n");
    vibe_print("  U / Z    Undo last edit (up to 16 steps)\n");
    vibe_print("  P / N    Reload VibeOS Engineering Loft / Clear blank sheet\n");
    vibe_print("  S / O    Save / Load /home/user/floorplan.plan\n");
    vibe_print("  E        Export 24-bit Blueprint BMP to /home/user/vibeplan.bmp\n");
    vibe_print("  Q / Esc  Quit cleanly\n");
}

static unsigned sample_vp_hash(void) {
    unsigned h = 2166136261u;
    for (int y = VP_Y; y < VP_B; y += 3) {
        const unsigned *row = ag_fb + y * AG_W;
        for (int x = VP_X; x < VP_R; x += 4) {
            h ^= row[x] & 0xffffffu;
            h *= 16777619u;
        }
    }
    return h;
}

static int plans_equal(const struct FloorPlan *a, const struct FloorPlan *b) {
    if (a->style != b->style || a->n_labels != b->n_labels) return 0;
    if (vu_strcmp(a->title, b->title) != 0) return 0;
    for (int i = 0; i < a->n_labels; ++i) {
        if (a->labels[i].gx != b->labels[i].gx ||
            a->labels[i].gy != b->labels[i].gy ||
            vu_strcmp(a->labels[i].name, b->labels[i].name) != 0) {
            return 0;
        }
    }
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (a->grid[y][x].type != b->grid[y][x].type ||
                a->grid[y][x].rot  != b->grid[y][x].rot) {
                return 0;
            }
        }
    }
    return 1;
}

static int run_self_test(void) {
    if (alloc_offscreen() < 0) {
        vibe_print("vibeplan: FAIL alloc\n");
        return 1;
    }

    /* 1. Verify exact area, m^2, perimeter & envelope-breach detection on 12x8 rect */
    struct FloorPlan rect_plan;
    struct PlanMetrics rect_m;
    plan_clear(&rect_plan, "Rect Test", STYLE_BLUEPRINT);
    plan_wall_line(&rect_plan, 4, 4, 15, 4);   /* 12 wide */
    plan_wall_line(&rect_plan, 4, 11, 15, 11); /* 12 wide */
    plan_wall_line(&rect_plan, 4, 4, 4, 11);   /*  8 tall */
    plan_wall_line(&rect_plan, 15, 4, 15, 11); /*  8 tall */
    plan_set(&rect_plan, 9, 11, CELL_DOOR, 0);
    plan_set(&rect_plan, 8,  4, CELL_WINDOW, 0);
    plan_set(&rect_plan, 6,  6, CELL_DESK, 0);
    plan_set(&rect_plan, 12, 6, CELL_RACK, 2);

    compute_metrics(&rect_plan, &rect_m);
    if (rect_m.enclosed_sqft != 60 || rect_m.perim_ft != 40 ||
        rect_m.m2_tenths != 56 || rect_m.n_rooms != 1 ||
        rect_m.n_doors != 1 || rect_m.n_windows != 1 ||
        rect_m.wall_ft != 34 || rect_m.fixture_count != 2) {
        vibe_print("vibeplan: FAIL rect area/perimeter\n");
        return 1;
    }

    /* Breach exterior wall -> enclosed area must drop to 0 */
    plan_set(&rect_plan, 4, 7, CELL_EMPTY, 0);
    compute_metrics(&rect_plan, &rect_m);
    if (rect_m.enclosed_sqft != 0 || rect_m.n_rooms != 0) {
        vibe_print("vibeplan: FAIL wall breach detection\n");
        return 1;
    }

    /* 2. Verify Measure Tape Pythagorean ft & meter conversion */
    int mdx, mdy, ft100, m100;
    compute_measure_dist(3, 3, 6, 7, &mdx, &mdy, &ft100, &m100);
    if (mdx != 3 || mdy != 4 || ft100 != 500 || m100 != 152) {
        vibe_print("vibeplan: FAIL measure tape math\n");
        return 1;
    }

    /* 3. Verify preloaded VibeOS Engineering Loft exact metrics & dual styles */
    build_engineering_loft(&g_plan, STYLE_BLUEPRINT);
    compute_metrics(&g_plan, &g_metrics);
    if (g_metrics.enclosed_sqft != 299 || g_metrics.perim_ft != 84 ||
        g_metrics.m2_tenths != 278 || g_metrics.n_rooms != 4 ||
        g_metrics.n_doors != 5 || g_metrics.n_windows != 14 ||
        g_metrics.wall_ft != 98 || g_metrics.fixture_count != 21) {
        vibe_print("vibeplan: FAIL engineering loft metrics\n");
        return 1;
    }

    set_status("VibeOS Engineering Loft - Classic Blueprint Blue");
    render_frame();
    unsigned h_bp = sample_vp_hash();

    g_plan.style = STYLE_DARK_CAD;
    render_frame();
    unsigned h_cad = sample_vp_hash();
    if (h_bp == h_cad) {
        vibe_print("vibeplan: FAIL blueprint vs dark cad identical\n");
        return 1;
    }

    /* 4. Verify .plan serialize/parse round-trip (memory + VibeFS file I/O) */
    g_plan.style = STYLE_BLUEPRINT;
    int plen = serialize_plan(&g_plan, g_plan_io, (int)sizeof(g_plan_io));
    if (plen <= 0) {
        vibe_print("vibeplan: FAIL serialize .plan\n");
        return 1;
    }

    struct FloorPlan mem_loaded;
    if (!parse_plan(g_plan_io, &mem_loaded) || !plans_equal(&g_plan, &mem_loaded)) {
        vibe_print("vibeplan: FAIL memory .plan roundtrip\n");
        return 1;
    }

    const char *plan_path = "/home/user/vibeplan-test.plan";
    long prc = vibe_save_file(plan_path, g_plan_io, (unsigned)plen);
    if (prc < 0 && prc != -VIBE_EEXIST) {
        vibe_print("vibeplan: FAIL save .plan\n");
        return 1;
    }

    long rlen = vibe_read_file(plan_path, g_plan_io, (unsigned)(sizeof(g_plan_io) - 1u));
    if (rlen <= 0) {
        vibe_print("vibeplan: FAIL read .plan\n");
        return 1;
    }
    g_plan_io[rlen] = 0;

    struct FloorPlan file_loaded;
    struct PlanMetrics file_m;
    if (!parse_plan(g_plan_io, &file_loaded) || !plans_equal(&g_plan, &file_loaded)) {
        vibe_print("vibeplan: FAIL file .plan roundtrip\n");
        return 1;
    }
    compute_metrics(&file_loaded, &file_m);
    if (file_m.enclosed_sqft != g_metrics.enclosed_sqft ||
        file_m.perim_ft != g_metrics.perim_ft ||
        file_m.wall_ft != g_metrics.wall_ft ||
        file_m.fixture_count != g_metrics.fixture_count) {
        vibe_print("vibeplan: FAIL loaded metrics mismatch\n");
        return 1;
    }

    /* 5. Render Classic Blueprint Blue Engineering Loft & export test BMP */
    render_frame();
    const char *bmp_path = "/home/user/vibeplan-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc == -VIBE_EEXIST) {
        long brd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
        if (brd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != 160u ||
            ag_rd32(ag_io_scratch + 22) != 90u ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            vibe_print("vibeplan: FAIL existing test bmp invalid\n");
            return 1;
        }
    } else if (brc < 54) {
        vibe_print("vibeplan: FAIL bmp export\n");
        return 1;
    }

    vibe_print("vibeplan: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Event Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    const char *open_path = (const char *)0;
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        if (argv[i][0] != '-') {
            open_path = argv[i];
        } else {
            vibe_print("vibeplan: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_help();
            return 1;
        }
    }

    if (ag_init() < 0) {
        vibe_print("vibeplan: failed to open 640x360 canvas\n");
        return 1;
    }

    if (open_path && load_plan_from_path(open_path)) {
        ag_scpy(g_last_plan_path, open_path, (int)sizeof(g_last_plan_path));
        char msg[112];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Opened ");
        str_cat(msg, (int)sizeof(msg), open_path);
        set_status(msg);
    } else {
        build_engineering_loft(&g_plan, STYLE_BLUEPRINT);
        compute_metrics(&g_plan, &g_metrics);
        set_status("VibeOS Engineering Loft (299 sq ft / 27.8 m^2) - Click grid to edit");
    }

    int dirty = 1;
    int quit = 0;

    while (!quit) {
        if (dirty) {
            render_frame();
            if (ag_present() < 0) break;
            dirty = 0;
        }

        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (handle_key((int)k)) { quit = 1; break; }
            dirty = 1;
        }
        if (quit) break;

        for (;;) {
            long c = vibe_click();
            if (c < 0) { quit = 1; break; }
            if (c == 0) break;
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) { quit = 1; break; }
            handle_click((int)rx, (int)ry);
            dirty = 1;
        }
        if (quit) break;

        vibe_sleep(16);
    }

    return 0;
}
