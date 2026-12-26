/* VibePCB - Interactive 2-Layer Printed Circuit Board (PCB) Layout Studio
 * 640x360 freestanding x86-64 ELF64 application using art_gfx.h & vibe_util.h.
 *
 * Features:
 *   - 40x24 grid (10px = 0.1" pitch = 400x240 FR-4 board) with 4 ENIG gold
 *     corner mounting holes and 0.1"/0.5"/1.0" imperial engineering rulers.
 *   - 2 toggleable copper layers: Top F.Cu (crimson-red), Bottom B.Cu
 *     (cobalt-blue), Both (with translucent crossover blending), Silkscreen.
 *   - Routing & Footprints: Top Trace, Bottom Trace (45-deg chamfer or 90-deg
 *     orthogonal), Through-Hole Vias (gold annular rings), DIP-8, DIP-16,
 *     SMD SOIC-8 (top-layer only pads), Resistor, Capacitor, LED, 1x4 Header,
 *     Inspect Net probe, and Erase.
 *   - Preloaded with a real "VibeOS 555 Audio Clock & LED Driver" 2-layer PCB
 *     with 9 components, 4 functional Top<->Bottom vias, and 7 verified nets.
 *   - Live BFS 2-layer net connectivity engine, real Design Rule Check (DRC),
 *     interactive net highlighting, 3D Solder-Mask Preview with 4 switchable
 *     solder-mask colors (Green / Matte Black / Royal Purple / Cobalt Blue),
 *     .pcb save/load, KiCad-style .net netlist export, and 24-bit BMP export.
 *   - CLI modes: --help, --self-test, or <path.pcb>.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants, Geometry & Board Limits
 * ========================================================================= */

#define GRID_W          40
#define GRID_H          24
#define CELL_PX         10
#define BOARD_W         (GRID_W * CELL_PX)   /* 400 px = 4.00" */
#define BOARD_H         (GRID_H * CELL_PX)   /* 240 px = 2.40" */

/* 640x360 Studio Layout */
#define TOP_H           24
#define STAT_H          18
#define LEFT_W          96
#define RIGHT_X         522
#define RIGHT_W         (AG_W - RIGHT_X)     /* 118 px */
#define WORK_Y          TOP_H
#define WORK_H          (AG_H - TOP_H - STAT_H) /* 318 px */

/* Center PCB Viewport & Rulers (inside x = 96..521) */
#define VP_X            LEFT_W
#define VP_W            (RIGHT_X - LEFT_W)   /* 426 px */
#define BOARD_X         116                  /* 18px left ruler + 2px pad */
#define BOARD_Y         46                   /* 18px top ruler + 4px pad */
#define SUBBAR_Y        291                  /* Board legend/net bar below PCB */
#define SUBBAR_H        47

/* Limits */
#define MAX_COMPS       32
#define MAX_PINS        16
#define MAX_NETS        128
#define MAX_DRC_MARKS   32
#define PCB_IO_CAP      16384
#define TITLE_MAX       44

/* Copper Layers */
#define LAYER_TOP       0
#define LAYER_BOT       1

/* Layer View Modes */
enum LayerView {
    VIEW_TOP = 0,
    VIEW_BOT,
    VIEW_BOTH
};

/* Solder-Mask Color Themes */
enum MaskColor {
    MASK_GREEN = 0,
    MASK_BLACK,
    MASK_PURPLE,
    MASK_BLUE,
    MASK_COUNT
};

/* Active Studio Tool */
enum ToolMode {
    TOOL_TOP_TRACE = 0,
    TOOL_BOT_TRACE,
    TOOL_VIA,
    TOOL_INSPECT,
    TOOL_ERASE,
    TOOL_DIP8,
    TOOL_DIP16,
    TOOL_SOIC8,
    TOOL_RES,
    TOOL_CAP,
    TOOL_LED,
    TOOL_HDR4,
    TOOL_COUNT
};

/* Electronic Footprint Types */
enum CompType {
    COMP_DIP8 = 0,
    COMP_DIP16,
    COMP_SOIC8,
    COMP_RES,
    COMP_CAP,
    COMP_LED,
    COMP_HDR4,
    COMP_COUNT
};

/* 8-Direction Copper Adjacency Bits (E, NE, N, NW, W, SW, S, SE) */
enum Dir8 {
    DIR_E  = 0,
    DIR_NE = 1,
    DIR_N  = 2,
    DIR_NW = 3,
    DIR_W  = 4,
    DIR_SW = 5,
    DIR_S  = 6,
    DIR_SE = 7
};

static const int g_dx[8]  = {  1,  1,  0, -1, -1, -1,  0,  1 };
static const int g_dy[8]  = {  0, -1, -1, -1,  0,  1,  1,  1 };
static const int g_opp[8] = {  4,  5,  6,  7,  0,  1,  2,  3 };

/* 4 Mounting Hole Grid Centers */
static const int g_mhole_x[4] = { 2, 37,  2, 37 };
static const int g_mhole_y[4] = { 2,  2, 21, 21 };

/* =========================================================================
 * Palette & Solder-Mask Theme Definitions
 * ========================================================================= */

#define COL_CU_TOP      0xe03131u   /* F.Cu crimson-red copper */
#define COL_CU_TOP_HI   0xff6b6bu
#define COL_CU_BOT      0x2563ebu   /* B.Cu cobalt-blue copper */
#define COL_CU_BOT_HI   0x60a5fau
#define COL_GOLD        0xeab308u   /* ENIG gold pads & vias */
#define COL_GOLD_HI     0xfef08au
#define COL_GOLD_LO     0x854d0eu
#define COL_DRILL       0x080b10u   /* Drilled through-hole void */
#define COL_SILK        0xf1f5f9u   /* Crisp white silkscreen */
#define COL_FR4_EDGE    0xb89c5eu   /* Exposed FR-4 fiberglass edge */
#define COL_NET_HI      0x22d3eeu   /* Highlighted net cyan glow */
#define COL_DRC_ERR     0xef4444u
#define COL_DRC_WARN    0xf59e0bu

struct MaskTheme {
    const char *name;
    const char *short_name;
    unsigned swatch;
    unsigned bg2d;
    unsigned grid_dot;
    unsigned grid_maj;
    unsigned edge2d;
    unsigned bg3d_tl;
    unsigned bg3d_br;
    unsigned cu3d_top;
    unsigned cu3d_hi;
    unsigned cu3d_bot;
};

static const struct MaskTheme g_masks[MASK_COUNT] = {
    {
        "Emerald Green", "Green", 0x168049u,
        0x093820u, 0x165a37u, 0x247d4fu, 0x2e6f48u,
        0x116337u, 0x073b1fu, 0x1c844cu, 0x30a465u, 0x062d18u
    },
    {
        "Matte Black", "Black", 0x2c323du,
        0x13161cu, 0x282f3bu, 0x3b4556u, 0x454f60u,
        0x22262eu, 0x101318u, 0x303642u, 0x444c5cu, 0x0c0e13u
    },
    {
        "Royal Purple", "Purple", 0x6d28d9u,
        0x25103eu, 0x43206cu, 0x623496u, 0x5c3688u,
        0x441b73u, 0x240c40u, 0x5f289eu, 0x7a3ec2u, 0x1d0933u
    },
    {
        "Cobalt Blue", "Blue", 0x1d4ed8u,
        0x0a2244u, 0x184073u, 0x275ea3u, 0x2c568eu,
        0x123e7au, 0x092145u, 0x1d58a8u, 0x3474c9u, 0x071936u
    }
};

/* =========================================================================
 * PCB Data Structures
 * ========================================================================= */

struct Component {
    int type;
    int gx;
    int gy;
    int rot;            /* 0 = horizontal, 1 = vertical */
    char ref[8];
    char val[12];
};

struct PcbBoard {
    char title[TITLE_MAX];
    int mask_color;
    unsigned char cu[2][GRID_H][GRID_W];    /* 8-dir neighbor masks per layer */
    unsigned char via[GRID_H][GRID_W];      /* 1 if gold through-hole via */
    struct Component comps[MAX_COMPS];
    int n_comps;
};

struct NetInfo {
    int id;
    int pad_count;
    int seg_top;
    int seg_bot;
    int via_count;
    int has_vcc;
    int has_gnd;
    char name[12];
};

struct DrcMark {
    int gx;
    int gy;
    int severity;       /* 1 = warning, 2 = error */
    char reason[28];
};

struct DrcReport {
    int seg_top;
    int seg_bot;
    int len_mils;       /* Total copper length in mils (100 mils = 0.1") */
    int n_vias;
    int n_pads;
    int n_active_nets;
    int err_short;
    int err_overlap;
    int err_edge;
    int warn_unconn;
    int warn_via;
    struct DrcMark marks[MAX_DRC_MARKS];
    int n_marks;
};

struct PadCoord {
    int gx;
    int gy;
    int is_pin1;
    int is_smd;
};

struct Rect {
    int x, y, w, h;
};

/* =========================================================================
 * Static Application State (Compact Bounded BSS)
 * ========================================================================= */

static struct PcbBoard g_pcb;
static struct NetInfo g_nets[MAX_NETS];
static int g_net_count = 0;                 /* Total BFS nets (1..g_net_count) */
static unsigned short g_net_map[2][GRID_H][GRID_W];
static signed char g_cell_comp[GRID_H][GRID_W];
static signed char g_cell_pin[GRID_H][GRID_W];
static unsigned char g_cell_pad_mask[GRID_H][GRID_W];
static signed char g_cell_body[GRID_H][GRID_W];
static struct DrcReport g_drc;

/* Interactive Studio State */
static int g_tool = TOOL_TOP_TRACE;
static int g_layer_view = VIEW_BOTH;
static int g_show_silk = 1;
static int g_show_grid = 1;
static int g_show_drc = 1;
static int g_view_3d = 0;
static int g_place_rot = 0;
static int g_route_45 = 1;                  /* 1 = 45-deg chamfer, 0 = 90-deg ortho */
static int g_anchor_active = 0;
static int g_anchor_x = 0;
static int g_anchor_y = 0;
static int g_sel_net = 0;                   /* Highlighted BFS net id (0 = none) */
static int g_hover_gx = -1;
static int g_hover_gy = -1;
static int g_net_list_ids[4];               /* Top displayed nets in right panel */
static int g_net_list_cnt = 0;

static char g_status[96];
static char g_last_pcb_path[72];
static char g_pcb_io[PCB_IO_CAP];

/* =========================================================================
 * String & Integer Helpers (Zero Libc)
 * ========================================================================= */

static void str_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src[i] && n < cap - 1) dst[n++] = src[i++];
    dst[n] = 0;
}

static void str_cat_ch(char *dst, int cap, char c) {
    if (!dst || cap <= 0) return;
    int n = ag_slen(dst);
    if (n < cap - 1) {
        dst[n] = c;
        dst[n + 1] = 0;
    }
}

static void str_cat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_cat(dst, cap, tmp);
}

static void str_cat_tenths(char *dst, int cap, int tenths) {
    if (tenths < 0) {
        str_cat_ch(dst, cap, '-');
        tenths = -tenths;
    }
    str_cat_int(dst, cap, tenths / 10);
    str_cat_ch(dst, cap, '.');
    str_cat_int(dst, cap, tenths % 10);
}

static void set_status(const char *msg) {
    ag_scpy(g_status, msg ? msg : "", (int)sizeof(g_status));
}

static int hit_rect(int mx, int my, struct Rect r) {
    return ag_hit(mx, my, r.x, r.y, r.w, r.h);
}

static int grid_in_bounds(int gx, int gy) {
    return gx >= 0 && gx < GRID_W && gy >= 0 && gy < GRID_H;
}

static int grid_to_px_x(int gx) {
    return BOARD_X + gx * CELL_PX + CELL_PX / 2;
}

static int grid_to_px_y(int gy) {
    return BOARD_Y + gy * CELL_PX + CELL_PX / 2;
}

static int px_to_grid(int mx, int my, int *gx_out, int *gy_out) {
    if (mx < BOARD_X || mx >= BOARD_X + BOARD_W ||
        my < BOARD_Y || my >= BOARD_Y + BOARD_H) {
        return 0;
    }
    *gx_out = (mx - BOARD_X) / CELL_PX;
    *gy_out = (my - BOARD_Y) / CELL_PX;
    return 1;
}

/* =========================================================================
 * Component Footprint Geometry & Semantic Pin Metadata
 * ========================================================================= */

static const char *const g_comp_type_names[COMP_COUNT] = {
    "DIP8", "DIP16", "SOIC8", "RES", "CAP", "LED", "HDR4"
};

static const char *const g_comp_prefix[COMP_COUNT] = {
    "U", "U", "U", "R", "C", "D", "J"
};

static const char *const g_comp_def_val[COMP_COUNT] = {
    "NE555", "74HC595", "OPAMP", "10K", "100nF", "RED", "HDR1x4"
};

static int comp_is_smd(int type) {
    return type == COMP_SOIC8;
}

static void comp_bounds(int type, int rot, int *w_out, int *h_out) {
    int w = 1, h = 1;
    switch (type) {
    case COMP_DIP8:  w = 4; h = 4; break;
    case COMP_DIP16: w = rot ? 4 : 8; h = rot ? 8 : 4; break;
    case COMP_SOIC8: w = rot ? 3 : 4; h = rot ? 4 : 3; break;
    case COMP_RES:   w = rot ? 1 : 5; h = rot ? 5 : 1; break;
    case COMP_CAP:   w = rot ? 1 : 4; h = rot ? 4 : 1; break;
    case COMP_LED:   w = rot ? 1 : 3; h = rot ? 3 : 1; break;
    case COMP_HDR4:  w = rot ? 1 : 4; h = rot ? 4 : 1; break;
    default: break;
    }
    *w_out = w;
    *h_out = h;
}

static int comp_get_pins(int type, int gx, int gy, int rot, struct PadCoord *out) {
    int smd = comp_is_smd(type);
    switch (type) {
    case COMP_DIP8:
        for (int i = 0; i < 4; ++i) {
            if (!rot) {
                out[i].gx     = gx + i;     out[i].gy     = gy + 3;
                out[4 + i].gx = gx + 3 - i; out[4 + i].gy = gy;
            } else {
                out[i].gx     = gx;         out[i].gy     = gy + i;
                out[4 + i].gx = gx + 3;     out[4 + i].gy = gy + 3 - i;
            }
            out[i].is_pin1 = (i == 0);
            out[4 + i].is_pin1 = 0;
            out[i].is_smd = 0;
            out[4 + i].is_smd = 0;
        }
        return 8;

    case COMP_DIP16:
        for (int i = 0; i < 8; ++i) {
            if (!rot) {
                out[i].gx     = gx + i;     out[i].gy     = gy + 3;
                out[8 + i].gx = gx + 7 - i; out[8 + i].gy = gy;
            } else {
                out[i].gx     = gx;         out[i].gy     = gy + i;
                out[8 + i].gx = gx + 3;     out[8 + i].gy = gy + 7 - i;
            }
            out[i].is_pin1 = (i == 0);
            out[8 + i].is_pin1 = 0;
            out[i].is_smd = 0;
            out[8 + i].is_smd = 0;
        }
        return 16;

    case COMP_SOIC8:
        for (int i = 0; i < 4; ++i) {
            if (!rot) {
                out[i].gx     = gx + i;     out[i].gy     = gy + 2;
                out[4 + i].gx = gx + 3 - i; out[4 + i].gy = gy;
            } else {
                out[i].gx     = gx;         out[i].gy     = gy + i;
                out[4 + i].gx = gx + 2;     out[4 + i].gy = gy + 3 - i;
            }
            out[i].is_pin1 = (i == 0);
            out[4 + i].is_pin1 = 0;
            out[i].is_smd = smd;
            out[4 + i].is_smd = smd;
        }
        return 8;

    case COMP_RES:
        out[0].gx = gx; out[0].gy = gy; out[0].is_pin1 = 0; out[0].is_smd = 0;
        out[1].gx = gx + (rot ? 0 : 4);
        out[1].gy = gy + (rot ? 4 : 0);
        out[1].is_pin1 = 0; out[1].is_smd = 0;
        return 2;

    case COMP_CAP:
        out[0].gx = gx; out[0].gy = gy; out[0].is_pin1 = 1; out[0].is_smd = 0;
        out[1].gx = gx + (rot ? 0 : 3);
        out[1].gy = gy + (rot ? 3 : 0);
        out[1].is_pin1 = 0; out[1].is_smd = 0;
        return 2;

    case COMP_LED:
        out[0].gx = gx; out[0].gy = gy; out[0].is_pin1 = 1; out[0].is_smd = 0;
        out[1].gx = gx + (rot ? 0 : 2);
        out[1].gy = gy + (rot ? 2 : 0);
        out[1].is_pin1 = 0; out[1].is_smd = 0;
        return 2;

    case COMP_HDR4:
        for (int i = 0; i < 4; ++i) {
            out[i].gx = gx + (rot ? 0 : i);
            out[i].gy = gy + (rot ? i : 0);
            out[i].is_pin1 = (i == 0);
            out[i].is_smd = 0;
        }
        return 4;

    default:
        return 0;
    }
}

/* Semantic pin names for net naming & KiCad netlist readability */
static const char *comp_pin_name(const struct Component *c, int pin_idx) {
    if (c->type == COMP_DIP8 && vu_strcmp(c->val, "NE555") == 0) {
        static const char *const n555[8] = {
            "GND", "TRIG", "OUT", "RST", "CV", "THR", "DIS", "VCC"
        };
        if (pin_idx >= 0 && pin_idx < 8) return n555[pin_idx];
    }
    if (c->type == COMP_HDR4 && vu_strcmp(c->val, "PWR/IO") == 0) {
        static const char *const nhdr[4] = { "VCC", "OUT", "TRIG", "GND" };
        if (pin_idx >= 0 && pin_idx < 4) return nhdr[pin_idx];
    }
    if (c->type == COMP_LED) {
        return pin_idx == 0 ? "A+" : "K-";
    }
    if (c->type == COMP_CAP) {
        return pin_idx == 0 ? "+" : "-";
    }
    return "";
}

static int comp_fits_board(int type, int gx, int gy, int rot) {
    int w, h;
    comp_bounds(type, rot, &w, &h);
    return gx >= 1 && gy >= 1 && (gx + w) <= (GRID_W - 1) && (gy + h) <= (GRID_H - 1);
}

static int is_in_mhole_keepout(int gx, int gy) {
    for (int i = 0; i < 4; ++i) {
        if (ag_abs(gx - g_mhole_x[i]) <= 1 && ag_abs(gy - g_mhole_y[i]) <= 1) {
            return 1;
        }
    }
    return 0;
}

static int is_edge_violation(int gx, int gy) {
    if (gx <= 0 || gx >= GRID_W - 1 || gy <= 0 || gy >= GRID_H - 1) return 1;
    return is_in_mhole_keepout(gx, gy);
}

/* =========================================================================
 * PCB Editing Primitives (Traces, Vias, Components)
 * ========================================================================= */

static void pcb_clear(struct PcbBoard *b, const char *title) {
    vu_memset(b, 0, sizeof(*b));
    ag_scpy(b->title, title ? title : "Untitled 2-Layer PCB", TITLE_MAX);
    b->mask_color = MASK_GREEN;
}

static int dir_from_step(int sx, int sy) {
    for (int d = 0; d < 8; ++d) {
        if (g_dx[d] == sx && g_dy[d] == sy) return d;
    }
    return -1;
}

static void pcb_add_step(struct PcbBoard *b, int layer, int x0, int y0, int x1, int y1) {
    if (layer < 0 || layer > 1) return;
    if (!grid_in_bounds(x0, y0) || !grid_in_bounds(x1, y1)) return;
    int d = dir_from_step(x1 - x0, y1 - y0);
    if (d < 0) return;
    b->cu[layer][y0][x0] |= (unsigned char)(1u << d);
    b->cu[layer][y1][x1] |= (unsigned char)(1u << g_opp[d]);
}

/* Draw a straight or 45-degree collinear segment from (x0,y0) to (x1,y1). */
static void pcb_add_line(struct PcbBoard *b, int layer, int x0, int y0, int x1, int y1) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int adx = ag_abs(dx), ady = ag_abs(dy);
    if (adx == 0 && ady == 0) return;
    /* Must be horizontal, vertical, or exact 45-deg diagonal */
    if (adx != 0 && ady != 0 && adx != ady) return;
    int sx = (dx > 0) ? 1 : (dx < 0 ? -1 : 0);
    int sy = (dy > 0) ? 1 : (dy < 0 ? -1 : 0);
    int steps = ag_max(adx, ady);
    int cx = x0, cy = y0;
    for (int i = 0; i < steps; ++i) {
        pcb_add_step(b, layer, cx, cy, cx + sx, cy + sy);
        cx += sx;
        cy += sy;
    }
}

/* Route a realistic 45-deg chamfered or 90-deg Manhattan trace between any two cells */
static void pcb_route_trace(struct PcbBoard *b, int layer,
                            int x0, int y0, int x1, int y1, int mode_45) {
    int dx = x1 - x0;
    int dy = y1 - y0;
    int adx = ag_abs(dx), ady = ag_abs(dy);
    if (adx == 0 && ady == 0) return;
    int sx = (dx > 0) ? 1 : (dx < 0 ? -1 : 0);
    int sy = (dy > 0) ? 1 : (dy < 0 ? -1 : 0);

    if (!mode_45 || adx == 0 || ady == 0 || adx == ady) {
        /* Straight, exact 45-deg, or 90-deg L-bend (horizontal then vertical) */
        if (adx == 0 || ady == 0 || (mode_45 && adx == ady)) {
            pcb_add_line(b, layer, x0, y0, x1, y1);
        } else {
            pcb_add_line(b, layer, x0, y0, x1, y0);
            pcb_add_line(b, layer, x1, y0, x1, y1);
        }
        return;
    }

    /* 45-degree chamfer dogleg: straight long leg + 45-deg miter into target */
    int diag = ag_min(adx, ady);
    int mx = x1 - sx * diag;
    int my = y1 - sy * diag;
    pcb_add_line(b, layer, x0, y0, mx, my);
    pcb_add_line(b, layer, mx, my, x1, y1);
}

static void pcb_erase_copper_at(struct PcbBoard *b, int layer, int gx, int gy) {
    if (!grid_in_bounds(gx, gy) || layer < 0 || layer > 1) return;
    unsigned char m = b->cu[layer][gy][gx];
    for (int d = 0; d < 8; ++d) {
        if (m & (1u << d)) {
            int nx = gx + g_dx[d];
            int ny = gy + g_dy[d];
            if (grid_in_bounds(nx, ny)) {
                b->cu[layer][ny][nx] &= (unsigned char)~(1u << g_opp[d]);
            }
        }
    }
    b->cu[layer][gy][gx] = 0;
}

static void pcb_set_via(struct PcbBoard *b, int gx, int gy, int present) {
    if (!grid_in_bounds(gx, gy)) return;
    b->via[gy][gx] = present ? 1 : 0;
}

static int pcb_add_comp(struct PcbBoard *b, int type, int gx, int gy, int rot,
                        const char *ref, const char *val) {
    if (b->n_comps >= MAX_COMPS) return -1;
    if (type < 0 || type >= COMP_COUNT) return -1;
    if (!comp_fits_board(type, gx, gy, rot)) return -1;
    struct Component *c = &b->comps[b->n_comps];
    c->type = type;
    c->gx = gx;
    c->gy = gy;
    c->rot = rot ? 1 : 0;
    ag_scpy(c->ref, ref ? ref : "X1", (int)sizeof(c->ref));
    ag_scpy(c->val, val ? val : g_comp_def_val[type], (int)sizeof(c->val));
    return b->n_comps++;
}

static void pcb_delete_comp(struct PcbBoard *b, int idx) {
    if (idx < 0 || idx >= b->n_comps) return;
    for (int i = idx; i + 1 < b->n_comps; ++i) {
        vu_memcpy(&b->comps[i], &b->comps[i + 1], sizeof(b->comps[i]));
    }
    b->n_comps--;
}

static void pcb_next_ref(const struct PcbBoard *b, int type, char *out, int cap) {
    const char *pfx = g_comp_prefix[type];
    for (int num = 1; num <= 99; ++num) {
        char cand[8];
        cand[0] = 0;
        str_cat(cand, (int)sizeof(cand), pfx);
        str_cat_int(cand, (int)sizeof(cand), num);
        int used = 0;
        for (int i = 0; i < b->n_comps; ++i) {
            if (vu_strcmp(b->comps[i].ref, cand) == 0) { used = 1; break; }
        }
        if (!used) {
            ag_scpy(out, cand, cap);
            return;
        }
    }
    ag_scpy(out, pfx, cap);
}

/* =========================================================================
 * Preloaded Starter Board: "VibeOS 555 Audio Clock & LED Driver"
 * ========================================================================= */

static void build_starter_555_board(struct PcbBoard *b) {
    pcb_clear(b, "VibeOS 555 Audio Clock & LED Driver");
    b->mask_color = MASK_GREEN;

    /* 9 Electronic Components (26 through-hole gold pads total) */
    pcb_add_comp(b, COMP_HDR4,  6,  9, 1, "J1", "PWR/IO");
    pcb_add_comp(b, COMP_CAP,  12, 10, 1, "C3", "100nF");
    pcb_add_comp(b, COMP_RES,  14,  6, 0, "R1", "10K");
    pcb_add_comp(b, COMP_RES,  22,  6, 0, "R2", "47K");
    pcb_add_comp(b, COMP_DIP8, 17, 10, 0, "U1", "NE555");
    pcb_add_comp(b, COMP_CAP,  23, 10, 1, "C2", "10nF");
    pcb_add_comp(b, COMP_CAP,  27, 10, 1, "C1", "10uF");
    pcb_add_comp(b, COMP_RES,  27, 16, 0, "R3", "330R");
    pcb_add_comp(b, COMP_LED,  34, 15, 1, "D1", "RED");

    /* 4 Functional Through-Hole Vias bridging F.Cu <-> B.Cu */
    pcb_set_via(b, 21,  4, 1);  /* V1: VCC to U1.4 RST */
    pcb_set_via(b, 10, 15, 1);  /* V2: TRIG sync to J1.3 */
    pcb_set_via(b, 19, 17, 1);  /* V3: OUT audio clock to J1.2 */
    pcb_set_via(b, 17, 19, 1);  /* V4: GND rail stitch to B.Cu return bus */

    /* --- NET 1: VCC (+5V) --- */
    /* Top F.Cu: J1.1(6,9) -> (6,6) -> R1.1(14,6), drop to C3.1(12,10) -> U1.8(17,10),
     * and branch up to Via V1(21,4) */
    pcb_add_line(b, LAYER_TOP,  6,  9,  6,  6);
    pcb_add_line(b, LAYER_TOP,  6,  6, 14,  6);
    pcb_add_line(b, LAYER_TOP, 12,  6, 12, 10);
    pcb_add_line(b, LAYER_TOP, 12, 10, 17, 10);
    pcb_add_line(b, LAYER_TOP, 14,  6, 14,  4);
    pcb_add_line(b, LAYER_TOP, 14,  4, 21,  4);
    /* Bottom B.Cu: Via V1(21,4) -> (21,12) -> 45-deg into U1.4 RST(20,13) */
    pcb_add_line(b, LAYER_BOT, 21,  4, 21, 12);
    pcb_add_line(b, LAYER_BOT, 21, 12, 20, 13);

    /* --- NET 2: DIS (Discharge) --- */
    /* Top F.Cu: R1.2(18,6) -> R2.1(22,6), and down to U1.7(18,10) */
    pcb_add_line(b, LAYER_TOP, 18,  6, 22,  6);
    pcb_add_line(b, LAYER_TOP, 18,  6, 18, 10);

    /* --- NET 3: CV (Control Voltage Bypass) --- */
    /* Top F.Cu: U1.5(20,10) -> C2.1(23,10) */
    pcb_add_line(b, LAYER_TOP, 20, 10, 23, 10);

    /* --- NET 4: TRIG / THR (Timing RC Node) --- */
    /* Top F.Cu: R2.2(26,6) -> 45-deg -> C1.1(27,10); U1.6(19,10) -> (19,8) -> (25,8) -> C1.1(27,10) */
    pcb_add_line(b, LAYER_TOP, 26,  6, 27,  7);
    pcb_add_line(b, LAYER_TOP, 27,  7, 27, 10);
    pcb_add_line(b, LAYER_TOP, 19, 10, 19,  8);
    pcb_add_line(b, LAYER_TOP, 19,  8, 25,  8);
    pcb_add_line(b, LAYER_TOP, 25,  8, 27, 10);
    /* Bottom B.Cu: U1.6(19,10) -> (19,11) -> 45-deg -> U1.2(18,13) -> (18,15) -> Via V2(10,15) */
    pcb_add_line(b, LAYER_BOT, 19, 10, 19, 11);
    pcb_add_line(b, LAYER_BOT, 19, 11, 18, 12);
    pcb_add_line(b, LAYER_BOT, 18, 12, 18, 15);
    pcb_add_line(b, LAYER_BOT, 18, 15, 10, 15);
    /* Top F.Cu: Via V2(10,15) -> 45-deg -> (9,14) -> (9,11) -> J1.3(6,11) */
    pcb_add_line(b, LAYER_TOP, 10, 15,  9, 14);
    pcb_add_line(b, LAYER_TOP,  9, 14,  9, 11);
    pcb_add_line(b, LAYER_TOP,  9, 11,  6, 11);

    /* --- NET 5: OUT (Audio Clock & LED Drive) --- */
    /* Top F.Cu: U1.3(19,13) -> Via V3(19,17), and branch right to R3.1(27,16) */
    pcb_add_line(b, LAYER_TOP, 19, 13, 19, 17);
    pcb_add_line(b, LAYER_TOP, 19, 16, 27, 16);
    /* Bottom B.Cu: Via V3(19,17) -> (8,17) -> (8,10) -> J1.2(6,10) */
    pcb_add_line(b, LAYER_BOT, 19, 17,  8, 17);
    pcb_add_line(b, LAYER_BOT,  8, 17,  8, 10);
    pcb_add_line(b, LAYER_BOT,  8, 10,  6, 10);

    /* --- NET 6: LED+ (Current-Limited Anode) --- */
    /* Top F.Cu: R3.2(31,16) -> (33,16) -> 45-deg -> D1.1(34,15) */
    pcb_add_line(b, LAYER_TOP, 31, 16, 33, 16);
    pcb_add_line(b, LAYER_TOP, 33, 16, 34, 15);

    /* --- NET 7: GND (Ground Return Rail) --- */
    /* Top F.Cu: C3.2(12,13) -> U1.1(17,13) -> Via V4(17,19), and C2.2(23,13) -> C1.2(27,13) */
    pcb_add_line(b, LAYER_TOP, 12, 13, 17, 13);
    pcb_add_line(b, LAYER_TOP, 17, 13, 17, 19);
    pcb_add_line(b, LAYER_TOP, 23, 13, 27, 13);
    /* Bottom B.Cu: J1.4(6,12) -> (6,19) -> (34,19) -> D1.2(34,17), plus C2.2(23,13) -> (23,19) */
    pcb_add_line(b, LAYER_BOT,  6, 12,  6, 19);
    pcb_add_line(b, LAYER_BOT,  6, 19, 34, 19);
    pcb_add_line(b, LAYER_BOT, 34, 19, 34, 17);
    pcb_add_line(b, LAYER_BOT, 23, 13, 23, 19);
}

/* =========================================================================
 * 2-Layer BFS Connectivity Engine & Live Design Rule Check (DRC)
 * ========================================================================= */

static void drc_push_mark(struct DrcReport *drc, int gx, int gy,
                          int severity, const char *reason) {
    if (drc->n_marks >= MAX_DRC_MARKS) return;
    /* Deduplicate identical cell + severity */
    for (int i = 0; i < drc->n_marks; ++i) {
        if (drc->marks[i].gx == gx && drc->marks[i].gy == gy &&
            drc->marks[i].severity >= severity) {
            return;
        }
    }
    struct DrcMark *m = &drc->marks[drc->n_marks++];
    m->gx = gx;
    m->gy = gy;
    m->severity = severity;
    ag_scpy(m->reason, reason, (int)sizeof(m->reason));
}

static unsigned short g_bfs_q[2 * GRID_W * GRID_H];

static void pcb_analyze(const struct PcbBoard *b) {
    vu_memset(g_net_map, 0, sizeof(g_net_map));
    vu_memset(g_cell_comp, -1, sizeof(g_cell_comp));
    vu_memset(g_cell_pin, -1, sizeof(g_cell_pin));
    vu_memset(g_cell_pad_mask, 0, sizeof(g_cell_pad_mask));
    vu_memset(g_cell_body, -1, sizeof(g_cell_body));
    vu_memset(g_nets, 0, sizeof(g_nets));
    vu_memset(&g_drc, 0, sizeof(g_drc));
    g_net_count = 0;

    /* 1. Rasterize component footprints & pads; detect overlaps & edge violations */
    for (int ci = 0; ci < b->n_comps; ++ci) {
        const struct Component *c = &b->comps[ci];
        int bw, bh;
        comp_bounds(c->type, c->rot, &bw, &bh);
        int overlap_flagged = 0;
        for (int dy = 0; dy < bh; ++dy) {
            for (int dx = 0; dx < bw; ++dx) {
                int gx = c->gx + dx;
                int gy = c->gy + dy;
                if (!grid_in_bounds(gx, gy)) continue;
                if (g_cell_body[gy][gx] >= 0) {
                    if (!overlap_flagged) {
                        g_drc.err_overlap++;
                        drc_push_mark(&g_drc, gx, gy, 2, "Component overlap");
                        overlap_flagged = 1;
                    }
                } else {
                    g_cell_body[gy][gx] = (signed char)ci;
                }
            }
        }

        struct PadCoord pins[MAX_PINS];
        int np = comp_get_pins(c->type, c->gx, c->gy, c->rot, pins);
        for (int pi = 0; pi < np; ++pi) {
            int gx = pins[pi].gx;
            int gy = pins[pi].gy;
            if (!grid_in_bounds(gx, gy)) continue;
            g_drc.n_pads++;
            if (g_cell_comp[gy][gx] >= 0) {
                if (!overlap_flagged) {
                    g_drc.err_overlap++;
                    drc_push_mark(&g_drc, gx, gy, 2, "Pad collision");
                    overlap_flagged = 1;
                }
            }
            g_cell_comp[gy][gx] = (signed char)ci;
            g_cell_pin[gy][gx] = (signed char)pi;
            g_cell_pad_mask[gy][gx] |= (unsigned char)(pins[pi].is_smd ? 1u : 3u);
            if (is_edge_violation(gx, gy)) {
                g_drc.err_edge++;
                drc_push_mark(&g_drc, gx, gy, 2, "Pad in edge/hole keepout");
            }
        }
    }

    /* 2. Count copper segments, length, vias, same-layer diagonal X-shorts & edge keepouts */
    static const int canon_dirs[4] = { DIR_E, DIR_S, DIR_SE, DIR_SW };
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (b->via[y][x]) {
                g_drc.n_vias++;
                if (is_edge_violation(x, y)) {
                    g_drc.err_edge++;
                    drc_push_mark(&g_drc, x, y, 2, "Via in edge/hole keepout");
                }
                int has_top = (b->cu[LAYER_TOP][y][x] != 0) || ((g_cell_pad_mask[y][x] & 1u) != 0);
                int has_bot = (b->cu[LAYER_BOT][y][x] != 0) || ((g_cell_pad_mask[y][x] & 2u) != 0);
                if (!has_top || !has_bot) {
                    g_drc.warn_via++;
                    drc_push_mark(&g_drc, x, y, 1, "Orphan via (1 layer)");
                }
            }
            for (int l = 0; l < 2; ++l) {
                unsigned char m = b->cu[l][y][x];
                if (m && is_edge_violation(x, y)) {
                    g_drc.err_edge++;
                    drc_push_mark(&g_drc, x, y, 2, "Trace in edge/hole keepout");
                }
                for (int k = 0; k < 4; ++k) {
                    int d = canon_dirs[k];
                    if (m & (1u << d)) {
                        if (l == LAYER_TOP) g_drc.seg_top++;
                        else g_drc.seg_bot++;
                        g_drc.len_mils += (d == DIR_E || d == DIR_S) ? 100 : 141;
                    }
                }
                /* Same-layer diagonal X-crossing short check */
                if (x + 1 < GRID_W && y + 1 < GRID_H) {
                    if ((b->cu[l][y][x] & (1u << DIR_SE)) &&
                        (b->cu[l][y][x + 1] & (1u << DIR_SW))) {
                        g_drc.err_short++;
                        drc_push_mark(&g_drc, x, y, 2, "Same-layer trace crossing");
                    }
                }
            }
        }
    }

    /* 3. 2-Layer BFS Flood-Fill across Top/Bottom Copper, Vias & Through-Hole Pads */
    for (int l = 0; l < 2; ++l) {
        for (int y = 0; y < GRID_H; ++y) {
            for (int x = 0; x < GRID_W; ++x) {
                if (g_net_map[l][y][x] != 0) continue;
                int has_cu = (b->cu[l][y][x] != 0) || (b->via[y][x] != 0) ||
                             ((g_cell_pad_mask[y][x] & (1u << l)) != 0);
                if (!has_cu) continue;
                if (g_net_count + 1 >= MAX_NETS) continue;

                int nid = ++g_net_count;
                struct NetInfo *ni = &g_nets[nid];
                ni->id = nid;

                int qh = 0, qt = 0;
                g_net_map[l][y][x] = (unsigned short)nid;
                g_bfs_q[qt++] = (unsigned short)((l << 11) | (y << 6) | x);

                while (qh < qt) {
                    unsigned short cur = g_bfs_q[qh++];
                    int cl = (cur >> 11) & 1;
                    int cy = (cur >> 6) & 31;
                    int cx = cur & 63;

                    /* Same-layer copper neighbors */
                    unsigned char mask = b->cu[cl][cy][cx];
                    for (int d = 0; d < 8; ++d) {
                        if (!(mask & (1u << d))) continue;
                        int nx = cx + g_dx[d];
                        int ny = cy + g_dy[d];
                        if (!grid_in_bounds(nx, ny)) continue;
                        if (g_net_map[cl][ny][nx] == 0) {
                            g_net_map[cl][ny][nx] = (unsigned short)nid;
                            g_bfs_q[qt++] = (unsigned short)((cl << 11) | (ny << 6) | nx);
                        }
                    }

                    /* Vertical Top<->Bottom bridge through Via or Through-Hole Pad */
                    if (b->via[cy][cx] || g_cell_pad_mask[cy][cx] == 3u) {
                        int ol = cl ^ 1;
                        if (g_net_map[ol][cy][cx] == 0) {
                            g_net_map[ol][cy][cx] = (unsigned short)nid;
                            g_bfs_q[qt++] = (unsigned short)((ol << 11) | (cy << 6) | cx);
                        }
                    }
                }
            }
        }
    }

    /* 4. Aggregate Net statistics, semantic names, floating pads & power shorts */
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (b->via[y][x]) {
                int nid = g_net_map[LAYER_TOP][y][x];
                if (nid > 0 && nid <= g_net_count) g_nets[nid].via_count++;
            }
            for (int l = 0; l < 2; ++l) {
                int nid = g_net_map[l][y][x];
                if (nid <= 0 || nid > g_net_count) continue;
                unsigned char m = b->cu[l][y][x];
                for (int k = 0; k < 4; ++k) {
                    if (m & (1u << canon_dirs[k])) {
                        if (l == LAYER_TOP) g_nets[nid].seg_top++;
                        else g_nets[nid].seg_bot++;
                    }
                }
            }
            int ci = g_cell_comp[y][x];
            int pi = g_cell_pin[y][x];
            if (ci >= 0 && pi >= 0) {
                int nid = g_net_map[LAYER_TOP][y][x];
                if (nid == 0) nid = g_net_map[LAYER_BOT][y][x];
                if (nid > 0 && nid <= g_net_count) {
                    struct NetInfo *ni = &g_nets[nid];
                    ni->pad_count++;
                    const char *pn = comp_pin_name(&b->comps[ci], pi);
                    if (vu_strcmp(pn, "VCC") == 0) ni->has_vcc = 1;
                    if (vu_strcmp(pn, "GND") == 0) ni->has_gnd = 1;
                    /* Priority semantic naming */
                    if (vu_strcmp(pn, "VCC") == 0) ag_scpy(ni->name, "VCC", 12);
                    else if (vu_strcmp(pn, "GND") == 0 && !ni->has_vcc) ag_scpy(ni->name, "GND", 12);
                    else if (!ni->name[0] && pn[0] && pn[0] != '+' && pn[0] != '-') {
                        if (vu_strcmp(pn, "A+") == 0) ag_scpy(ni->name, "LED+", 12);
                        else ag_scpy(ni->name, pn, 12);
                    }
                }
            }
        }
    }

    for (int nid = 1; nid <= g_net_count; ++nid) {
        struct NetInfo *ni = &g_nets[nid];
        if (!ni->name[0]) {
            ag_scpy(ni->name, "NET_", 12);
            str_cat_int(ni->name, 12, nid);
        }
        int has_cu = (ni->seg_top + ni->seg_bot) > 0;
        if (ni->pad_count >= 2 || has_cu) {
            g_drc.n_active_nets++;
        } else if (ni->pad_count == 1) {
            g_drc.warn_unconn++;
            /* Locate the floating pad for DRC marker */
            for (int y = 0; y < GRID_H; ++y) {
                for (int x = 0; x < GRID_W; ++x) {
                    if (g_cell_comp[y][x] >= 0 &&
                        (g_net_map[LAYER_TOP][y][x] == nid || g_net_map[LAYER_BOT][y][x] == nid)) {
                        drc_push_mark(&g_drc, x, y, 1, "Unconnected pad");
                    }
                }
            }
        }
        if (ni->has_vcc && ni->has_gnd) {
            g_drc.err_short++;
            ag_scpy(ni->name, "VCC!GND", 12);
            for (int y = 0; y < GRID_H; ++y) {
                for (int x = 0; x < GRID_W; ++x) {
                    if (g_cell_comp[y][x] >= 0 && g_net_map[LAYER_TOP][y][x] == nid) {
                        drc_push_mark(&g_drc, x, y, 2, "VCC-to-GND SHORT!");
                        break;
                    }
                }
            }
        }
    }

    /* Validate selected net still exists */
    if (g_sel_net > g_net_count) g_sel_net = 0;

    /* Pick top 4 largest active nets for Right Inspector quick-highlight list */
    g_net_list_cnt = 0;
    int used[MAX_NETS];
    vu_memset(used, 0, sizeof(used));
    for (int slot = 0; slot < 4; ++slot) {
        int best = 0, best_score = -1;
        for (int nid = 1; nid <= g_net_count; ++nid) {
            if (used[nid]) continue;
            struct NetInfo *ni = &g_nets[nid];
            if (ni->pad_count < 2 && (ni->seg_top + ni->seg_bot) == 0) continue;
            int score = ni->pad_count * 100 + ni->seg_top + ni->seg_bot;
            if (ni->has_vcc) score += 2000;
            if (ni->has_gnd) score += 1500;
            if (score > best_score) {
                best_score = score;
                best = nid;
            }
        }
        if (best > 0) {
            used[best] = 1;
            g_net_list_ids[g_net_list_cnt++] = best;
        }
    }
}

/* Query net id at a grid cell respecting active layer visibility */
static int pcb_net_at(int gx, int gy) {
    if (!grid_in_bounds(gx, gy)) return 0;
    if (g_layer_view == VIEW_TOP) return g_net_map[LAYER_TOP][gy][gx];
    if (g_layer_view == VIEW_BOT) return g_net_map[LAYER_BOT][gy][gx];
    int n = g_net_map[LAYER_TOP][gy][gx];
    return n ? n : g_net_map[LAYER_BOT][gy][gx];
}

/* =========================================================================
 * .pcb Save / Load Serialization & .net Netlist Export
 * ========================================================================= */

static int serialize_pcb(const struct PcbBoard *b, char *out, int cap) {
    if (!b || !out || cap < 64) return -1;
    out[0] = 0;
    str_cat(out, cap, "VIBEPCB 1\n");
    str_cat(out, cap, "TITLE ");
    str_cat(out, cap, b->title[0] ? b->title : "VibePCB Board");
    str_cat_ch(out, cap, '\n');
    str_cat(out, cap, "MASK ");
    str_cat_int(out, cap, b->mask_color);
    str_cat_ch(out, cap, '\n');

    for (int i = 0; i < b->n_comps; ++i) {
        const struct Component *c = &b->comps[i];
        str_cat(out, cap, "COMP ");
        str_cat_int(out, cap, c->type);
        str_cat_ch(out, cap, ' ');
        str_cat_int(out, cap, c->gx);
        str_cat_ch(out, cap, ' ');
        str_cat_int(out, cap, c->gy);
        str_cat_ch(out, cap, ' ');
        str_cat_int(out, cap, c->rot);
        str_cat_ch(out, cap, ' ');
        str_cat(out, cap, c->ref[0] ? c->ref : "X1");
        str_cat_ch(out, cap, ' ');
        str_cat(out, cap, c->val[0] ? c->val : "VAL");
        str_cat_ch(out, cap, '\n');
    }

    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            if (b->via[y][x]) {
                str_cat(out, cap, "VIA ");
                str_cat_int(out, cap, x);
                str_cat_ch(out, cap, ' ');
                str_cat_int(out, cap, y);
                str_cat_ch(out, cap, '\n');
            }
        }
    }

    /* Emit maximal collinear runs in canonical directions (100% bit-exact lossless) */
    static const int cdirs[4] = { DIR_E, DIR_S, DIR_SE, DIR_SW };
    for (int l = 0; l < 2; ++l) {
        for (int k = 0; k < 4; ++k) {
            int d = cdirs[k];
            int opp = g_opp[d];
            for (int y = 0; y < GRID_H; ++y) {
                for (int x = 0; x < GRID_W; ++x) {
                    if (!(b->cu[l][y][x] & (1u << d))) continue;
                    if (b->cu[l][y][x] & (1u << opp)) continue;
                    int ex = x, ey = y;
                    while (b->cu[l][ey][ex] & (1u << d)) {
                        int nx = ex + g_dx[d];
                        int ny = ey + g_dy[d];
                        if (!grid_in_bounds(nx, ny)) break;
                        ex = nx;
                        ey = ny;
                    }
                    str_cat(out, cap, "SEG ");
                    str_cat_int(out, cap, l);
                    str_cat_ch(out, cap, ' ');
                    str_cat_int(out, cap, x);
                    str_cat_ch(out, cap, ' ');
                    str_cat_int(out, cap, y);
                    str_cat_ch(out, cap, ' ');
                    str_cat_int(out, cap, ex);
                    str_cat_ch(out, cap, ' ');
                    str_cat_int(out, cap, ey);
                    str_cat_ch(out, cap, '\n');
                }
            }
        }
    }

    str_cat(out, cap, "END\n");
    return ag_slen(out);
}

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

static int next_int(const char **pp, int *out) {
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
    *out = neg ? -v : v;
    *pp = p;
    return 1;
}

static int next_word(const char **pp, char *out, int cap) {
    const char *p = skip_ws(*pp);
    if (!*p) return 0;
    int i = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        if (i < cap - 1) out[i++] = *p;
        ++p;
    }
    out[i] = 0;
    *pp = p;
    return i > 0;
}

static int parse_pcb(const char *src, struct PcbBoard *out) {
    if (!src || !out) return 0;
    struct PcbBoard tmp;
    pcb_clear(&tmp, "Loaded PCB");
    int saw_hdr = 0;

    const char *p = src;
    while (*p) {
        char line[128];
        int li = 0;
        while (*p && *p != '\n' && *p != '\r') {
            if (li < (int)sizeof(line) - 1) line[li++] = *p;
            ++p;
        }
        line[li] = 0;
        while (*p == '\n' || *p == '\r') ++p;

        const char *q = skip_ws(line);
        if (*q == 0 || *q == '#') continue;

        if (vu_strncmp(q, "VIBEPCB ", 8) == 0) {
            saw_hdr = 1;
            continue;
        }
        if (vu_strncmp(q, "TITLE ", 6) == 0) {
            ag_scpy(tmp.title, skip_ws(q + 6), TITLE_MAX);
            continue;
        }
        if (vu_strncmp(q, "MASK ", 5) == 0) {
            const char *r = q + 5;
            int m = 0;
            if (next_int(&r, &m) && m >= 0 && m < MASK_COUNT) tmp.mask_color = m;
            continue;
        }
        if (vu_strncmp(q, "COMP ", 5) == 0) {
            const char *r = q + 5;
            int type = 0, gx = 0, gy = 0, rot = 0;
            char ref[8], val[12];
            if (!next_int(&r, &type) || !next_int(&r, &gx) ||
                !next_int(&r, &gy) || !next_int(&r, &rot)) return 0;
            if (!next_word(&r, ref, (int)sizeof(ref))) ag_scpy(ref, "X1", (int)sizeof(ref));
            if (!next_word(&r, val, (int)sizeof(val))) ag_scpy(val, "VAL", (int)sizeof(val));
            if (pcb_add_comp(&tmp, type, gx, gy, rot, ref, val) < 0) return 0;
            continue;
        }
        if (vu_strncmp(q, "VIA ", 4) == 0) {
            const char *r = q + 4;
            int gx = 0, gy = 0;
            if (!next_int(&r, &gx) || !next_int(&r, &gy)) return 0;
            pcb_set_via(&tmp, gx, gy, 1);
            continue;
        }
        if (vu_strncmp(q, "SEG ", 4) == 0) {
            const char *r = q + 4;
            int l = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;
            if (!next_int(&r, &l) || !next_int(&r, &x0) || !next_int(&r, &y0) ||
                !next_int(&r, &x1) || !next_int(&r, &y1)) return 0;
            pcb_add_line(&tmp, l, x0, y0, x1, y1);
            continue;
        }
        if (vu_strcmp(q, "END") == 0) {
            break;
        }
    }

    if (!saw_hdr) return 0;
    vu_memcpy(out, &tmp, sizeof(*out));
    return 1;
}

static int serialize_netlist(const struct PcbBoard *b, char *out, int cap) {
    if (!b || !out || cap < 128) return -1;
    int drc_err = g_drc.err_short + g_drc.err_overlap + g_drc.err_edge;
    int drc_warn = g_drc.warn_unconn + g_drc.warn_via;
    out[0] = 0;
    str_cat(out, cap, "# VibePCB Netlist Export v1\n");
    str_cat(out, cap, "# Board: ");
    str_cat(out, cap, b->title);
    str_cat(out, cap, " (4.0\" x 2.4\" FR-4 2-Layer)\n");
    str_cat(out, cap, "# Mask: ");
    str_cat(out, cap, g_masks[b->mask_color].name);
    str_cat(out, cap, " | DRC: ");
    str_cat(out, cap, (drc_err == 0 && drc_warn == 0) ? "PASS" : (drc_err ? "FAIL" : "WARN"));
    str_cat(out, cap, " (");
    str_cat_int(out, cap, drc_err);
    str_cat(out, cap, " err, ");
    str_cat_int(out, cap, drc_warn);
    str_cat(out, cap, " warn)\n\nBOM:\n");

    for (int i = 0; i < b->n_comps; ++i) {
        const struct Component *c = &b->comps[i];
        str_cat(out, cap, "  ");
        str_cat(out, cap, c->ref);
        str_cat(out, cap, "\t");
        str_cat(out, cap, g_comp_type_names[c->type]);
        str_cat(out, cap, "\t");
        str_cat(out, cap, c->val);
        str_cat(out, cap, "\t@(");
        str_cat_tenths(out, cap, c->gx);
        str_cat(out, cap, "\",");
        str_cat_tenths(out, cap, c->gy);
        str_cat(out, cap, "\")\n");
    }

    str_cat(out, cap, "\nNETS:\n");
    for (int nid = 1; nid <= g_net_count; ++nid) {
        const struct NetInfo *ni = &g_nets[nid];
        if (ni->pad_count < 2 && (ni->seg_top + ni->seg_bot) == 0) continue;
        str_cat(out, cap, "  NET ");
        str_cat_int(out, cap, nid);
        str_cat_ch(out, cap, ' ');
        str_cat(out, cap, ni->name);
        str_cat(out, cap, " [");
        if (ni->seg_top && ni->seg_bot) str_cat(out, cap, "F.Cu+B.Cu");
        else if (ni->seg_top) str_cat(out, cap, "F.Cu");
        else if (ni->seg_bot) str_cat(out, cap, "B.Cu");
        else str_cat(out, cap, "PAD");
        if (ni->via_count > 0) {
            str_cat(out, cap, ",");
            str_cat_int(out, cap, ni->via_count);
            str_cat(out, cap, "via");
        }
        str_cat(out, cap, "]:");

        for (int ci = 0; ci < b->n_comps; ++ci) {
            const struct Component *c = &b->comps[ci];
            struct PadCoord pins[MAX_PINS];
            int np = comp_get_pins(c->type, c->gx, c->gy, c->rot, pins);
            for (int pi = 0; pi < np; ++pi) {
                int gx = pins[pi].gx, gy = pins[pi].gy;
                if (!grid_in_bounds(gx, gy)) continue;
                int pnet = g_net_map[LAYER_TOP][gy][gx];
                if (!pnet) pnet = g_net_map[LAYER_BOT][gy][gx];
                if (pnet == nid) {
                    str_cat_ch(out, cap, ' ');
                    str_cat(out, cap, c->ref);
                    str_cat_ch(out, cap, '.');
                    str_cat_int(out, cap, pi + 1);
                    const char *pn = comp_pin_name(c, pi);
                    if (pn[0]) {
                        str_cat_ch(out, cap, '(');
                        str_cat(out, cap, pn);
                        str_cat_ch(out, cap, ')');
                    }
                }
            }
        }
        str_cat_ch(out, cap, '\n');
    }
    return ag_slen(out);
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

static int load_pcb_from_path(const char *path) {
    long n = vibe_read_file(path, g_pcb_io, (unsigned)(sizeof(g_pcb_io) - 1u));
    if (n <= 0) return 0;
    g_pcb_io[n] = 0;
    if (!parse_pcb(g_pcb_io, &g_pcb)) return 0;
    g_anchor_active = 0;
    g_sel_net = 0;
    pcb_analyze(&g_pcb);
    ag_scpy(g_last_pcb_path, path, (int)sizeof(g_last_pcb_path));
    return 1;
}

static void action_save_pcb(void) {
    int len = serialize_pcb(&g_pcb, g_pcb_io, (int)sizeof(g_pcb_io));
    if (len <= 0) { set_status("PCB serialize failed"); return; }
    char saved[72];
    long rc = save_file_unique("/home/user/board", ".pcb", g_pcb_io,
                               (unsigned)len, saved, (int)sizeof(saved));
    if (rc >= 0) {
        ag_scpy(g_last_pcb_path, saved, (int)sizeof(g_last_pcb_path));
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Saved ");
        str_cat(msg, (int)sizeof(msg), saved);
        set_status(msg);
    } else {
        set_status("Save failed (VibeFS error)");
    }
}

static void action_load_pcb(void) {
    const char *path = g_last_pcb_path[0] ? g_last_pcb_path : "/home/user/board.pcb";
    if (load_pcb_from_path(path)) {
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Loaded ");
        str_cat(msg, (int)sizeof(msg), path);
        set_status(msg);
    } else if (vu_strcmp(path, "/home/user/board.pcb") != 0 &&
               load_pcb_from_path("/home/user/board.pcb")) {
        set_status("Loaded /home/user/board.pcb");
    } else {
        set_status("No /home/user/board.pcb found (press S to save first)");
    }
}

static void action_export_netlist(void) {
    int len = serialize_netlist(&g_pcb, g_pcb_io, (int)sizeof(g_pcb_io));
    if (len <= 0) { set_status("Netlist export failed"); return; }
    char saved[72];
    long rc = save_file_unique("/home/user/board", ".net", g_pcb_io,
                               (unsigned)len, saved, (int)sizeof(saved));
    if (rc >= 0) {
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Exported netlist: ");
        str_cat(msg, (int)sizeof(msg), saved);
        set_status(msg);
    } else {
        set_status("Netlist export failed");
    }
}

/* =========================================================================
 * Custom Drawing Primitives (Translucent Copper, Pads, Vias, 3D Shading)
 * ========================================================================= */

/* Alpha-blended filled circle clipped to the 400x240 PCB surface */
static void pcb_fill_circle_a(int cx, int cy, int r, unsigned rgb, int alpha) {
    if (alpha <= 0) return;
    int r2 = r * r;
    int bx0 = BOARD_X, by0 = BOARD_Y;
    int bx1 = BOARD_X + BOARD_W - 1, by1 = BOARD_Y + BOARD_H - 1;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < by0 || y > by1) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, bx0);
        int x1 = ag_min(cx + dx, bx1);
        unsigned *row = ag_fb + y * AG_W;
        if (alpha >= 255) {
            for (int x = x0; x <= x1; ++x) row[x] = rgb & 0xffffffu;
        } else {
            for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, alpha);
        }
    }
}

/* Alpha-blended thick trace segment between pixel centers */
static void pcb_trace_seg_a(int x0, int y0, int x1, int y1, int rad,
                            unsigned rgb, int alpha) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    /* Stamp along center line, using crisp disk stamping */
    for (;;) {
        pcb_fill_circle_a(x0, y0, rad, rgb, alpha);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* Non-double-blending per-layer copper rasterizer using a fast scratch mask
 * so translucent F.Cu over B.Cu has uniform opacity with ZERO joint dark spots! */
static unsigned char g_layer_mask[BOARD_H][BOARD_W];

static void layer_mask_clear(void) {
    vu_memset(g_layer_mask, 0, sizeof(g_layer_mask));
}

static void layer_mask_disc(int lx, int ly, int r, unsigned char val) {
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = ly + dy;
        if ((unsigned)y >= (unsigned)BOARD_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(lx - dx, 0);
        int x1 = ag_min(lx + dx, BOARD_W - 1);
        unsigned char *row = g_layer_mask[y];
        for (int x = x0; x <= x1; ++x) {
            if (val > row[x]) row[x] = val;
        }
    }
}

static void layer_mask_seg(int x0, int y0, int x1, int y1, int r, unsigned char val) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        layer_mask_disc(x0, y0, r, val);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void draw_copper_layer_2d(int layer, unsigned col_main, unsigned col_hi, int alpha) {
    layer_mask_clear();
    static const int cdirs[4] = { DIR_E, DIR_S, DIR_SE, DIR_SW };

    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            unsigned char m = g_pcb.cu[layer][y][x];
            if (!m) continue;
            int px0 = x * CELL_PX + CELL_PX / 2;
            int py0 = y * CELL_PX + CELL_PX / 2;
            int is_sel = (g_sel_net > 0 && g_net_map[layer][y][x] == g_sel_net);
            unsigned char val = is_sel ? 2u : 1u;
            for (int k = 0; k < 4; ++k) {
                int d = cdirs[k];
                if (!(m & (1u << d))) continue;
                int nx = x + g_dx[d];
                int ny = y + g_dy[d];
                if (!grid_in_bounds(nx, ny)) continue;
                int px1 = nx * CELL_PX + CELL_PX / 2;
                int py1 = ny * CELL_PX + CELL_PX / 2;
                layer_mask_seg(px0, py0, px1, py1, 2, val);
            }
        }
    }

    for (int y = 0; y < BOARD_H; ++y) {
        const unsigned char *mr = g_layer_mask[y];
        unsigned *fb_row = ag_fb + (BOARD_Y + y) * AG_W + BOARD_X;
        for (int x = 0; x < BOARD_W; ++x) {
            unsigned char v = mr[x];
            if (!v) continue;
            if (v == 2u) {
                fb_row[x] = ag_blend(fb_row[x], COL_NET_HI, 225);
            } else {
                /* Subtle bright center highlight where all 4 neighbors are copper */
                int inner = (x > 0 && x + 1 < BOARD_W && y > 0 && y + 1 < BOARD_H &&
                             mr[x - 1] && mr[x + 1] &&
                             g_layer_mask[y - 1][x] && g_layer_mask[y + 1][x]);
                unsigned c = inner ? col_hi : col_main;
                fb_row[x] = ag_blend(fb_row[x], c, alpha);
            }
        }
    }
}

static void draw_copper_layer_3d(int layer, const struct MaskTheme *mt) {
    layer_mask_clear();
    static const int cdirs[4] = { DIR_E, DIR_S, DIR_SE, DIR_SW };
    for (int y = 0; y < GRID_H; ++y) {
        for (int x = 0; x < GRID_W; ++x) {
            unsigned char m = g_pcb.cu[layer][y][x];
            if (!m) continue;
            int px0 = x * CELL_PX + CELL_PX / 2;
            int py0 = y * CELL_PX + CELL_PX / 2;
            int is_sel = (g_sel_net > 0 && g_net_map[layer][y][x] == g_sel_net);
            unsigned char val = is_sel ? 2u : 1u;
            for (int k = 0; k < 4; ++k) {
                int d = cdirs[k];
                if (!(m & (1u << d))) continue;
                int nx = x + g_dx[d];
                int ny = y + g_dy[d];
                if (!grid_in_bounds(nx, ny)) continue;
                layer_mask_seg(px0, py0, nx * CELL_PX + CELL_PX / 2,
                               ny * CELL_PX + CELL_PX / 2, 2, val);
            }
        }
    }

    for (int y = 0; y < BOARD_H; ++y) {
        const unsigned char *mr = g_layer_mask[y];
        unsigned *fb_row = ag_fb + (BOARD_Y + y) * AG_W + BOARD_X;
        for (int x = 0; x < BOARD_W; ++x) {
            unsigned char v = mr[x];
            if (!v) continue;
            if (v == 2u) {
                fb_row[x] = ag_blend(fb_row[x], COL_NET_HI, 175);
            } else if (layer == LAYER_BOT) {
                /* Faint copper trace visible through translucent FR-4 core */
                fb_row[x] = ag_blend(fb_row[x], mt->cu3d_bot, 95);
            } else {
                /* Raised embossed copper trace underneath glossy solder mask */
                int top_edge = (y > 0 && !g_layer_mask[y - 1][x]) ||
                               (x > 0 && !mr[x - 1]);
                int bot_edge = (y + 1 < BOARD_H && !g_layer_mask[y + 1][x]) ||
                               (x + 1 < BOARD_W && !mr[x + 1]);
                if (top_edge) fb_row[x] = ag_blend(fb_row[x], mt->cu3d_hi, 210);
                else if (bot_edge) fb_row[x] = ag_blend(fb_row[x], 0x05100au, 120);
                else fb_row[x] = ag_blend(fb_row[x], mt->cu3d_top, 210);
            }
        }
    }
}

static void draw_gold_via(int gx, int gy, int highlight) {
    int cx = grid_to_px_x(gx);
    int cy = grid_to_px_y(gy);
    if (highlight) ag_fill_circle(cx, cy, 5, COL_NET_HI);
    ag_fill_circle(cx, cy, 4, COL_GOLD_LO);
    ag_fill_circle(cx, cy, 3, COL_GOLD);
    ag_px(cx - 2, cy - 2, COL_GOLD_HI);
    ag_px(cx - 1, cy - 2, COL_GOLD_HI);
    ag_px(cx - 2, cy - 1, COL_GOLD_HI);
    ag_fill_circle(cx, cy, 1, COL_DRILL);
}

static void draw_gold_pad(int gx, int gy, int is_pin1, int is_smd, int rot, int highlight) {
    int cx = grid_to_px_x(gx);
    int cy = grid_to_px_y(gy);
    if (is_smd) {
        int pw = rot ? 8 : 5;
        int ph = rot ? 5 : 8;
        if (highlight) ag_rect(cx - pw / 2 - 1, cy - ph / 2 - 1, pw + 2, ph + 2, COL_NET_HI);
        ag_rect(cx - pw / 2, cy - ph / 2, pw, ph, COL_GOLD_LO);
        ag_rect(cx - pw / 2 + 1, cy - ph / 2 + 1, pw - 2, ph - 2, COL_GOLD);
        ag_rect(cx - pw / 2 + 1, cy - ph / 2 + 1, pw - 2, 1, COL_GOLD_HI);
        return;
    }
    if (is_pin1) {
        if (highlight) ag_rect(cx - 5, cy - 5, 11, 11, COL_NET_HI);
        ag_rect(cx - 4, cy - 4, 9, 9, COL_GOLD_LO);
        ag_rect(cx - 3, cy - 3, 7, 7, COL_GOLD);
        ag_rect(cx - 3, cy - 3, 7, 1, COL_GOLD_HI);
        ag_rect(cx - 3, cy - 3, 1, 7, COL_GOLD_HI);
        ag_rect(cx - 1, cy - 1, 3, 3, COL_DRILL);
    } else {
        if (highlight) ag_fill_circle(cx, cy, 5, COL_NET_HI);
        ag_fill_circle(cx, cy, 4, COL_GOLD_LO);
        ag_fill_circle(cx, cy, 3, COL_GOLD);
        ag_px(cx - 2, cy - 2, COL_GOLD_HI);
        ag_px(cx - 1, cy - 2, COL_GOLD_HI);
        ag_px(cx - 2, cy - 1, COL_GOLD_HI);
        ag_fill_circle(cx, cy, 1, COL_DRILL);
    }
}

static void draw_mounting_holes(int view_3d) {
    for (int i = 0; i < 4; ++i) {
        int cx = grid_to_px_x(g_mhole_x[i]);
        int cy = grid_to_px_y(g_mhole_y[i]);
        if (g_show_silk && !view_3d) {
            ag_circle(cx, cy, 10, ag_blend(COL_SILK, g_masks[g_pcb.mask_color].bg2d, 100));
        }
        /* ENIG gold mounting ring with chamfer highlight */
        ag_fill_circle(cx, cy, 8, COL_GOLD_LO);
        ag_fill_circle(cx, cy, 7, COL_GOLD);
        ag_circle(cx - 1, cy - 1, 6, COL_GOLD_HI);
        ag_fill_circle(cx, cy, 5, COL_GOLD);
        /* Drilled mounting screw hole */
        ag_fill_circle(cx, cy, 4, COL_DRILL);
        ag_circle(cx, cy, 4, 0x3b2c0au);
    }
}

/* =========================================================================
 * Component Silkscreen (2D EDA) & Realistic 3D Body Rendering
 * ========================================================================= */

static void draw_comp_silkscreen(const struct Component *c) {
    int x0 = grid_to_px_x(c->gx);
    int y0 = grid_to_px_y(c->gy);
    int bw, bh;
    comp_bounds(c->type, c->rot, &bw, &bh);
    int x1 = grid_to_px_x(c->gx + bw - 1);
    int y1 = grid_to_px_y(c->gy + bh - 1);
    int mx = (x0 + x1) / 2;
    int my = (y0 + y1) / 2;

    switch (c->type) {
    case COMP_DIP8:
    case COMP_DIP16:
        if (!c->rot) {
            int bx = x0 - 4, by = y0 + 5, w = (x1 - x0) + 9, h = (y1 - y0) - 9;
            ag_frame(bx, by, w, h, COL_SILK);
            /* Pin-1 semicircular notch on left edge */
            ag_rect(bx, my - 3, 2, 7, g_masks[g_pcb.mask_color].bg2d);
            ag_circle(bx + 1, my, 3, COL_SILK);
            ag_fill_circle(bx + 4, by + h - 4, 1, COL_SILK);
            ag_text_clip(bx + 6, my - 3, w - 8, c->val, COL_SILK);
            ag_text(bx, y0 - 12, c->ref, COL_SILK);
        } else {
            int bx = x0 + 5, by = y0 - 4, w = (x1 - x0) - 9, h = (y1 - y0) + 9;
            ag_frame(bx, by, w, h, COL_SILK);
            ag_rect(mx - 3, by, 7, 2, g_masks[g_pcb.mask_color].bg2d);
            ag_circle(mx, by + 1, 3, COL_SILK);
            ag_fill_circle(bx + 4, by + 4, 1, COL_SILK);
            ag_text(bx + w + 3, by + 2, c->ref, COL_SILK);
        }
        break;

    case COMP_SOIC8:
        if (!c->rot) {
            int bx = x0 - 3, by = y0 + 5, w = (x1 - x0) + 7, h = (y1 - y0) - 9;
            ag_frame(bx, by, w, h, COL_SILK);
            ag_fill_circle(bx + 3, by + h - 3, 1, COL_SILK);
            ag_text(bx, y0 - 11, c->ref, COL_SILK);
        } else {
            int bx = x0 + 5, by = y0 - 3, w = (x1 - x0) - 9, h = (y1 - y0) + 7;
            ag_frame(bx, by, w, h, COL_SILK);
            ag_fill_circle(bx + 3, by + 3, 1, COL_SILK);
            ag_text(bx + w + 3, by, c->ref, COL_SILK);
        }
        break;

    case COMP_RES:
        if (!c->rot) {
            ag_line(x0 + 5, y0, x0 + 9, y0, COL_SILK);
            ag_line(x1 - 9, y0, x1 - 5, y0, COL_SILK);
            ag_frame(x0 + 9, y0 - 4, (x1 - x0) - 18, 9, COL_SILK);
            ag_text(x0 + 9, y0 - 12, c->ref, COL_SILK);
            ag_text(x0 + 23, y0 - 12, c->val, ag_blend(COL_SILK, AG_MUTED, 90));
        } else {
            ag_line(x0, y0 + 5, x0, y0 + 9, COL_SILK);
            ag_line(x0, y1 - 9, x0, y1 - 5, COL_SILK);
            ag_frame(x0 - 4, y0 + 9, 9, (y1 - y0) - 18, COL_SILK);
            ag_text(x0 + 7, my - 3, c->ref, COL_SILK);
        }
        break;

    case COMP_CAP:
        if (!c->rot) {
            ag_line(x0 + 5, y0, mx - 2, y0, COL_SILK);
            ag_line(mx + 2, y0, x1 - 5, y0, COL_SILK);
            ag_rect(mx - 2, y0 - 5, 1, 11, COL_SILK);
            ag_rect(mx + 2, y0 - 5, 1, 11, COL_SILK);
            ag_text(x0 + 5, y0 - 12, c->ref, COL_SILK);
        } else {
            ag_line(x0, y0 + 5, x0, my - 2, COL_SILK);
            ag_line(x0, my + 2, x0, y1 - 5, COL_SILK);
            ag_rect(x0 - 5, my - 2, 11, 1, COL_SILK);
            ag_rect(x0 - 5, my + 2, 11, 1, COL_SILK);
            /* Small '+' polarity mark near Pin 1 */
            ag_line(x0 - 7, y0 - 2, x0 - 7, y0 + 2, COL_SILK);
            ag_line(x0 - 9, y0, x0 - 5, y0, COL_SILK);
            ag_text(x0 + 7, my - 7, c->ref, COL_SILK);
            ag_text(x0 + 7, my + 2, c->val, ag_blend(COL_SILK, AG_MUTED, 90));
        }
        break;

    case COMP_LED:
        ag_circle(mx, my, 8, COL_SILK);
        /* Flat cathode side indicator */
        if (!c->rot) {
            ag_rect(mx + 6, my - 5, 2, 11, COL_SILK);
            ag_text(mx - 6, my - 16, c->ref, COL_SILK);
        } else {
            ag_rect(mx - 5, my + 6, 11, 2, COL_SILK);
            ag_line(x0 - 8, y0 - 2, x0 - 8, y0 + 2, COL_SILK);
            ag_line(x0 - 10, y0, x0 - 6, y0, COL_SILK);
            ag_text(mx + 10, my - 7, c->ref, COL_SILK);
            ag_text(mx + 10, my + 2, c->val, 0xfca5a5u);
        }
        break;

    case COMP_HDR4:
        ag_frame(x0 - 5, y0 - 5, (x1 - x0) + 11, (y1 - y0) + 11, COL_SILK);
        if (c->rot) {
            ag_text(x0 - 5, y0 - 13, c->ref, COL_SILK);
            if (vu_strcmp(c->val, "PWR/IO") == 0) {
                static const char *const hl[4] = { "VCC", "OUT", "TRG", "GND" };
                for (int i = 0; i < 4; ++i) {
                    ag_text(x0 - 25, y0 + i * CELL_PX - 3, hl[i], COL_SILK);
                }
            }
        } else {
            ag_text(x0 - 5, y0 - 13, c->ref, COL_SILK);
        }
        break;

    default:
        break;
    }
}

static void draw_comp_3d_body(const struct Component *c) {
    int x0 = grid_to_px_x(c->gx);
    int y0 = grid_to_px_y(c->gy);
    int bw, bh;
    comp_bounds(c->type, c->rot, &bw, &bh);
    int x1 = grid_to_px_x(c->gx + bw - 1);
    int y1 = grid_to_px_y(c->gy + bh - 1);
    int mx = (x0 + x1) / 2;
    int my = (y0 + y1) / 2;

    switch (c->type) {
    case COMP_DIP8:
    case COMP_DIP16: {
        int bx = c->rot ? (x0 + 4) : (x0 - 4);
        int by = c->rot ? (y0 - 4) : (y0 + 4);
        int w  = c->rot ? ((x1 - x0) - 7) : ((x1 - x0) + 9);
        int h  = c->rot ? ((y1 - y0) + 9) : ((y1 - y0) - 7);
        /* Cast drop shadow */
        ag_rect_a(bx + 3, by + 3, w, h, 0x000000u, 115);
        /* Shiny metallic tinned IC pins connecting pads to epoxy body */
        struct PadCoord pins[MAX_PINS];
        int np = comp_get_pins(c->type, c->gx, c->gy, c->rot, pins);
        for (int i = 0; i < np; ++i) {
            int px = grid_to_px_x(pins[i].gx);
            int py = grid_to_px_y(pins[i].gy);
            if (!c->rot) ag_rect(px - 1, ag_min(py, my), 3, ag_abs(my - py), 0xcbd5e1u);
            else ag_rect(ag_min(px, mx), py - 1, ag_abs(mx - px), 3, 0xcbd5e1u);
        }
        /* Matte black epoxy IC package with bevel highlight */
        ag_rect(bx, by, w, h, 0x1b2029u);
        ag_rect(bx, by, w, 2, 0x333c4cu);
        ag_rect(bx, by, 2, h, 0x2b3342u);
        ag_rect(bx, by + h - 2, w, 2, 0x0e1117u);
        ag_rect(bx + w - 2, by, 2, h, 0x12161eu);
        /* Moulded notch & Pin 1 dimple */
        if (!c->rot) {
            ag_fill_circle(bx + 1, my, 3, 0x0d1016u);
            ag_fill_circle(bx + 5, by + h - 5, 2, 0x2e3747u);
            ag_text_clip(bx + 6, my - 3, w - 8, c->val, 0x94a3b8u);
        } else {
            ag_fill_circle(mx, by + 1, 3, 0x0d1016u);
            ag_fill_circle(bx + 5, by + 5, 2, 0x2e3747u);
        }
        break;
    }

    case COMP_SOIC8: {
        int bx = c->rot ? (x0 + 4) : (x0 - 2);
        int by = c->rot ? (y0 - 2) : (y0 + 4);
        int w  = c->rot ? ((x1 - x0) - 7) : ((x1 - x0) + 5);
        int h  = c->rot ? ((y1 - y0) + 5) : ((y1 - y0) - 7);
        ag_rect_a(bx + 2, by + 2, w, h, 0x000000u, 100);
        ag_rect(bx, by, w, h, 0x181c24u);
        ag_rect(bx, by, w, 1, 0x3a4354u);
        ag_fill_circle(bx + 3, by + h - 3, 1, 0x94a3b8u);
        break;
    }

    case COMP_RES: {
        /* Realistic axial resistor with silver leads and color-code bands */
        unsigned b1 = 0x92400eu, b2 = 0x111827u, b3 = 0xf97316u; /* 10K: Brn-Blk-Org */
        if (vu_strcmp(c->val, "47K") == 0) { b1 = 0xfacc15u; b2 = 0x7e22ceu; b3 = 0xf97316u; }
        else if (vu_strcmp(c->val, "330R") == 0) { b1 = 0xf97316u; b2 = 0xf97316u; b3 = 0x92400eu; }
        if (!c->rot) {
            ag_rect_a(x0 + 9, y0 - 2, (x1 - x0) - 16, 9, 0x000000u, 105);
            ag_rect(x0 + 2, y0 - 1, (x1 - x0) - 4, 2, 0xcbd5e1u);
            int rx = x0 + 8, rw = (x1 - x0) - 16;
            ag_rect(rx, y0 - 4, rw, 9, 0xd4a373u);
            ag_rect(rx, y0 - 4, rw, 2, 0xedd0aau);
            ag_rect(rx, y0 + 3, rw, 2, 0x9c6e44u);
            ag_rect(rx + 4,  y0 - 4, 2, 9, b1);
            ag_rect(rx + 8,  y0 - 4, 2, 9, b2);
            ag_rect(rx + 12, y0 - 4, 2, 9, b3);
            ag_rect(rx + rw - 5, y0 - 4, 2, 9, COL_GOLD);
        } else {
            ag_rect_a(x0 - 2, y0 + 9, 9, (y1 - y0) - 16, 0x000000u, 105);
            ag_rect(x0 - 1, y0 + 2, 2, (y1 - y0) - 4, 0xcbd5e1u);
            int ry = y0 + 8, rh = (y1 - y0) - 16;
            ag_rect(x0 - 4, ry, 9, rh, 0xd4a373u);
            ag_rect(x0 - 4, ry, 2, rh, 0xedd0aau);
            ag_rect(x0 + 3, ry, 2, rh, 0x9c6e44u);
            ag_rect(x0 - 4, ry + 4, 9, 2, b1);
            ag_rect(x0 - 4, ry + 8, 9, 2, b2);
            ag_rect(x0 - 4, ry + 12, 9, 2, b3);
            ag_rect(x0 - 4, ry + rh - 5, 9, 2, COL_GOLD);
        }
        break;
    }

    case COMP_CAP: {
        int is_elec = (vu_strcmp(c->val, "10uF") == 0);
        if (is_elec) {
            /* Cylindrical aluminum electrolytic capacitor */
            pcb_fill_circle_a(mx + 2, my + 2, 8, 0x000000u, 115);
            ag_fill_circle(mx, my, 8, 0x1e3a8au);
            ag_fill_circle(mx, my, 6, 0xdbeafeu);
            ag_line(mx - 4, my, mx + 4, my, 0x94a3b8u);
            ag_line(mx, my - 4, mx, my + 4, 0x94a3b8u);
            ag_rect(mx - 3, my + 5, 7, 2, 0xe2e8f0u); /* cathode stripe */
        } else {
            /* Yellow ceramic monolithic decoupling capacitor */
            if (!c->rot) {
                ag_rect_a(mx - 6, my - 3, 14, 9, 0x000000u, 100);
                ag_rect(x0 + 2, y0 - 1, (x1 - x0) - 4, 2, 0xcbd5e1u);
                ag_rect(mx - 7, my - 4, 14, 8, 0xeab308u);
                ag_rect(mx - 7, my - 4, 14, 2, 0xfef08au);
            } else {
                ag_rect_a(mx - 3, my - 6, 9, 14, 0x000000u, 100);
                ag_rect(x0 - 1, y0 + 2, 2, (y1 - y0) - 4, 0xcbd5e1u);
                ag_rect(mx - 4, my - 7, 8, 14, 0xeab308u);
                ag_rect(mx - 4, my - 7, 2, 14, 0xfef08au);
            }
        }
        break;
    }

    case COMP_LED:
        /* Translucent crimson glowing 5mm LED dome with specular highlight */
        pcb_fill_circle_a(mx, my, 12, 0xef4444u, 55);
        pcb_fill_circle_a(mx + 2, my + 2, 7, 0x000000u, 115);
        ag_fill_circle(mx, my, 7, 0x991b1bu);
        ag_fill_circle(mx, my, 6, 0xdc2626u);
        ag_fill_circle(mx - 1, my - 1, 4, 0xef4444u);
        ag_fill_circle(mx - 2, my - 2, 2, 0xfca5a5u);
        ag_px(mx - 2, my - 2, 0xffffffu);
        break;

    case COMP_HDR4: {
        int bx = x0 - 4, by = y0 - 4;
        int w = (x1 - x0) + 9, h = (y1 - y0) + 9;
        ag_rect_a(bx + 2, by + 2, w, h, 0x000000u, 120);
        ag_rect(bx, by, w, h, 0x161a22u);
        ag_frame(bx, by, w, h, 0x333c4cu);
        for (int i = 0; i < 4; ++i) {
            int px = x0 + (c->rot ? 0 : i * CELL_PX);
            int py = y0 + (c->rot ? i * CELL_PX : 0);
            ag_rect(px - 2, py - 2, 5, 5, COL_GOLD_LO);
            ag_rect(px - 1, py - 1, 3, 3, COL_GOLD_HI);
        }
        break;
    }

    default:
        break;
    }
}

/* =========================================================================
 * PCB Viewport Rendering (Rulers, Board, Copper, Pads, Silk, Ghost, DRC)
 * ========================================================================= */

static void draw_rulers(void) {
    /* Top Horizontal Ruler (0.0" .. 4.0") */
    ag_rect(BOARD_X, 26, BOARD_W, 18, 0x121824u);
    ag_rect(BOARD_X, 43, BOARD_W, 1, AG_BORDER);
    for (int gx = 0; gx <= GRID_W; ++gx) {
        int x = BOARD_X + gx * CELL_PX;
        int th = (gx % 10 == 0) ? 7 : ((gx % 5 == 0) ? 5 : 3);
        unsigned tc = (gx % 10 == 0) ? AG_TEXT : ((gx % 5 == 0) ? AG_MUTED : AG_BORDER2);
        ag_rect(x, 43 - th, 1, th, tc);
        if (gx % 10 == 0 && gx < GRID_W) {
            char lbl[8];
            lbl[0] = 0;
            str_cat_int(lbl, (int)sizeof(lbl), gx / 10);
            str_cat_ch(lbl, (int)sizeof(lbl), '"');
            ag_text(x + 2, 29, lbl, AG_MUTED);
        }
    }
    ag_text(BOARD_X + BOARD_W - 18, 29, "4\"", AG_MUTED);

    /* Left Vertical Ruler (0.0" .. 2.4") */
    ag_rect(VP_X + 2, BOARD_Y, 16, BOARD_H, 0x121824u);
    ag_rect(BOARD_X - 2, BOARD_Y, 1, BOARD_H, AG_BORDER);
    for (int gy = 0; gy <= GRID_H; ++gy) {
        int y = BOARD_Y + gy * CELL_PX;
        int tw = (gy % 10 == 0) ? 6 : ((gy % 5 == 0) ? 4 : 2);
        unsigned tc = (gy % 10 == 0) ? AG_TEXT : ((gy % 5 == 0) ? AG_MUTED : AG_BORDER2);
        ag_rect(BOARD_X - 2 - tw, y, tw, 1, tc);
        if (gy % 10 == 0 && gy < GRID_H) {
            char lbl[4];
            lbl[0] = (char)('0' + gy / 10);
            lbl[1] = 0;
            ag_text(VP_X + 4, y + 2, lbl, AG_MUTED);
        }
    }

    /* Corner unit marker */
    ag_rect(VP_X + 2, 26, 16, 18, 0x121824u);
    ag_text(VP_X + 4, 31, "in", AG_ACCENT);

    /* Live cursor tracking ticks on both rulers */
    if (g_hover_gx >= 0 && g_hover_gx < GRID_W && g_hover_gy >= 0 && g_hover_gy < GRID_H) {
        int hx = grid_to_px_x(g_hover_gx);
        int hy = grid_to_px_y(g_hover_gy);
        ag_rect(hx - 1, 38, 3, 6, AG_ACCENT);
        ag_rect(BOARD_X - 8, hy - 1, 6, 3, AG_ACCENT);
    }
}

static void draw_pcb_board(void) {
    const struct MaskTheme *mt = &g_masks[g_pcb.mask_color];

    /* Dark workbench backdrop & subtle PCB shadow */
    ag_rect(VP_X, WORK_Y, VP_W, WORK_H, 0x0c1018u);
    draw_rulers();
    ag_rect_a(BOARD_X + 4, BOARD_Y + 4, BOARD_W, BOARD_H, 0x000000u, 140);

    if (g_view_3d) {
        /* 3D Solder-Mask Shaded FR-4 Substrate */
        for (int y = 0; y < BOARD_H; ++y) {
            unsigned *row = ag_fb + (BOARD_Y + y) * AG_W + BOARD_X;
            int ty = (y * 255) / (BOARD_H - 1);
            for (int x = 0; x < BOARD_W; ++x) {
                int tx = (x * 255) / (BOARD_W - 1);
                int t = (tx * 3 + ty * 5) >> 3;
                unsigned c = ag_blend(mt->bg3d_tl, mt->bg3d_br, t);
                /* Subtle woven FR-4 fiberglass micro-texture */
                if (((x + y) & 3) == 0) c = ag_blend(c, 0xffffffu, 6);
                row[x] = c;
            }
        }
        /* Exposed tan FR-4 fiberglass bevelled edge */
        ag_frame(BOARD_X - 1, BOARD_Y - 1, BOARD_W + 2, BOARD_H + 2, COL_FR4_EDGE);
        ag_frame(BOARD_X, BOARD_Y, BOARD_W, BOARD_H, ag_blend(mt->bg3d_tl, 0xffffffu, 40));

        /* Embossed Bottom & Top copper under solder mask */
        draw_copper_layer_3d(LAYER_BOT, mt);
        draw_copper_layer_3d(LAYER_TOP, mt);

        /* Crisp white silkscreen etched onto solder mask */
        if (g_show_silk) {
            ag_text_clip(BOARD_X + 42, BOARD_Y + 8, 280, g_pcb.title, 0xdbeafeu);
            ag_text(BOARD_X + BOARD_W - 114, BOARD_Y + BOARD_H - 13, "4.0x2.4\" 2L", 0xdbeafeu);
            for (int i = 0; i < g_pcb.n_comps; ++i) draw_comp_silkscreen(&g_pcb.comps[i]);
        }

        /* Gold Mounting Holes, Vias, Pads & 3D Components */
        draw_mounting_holes(1);
        for (int y = 0; y < GRID_H; ++y) {
            for (int x = 0; x < GRID_W; ++x) {
                if (g_pcb.via[y][x]) {
                    int hi = (g_sel_net > 0 && g_net_map[LAYER_TOP][y][x] == g_sel_net);
                    draw_gold_via(x, y, hi);
                }
            }
        }
        for (int i = 0; i < g_pcb.n_comps; ++i) {
            const struct Component *c = &g_pcb.comps[i];
            struct PadCoord pins[MAX_PINS];
            int np = comp_get_pins(c->type, c->gx, c->gy, c->rot, pins);
            for (int p = 0; p < np; ++p) {
                int gx = pins[p].gx, gy = pins[p].gy;
                int hi = (g_sel_net > 0 && grid_in_bounds(gx, gy) &&
                          (g_net_map[LAYER_TOP][gy][gx] == g_sel_net ||
                           g_net_map[LAYER_BOT][gy][gx] == g_sel_net));
                draw_gold_pad(gx, gy, pins[p].is_pin1, pins[p].is_smd, c->rot, hi);
            }
            draw_comp_3d_body(c);
        }
    } else {
        /* 2D EDA Layout View */
        ag_rect(BOARD_X, BOARD_Y, BOARD_W, BOARD_H, mt->bg2d);
        ag_frame(BOARD_X - 1, BOARD_Y - 1, BOARD_W + 2, BOARD_H + 2, COL_FR4_EDGE);
        ag_frame(BOARD_X, BOARD_Y, BOARD_W, BOARD_H, mt->edge2d);

        /* 0.1" Pitch Grid Dots (with 0.5" major brighter dots) */
        if (g_show_grid) {
            for (int gy = 0; gy < GRID_H; ++gy) {
                int py = grid_to_px_y(gy);
                for (int gx = 0; gx < GRID_W; ++gx) {
                    int px = grid_to_px_x(gx);
                    int maj = (gx % 5 == 0 && gy % 5 == 0);
                    ag_px(px, py, maj ? mt->grid_maj : mt->grid_dot);
                    if (maj) {
                        ag_px(px + 1, py, mt->grid_dot);
                        ag_px(px, py + 1, mt->grid_dot);
                    }
                }
            }
        }

        /* 2 Copper Layers with Authentic Translucent Overlap in BOTH mode */
        if (g_layer_view == VIEW_BOT || g_layer_view == VIEW_BOTH) {
            int alpha = (g_layer_view == VIEW_BOT) ? 245 : 210;
            draw_copper_layer_2d(LAYER_BOT, COL_CU_BOT, COL_CU_BOT_HI, alpha);
        }
        if (g_layer_view == VIEW_TOP || g_layer_view == VIEW_BOTH) {
            int alpha = (g_layer_view == VIEW_TOP) ? 245 : 185;
            draw_copper_layer_2d(LAYER_TOP, COL_CU_TOP, COL_CU_TOP_HI, alpha);
        }

        /* Gold Mounting Holes */
        draw_mounting_holes(0);

        /* Gold Through-Hole Vias */
        for (int y = 0; y < GRID_H; ++y) {
            for (int x = 0; x < GRID_W; ++x) {
                if (g_pcb.via[y][x]) {
                    int hi = (g_sel_net > 0 && g_net_map[LAYER_TOP][y][x] == g_sel_net);
                    draw_gold_via(x, y, hi);
                }
            }
        }

        /* Gold Component Pads (SMD Top-only pads dim when viewing B.Cu only) */
        for (int i = 0; i < g_pcb.n_comps; ++i) {
            const struct Component *c = &g_pcb.comps[i];
            struct PadCoord pins[MAX_PINS];
            int np = comp_get_pins(c->type, c->gx, c->gy, c->rot, pins);
            for (int p = 0; p < np; ++p) {
                if (pins[p].is_smd && g_layer_view == VIEW_BOT) continue;
                int gx = pins[p].gx, gy = pins[p].gy;
                int hi = (g_sel_net > 0 && grid_in_bounds(gx, gy) &&
                          (g_net_map[LAYER_TOP][gy][gx] == g_sel_net ||
                           g_net_map[LAYER_BOT][gy][gx] == g_sel_net));
                draw_gold_pad(gx, gy, pins[p].is_pin1, pins[p].is_smd, c->rot, hi);
            }
        }

        /* Crisp White Silkscreen Overlay */
        if (g_show_silk) {
            ag_text_clip(BOARD_X + 42, BOARD_Y + 8, 280, g_pcb.title, 0xdbeafeu);
            ag_text(BOARD_X + BOARD_W - 114, BOARD_Y + BOARD_H - 13, "4.0x2.4\" 2L", 0xdbeafeu);
            for (int i = 0; i < g_pcb.n_comps; ++i) draw_comp_silkscreen(&g_pcb.comps[i]);
        }
    }

    /* DRC Violation Markers on Board */
    if (g_show_drc && g_drc.n_marks > 0) {
        for (int i = 0; i < g_drc.n_marks; ++i) {
            int cx = grid_to_px_x(g_drc.marks[i].gx);
            int cy = grid_to_px_y(g_drc.marks[i].gy);
            unsigned mc = (g_drc.marks[i].severity >= 2) ? COL_DRC_ERR : COL_DRC_WARN;
            ag_line(cx, cy - 6, cx + 6, cy, mc);
            ag_line(cx + 6, cy, cx, cy + 6, mc);
            ag_line(cx, cy + 6, cx - 6, cy, mc);
            ag_line(cx - 6, cy, cx, cy - 6, mc);
        }
    }

    /* Interactive Trace Anchor, Live Rubber-Band Preview & Component Ghost */
    if (!g_view_3d && g_hover_gx >= 0 && g_hover_gx < GRID_W &&
        g_hover_gy >= 0 && g_hover_gy < GRID_H) {
        int hx = grid_to_px_x(g_hover_gx);
        int hy = grid_to_px_y(g_hover_gy);

        if ((g_tool == TOOL_TOP_TRACE || g_tool == TOOL_BOT_TRACE) && g_anchor_active) {
            int ax = grid_to_px_x(g_anchor_x);
            int ay = grid_to_px_y(g_anchor_y);
            unsigned tc = (g_tool == TOOL_TOP_TRACE) ? COL_CU_TOP_HI : COL_CU_BOT_HI;
            int dx = g_hover_gx - g_anchor_x;
            int dy = g_hover_gy - g_anchor_y;
            int adx = ag_abs(dx), ady = ag_abs(dy);
            if (!g_route_45 || adx == 0 || ady == 0 || adx == ady) {
                if (adx == 0 || ady == 0 || (g_route_45 && adx == ady)) {
                    pcb_trace_seg_a(ax, ay, hx, hy, 2, tc, 150);
                } else {
                    pcb_trace_seg_a(ax, ay, hx, ay, 2, tc, 150);
                    pcb_trace_seg_a(hx, ay, hx, hy, 2, tc, 150);
                }
            } else {
                int sx = dx > 0 ? 1 : -1;
                int sy = dy > 0 ? 1 : -1;
                int diag = ag_min(adx, ady);
                int mx = grid_to_px_x(g_hover_gx - sx * diag);
                int my = grid_to_px_y(g_hover_gy - sy * diag);
                pcb_trace_seg_a(ax, ay, mx, my, 2, tc, 150);
                pcb_trace_seg_a(mx, my, hx, hy, 2, tc, 150);
            }
            ag_circle(ax, ay, 5, 0xffffffu);
        } else if (g_tool >= TOOL_DIP8 && g_tool <= TOOL_HDR4) {
            int ctype = g_tool - TOOL_DIP8;
            int fits = comp_fits_board(ctype, g_hover_gx, g_hover_gy, g_place_rot);
            unsigned gc = fits ? AG_OK : AG_DANGER;
            int bw, bh;
            comp_bounds(ctype, g_place_rot, &bw, &bh);
            int bx = BOARD_X + g_hover_gx * CELL_PX;
            int by = BOARD_Y + g_hover_gy * CELL_PX;
            ag_frame(bx, by, bw * CELL_PX, bh * CELL_PX, gc);
            if (fits) {
                struct PadCoord pins[MAX_PINS];
                int np = comp_get_pins(ctype, g_hover_gx, g_hover_gy, g_place_rot, pins);
                for (int p = 0; p < np; ++p) {
                    ag_circle(grid_to_px_x(pins[p].gx), grid_to_px_y(pins[p].gy), 3, gc);
                }
            }
        } else {
            /* Crisp CAD crosshair */
            unsigned cc = (g_tool == TOOL_ERASE) ? AG_DANGER :
                          (g_tool == TOOL_VIA) ? COL_GOLD_HI : AG_ACCENT;
            ag_frame(hx - 4, hy - 4, 9, 9, cc);
        }
    }

    if (g_anchor_active && (g_tool == TOOL_TOP_TRACE || g_tool == TOOL_BOT_TRACE)) {
        int ax = grid_to_px_x(g_anchor_x);
        int ay = grid_to_px_y(g_anchor_y);
        ag_circle(ax, ay, 5, 0xfef08au);
    }
}

/* =========================================================================
 * Sub-Board Legend & Active Net Pin Readout Strip (y = 291..337)
 * ========================================================================= */

static void draw_subboard_strip(void) {
    int sx = VP_X + 6;
    int sw = VP_W - 12;
    ag_panel(sx, SUBBAR_Y, sw, SUBBAR_H, AG_PANEL, AG_BORDER);

    /* Line 1: Board Title + Physical Spec */
    ag_rect(sx + 5, SUBBAR_Y + 6, 3, 9, g_masks[g_pcb.mask_color].swatch);
    ag_text_clip(sx + 12, SUBBAR_Y + 7, 240, g_pcb.title, AG_TEXT);
    ag_text(sx + sw - 156, SUBBAR_Y + 7, "4.0x2.4\" | 0.1\" | FR-4 2L", AG_MUTED);

    ag_rect(sx + 4, SUBBAR_Y + 18, sw - 8, 1, AG_BORDER);

    /* Line 2: Layer Key Swatches + Active/Hovered Net Pin List */
    int y2 = SUBBAR_Y + 23;
    ag_rect(sx + 6, y2 + 1, 7, 5, COL_CU_TOP);
    ag_text(sx + 16, y2, "F.Cu", AG_MUTED);
    ag_rect(sx + 44, y2 + 1, 7, 5, COL_CU_BOT);
    ag_text(sx + 54, y2, "B.Cu", AG_MUTED);
    ag_rect(sx + 82, y2 + 1, 7, 5, ag_blend(COL_CU_BOT, COL_CU_TOP, 185));
    ag_text(sx + 92, y2, "Xover", AG_MUTED);
    ag_fill_circle(sx + 130, y2 + 3, 3, COL_GOLD);
    ag_px(sx + 130, y2 + 3, COL_DRILL);
    ag_text(sx + 136, y2, "Via", AG_MUTED);

    /* Right side of Line 2 + Line 3: Live Selected/Hovered Net Details */
    int nid = g_sel_net;
    if (!nid && g_hover_gx >= 0 && g_hover_gy >= 0) {
        nid = pcb_net_at(g_hover_gx, g_hover_gy);
    }

    int y3 = SUBBAR_Y + 35;
    if (nid > 0 && nid <= g_net_count) {
        const struct NetInfo *ni = &g_nets[nid];
        char hdr[96];
        hdr[0] = 0;
        str_cat(hdr, (int)sizeof(hdr), "NET #");
        str_cat_int(hdr, (int)sizeof(hdr), nid);
        str_cat(hdr, (int)sizeof(hdr), " [");
        str_cat(hdr, (int)sizeof(hdr), ni->name);
        str_cat(hdr, (int)sizeof(hdr), "]  ");
        str_cat_int(hdr, (int)sizeof(hdr), ni->pad_count);
        str_cat(hdr, (int)sizeof(hdr), "p ");
        str_cat_int(hdr, (int)sizeof(hdr), ni->seg_top);
        str_cat(hdr, (int)sizeof(hdr), "T/");
        str_cat_int(hdr, (int)sizeof(hdr), ni->seg_bot);
        str_cat(hdr, (int)sizeof(hdr), "B ");
        str_cat_int(hdr, (int)sizeof(hdr), ni->via_count);
        str_cat(hdr, (int)sizeof(hdr), "v");
        ag_text_clip(sx + 164, y2, sw - 170, hdr, COL_NET_HI);

        /* List connected component pins on Line 3 */
        char pins_str[120];
        pins_str[0] = 0;
        str_cat(pins_str, (int)sizeof(pins_str), "Pins:");
        int shown = 0;
        for (int ci = 0; ci < g_pcb.n_comps; ++ci) {
            const struct Component *c = &g_pcb.comps[ci];
            struct PadCoord pc[MAX_PINS];
            int np = comp_get_pins(c->type, c->gx, c->gy, c->rot, pc);
            for (int pi = 0; pi < np; ++pi) {
                int gx = pc[pi].gx, gy = pc[pi].gy;
                if (!grid_in_bounds(gx, gy)) continue;
                int pn = g_net_map[LAYER_TOP][gy][gx];
                if (!pn) pn = g_net_map[LAYER_BOT][gy][gx];
                if (pn == nid) {
                    str_cat_ch(pins_str, (int)sizeof(pins_str), ' ');
                    str_cat(pins_str, (int)sizeof(pins_str), c->ref);
                    str_cat_ch(pins_str, (int)sizeof(pins_str), '.');
                    str_cat_int(pins_str, (int)sizeof(pins_str), pi + 1);
                    const char *nm = comp_pin_name(c, pi);
                    if (nm[0]) {
                        str_cat_ch(pins_str, (int)sizeof(pins_str), '(');
                        str_cat(pins_str, (int)sizeof(pins_str), nm);
                        str_cat_ch(pins_str, (int)sizeof(pins_str), ')');
                    }
                    shown++;
                }
            }
        }
        if (!shown) str_cat(pins_str, (int)sizeof(pins_str), " (copper trace only)");
        ag_text_clip(sx + 6, y3, sw - 12, pins_str, AG_TEXT);
    } else {
        ag_text_clip(sx + 164, y2, sw - 170, "Hover or click Inspect to probe any 2L net", AG_MUTED);
        if (g_drc.n_marks > 0) {
            char dm[96];
            dm[0] = 0;
            str_cat(dm, (int)sizeof(dm), "DRC: ");
            str_cat(dm, (int)sizeof(dm), g_drc.marks[0].reason);
            str_cat(dm, (int)sizeof(dm), " @(");
            str_cat_tenths(dm, (int)sizeof(dm), g_drc.marks[0].gx);
            str_cat(dm, (int)sizeof(dm), "\",");
            str_cat_tenths(dm, (int)sizeof(dm), g_drc.marks[0].gy);
            str_cat(dm, (int)sizeof(dm), "\")");
            ag_text_clip(sx + 6, y3, sw - 12, dm,
                         g_drc.marks[0].severity >= 2 ? COL_DRC_ERR : COL_DRC_WARN);
        } else {
            ag_text_clip(sx + 6, y3, sw - 12,
                         "Tip: Press V while routing to drop a Via & flip F.Cu <-> B.Cu!",
                         AG_MUTED);
        }
    }
}

/* =========================================================================
 * UI Hit Rectangles & Full Studio Frame Render
 * ========================================================================= */

/* Topbar Action Buttons */
static const struct Rect r_top_555   = { 150, 3, 30, 18 };
static const struct Rect r_top_clr   = { 183, 3, 36, 18 };
static const struct Rect r_top_ltop  = { 224, 3, 34, 18 };
static const struct Rect r_top_lbot  = { 260, 3, 34, 18 };
static const struct Rect r_top_lboth = { 296, 3, 34, 18 };
static const struct Rect r_top_silk  = { 334, 3, 34, 18 };
static const struct Rect r_top_3d    = { 372, 3, 28, 18 };
static const struct Rect r_top_net   = { 404, 3, 32, 18 };
static const struct Rect r_top_save  = { 440, 3, 34, 18 };
static const struct Rect r_top_load  = { 476, 3, 34, 18 };
static const struct Rect r_top_bmp   = { 512, 3, 32, 18 };

/* Left Panel Tool Buttons */
static struct Rect left_tool_rect(int tool) {
    struct Rect r;
    r.x = 4;
    r.w = LEFT_W - 8;
    r.h = 17;
    if (tool <= TOOL_ERASE) {
        r.y = 38 + tool * 19;
    } else {
        r.y = 149 + (tool - TOOL_DIP8) * 19;
    }
    return r;
}

static const struct Rect r_left_rot   = { 4, 288, 43, 16 };
static const struct Rect r_left_grid  = { 49, 288, 43, 16 };
static const struct Rect r_left_route = { 4, 306, 88, 15 };
static const struct Rect r_left_clrhi = { 4, 323, 88, 15 };

/* Right Panel Controls */
static struct Rect right_mask_rect(int idx) {
    struct Rect r;
    r.x = RIGHT_X + 5 + (idx & 1) * 55;
    r.y = 40 + (idx >> 1) * 17;
    r.w = 53;
    r.h = 15;
    return r;
}

static const struct Rect r_right_3d   = { RIGHT_X + 5, 76, 108, 17 };
static const struct Rect r_right_drc  = { RIGHT_X + 5, 250, 108, 16 };
static const struct Rect r_right_netx = { RIGHT_X + 5, 321, 108, 16 };

static struct Rect right_net_chip_rect(int slot) {
    struct Rect r;
    r.x = RIGHT_X + 5 + (slot & 1) * 55;
    r.y = 285 + (slot >> 1) * 17;
    r.w = 53;
    r.h = 15;
    return r;
}

static void draw_stat_row(int y, const char *lbl, long val, unsigned val_col) {
    ag_text(RIGHT_X + 9, y, lbl, AG_MUTED);
    char buf[16];
    ag_int_str(buf, val);
    int nw = ag_slen(buf) * 6;
    ag_text(RIGHT_X + RIGHT_W - nw - 9, y, buf, val_col);
}

static void render_frame(void) {
    ag_clear(AG_BG);

    /* 1. Top Studio Chrome */
    ag_grad_h(0, 0, AG_W, TOP_H, 0x151c2au, 0x1e2942u);
    ag_rect(0, TOP_H - 1, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, AG_OK);
    ag_text(14, 8, "VibePCB", AG_TEXT);
    ag_text(62, 8, "2-Layer EDA", AG_MUTED);

    ag_button(r_top_555.x, r_top_555.y, r_top_555.w, r_top_555.h, "555", 0, AG_OK, 0, -1, -1);
    ag_button(r_top_clr.x, r_top_clr.y, r_top_clr.w, r_top_clr.h, "Clear", 0, AG_WARN, 0, -1, -1);

    ag_button(r_top_ltop.x, r_top_ltop.y, r_top_ltop.w, r_top_ltop.h,
              "F.Cu", g_layer_view == VIEW_TOP, COL_CU_TOP, 0, -1, -1);
    ag_button(r_top_lbot.x, r_top_lbot.y, r_top_lbot.w, r_top_lbot.h,
              "B.Cu", g_layer_view == VIEW_BOT, COL_CU_BOT, 0, -1, -1);
    ag_button(r_top_lboth.x, r_top_lboth.y, r_top_lboth.w, r_top_lboth.h,
              "Both", g_layer_view == VIEW_BOTH, AG_ACCENT2, 0, -1, -1);
    ag_button(r_top_silk.x, r_top_silk.y, r_top_silk.w, r_top_silk.h,
              "Silk", g_show_silk, COL_SILK, 0, -1, -1);
    ag_button(r_top_3d.x, r_top_3d.y, r_top_3d.w, r_top_3d.h,
              "3D", g_view_3d, AG_OK, 0, -1, -1);
    ag_button(r_top_net.x, r_top_net.y, r_top_net.w, r_top_net.h,
              "Net", 0, AG_ACCENT, 0, -1, -1);
    ag_button(r_top_save.x, r_top_save.y, r_top_save.w, r_top_save.h,
              "Save", 0, AG_ACCENT, 0, -1, -1);
    ag_button(r_top_load.x, r_top_load.y, r_top_load.w, r_top_load.h,
              "Load", 0, AG_ACCENT, 0, -1, -1);
    ag_button(r_top_bmp.x, r_top_bmp.y, r_top_bmp.w, r_top_bmp.h,
              "BMP", 0, AG_OK, 0, -1, -1);

    /* Top-right live DRC Status Pill */
    int drc_err = g_drc.err_short + g_drc.err_overlap + g_drc.err_edge;
    int drc_warn = g_drc.warn_unconn + g_drc.warn_via;
    unsigned drc_col = (drc_err > 0) ? COL_DRC_ERR : (drc_warn > 0 ? COL_DRC_WARN : AG_OK);
    char drc_lbl[16];
    drc_lbl[0] = 0;
    if (drc_err == 0 && drc_warn == 0) {
        ag_scpy(drc_lbl, "DRC: PASS", (int)sizeof(drc_lbl));
    } else if (drc_err > 0) {
        ag_scpy(drc_lbl, "DRC:", (int)sizeof(drc_lbl));
        str_cat_int(drc_lbl, (int)sizeof(drc_lbl), drc_err);
        str_cat(drc_lbl, (int)sizeof(drc_lbl), " ERR");
    } else {
        ag_scpy(drc_lbl, "DRC:", (int)sizeof(drc_lbl));
        str_cat_int(drc_lbl, (int)sizeof(drc_lbl), drc_warn);
        str_cat(drc_lbl, (int)sizeof(drc_lbl), " WRN");
    }
    ag_panel(550, 3, 86, 18, AG_WELL, drc_col);
    ag_text(550 + (86 - ag_slen(drc_lbl) * 6) / 2, 8, drc_lbl, drc_col);

    /* 2. Left Tool & Footprint Palette */
    ag_panel(0, WORK_Y, LEFT_W, WORK_H, AG_PANEL, AG_BORDER);
    ag_text(6, 28, "ROUTING", AG_MUTED);

    static const char *const tool_names[TOOL_COUNT] = {
        "Top Trace", "Bot Trace", "Via F<>B", "Inspect", "Erase",
        "DIP-8 IC", "DIP-16 IC", "SMD SOIC8", "Resistor", "Capacitor",
        "LED Diode", "Pin Hdr 4"
    };
    static const unsigned tool_accents[TOOL_COUNT] = {
        COL_CU_TOP, COL_CU_BOT, COL_GOLD, COL_NET_HI, AG_DANGER,
        AG_ACCENT, AG_ACCENT, AG_ACCENT2, AG_WARN, AG_OK,
        0xef4444u, COL_GOLD
    };

    for (int t = 0; t < TOOL_COUNT; ++t) {
        if (t == TOOL_DIP8) {
            ag_rect(4, 134, LEFT_W - 8, 1, AG_BORDER);
            ag_text(6, 139, "FOOTPRINTS", AG_MUTED);
        }
        struct Rect r = left_tool_rect(t);
        ag_button(r.x, r.y, r.w, r.h, tool_names[t], g_tool == t, tool_accents[t], 0, -1, -1);
        /* Tiny color indicator dot on left edge of button */
        ag_rect(r.x + 3, r.y + 6, 3, 5, tool_accents[t]);
    }

    ag_rect(4, 284, LEFT_W - 8, 1, AG_BORDER);
    ag_button(r_left_rot.x, r_left_rot.y, r_left_rot.w, r_left_rot.h,
              g_place_rot ? "Rot90" : "Rot 0", g_place_rot, AG_ACCENT, 0, -1, -1);
    ag_button(r_left_grid.x, r_left_grid.y, r_left_grid.w, r_left_grid.h,
              "Grid", g_show_grid, AG_OK, 0, -1, -1);
    ag_button(r_left_route.x, r_left_route.y, r_left_route.w, r_left_route.h,
              g_route_45 ? "Route: 45deg" : "Route: 90deg", g_route_45, AG_ACCENT2, 0, -1, -1);
    ag_button(r_left_clrhi.x, r_left_clrhi.y, r_left_clrhi.w, r_left_clrhi.h,
              g_sel_net ? "Clear NetHi" : "Show DRC", g_sel_net ? 1 : g_show_drc,
              g_sel_net ? COL_NET_HI : COL_DRC_WARN, 0, -1, -1);

    /* 3. Center 400x240 PCB Viewport & Sub-Board Info Strip */
    draw_pcb_board();
    draw_subboard_strip();

    /* 4. Right Board Inspector & Live DRC Panel */
    ag_panel(RIGHT_X, WORK_Y, RIGHT_W, WORK_H, AG_PANEL, AG_BORDER);
    ag_text(RIGHT_X + 6, 28, "SOLDER MASK [M]", AG_MUTED);

    for (int i = 0; i < MASK_COUNT; ++i) {
        struct Rect r = right_mask_rect(i);
        ag_button(r.x, r.y, r.w, r.h, g_masks[i].short_name,
                  g_pcb.mask_color == i, g_masks[i].swatch, 0, -1, -1);
        ag_rect(r.x + 3, r.y + 4, 4, 7, g_masks[i].swatch);
    }

    ag_button(r_right_3d.x, r_right_3d.y, r_right_3d.w, r_right_3d.h,
              g_view_3d ? "2D EDA Layout" : "3D Mask View", g_view_3d, AG_OK, 0, -1, -1);

    /* Copper & BOM Telemetry Card */
    ag_panel(RIGHT_X + 5, 97, 108, 86, AG_WELL, AG_BORDER);
    ag_text(RIGHT_X + 9, 101, "BOARD METRICS", AG_ACCENT);
    ag_rect(RIGHT_X + 8, 110, 102, 1, AG_BORDER);
    draw_stat_row(114, "F.Cu Seg:", g_drc.seg_top, COL_CU_TOP_HI);
    draw_stat_row(125, "B.Cu Seg:", g_drc.seg_bot, COL_CU_BOT_HI);
    draw_stat_row(136, "Vias    :", g_drc.n_vias, COL_GOLD_HI);
    draw_stat_row(147, "Parts   :", g_pcb.n_comps, AG_TEXT);
    draw_stat_row(158, "Pads    :", g_drc.n_pads, COL_GOLD);
    {
        ag_text(RIGHT_X + 9, 169, "Cu Len  :", AG_MUTED);
        char lbuf[16];
        lbuf[0] = 0;
        str_cat_tenths(lbuf, (int)sizeof(lbuf), (g_drc.len_mils + 50) / 100);
        str_cat_ch(lbuf, (int)sizeof(lbuf), '"');
        int nw = ag_slen(lbuf) * 6;
        ag_text(RIGHT_X + RIGHT_W - nw - 9, 169, lbuf, AG_OK);
    }

    /* Live DRC Check Card */
    ag_panel(RIGHT_X + 5, 187, 108, 60, AG_WELL, drc_col);
    ag_text(RIGHT_X + 9, 191, "DRC CHECK", drc_col);
    ag_text(RIGHT_X + 77, 191, (drc_err == 0 && drc_warn == 0) ? "PASS" :
                               (drc_err ? "FAIL" : "WARN"), drc_col);
    ag_rect(RIGHT_X + 8, 200, 102, 1, AG_BORDER);
    draw_stat_row(204, "Shorts :", g_drc.err_short, g_drc.err_short ? COL_DRC_ERR : AG_OK);
    draw_stat_row(214, "Overlap:", g_drc.err_overlap + g_drc.err_edge,
                  (g_drc.err_overlap + g_drc.err_edge) ? COL_DRC_ERR : AG_OK);
    draw_stat_row(224, "OpenPad:", g_drc.warn_unconn, g_drc.warn_unconn ? COL_DRC_WARN : AG_OK);
    draw_stat_row(234, "Nets   :", g_drc.n_active_nets, COL_NET_HI);

    ag_button(r_right_drc.x, r_right_drc.y, r_right_drc.w, r_right_drc.h,
              "Run DRC [D]", 0, drc_col, 0, -1, -1);

    /* Quick Net Highlight Selector (Top 4 BFS Nets) */
    ag_text(RIGHT_X + 6, 274, "ACTIVE NETS", AG_MUTED);
    for (int i = 0; i < 4; ++i) {
        struct Rect r = right_net_chip_rect(i);
        if (i < g_net_list_cnt) {
            int nid = g_net_list_ids[i];
            ag_button(r.x, r.y, r.w, r.h, g_nets[nid].name,
                      g_sel_net == nid, COL_NET_HI, 0, -1, -1);
        } else {
            ag_panel(r.x, r.y, r.w, r.h, AG_WELL, AG_BORDER);
        }
    }

    ag_button(r_right_netx.x, r_right_netx.y, r_right_netx.w, r_right_netx.h,
              "Export .NET [N]", 0, AG_ACCENT, 0, -1, -1);

    /* 5. Bottom Status Bar */
    char right_stat[36];
    right_stat[0] = 0;
    if (g_hover_gx >= 0 && g_hover_gx < GRID_W && g_hover_gy >= 0 && g_hover_gy < GRID_H) {
        str_cat(right_stat, (int)sizeof(right_stat), "X:");
        str_cat_tenths(right_stat, (int)sizeof(right_stat), g_hover_gx);
        str_cat(right_stat, (int)sizeof(right_stat), "\" Y:");
        str_cat_tenths(right_stat, (int)sizeof(right_stat), g_hover_gy);
        str_cat(right_stat, (int)sizeof(right_stat), "\" ");
    }
    str_cat(right_stat, (int)sizeof(right_stat),
            g_view_3d ? "[3D]" :
            (g_layer_view == VIEW_TOP ? "[F.Cu]" :
             (g_layer_view == VIEW_BOT ? "[B.Cu]" : "[2-Lyr]")));

    const char *left_stat = g_status[0] ? g_status
        : "1-3 Layers | F/B Trace | V Via | R Rot | M Mask | P 3D | D DRC | S/O PCB | E BMP | Q Quit";
    ag_statusbar(left_stat, right_stat);
}

/* =========================================================================
 * Interactive Mouse & Keyboard Handlers
 * ========================================================================= */

static void report_drc_status(void) {
    pcb_analyze(&g_pcb);
    int errs = g_drc.err_short + g_drc.err_overlap + g_drc.err_edge;
    int warns = g_drc.warn_unconn + g_drc.warn_via;
    char msg[96];
    msg[0] = 0;
    if (errs == 0 && warns == 0) {
        str_cat(msg, (int)sizeof(msg), "DRC PASS: 0 errors, ");
        str_cat_int(msg, (int)sizeof(msg), g_drc.n_active_nets);
        str_cat(msg, (int)sizeof(msg), " connected nets, ");
        str_cat_int(msg, (int)sizeof(msg), g_drc.n_vias);
        str_cat(msg, (int)sizeof(msg), " vias verified!");
    } else {
        str_cat(msg, (int)sizeof(msg), "DRC: ");
        str_cat_int(msg, (int)sizeof(msg), errs);
        str_cat(msg, (int)sizeof(msg), " err, ");
        str_cat_int(msg, (int)sizeof(msg), warns);
        str_cat(msg, (int)sizeof(msg), " warn");
        if (g_drc.n_marks > 0) {
            str_cat(msg, (int)sizeof(msg), " - ");
            str_cat(msg, (int)sizeof(msg), g_drc.marks[0].reason);
        }
    }
    set_status(msg);
}

static void handle_board_click(int gx, int gy) {
    if (g_view_3d) {
        /* In 3D preview, clicking inspects the clicked copper net */
        int nid = pcb_net_at(gx, gy);
        g_sel_net = (nid == g_sel_net) ? 0 : nid;
        if (g_sel_net) {
            char msg[80];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "3D Inspect Net #");
            str_cat_int(msg, (int)sizeof(msg), g_sel_net);
            str_cat(msg, (int)sizeof(msg), " [");
            str_cat(msg, (int)sizeof(msg), g_nets[g_sel_net].name);
            str_cat(msg, (int)sizeof(msg), "]");
            set_status(msg);
        } else {
            set_status("3D Preview (press P or click 2D EDA Layout to edit)");
        }
        return;
    }

    /* Routing Tools: Top Trace F.Cu & Bottom Trace B.Cu */
    if (g_tool == TOOL_TOP_TRACE || g_tool == TOOL_BOT_TRACE) {
        int layer = (g_tool == TOOL_TOP_TRACE) ? LAYER_TOP : LAYER_BOT;
        if (!g_anchor_active) {
            g_anchor_active = 1;
            g_anchor_x = gx;
            g_anchor_y = gy;
            set_status(layer == LAYER_TOP
                       ? "F.Cu trace started - click next grid point (V=drop Via, Space=end)"
                       : "B.Cu trace started - click next grid point (V=drop Via, Space=end)");
        } else if (gx == g_anchor_x && gy == g_anchor_y) {
            g_anchor_active = 0;
            set_status("Trace finished");
        } else {
            pcb_route_trace(&g_pcb, layer, g_anchor_x, g_anchor_y, gx, gy, g_route_45);
            g_anchor_x = gx;
            g_anchor_y = gy;
            pcb_analyze(&g_pcb);
            int nid = g_net_map[layer][gy][gx];
            if (nid > 0) g_sel_net = nid;
            char msg[80];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), layer == LAYER_TOP ? "Routed F.Cu -> (" : "Routed B.Cu -> (");
            str_cat_tenths(msg, (int)sizeof(msg), gx);
            str_cat(msg, (int)sizeof(msg), "\",");
            str_cat_tenths(msg, (int)sizeof(msg), gy);
            str_cat(msg, (int)sizeof(msg), "\") [Space to end]");
            set_status(msg);
        }
        return;
    }

    /* Via Tool: Place / Toggle Gold Through-Hole Via */
    if (g_tool == TOOL_VIA) {
        if (is_edge_violation(gx, gy)) {
            set_status("Cannot place via in board edge or mounting hole keepout");
            return;
        }
        int nv = !g_pcb.via[gy][gx];
        pcb_set_via(&g_pcb, gx, gy, nv);
        pcb_analyze(&g_pcb);
        set_status(nv ? "Placed Through-Hole Via (connects F.Cu <-> B.Cu)"
                      : "Removed Via");
        return;
    }

    /* Inspect Net Tool */
    if (g_tool == TOOL_INSPECT) {
        int nid = pcb_net_at(gx, gy);
        g_sel_net = (nid == g_sel_net) ? 0 : nid;
        if (g_sel_net > 0 && g_sel_net <= g_net_count) {
            const struct NetInfo *ni = &g_nets[g_sel_net];
            char msg[96];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Net #");
            str_cat_int(msg, (int)sizeof(msg), g_sel_net);
            str_cat(msg, (int)sizeof(msg), " [");
            str_cat(msg, (int)sizeof(msg), ni->name);
            str_cat(msg, (int)sizeof(msg), "]: ");
            str_cat_int(msg, (int)sizeof(msg), ni->pad_count);
            str_cat(msg, (int)sizeof(msg), " pads, ");
            str_cat_int(msg, (int)sizeof(msg), ni->seg_top);
            str_cat(msg, (int)sizeof(msg), " top, ");
            str_cat_int(msg, (int)sizeof(msg), ni->seg_bot);
            str_cat(msg, (int)sizeof(msg), " bot");
            set_status(msg);
        } else {
            set_status("No copper net at clicked grid point");
        }
        return;
    }

    /* Erase Tool: Via -> Component -> Active Copper Layer(s) */
    if (g_tool == TOOL_ERASE) {
        if (g_pcb.via[gy][gx]) {
            pcb_set_via(&g_pcb, gx, gy, 0);
            pcb_analyze(&g_pcb);
            set_status("Erased Via");
            return;
        }
        int ci = g_cell_comp[gy][gx];
        if (ci < 0) ci = g_cell_body[gy][gx];
        if (ci >= 0 && ci < g_pcb.n_comps) {
            char msg[64];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Removed component ");
            str_cat(msg, (int)sizeof(msg), g_pcb.comps[ci].ref);
            pcb_delete_comp(&g_pcb, ci);
            pcb_analyze(&g_pcb);
            set_status(msg);
            return;
        }
        int erased = 0;
        if (g_layer_view != VIEW_BOT && g_pcb.cu[LAYER_TOP][gy][gx]) {
            pcb_erase_copper_at(&g_pcb, LAYER_TOP, gx, gy);
            erased = 1;
        }
        if (g_layer_view != VIEW_TOP && g_pcb.cu[LAYER_BOT][gy][gx]) {
            pcb_erase_copper_at(&g_pcb, LAYER_BOT, gx, gy);
            erased = 1;
        }
        if (erased) {
            pcb_analyze(&g_pcb);
            set_status("Erased copper trace junction");
        } else {
            set_status("Nothing to erase at this grid cell");
        }
        return;
    }

    /* Component Placement Tools (DIP-8, DIP-16, SOIC-8, RES, CAP, LED, HDR4) */
    if (g_tool >= TOOL_DIP8 && g_tool <= TOOL_HDR4) {
        int ctype = g_tool - TOOL_DIP8;
        if (!comp_fits_board(ctype, gx, gy, g_place_rot)) {
            set_status("Footprint extends outside board keepout boundary");
            return;
        }
        char ref[8];
        pcb_next_ref(&g_pcb, ctype, ref, (int)sizeof(ref));
        if (pcb_add_comp(&g_pcb, ctype, gx, gy, g_place_rot, ref, g_comp_def_val[ctype]) >= 0) {
            pcb_analyze(&g_pcb);
            char msg[80];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Placed ");
            str_cat(msg, (int)sizeof(msg), ref);
            str_cat(msg, (int)sizeof(msg), " (");
            str_cat(msg, (int)sizeof(msg), g_comp_type_names[ctype]);
            str_cat(msg, (int)sizeof(msg), ") - press R to rotate");
            set_status(msg);
        } else {
            set_status("Component limit reached (max 32 parts)");
        }
    }
}

static void handle_click(int mx, int my) {
    /* 1. Topbar Controls */
    if (hit_rect(mx, my, r_top_555)) {
        build_starter_555_board(&g_pcb);
        g_anchor_active = 0;
        g_sel_net = 0;
        pcb_analyze(&g_pcb);
        set_status("Loaded starter: VibeOS 555 Audio Clock & LED Driver");
        return;
    }
    if (hit_rect(mx, my, r_top_clr)) {
        int keep_mask = g_pcb.mask_color;
        pcb_clear(&g_pcb, "Custom 2-Layer PCB");
        g_pcb.mask_color = keep_mask;
        g_anchor_active = 0;
        g_sel_net = 0;
        pcb_analyze(&g_pcb);
        set_status("Cleared PCB workspace");
        return;
    }
    if (hit_rect(mx, my, r_top_ltop)) {
        g_layer_view = VIEW_TOP;
        g_view_3d = 0;
        set_status("Layer view: Top F.Cu (crimson copper)");
        return;
    }
    if (hit_rect(mx, my, r_top_lbot)) {
        g_layer_view = VIEW_BOT;
        g_view_3d = 0;
        set_status("Layer view: Bottom B.Cu (cobalt copper)");
        return;
    }
    if (hit_rect(mx, my, r_top_lboth)) {
        g_layer_view = VIEW_BOTH;
        g_view_3d = 0;
        set_status("Layer view: Both F.Cu + B.Cu (translucent overlap)");
        return;
    }
    if (hit_rect(mx, my, r_top_silk)) {
        g_show_silk = !g_show_silk;
        set_status(g_show_silk ? "Silkscreen overlay ON" : "Silkscreen overlay OFF");
        return;
    }
    if (hit_rect(mx, my, r_top_3d) || hit_rect(mx, my, r_right_3d)) {
        g_view_3d = !g_view_3d;
        g_anchor_active = 0;
        set_status(g_view_3d ? "3D Solder-Mask Preview ON (press M to switch mask color)"
                             : "2D EDA Layout View");
        return;
    }
    if (hit_rect(mx, my, r_top_net) || hit_rect(mx, my, r_right_netx)) {
        action_export_netlist();
        return;
    }
    if (hit_rect(mx, my, r_top_save)) {
        action_save_pcb();
        return;
    }
    if (hit_rect(mx, my, r_top_load)) {
        action_load_pcb();
        return;
    }
    if (hit_rect(mx, my, r_top_bmp)) {
        render_frame();
        char saved[72];
        long rc = save_bmp_unique("/home/user/vibepcb", saved, (int)sizeof(saved));
        if (rc >= 0) {
            char msg[96];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Exported BMP: ");
            str_cat(msg, (int)sizeof(msg), saved);
            set_status(msg);
        } else {
            set_status("BMP export failed");
        }
        return;
    }

    /* 2. Left Panel Tools & Toggles */
    for (int t = 0; t < TOOL_COUNT; ++t) {
        if (hit_rect(mx, my, left_tool_rect(t))) {
            g_tool = t;
            g_anchor_active = 0;
            if (t == TOOL_TOP_TRACE && g_layer_view == VIEW_BOT) g_layer_view = VIEW_BOTH;
            if (t == TOOL_BOT_TRACE && g_layer_view == VIEW_TOP) g_layer_view = VIEW_BOTH;
            if (g_view_3d && t != TOOL_INSPECT) g_view_3d = 0;
            static const char *const hints[TOOL_COUNT] = {
                "Top Trace (F.Cu): click start -> click points (V=Via+flip)",
                "Bottom Trace (B.Cu): click start -> click points (V=Via+flip)",
                "Via tool: click grid cell to place/remove gold Through-Hole Via",
                "Inspect tool: click any pad, via, or trace to highlight BFS net",
                "Erase tool: click via, component, or copper junction to remove",
                "DIP-8 IC (through-hole): click PCB to place (R=rotate)",
                "DIP-16 IC (through-hole): click PCB to place (R=rotate)",
                "SMD SOIC-8 (Top F.Cu pads only): click PCB to place (R=rotate)",
                "Resistor (0.4\" axial): click PCB to place (R=rotate)",
                "Capacitor (0.3\" pitch): click PCB to place (R=rotate)",
                "LED Diode (A+/K-): click PCB to place (R=rotate)",
                "Pin Header 1x4 (0.1\" pitch): click PCB to place (R=rotate)"
            };
            set_status(hints[t]);
            return;
        }
    }

    if (hit_rect(mx, my, r_left_rot)) {
        g_place_rot = !g_place_rot;
        set_status(g_place_rot ? "Footprint rotation: 90 deg (vertical)"
                               : "Footprint rotation: 0 deg (horizontal)");
        return;
    }
    if (hit_rect(mx, my, r_left_grid)) {
        g_show_grid = !g_show_grid;
        set_status(g_show_grid ? "0.1\" grid dots ON" : "0.1\" grid dots OFF");
        return;
    }
    if (hit_rect(mx, my, r_left_route)) {
        g_route_45 = !g_route_45;
        set_status(g_route_45 ? "Trace routing: 45-deg chamfered PCB miter"
                              : "Trace routing: 90-deg Manhattan orthogonal");
        return;
    }
    if (hit_rect(mx, my, r_left_clrhi)) {
        if (g_sel_net) {
            g_sel_net = 0;
            set_status("Cleared net highlight");
        } else {
            g_show_drc = !g_show_drc;
            set_status(g_show_drc ? "DRC board markers ON" : "DRC board markers OFF");
        }
        return;
    }

    /* 3. Right Panel Solder Mask Switcher, DRC & Net Chips */
    for (int i = 0; i < MASK_COUNT; ++i) {
        if (hit_rect(mx, my, right_mask_rect(i))) {
            g_pcb.mask_color = i;
            char msg[64];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Solder mask: ");
            str_cat(msg, (int)sizeof(msg), g_masks[i].name);
            set_status(msg);
            return;
        }
    }
    if (hit_rect(mx, my, r_right_drc)) {
        g_show_drc = 1;
        report_drc_status();
        return;
    }
    for (int i = 0; i < g_net_list_cnt; ++i) {
        if (hit_rect(mx, my, right_net_chip_rect(i))) {
            int nid = g_net_list_ids[i];
            g_sel_net = (g_sel_net == nid) ? 0 : nid;
            if (g_sel_net) {
                char msg[80];
                msg[0] = 0;
                str_cat(msg, (int)sizeof(msg), "Highlighting Net [");
                str_cat(msg, (int)sizeof(msg), g_nets[nid].name);
                str_cat(msg, (int)sizeof(msg), "] (");
                str_cat_int(msg, (int)sizeof(msg), g_nets[nid].pad_count);
                str_cat(msg, (int)sizeof(msg), " pads)");
                set_status(msg);
            } else {
                set_status("Cleared net highlight");
            }
            return;
        }
    }

    /* 4. Center 400x240 PCB Grid Click */
    int gx, gy;
    if (px_to_grid(mx, my, &gx, &gy)) {
        handle_board_click(gx, gy);
    }
}

/* Returns 1 to quit cleanly, 0 to continue. */
static int handle_key(int k) {
    if (k == 'q' || k == 'Q' || k == 27) return 1;

    if (k == '1') {
        g_layer_view = VIEW_TOP; g_view_3d = 0;
        set_status("Layer view: Top F.Cu only");
    } else if (k == '2') {
        g_layer_view = VIEW_BOT; g_view_3d = 0;
        set_status("Layer view: Bottom B.Cu only");
    } else if (k == '3') {
        g_layer_view = VIEW_BOTH; g_view_3d = 0;
        set_status("Layer view: Both F.Cu + B.Cu");
    } else if (k == 'k' || k == 'K') {
        g_show_silk = !g_show_silk;
        set_status(g_show_silk ? "Silkscreen ON" : "Silkscreen OFF");
    } else if (k == 'p' || k == 'P') {
        g_view_3d = !g_view_3d;
        g_anchor_active = 0;
        set_status(g_view_3d ? "3D Solder-Mask Preview ON" : "2D EDA Layout View");
    } else if (k == 'm' || k == 'M') {
        g_pcb.mask_color = (g_pcb.mask_color + 1) % MASK_COUNT;
        char msg[64];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Solder mask: ");
        str_cat(msg, (int)sizeof(msg), g_masks[g_pcb.mask_color].name);
        set_status(msg);
    } else if (k == 'f' || k == 'F') {
        g_tool = TOOL_TOP_TRACE; g_view_3d = 0;
        if (g_layer_view == VIEW_BOT) g_layer_view = VIEW_BOTH;
        set_status("Tool: Top Trace (F.Cu)");
    } else if (k == 'b' || k == 'B') {
        g_tool = TOOL_BOT_TRACE; g_view_3d = 0;
        if (g_layer_view == VIEW_TOP) g_layer_view = VIEW_BOTH;
        set_status("Tool: Bottom Trace (B.Cu)");
    } else if (k == 'v' || k == 'V') {
        /* KiCad-style live Via drop + layer flip when mid-trace! */
        if (g_anchor_active && (g_tool == TOOL_TOP_TRACE || g_tool == TOOL_BOT_TRACE)) {
            if (!is_edge_violation(g_anchor_x, g_anchor_y)) {
                pcb_set_via(&g_pcb, g_anchor_x, g_anchor_y, 1);
                g_tool = (g_tool == TOOL_TOP_TRACE) ? TOOL_BOT_TRACE : TOOL_TOP_TRACE;
                g_layer_view = VIEW_BOTH;
                pcb_analyze(&g_pcb);
                set_status(g_tool == TOOL_TOP_TRACE
                           ? "Dropped Via -> flipped to Top F.Cu!"
                           : "Dropped Via -> flipped to Bottom B.Cu!");
            } else {
                set_status("Cannot place via in keepout zone");
            }
        } else {
            g_tool = TOOL_VIA; g_anchor_active = 0; g_view_3d = 0;
            set_status("Tool: Through-Hole Via (gold annular ring)");
        }
    } else if (k == 'i' || k == 'I') {
        g_tool = TOOL_INSPECT; g_anchor_active = 0;
        set_status("Tool: Inspect / Highlight BFS Net");
    } else if (k == 'x' || k == 'X') {
        g_tool = TOOL_ERASE; g_anchor_active = 0; g_view_3d = 0;
        set_status("Tool: Erase");
    } else if (k == 'r' || k == 'R') {
        g_place_rot = !g_place_rot;
        set_status(g_place_rot ? "Rotation: 90 deg" : "Rotation: 0 deg");
    } else if (k == 't' || k == 'T') {
        g_route_45 = !g_route_45;
        set_status(g_route_45 ? "Router: 45-deg chamfer" : "Router: 90-deg orthogonal");
    } else if (k == 'g' || k == 'G') {
        g_show_grid = !g_show_grid;
        set_status(g_show_grid ? "Grid dots ON" : "Grid dots OFF");
    } else if (k == 'd' || k == 'D') {
        g_show_drc = 1;
        report_drc_status();
    } else if (k == 'n' || k == 'N') {
        action_export_netlist();
    } else if (k == 's' || k == 'S') {
        action_save_pcb();
    } else if (k == 'o' || k == 'O') {
        action_load_pcb();
    } else if (k == 'e' || k == 'E') {
        render_frame();
        char saved[72];
        long rc = save_bmp_unique("/home/user/vibepcb", saved, (int)sizeof(saved));
        if (rc >= 0) {
            char msg[96];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Exported BMP: ");
            str_cat(msg, (int)sizeof(msg), saved);
            set_status(msg);
        } else {
            set_status("BMP export failed");
        }
    } else if (k == '0') {
        build_starter_555_board(&g_pcb);
        g_anchor_active = 0;
        g_sel_net = 0;
        pcb_analyze(&g_pcb);
        set_status("Reloaded VibeOS 555 Audio Clock & LED Driver PCB");
    } else if (k == 'c' || k == 'C') {
        int km = g_pcb.mask_color;
        pcb_clear(&g_pcb, "Custom 2-Layer PCB");
        g_pcb.mask_color = km;
        g_anchor_active = 0;
        g_sel_net = 0;
        pcb_analyze(&g_pcb);
        set_status("Cleared PCB board");
    } else if (k == ' ' || k == '\t' || k == '\b') {
        if (g_anchor_active) {
            g_anchor_active = 0;
            set_status("Trace chain finished");
        } else if (g_sel_net) {
            g_sel_net = 0;
            set_status("Cleared net highlight");
        }
    }
    return 0;
}

/* =========================================================================
 * CLI Usage & Automated Offscreen Verification Self-Test
 * ========================================================================= */

static void print_help(void) {
    vibe_print("VibePCB - 2-Layer Printed Circuit Board (PCB) Layout Designer Studio\n");
    vibe_print("Usage:\n");
    vibe_print("  vibepcb               Launch interactive 640x360 2-layer PCB studio\n");
    vibe_print("  vibepcb <file.pcb>    Open a saved .pcb board file\n");
    vibe_print("  vibepcb --self-test   Verify BFS nets, DRC, .pcb round-trip & BMP export\n");
    vibe_print("  vibepcb --help        Show this help text\n\n");
    vibe_print("Controls:\n");
    vibe_print("  1 / 2 / 3   Layer visibility: Top F.Cu / Bottom B.Cu / Both\n");
    vibe_print("  K           Toggle white Silkscreen overlay\n");
    vibe_print("  P           Toggle 3D Solder-Mask Preview\n");
    vibe_print("  M           Cycle Solder-Mask color (Green / Black / Purple / Blue)\n");
    vibe_print("  F / B / V   Top Trace / Bottom Trace / Via (V mid-trace drops Via+flips!)\n");
    vibe_print("  I / X       Inspect Net (BFS highlight) / Erase tool\n");
    vibe_print("  R / T / G   Rotate footprint / 45-vs-90 router / Grid dots\n");
    vibe_print("  D / N       Run DRC Check / Export KiCad-style Netlist (.net)\n");
    vibe_print("  S / O / E   Save /home/user/board.pcb / Load .pcb / Export vibepcb.bmp\n");
    vibe_print("  0 / C       Reload 555 Starter PCB / Clear Board\n");
    vibe_print("  Q / Esc     Quit cleanly\n");
}

static unsigned sample_board_hash(void) {
    unsigned h = 2166136261u;
    for (int y = BOARD_Y; y < BOARD_Y + BOARD_H; y += 3) {
        const unsigned *row = ag_fb + y * AG_W;
        for (int x = BOARD_X; x < BOARD_X + BOARD_W; x += 4) {
            h ^= row[x] & 0xffffffu;
            h *= 16777619u;
        }
    }
    return h;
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

static int run_self_test(void) {
    if (alloc_offscreen() < 0) {
        vibe_print("vibepcb: FAIL alloc\n");
        return 1;
    }

    /* 1. Build starter "VibeOS 555 Audio Clock & LED Driver" & verify BFS nets + DRC */
    build_starter_555_board(&g_pcb);
    pcb_analyze(&g_pcb);

    if (g_pcb.n_comps != 9 || g_drc.n_vias != 4 || g_drc.n_pads != 26) {
        vibe_print("vibepcb: FAIL starter board counts\n");
        return 1;
    }
    if (g_drc.err_short != 0 || g_drc.err_overlap != 0 || g_drc.err_edge != 0 ||
        g_drc.warn_unconn != 0 || g_drc.warn_via != 0) {
        vibe_print("vibepcb: FAIL starter DRC\n");
        return 1;
    }
    if (g_drc.n_active_nets != 7 || g_drc.seg_top <= 0 || g_drc.seg_bot <= 0) {
        vibe_print("vibepcb: FAIL starter nets/layers\n");
        return 1;
    }

    /* Verify real 2-layer BFS connectivity across Top + Via + Bottom */
    int n_vcc_j1  = g_net_map[LAYER_TOP][9][6];    /* J1.1 VCC */
    int n_vcc_rst = g_net_map[LAYER_BOT][13][20];  /* U1.4 RST via V1 */
    int n_gnd_j1  = g_net_map[LAYER_BOT][12][6];   /* J1.4 GND */
    int n_gnd_led = g_net_map[LAYER_BOT][17][34];  /* D1.2 K-  */
    int n_gnd_u1  = g_net_map[LAYER_TOP][13][17];  /* U1.1 GND via V4 */
    int n_out_j1  = g_net_map[LAYER_BOT][10][6];   /* J1.2 OUT via V3 */
    int n_out_r3  = g_net_map[LAYER_TOP][16][27];  /* R3.1 OUT */
    int n_trg_j1  = g_net_map[LAYER_TOP][11][6];   /* J1.3 TRIG via V2 */
    int n_trg_c1  = g_net_map[LAYER_TOP][10][27];  /* C1.1 THR */

    if (n_vcc_j1 == 0 || n_vcc_j1 != n_vcc_rst ||
        n_gnd_j1 == 0 || n_gnd_j1 != n_gnd_led || n_gnd_j1 != n_gnd_u1 ||
        n_vcc_j1 == n_gnd_j1 ||
        n_out_j1 == 0 || n_out_j1 != n_out_r3 ||
        n_trg_j1 == 0 || n_trg_j1 != n_trg_c1) {
        vibe_print("vibepcb: FAIL 2-layer BFS connectivity\n");
        return 1;
    }

    /* 2. Verify removing Via V1(21,4) electrically splits U1.4 RST from VCC */
    static struct PcbBoard scratch;
    vu_memcpy(&scratch, &g_pcb, sizeof(scratch));
    pcb_set_via(&scratch, 21, 4, 0);
    pcb_analyze(&scratch);
    if (g_net_map[LAYER_TOP][9][6] == g_net_map[LAYER_BOT][13][20]) {
        vibe_print("vibepcb: FAIL via isolation check\n");
        return 1;
    }

    /* 3. Verify SMD SOIC-8 top-layer isolation (Bottom trace passes freely underneath) */
    pcb_clear(&scratch, "SMD Test");
    pcb_add_comp(&scratch, COMP_SOIC8, 10, 10, 0, "U1", "SOIC8");
    pcb_add_line(&scratch, LAYER_BOT, 8, 12, 16, 12); /* passes under pin 1 (10,12) on B.Cu */
    pcb_analyze(&scratch);
    if (g_net_map[LAYER_TOP][12][10] == g_net_map[LAYER_BOT][12][10]) {
        vibe_print("vibepcb: FAIL SMD top-only isolation\n");
        return 1;
    }

    /* 4. Restore starter board & run .pcb serialize -> save -> load -> parse round-trip */
    build_starter_555_board(&g_pcb);
    pcb_analyze(&g_pcb);
    int slen = serialize_pcb(&g_pcb, g_pcb_io, (int)sizeof(g_pcb_io));
    if (slen <= 0) {
        vibe_print("vibepcb: FAIL .pcb serialize\n");
        return 1;
    }

    /* In-memory round-trip check */
    static struct PcbBoard loaded;
    if (!parse_pcb(g_pcb_io, &loaded)) {
        vibe_print("vibepcb: FAIL .pcb parse\n");
        return 1;
    }
    if (loaded.n_comps != g_pcb.n_comps ||
        vu_memcmp(loaded.cu, g_pcb.cu, sizeof(g_pcb.cu)) != 0 ||
        vu_memcmp(loaded.via, g_pcb.via, sizeof(g_pcb.via)) != 0) {
        vibe_print("vibepcb: FAIL .pcb round-trip mismatch\n");
        return 1;
    }

    /* File-backed .pcb save & read-back round-trip on VibeFS */
    const char *pcb_path = "/home/user/vibepcb-test.pcb";
    long prc = vibe_save_file(pcb_path, g_pcb_io, (unsigned)slen);
    if (prc < 0 && prc != -VIBE_EEXIST) {
        vibe_print("vibepcb: FAIL save .pcb\n");
        return 1;
    }
    long rlen = vibe_read_file(pcb_path, g_pcb_io, (unsigned)(sizeof(g_pcb_io) - 1u));
    if (rlen <= 0) {
        vibe_print("vibepcb: FAIL read-back .pcb\n");
        return 1;
    }
    g_pcb_io[rlen] = 0;
    if (!parse_pcb(g_pcb_io, &loaded) || loaded.n_comps != 9) {
        vibe_print("vibepcb: FAIL file .pcb parse\n");
        return 1;
    }

    /* Verify netlist serializer produces valid netlist output */
    pcb_analyze(&loaded);
    int nlen = serialize_netlist(&loaded, g_pcb_io, (int)sizeof(g_pcb_io));
    if (nlen < 120) {
        vibe_print("vibepcb: FAIL netlist export\n");
        return 1;
    }

    /* 5. Verify distinct 2D EDA vs 3D Solder-Mask rendering & save /home/user/vibepcb-test.bmp */
    vu_memcpy(&g_pcb, &loaded, sizeof(g_pcb));
    pcb_analyze(&g_pcb);
    g_view_3d = 1;
    render_frame();
    unsigned h3d = sample_board_hash();

    g_view_3d = 0;
    g_layer_view = VIEW_BOTH;
    g_show_silk = 1;
    render_frame();
    unsigned h2d = sample_board_hash();

    if (h2d == 0 || h3d == 0 || h2d == h3d) {
        vibe_print("vibepcb: FAIL 2D/3D render check\n");
        return 1;
    }

    long brc = ag_save_bmp_region("/home/user/vibepcb-test.bmp", 0, 0, AG_W, AG_H);
    if (brc < 0 && brc != -VIBE_EEXIST) {
        vibe_print("vibepcb: FAIL save /home/user/vibepcb-test.bmp\n");
        return 1;
    }

    vibe_print("vibepcb: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point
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
            vibe_print("vibepcb: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_help();
            return 1;
        }
    }

    if (ag_init() < 0) {
        vibe_print("vibepcb: failed to open 640x360 canvas\n");
        return 1;
    }

    if (open_path && load_pcb_from_path(open_path)) {
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Opened ");
        str_cat(msg, (int)sizeof(msg), open_path);
        set_status(msg);
    } else {
        build_starter_555_board(&g_pcb);
        pcb_analyze(&g_pcb);
        set_status("VibeOS 555 Audio Clock & LED Driver | 2-Layer PCB Ready (P=3D, M=Mask, D=DRC)");
    }

    int dirty = 1;
    while (1) {
        int quit = 0;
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
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            handle_click(mx, my);
            dirty = 1;
        }
        if (quit) break;

        /* Live grid crosshair & rubber-band trace hover tracking */
        long hx_raw = vibe_mouse_x();
        long hy_raw = vibe_mouse_y();
        if (hx_raw >= 0 && hy_raw >= 0) {
            int ngx = -1, ngy = -1;
            px_to_grid((int)hx_raw, (int)hy_raw, &ngx, &ngy);
            if (ngx != g_hover_gx || ngy != g_hover_gy) {
                g_hover_gx = ngx;
                g_hover_gy = ngy;
                dirty = 1;
            }
        }

        if (dirty) {
            render_frame();
            if (ag_present() < 0) break;
            dirty = 0;
        }
        vibe_sleep(16);
    }

    return 0;
}
