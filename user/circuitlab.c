/* CircuitLab - Interactive Digital Logic Gate & Breadboard Simulator for VibeOS
 * 640x360 freestanding x86-64 ELF64 application using art_gfx.h and vibe_util.h.
 *
 * Features:
 *   - Up to 32 logic nodes and 64 wires with iterative steady-state combinational
 *     propagation and synchronous/ripple rising-edge D flip-flop evaluation.
 *   - Gate types: INPUT, CLOCK, AND, OR, XOR, NOT, NAND, NOR, DFF, LED, HEX7.
 *   - 4 working built-in presets: Half Adder, Full Adder, SR/D Flip-Flop Latch,
 *     and 4-Bit Binary Counter with live 7-segment hex readout (0..F).
 *   - Interactive toggling, live pin-to-pin wiring, gate placement, moving,
 *     deletion, live 5-channel logic analyzer, .ckt save/load, and BMP export.
 *   - CLI modes: --help, --self-test, or <path.ckt>.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants & Layout Geometry
 * ========================================================================= */

#define MAX_NODES      32
#define MAX_WIRES      64
#define LABEL_MAX      10
#define TRACE_CHANNELS 5
#define TRACE_LEN      88

/* Layout regions on 640x360 framebuffer */
#define TOP_H          24
#define SIDE_W         98
#define STAT_H         18
#define BOARD_X        SIDE_W
#define BOARD_Y        TOP_H
#define BOARD_W        (AG_W - SIDE_W)       /* 542 */
#define ANALYZER_Y     286
#define ANALYZER_H     (AG_H - STAT_H - ANALYZER_Y) /* 56 */
#define BOARD_WORK_BOT (ANALYZER_Y - 4)      /* 282 */

/* Breadboard & Signal Palette */
#define COL_PCB        0x0b1019u
#define COL_PCB_DOT    0x1b263bu
#define COL_PCB_DOT2   0x283856u
#define COL_WIRE_LO    0x354662u
#define COL_WIRE_HI    0x2cf2c8u
#define COL_WIRE_GLOW  0x134f52u
#define COL_CLK_HI     0x38d8ffu
#define COL_CLK_GLOW   0x12445eu
#define COL_GATE_BG    0x161f30u
#define COL_GATE_HI    0x1d2e46u
#define COL_GATE_BD    0x465b80u
#define COL_GATE_BD_HI 0x38e8ffu
#define COL_PIN_LO     0x536685u
#define COL_PIN_HI     0x3df5ccu
#define COL_PIN_SEL    0xfacc15u

enum GateType {
    G_INPUT = 0,
    G_CLOCK,
    G_AND,
    G_OR,
    G_XOR,
    G_NOT,
    G_NAND,
    G_NOR,
    G_DFF,
    G_LED,
    G_HEX7,
    G_COUNT
};

enum ToolMode {
    TOOL_USE = 0,
    TOOL_WIRE,
    TOOL_MOVE,
    TOOL_DEL,
    TOOL_PLACE
};

enum PresetId {
    PRESET_CUSTOM = 0,
    PRESET_HALF_ADDER = 1,
    PRESET_FULL_ADDER = 2,
    PRESET_LATCH = 3,
    PRESET_COUNTER = 4
};

struct Node {
    int type;
    int x, y;
    int state;      /* INPUT: 0/1, CLOCK: 0/1, DFF: Q(0/1), LED: color 0..2 */
    int out;        /* current output value (0/1; HEX7: 0..15) */
    int prev_clk;   /* DFF previous stable CLK pin level */
    char label[LABEL_MAX];
};

struct Wire {
    int src;        /* source node index */
    int dst;        /* destination node index */
    int dst_pin;    /* destination input pin index (0..3) */
};

struct Circuit {
    struct Node nodes[MAX_NODES];
    struct Wire wires[MAX_WIRES];
    int n_nodes;
    int n_wires;
};

struct Rect {
    int x, y, w, h;
};

/* =========================================================================
 * Static Application State (small bounded BSS)
 * ========================================================================= */

static struct Circuit g_ckt;
static int g_preset = PRESET_HALF_ADDER;
static int g_tool = TOOL_USE;
static int g_place_type = G_AND;
static int g_wire_src = -1;       /* node index when wiring output -> input */
static int g_move_node = -1;      /* node index picked up in MOVE mode */
static int g_sel_node = -1;       /* last touched node for inspector */
static int g_running = 1;         /* auto clock oscillator enabled */
static int g_clk_speed = 1;       /* 0=1Hz (500ms), 1=2Hz (250ms), 2=4Hz (125ms) */
static unsigned g_clk_cycles = 0; /* count of rising clock transitions */
static int g_modified = 0;        /* 1 if user edited preset */

static char g_status[96];
static char g_last_ckt_path[64];
static char g_ckt_io[8192];

/* Live 5-channel logic analyzer ring buffer */
static int g_trace_nodes[TRACE_CHANNELS];
static int g_trace_count = 0;
static unsigned char g_trace_buf[TRACE_CHANNELS][TRACE_LEN];
static int g_trace_head = 0;
static int g_trace_filled = 0;

/* Cached truth-table verification flags for presets 1 & 2 */
static int g_ha_verified = 0;
static int g_fa_verified = 0;

/* Gate metadata */
static const char *const g_type_names[G_COUNT] = {
    "INPUT", "CLOCK", "AND", "OR", "XOR", "NOT",
    "NAND", "NOR", "DFF", "LED", "HEX7"
};

static const char *const g_type_short[G_COUNT] = {
    "INPUT", "CLOCK", "AND", "OR", "XOR", "NOT",
    "NAND", "NOR", "DFF", "LED", "HEX 7-SEG"
};

static const int g_gate_w[G_COUNT] = {
    44, 48, 48, 48, 50, 44, 50, 50, 52, 34, 78
};

static const int g_gate_h[G_COUNT] = {
    28, 30, 30, 30, 30, 26, 30, 30, 40, 30, 96
};

static const int g_gate_nin[G_COUNT] = {
    0, 0, 2, 2, 2, 1, 2, 2, 2, 1, 4
};

static const int g_gate_nout[G_COUNT] = {
    1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0
};

/* Standard 7-segment hex bitmasks: bit0=a, 1=b, 2=c, 3=d, 4=e, 5=f, 6=g */
static const unsigned char g_hex7_seg[16] = {
    0x3Fu, 0x06u, 0x5Bu, 0x4Fu,
    0x66u, 0x6Du, 0x7Du, 0x07u,
    0x7Fu, 0x6Fu, 0x77u, 0x7Cu,
    0x39u, 0x5Eu, 0x79u, 0x71u
};

static const char g_hex_chars[17] = "0123456789ABCDEF";

/* =========================================================================
 * String & Buffer Helpers (zero libc)
 * ========================================================================= */

static void set_status(const char *msg) {
    ag_scpy(g_status, msg, (int)sizeof(g_status));
}

static void str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n + 1 < cap) {
        dst[n++] = src[i++];
    }
    if (cap > 0) dst[n] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_append(dst, cap, num);
}

static void str_append_ch(char *dst, int cap, char c) {
    int n = ag_slen(dst);
    if (n + 1 < cap) {
        dst[n] = c;
        dst[n + 1] = 0;
    }
}

static int parse_gate_type(const char *name) {
    for (int i = 0; i < G_COUNT; ++i) {
        if (vu_stricmp(name, g_type_names[i]) == 0) return i;
    }
    return -1;
}

/* =========================================================================
 * Geometry & Pin Coordinates
 * ========================================================================= */

static void node_in_pin(const struct Node *nd, int pin, int *px, int *py) {
    int h = g_gate_h[nd->type];
    int nin = g_gate_nin[nd->type];
    *px = nd->x;
    if (nin <= 1) {
        *py = nd->y + h / 2;
    } else if (nin == 2) {
        if (nd->type == G_DFF) {
            *py = (pin == 0) ? (nd->y + 12) : (nd->y + 28);
        } else {
            *py = (pin == 0) ? (nd->y + 9) : (nd->y + h - 9);
        }
    } else {
        /* 4-pin HEX7 */
        *py = nd->y + 18 + pin * 20;
    }
}

static void node_out_pin(const struct Node *nd, int *px, int *py) {
    *px = nd->x + g_gate_w[nd->type];
    *py = nd->y + g_gate_h[nd->type] / 2;
}

/* =========================================================================
 * Circuit Manipulation
 * ========================================================================= */

static void ckt_clear(struct Circuit *c) {
    vu_memset(c, 0, sizeof(*c));
}

static int ckt_add_node(struct Circuit *c, int type, int x, int y,
                        int state, const char *label) {
    if (c->n_nodes >= MAX_NODES || type < 0 || type >= G_COUNT) return -1;
    int idx = c->n_nodes++;
    struct Node *nd = &c->nodes[idx];
    nd->type = type;
    nd->x = x;
    nd->y = y;
    nd->state = state;
    nd->out = (type == G_INPUT || type == G_CLOCK || type == G_DFF) ? (state & 1) : 0;
    nd->prev_clk = 0;
    if (label && label[0]) {
        ag_scpy(nd->label, label, LABEL_MAX);
    } else {
        ag_scpy(nd->label, g_type_names[type], LABEL_MAX);
    }
    return idx;
}

static int ckt_add_wire(struct Circuit *c, int src, int dst, int dst_pin) {
    if (src < 0 || src >= c->n_nodes || dst < 0 || dst >= c->n_nodes) return -1;
    if (g_gate_nout[c->nodes[src].type] <= 0) return -1;
    if (dst_pin < 0 || dst_pin >= g_gate_nin[c->nodes[dst].type]) return -1;

    /* Replace any existing wire driving the exact same (dst, dst_pin) */
    for (int i = 0; i < c->n_wires; ++i) {
        if (c->wires[i].dst == dst && c->wires[i].dst_pin == dst_pin) {
            c->wires[i].src = src;
            return i;
        }
    }
    if (c->n_wires >= MAX_WIRES) return -1;
    int idx = c->n_wires++;
    c->wires[idx].src = src;
    c->wires[idx].dst = dst;
    c->wires[idx].dst_pin = dst_pin;
    return idx;
}

static void ckt_delete_wire(struct Circuit *c, int widx) {
    if (widx < 0 || widx >= c->n_wires) return;
    for (int i = widx; i + 1 < c->n_wires; ++i) {
        c->wires[i] = c->wires[i + 1];
    }
    c->n_wires--;
}

static void ckt_delete_node(struct Circuit *c, int nidx) {
    if (nidx < 0 || nidx >= c->n_nodes) return;
    /* Remove wires referencing nidx, and remap indices > nidx */
    int out_w = 0;
    for (int i = 0; i < c->n_wires; ++i) {
        if (c->wires[i].src == nidx || c->wires[i].dst == nidx) continue;
        struct Wire w = c->wires[i];
        if (w.src > nidx) w.src--;
        if (w.dst > nidx) w.dst--;
        c->wires[out_w++] = w;
    }
    c->n_wires = out_w;
    for (int i = nidx; i + 1 < c->n_nodes; ++i) {
        c->nodes[i] = c->nodes[i + 1];
    }
    c->n_nodes--;
}

/* =========================================================================
 * Digital Logic Simulation Engine
 * Iterative steady-state combinational propagation + clocked edge-triggered
 * DFF evaluation (supports both synchronous cascades and ripple counters).
 * ========================================================================= */

static int sim_read_pin(const struct Circuit *c, int dst, int pin) {
    for (int i = 0; i < c->n_wires; ++i) {
        if (c->wires[i].dst == dst && c->wires[i].dst_pin == pin) {
            int src = c->wires[i].src;
            if (src >= 0 && src < c->n_nodes) {
                return c->nodes[src].out ? 1 : 0;
            }
        }
    }
    return 0;
}

static void sim_settle_comb(struct Circuit *c) {
    for (int iter = 0; iter < 24; ++iter) {
        int changed = 0;
        for (int i = 0; i < c->n_nodes; ++i) {
            struct Node *nd = &c->nodes[i];
            int nv = nd->out;
            switch (nd->type) {
            case G_INPUT:
            case G_CLOCK:
            case G_DFF:
                nv = nd->state ? 1 : 0;
                break;
            case G_NOT: {
                int a = sim_read_pin(c, i, 0);
                nv = a ? 0 : 1;
                break;
            }
            case G_AND: {
                int a = sim_read_pin(c, i, 0);
                int b = sim_read_pin(c, i, 1);
                nv = (a & b) ? 1 : 0;
                break;
            }
            case G_OR: {
                int a = sim_read_pin(c, i, 0);
                int b = sim_read_pin(c, i, 1);
                nv = (a | b) ? 1 : 0;
                break;
            }
            case G_XOR: {
                int a = sim_read_pin(c, i, 0);
                int b = sim_read_pin(c, i, 1);
                nv = (a ^ b) ? 1 : 0;
                break;
            }
            case G_NAND: {
                int a = sim_read_pin(c, i, 0);
                int b = sim_read_pin(c, i, 1);
                nv = (a & b) ? 0 : 1;
                break;
            }
            case G_NOR: {
                int a = sim_read_pin(c, i, 0);
                int b = sim_read_pin(c, i, 1);
                nv = (a | b) ? 0 : 1;
                break;
            }
            case G_LED:
                nv = sim_read_pin(c, i, 0);
                break;
            case G_HEX7: {
                int b0 = sim_read_pin(c, i, 0);
                int b1 = sim_read_pin(c, i, 1);
                int b2 = sim_read_pin(c, i, 2);
                int b3 = sim_read_pin(c, i, 3);
                nv = (b0 & 1) | ((b1 & 1) << 1) | ((b2 & 1) << 2) | ((b3 & 1) << 3);
                break;
            }
            default:
                break;
            }
            if (nv != nd->out) {
                nd->out = nv;
                changed = 1;
            }
        }
        if (!changed) break;
    }
}

/* Sync initial prev_clk levels after loading a preset or .ckt file so initial
 * HIGH levels on ripple-counter inverters do not trigger a false clock edge. */
static void sim_init_sync(struct Circuit *c) {
    sim_settle_comb(c);
    for (int i = 0; i < c->n_nodes; ++i) {
        if (c->nodes[i].type == G_DFF) {
            c->nodes[i].prev_clk = sim_read_pin(c, i, 1);
        }
    }
}

/* Full simulation step: settle combinational logic, detect rising edges on all
 * DFFs simultaneously, latch captured D inputs, and repeat for ripple chains. */
static void sim_evaluate(struct Circuit *c) {
    sim_settle_comb(c);
    for (int wave = 0; wave < MAX_NODES; ++wave) {
        int rising[MAX_NODES];
        int cap_d[MAX_NODES];
        int any_rise = 0;

        for (int i = 0; i < c->n_nodes; ++i) {
            rising[i] = 0;
            cap_d[i] = 0;
            if (c->nodes[i].type == G_DFF) {
                int d = sim_read_pin(c, i, 0);
                int clk = sim_read_pin(c, i, 1);
                if (c->nodes[i].prev_clk == 0 && clk == 1) {
                    rising[i] = 1;
                    cap_d[i] = d;
                    any_rise = 1;
                }
                c->nodes[i].prev_clk = clk;
            }
        }
        if (!any_rise) break;

        for (int i = 0; i < c->n_nodes; ++i) {
            if (rising[i]) {
                c->nodes[i].state = cap_d[i] ? 1 : 0;
                c->nodes[i].out = c->nodes[i].state;
            }
        }
        sim_settle_comb(c);
    }
}

static int ckt_has_clock(const struct Circuit *c) {
    for (int i = 0; i < c->n_nodes; ++i) {
        if (c->nodes[i].type == G_CLOCK) return 1;
    }
    return 0;
}

static void sim_toggle_clocks(struct Circuit *c) {
    int rose = 0;
    for (int i = 0; i < c->n_nodes; ++i) {
        if (c->nodes[i].type == G_CLOCK) {
            c->nodes[i].state ^= 1;
            if (c->nodes[i].state) rose = 1;
        }
    }
    if (rose && c == &g_ckt) g_clk_cycles++;
    sim_evaluate(c);
}

/* Clean single rising-edge pulse on all CLOCK nodes (0 -> eval -> 1 -> eval).
 * If trace_cb != 0, captures both the low half-cycle and high half-cycle so
 * manual stepping renders crisp clock pulses in the logic analyzer. */
static void trace_sample(void);

static void sim_step_clock_pulse(struct Circuit *c, int with_trace) {
    int any = 0;
    for (int i = 0; i < c->n_nodes; ++i) {
        if (c->nodes[i].type == G_CLOCK) {
            c->nodes[i].state = 0;
            any = 1;
        }
    }
    if (!any) {
        sim_evaluate(c);
        if (with_trace) trace_sample();
        return;
    }
    sim_evaluate(c);
    if (with_trace) trace_sample();
    for (int i = 0; i < c->n_nodes; ++i) {
        if (c->nodes[i].type == G_CLOCK) {
            c->nodes[i].state = 1;
        }
    }
    if (c == &g_ckt) g_clk_cycles++;
    sim_evaluate(c);
    if (with_trace) trace_sample();
}

/* =========================================================================
 * Built-in Preset Circuits (1..4)
 * ========================================================================= */

static void build_half_adder(struct Circuit *c, int init_a, int init_b) {
    ckt_clear(c);
    int a   = ckt_add_node(c, G_INPUT, 144,  92, init_a, "A");
    int b   = ckt_add_node(c, G_INPUT, 144, 180, init_b, "B");
    int x   = ckt_add_node(c, G_XOR,   302,  92, 0, "XOR1");
    int an  = ckt_add_node(c, G_AND,   302, 180, 0, "AND1");
    int ls  = ckt_add_node(c, G_LED,   474,  92, 0, "SUM");   /* green */
    int lc  = ckt_add_node(c, G_LED,   474, 180, 2, "CRY");   /* cyan  */
    ckt_add_wire(c, a, x, 0);
    ckt_add_wire(c, b, x, 1);
    ckt_add_wire(c, a, an, 0);
    ckt_add_wire(c, b, an, 1);
    ckt_add_wire(c, x, ls, 0);
    ckt_add_wire(c, an, lc, 0);
    sim_init_sync(c);
}

static void build_full_adder(struct Circuit *c, int ia, int ib, int icin) {
    ckt_clear(c);
    int a   = ckt_add_node(c, G_INPUT, 118,  56, ia,   "A");
    int b   = ckt_add_node(c, G_INPUT, 118, 130, ib,   "B");
    int cin = ckt_add_node(c, G_INPUT, 118, 212, icin, "Cin");
    int x1  = ckt_add_node(c, G_XOR,   232,  66, 0,    "X1");
    int a1  = ckt_add_node(c, G_AND,   232, 160, 0,    "A1");
    int x2  = ckt_add_node(c, G_XOR,   356,  78, 0,    "X2");
    int a2  = ckt_add_node(c, G_AND,   356, 152, 0,    "A2");
    int o1  = ckt_add_node(c, G_OR,    466, 174, 0,    "OR1");
    int ls  = ckt_add_node(c, G_LED,   564,  78, 0,    "SUM");
    int lc  = ckt_add_node(c, G_LED,   564, 174, 2,    "Cout");

    ckt_add_wire(c, a,  x1, 0);
    ckt_add_wire(c, b,  x1, 1);
    ckt_add_wire(c, a,  a1, 0);
    ckt_add_wire(c, b,  a1, 1);
    ckt_add_wire(c, x1, x2, 0);
    ckt_add_wire(c, cin, x2, 1);
    ckt_add_wire(c, x1, a2, 0);
    ckt_add_wire(c, cin, a2, 1);
    ckt_add_wire(c, a2, o1, 0);
    ckt_add_wire(c, a1, o1, 1);
    ckt_add_wire(c, x2, ls, 0);
    ckt_add_wire(c, o1, lc, 0);
    sim_init_sync(c);
}

static void build_latch(struct Circuit *c) {
    ckt_clear(c);
    /* Top half: Cross-coupled NOR SR Latch */
    int r   = ckt_add_node(c, G_INPUT, 134,  44, 0, "R");
    int s   = ckt_add_node(c, G_INPUT, 134, 118, 0, "S");
    int n1  = ckt_add_node(c, G_NOR,   286,  44, 0, "NOR1");
    int n2  = ckt_add_node(c, G_NOR,   286, 118, 1, "NOR2");
    int lq  = ckt_add_node(c, G_LED,   464,  44, 0, "Q");
    int lqb = ckt_add_node(c, G_LED,   464, 118, 1, "/Q");

    /* Start SR latch deterministically in Reset state (Q=0, /Q=1) */
    c->nodes[n1].out = 0;
    c->nodes[n2].out = 1;

    ckt_add_wire(c, r,  n1, 0);
    ckt_add_wire(c, n2, n1, 1);
    ckt_add_wire(c, n1, n2, 0);
    ckt_add_wire(c, s,  n2, 1);
    ckt_add_wire(c, n1, lq, 0);
    ckt_add_wire(c, n2, lqb, 0);

    /* Bottom half: Clocked D Flip-Flop */
    int d   = ckt_add_node(c, G_INPUT, 134, 180, 1, "D");
    int clk = ckt_add_node(c, G_CLOCK, 130, 228, 0, "CLK");
    int dff = ckt_add_node(c, G_DFF,   286, 194, 0, "DFF");
    int inv = ckt_add_node(c, G_NOT,   376, 232, 0, "INV");
    int dq  = ckt_add_node(c, G_LED,   464, 184, 2, "Q_D");
    int dqb = ckt_add_node(c, G_LED,   464, 230, 1, "/Q_D");

    ckt_add_wire(c, d,   dff, 0);
    ckt_add_wire(c, clk, dff, 1);
    ckt_add_wire(c, dff, dq,  0);
    ckt_add_wire(c, dff, inv, 0);
    ckt_add_wire(c, inv, dqb, 0);

    sim_init_sync(c);
}

static void build_counter4(struct Circuit *c) {
    ckt_clear(c);
    int clk = ckt_add_node(c, G_CLOCK, 104, 112, 0, "CLK");

    int dff[4], inv[4], led[4];
    static const char *const q_lbl[4] = { "Q0", "Q1", "Q2", "Q3" };
    static const char *const n_lbl[4] = { "N0", "N1", "N2", "N3" };
    static const char *const b_lbl[4] = { "B0", "B1", "B2", "B3" };
    static const int led_col[4] = { 2, 2, 2, 0 };

    for (int i = 0; i < 4; ++i) {
        int sx = 172 + i * 88;
        dff[i] = ckt_add_node(c, G_DFF, sx,     98,  0, q_lbl[i]);
        inv[i] = ckt_add_node(c, G_NOT, sx + 4, 162, 0, n_lbl[i]);
        led[i] = ckt_add_node(c, G_LED, sx + 9, 40,  led_col[i], b_lbl[i]);
    }
    int hex = ckt_add_node(c, G_HEX7, 544, 96, 0, "HEX");

    /* Cascade ripple toggle stages: DFF_i.Q -> NOT_i -> DFF_i.D & DFF_{i+1}.CLK */
    ckt_add_wire(c, clk, dff[0], 1);
    for (int i = 0; i < 4; ++i) {
        ckt_add_wire(c, dff[i], inv[i], 0);
        ckt_add_wire(c, inv[i], dff[i], 0);
        ckt_add_wire(c, dff[i], led[i], 0);
        ckt_add_wire(c, dff[i], hex,    i);
        if (i + 1 < 4) {
            ckt_add_wire(c, inv[i], dff[i + 1], 1);
        }
    }
    sim_init_sync(c);
}

/* =========================================================================
 * Automated Truth-Table Verification (used by UI and --self-test)
 * ========================================================================= */

static int verify_half_adder(void) {
    struct Circuit tc;
    build_half_adder(&tc, 0, 0);
    for (int a = 0; a <= 1; ++a) {
        for (int b = 0; b <= 1; ++b) {
            tc.nodes[0].state = a;
            tc.nodes[1].state = b;
            sim_evaluate(&tc);
            int got_s = tc.nodes[4].out;
            int got_c = tc.nodes[5].out;
            int exp_s = a ^ b;
            int exp_c = a & b;
            if (got_s != exp_s || got_c != exp_c) return 0;
        }
    }
    return 1;
}

static int verify_full_adder(void) {
    struct Circuit tc;
    build_full_adder(&tc, 0, 0, 0);
    for (int a = 0; a <= 1; ++a) {
        for (int b = 0; b <= 1; ++b) {
            for (int cin = 0; cin <= 1; ++cin) {
                tc.nodes[0].state = a;
                tc.nodes[1].state = b;
                tc.nodes[2].state = cin;
                sim_evaluate(&tc);
                int got_s = tc.nodes[8].out;
                int got_c = tc.nodes[9].out;
                int sum = a + b + cin;
                int exp_s = sum & 1;
                int exp_c = (sum >> 1) & 1;
                if (got_s != exp_s || got_c != exp_c) return 0;
            }
        }
    }
    return 1;
}

static int verify_latch(void) {
    struct Circuit tc;
    build_latch(&tc);
    /* Initial SR state: Q=0, /Q=1 */
    if (tc.nodes[4].out != 0 || tc.nodes[5].out != 1) return 0;
    /* Set S=1 -> Q=1, /Q=0 */
    tc.nodes[1].state = 1;
    sim_evaluate(&tc);
    if (tc.nodes[4].out != 1 || tc.nodes[5].out != 0) return 0;
    /* Release S=0 -> holds Q=1, /Q=0 */
    tc.nodes[1].state = 0;
    sim_evaluate(&tc);
    if (tc.nodes[4].out != 1 || tc.nodes[5].out != 0) return 0;
    /* Reset R=1 -> Q=0, /Q=1 */
    tc.nodes[0].state = 1;
    sim_evaluate(&tc);
    if (tc.nodes[4].out != 0 || tc.nodes[5].out != 1) return 0;
    /* Release R=0 -> holds Q=0, /Q=1 */
    tc.nodes[0].state = 0;
    sim_evaluate(&tc);
    if (tc.nodes[4].out != 0 || tc.nodes[5].out != 1) return 0;

    /* D Flip-Flop: D=1, before clock edge Q_D=0 */
    if (tc.nodes[10].out != 0 || tc.nodes[11].out != 1) return 0;
    /* Pulse clock -> latches D=1 into Q_D=1 */
    sim_step_clock_pulse(&tc, 0);
    if (tc.nodes[10].out != 1 || tc.nodes[11].out != 0) return 0;
    /* Change D=0 without clock edge -> Q_D holds 1 */
    tc.nodes[6].state = 0;
    sim_evaluate(&tc);
    if (tc.nodes[10].out != 1 || tc.nodes[11].out != 0) return 0;
    /* Pulse clock -> latches D=0 into Q_D=0 */
    sim_step_clock_pulse(&tc, 0);
    if (tc.nodes[10].out != 0 || tc.nodes[11].out != 1) return 0;
    return 1;
}

static int verify_counter4(void) {
    struct Circuit tc;
    build_counter4(&tc);
    if (tc.nodes[13].out != 0) return 0;
    for (int expected = 1; expected <= 16; ++expected) {
        sim_step_clock_pulse(&tc, 0);
        int exp_mod = expected & 15;
        if (tc.nodes[13].out != exp_mod) return 0;
        /* Verify each bit LED matches */
        if (tc.nodes[3].out  != ((exp_mod >> 0) & 1)) return 0;
        if (tc.nodes[6].out  != ((exp_mod >> 1) & 1)) return 0;
        if (tc.nodes[9].out  != ((exp_mod >> 2) & 1)) return 0;
        if (tc.nodes[12].out != ((exp_mod >> 3) & 1)) return 0;
    }
    return 1;
}

/* =========================================================================
 * Live Logic Analyzer Trace Buffer
 * ========================================================================= */

static void trace_rebuild_channels(void) {
    g_trace_count = 0;
    /* 1. Add CLOCK nodes first */
    for (int i = 0; i < g_ckt.n_nodes && g_trace_count < TRACE_CHANNELS; ++i) {
        if (g_ckt.nodes[i].type == G_CLOCK) {
            g_trace_nodes[g_trace_count++] = i;
        }
    }
    /* 2. On adder/combinational presets, show INPUTs before LEDs for clarity */
    if (g_preset == PRESET_HALF_ADDER || g_preset == PRESET_FULL_ADDER) {
        for (int i = 0; i < g_ckt.n_nodes && g_trace_count < TRACE_CHANNELS; ++i) {
            if (g_ckt.nodes[i].type == G_INPUT) {
                g_trace_nodes[g_trace_count++] = i;
            }
        }
    }
    /* 3. Add LEDs */
    for (int i = 0; i < g_ckt.n_nodes && g_trace_count < TRACE_CHANNELS; ++i) {
        if (g_ckt.nodes[i].type == G_LED) {
            g_trace_nodes[g_trace_count++] = i;
        }
    }
    /* 4. If fewer than 4 channels so far, fill with INPUT / DFF / logic gates */
    if (g_trace_count < 4) {
        for (int i = 0; i < g_ckt.n_nodes && g_trace_count < TRACE_CHANNELS; ++i) {
            int t = g_ckt.nodes[i].type;
            if (t == G_CLOCK || t == G_LED || t == G_HEX7) continue;
            int dup = 0;
            for (int j = 0; j < g_trace_count; ++j) {
                if (g_trace_nodes[j] == i) { dup = 1; break; }
            }
            if (!dup) g_trace_nodes[g_trace_count++] = i;
        }
    }
}

static void trace_reset(void) {
    vu_memset(g_trace_buf, 0, sizeof(g_trace_buf));
    g_trace_head = 0;
    g_trace_filled = 0;
    trace_rebuild_channels();
}

static void trace_sample(void) {
    trace_rebuild_channels();
    for (int ch = 0; ch < g_trace_count; ++ch) {
        int ni = g_trace_nodes[ch];
        unsigned char v = (ni >= 0 && ni < g_ckt.n_nodes && g_ckt.nodes[ni].out) ? 1u : 0u;
        g_trace_buf[ch][g_trace_head] = v;
    }
    g_trace_head = (g_trace_head + 1) % TRACE_LEN;
    if (g_trace_filled < TRACE_LEN) g_trace_filled++;
}

static void load_preset(int preset_id) {
    g_preset = preset_id;
    g_modified = 0;
    g_wire_src = -1;
    g_move_node = -1;
    g_sel_node = -1;
    g_tool = TOOL_USE;
    g_clk_cycles = 0;

    switch (preset_id) {
    case PRESET_HALF_ADDER:
        build_half_adder(&g_ckt, 1, 0);
        set_status("Half Adder loaded (4/4 verified) - click A/B switches!");
        break;
    case PRESET_FULL_ADDER:
        build_full_adder(&g_ckt, 1, 0, 1);
        set_status("Full Adder loaded (8/8 verified) - click A/B/Cin switches!");
        break;
    case PRESET_LATCH:
        build_latch(&g_ckt);
        set_status("SR & D Flip-Flop Latch - toggle R/S/D or step CLK (T)");
        break;
    case PRESET_COUNTER:
        build_counter4(&g_ckt);
        g_running = 1;
        set_status("4-Bit Binary Counter (0..F) - Space:Pause  T:Step");
        break;
    default:
        ckt_clear(&g_ckt);
        set_status("Blank breadboard - pick a gate on the left to build");
        break;
    }
    trace_reset();
    for (int i = 0; i < 6; ++i) trace_sample();
}

/* =========================================================================
 * .ckt Serialization & Deserialization
 * Format:
 *   CKT1
 *   N <TYPE> <X> <Y> <STATE> <LABEL>
 *   W <SRC> <DST> <DST_PIN>
 * ========================================================================= */

static int serialize_ckt(const struct Circuit *c, char *buf, int cap) {
    if (cap < 16) return 0;
    buf[0] = 0;
    str_append(buf, cap, "CKT1\n");
    for (int i = 0; i < c->n_nodes; ++i) {
        const struct Node *nd = &c->nodes[i];
        int st = nd->state;
        /* Preserve combinational latch outputs in state field across save/load */
        if (nd->type == G_NOR || nd->type == G_NAND) st = nd->out ? 1 : 0;
        str_append(buf, cap, "N ");
        str_append(buf, cap, g_type_names[nd->type]);
        str_append_ch(buf, cap, ' ');
        str_append_int(buf, cap, nd->x);
        str_append_ch(buf, cap, ' ');
        str_append_int(buf, cap, nd->y);
        str_append_ch(buf, cap, ' ');
        str_append_int(buf, cap, st);
        str_append_ch(buf, cap, ' ');
        str_append(buf, cap, nd->label[0] ? nd->label : g_type_names[nd->type]);
        str_append_ch(buf, cap, '\n');
    }
    for (int i = 0; i < c->n_wires; ++i) {
        str_append(buf, cap, "W ");
        str_append_int(buf, cap, c->wires[i].src);
        str_append_ch(buf, cap, ' ');
        str_append_int(buf, cap, c->wires[i].dst);
        str_append_ch(buf, cap, ' ');
        str_append_int(buf, cap, c->wires[i].dst_pin);
        str_append_ch(buf, cap, '\n');
    }
    return ag_slen(buf);
}

static const char *skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t') ++p;
    return p;
}

static const char *read_tok(const char *p, char *out, int cap) {
    p = skip_ws(p);
    int n = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n') {
        if (n + 1 < cap) out[n++] = *p;
        ++p;
    }
    if (cap > 0) out[n] = 0;
    return p;
}

static int parse_ckt(const char *src, struct Circuit *out) {
    struct Circuit tmp;
    ckt_clear(&tmp);
    const char *p = src;
    char tok[32];

    /* Check header */
    p = read_tok(p, tok, (int)sizeof(tok));
    if (vu_strcmp(tok, "CKT1") != 0) return 0;

    while (*p) {
        while (*p == '\r' || *p == '\n' || *p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        if (*p == '#') {
            while (*p && *p != '\n') ++p;
            continue;
        }
        p = read_tok(p, tok, (int)sizeof(tok));
        if (vu_strcmp(tok, "N") == 0) {
            char tname[16], sx[16], sy[16], sst[16], lbl[LABEL_MAX];
            vu_i64 vx = 0, vy = 0, vst = 0;
            p = read_tok(p, tname, (int)sizeof(tname));
            p = read_tok(p, sx, (int)sizeof(sx));
            p = read_tok(p, sy, (int)sizeof(sy));
            p = read_tok(p, sst, (int)sizeof(sst));
            p = read_tok(p, lbl, (int)sizeof(lbl));
            int gt = parse_gate_type(tname);
            if (gt < 0 || !vu_parse_i64(sx, &vx) || !vu_parse_i64(sy, &vy) ||
                !vu_parse_i64(sst, &vst)) {
                return 0;
            }
            int x = ag_clamp((int)vx, BOARD_X + 4, AG_W - g_gate_w[gt] - 4);
            int y = ag_clamp((int)vy, BOARD_Y + 6, BOARD_WORK_BOT - g_gate_h[gt] - 4);
            int idx = ckt_add_node(&tmp, gt, x, y, (int)vst, lbl);
            if (idx < 0) return 0;
            if (gt == G_NOR || gt == G_NAND) {
                tmp.nodes[idx].out = (vst != 0) ? 1 : 0;
            }
        } else if (vu_strcmp(tok, "W") == 0) {
            char s0[16], s1[16], s2[16];
            vu_i64 v0 = 0, v1 = 0, v2 = 0;
            p = read_tok(p, s0, (int)sizeof(s0));
            p = read_tok(p, s1, (int)sizeof(s1));
            p = read_tok(p, s2, (int)sizeof(s2));
            if (!vu_parse_i64(s0, &v0) || !vu_parse_i64(s1, &v1) || !vu_parse_i64(s2, &v2)) {
                return 0;
            }
            if (ckt_add_wire(&tmp, (int)v0, (int)v1, (int)v2) < 0) return 0;
        }
        while (*p && *p != '\n') ++p;
    }

    sim_init_sync(&tmp);
    vu_memcpy(out, &tmp, sizeof(tmp));
    return 1;
}

/* Save helper that handles VibeFS create-only VIBE_EEXIST by incrementing suffix */
static long save_file_unique(const char *base_no_ext, const char *ext,
                             const void *data, unsigned len,
                             char *saved_path, int path_cap) {
    char path[64];
    path[0] = 0;
    str_append(path, (int)sizeof(path), base_no_ext);
    str_append(path, (int)sizeof(path), ext);
    long rc = vibe_save_file(path, data, len);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, path, path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        path[0] = 0;
        str_append(path, (int)sizeof(path), base_no_ext);
        str_append_ch(path, (int)sizeof(path), '-');
        str_append_int(path, (int)sizeof(path), n);
        str_append(path, (int)sizeof(path), ext);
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
    char path[64];
    path[0] = 0;
    str_append(path, (int)sizeof(path), base_no_ext);
    str_append(path, (int)sizeof(path), ".bmp");
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, path, path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        path[0] = 0;
        str_append(path, (int)sizeof(path), base_no_ext);
        str_append_ch(path, (int)sizeof(path), '-');
        str_append_int(path, (int)sizeof(path), n);
        str_append(path, (int)sizeof(path), ".bmp");
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            if (saved_path) ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void action_save_ckt(void) {
    int len = serialize_ckt(&g_ckt, g_ckt_io, (int)sizeof(g_ckt_io));
    char saved[64];
    long rc = save_file_unique("/home/user/circuit", ".ckt",
                               g_ckt_io, (unsigned)len, saved, (int)sizeof(saved));
    if (rc >= 0) {
        ag_scpy(g_last_ckt_path, saved, (int)sizeof(g_last_ckt_path));
        char msg[96];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "Saved ");
        str_append(msg, (int)sizeof(msg), saved);
        set_status(msg);
    } else {
        set_status("Save failed (VibeFS error)");
    }
}

static int load_ckt_from_path(const char *path) {
    long n = vibe_read_file(path, g_ckt_io, (unsigned)(sizeof(g_ckt_io) - 1u));
    if (n <= 0) return 0;
    g_ckt_io[n] = 0;
    if (!parse_ckt(g_ckt_io, &g_ckt)) return 0;
    g_preset = PRESET_CUSTOM;
    g_modified = 1;
    g_wire_src = -1;
    g_move_node = -1;
    g_sel_node = -1;
    g_clk_cycles = 0;
    trace_reset();
    for (int i = 0; i < 6; ++i) trace_sample();
    return 1;
}

static void action_load_ckt(void) {
    const char *path = g_last_ckt_path[0] ? g_last_ckt_path : "/home/user/circuit.ckt";
    if (load_ckt_from_path(path)) {
        char msg[96];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "Loaded ");
        str_append(msg, (int)sizeof(msg), path);
        set_status(msg);
    } else if (g_last_ckt_path[0] && load_ckt_from_path("/home/user/circuit.ckt")) {
        set_status("Loaded /home/user/circuit.ckt");
    } else {
        set_status("No saved circuit found at /home/user/circuit.ckt");
    }
}

/* =========================================================================
 * UI Button Layout Tables (shared by click hit-test & renderer)
 * ========================================================================= */

static const struct Rect r_preset[4] = {
    {  82, 3, 54, 18 },
    { 139, 3, 54, 18 },
    { 196, 3, 54, 18 },
    { 253, 3, 54, 18 }
};

static const struct Rect r_run   = { 317, 3, 46, 18 };
static const struct Rect r_step  = { 366, 3, 38, 18 };
static const struct Rect r_clear = { 407, 3, 42, 18 };
static const struct Rect r_save  = { 452, 3, 38, 18 };
static const struct Rect r_load  = { 493, 3, 38, 18 };
static const struct Rect r_bmp   = { 534, 3, 34, 18 };
static const struct Rect r_speed = { 571, 3, 64, 18 };

static const struct Rect r_tools[4] = {
    {  4, 38, 43, 17 }, /* Use */
    { 50, 38, 43, 17 }, /* Wire */
    {  4, 58, 43, 17 }, /* Move */
    { 50, 58, 43, 17 }  /* Del */
};

static struct Rect palette_gate_rect(int gt) {
    if (gt == G_HEX7) {
        struct Rect r = { 4, 198, 89, 18 };
        return r;
    }
    int row = gt / 2;
    int col = gt & 1;
    struct Rect r = { 4 + col * 46, 93 + row * 21, 43, 18 };
    return r;
}

static int hit_rect(int mx, int my, struct Rect r) {
    return ag_hit(mx, my, r.x, r.y, r.w, r.h);
}

/* =========================================================================
 * Wire Geometry & Smart Orthogonal Routing
 * ========================================================================= */

struct WirePath {
    int n_pts;
    int x[6];
    int y[6];
};

static int hseg_hits_other_node(const struct Circuit *c, int src, int dst,
                                int x0, int x1, int y) {
    int xa = ag_min(x0, x1), xb = ag_max(x0, x1);
    for (int i = 0; i < c->n_nodes; ++i) {
        if (i == src || i == dst) continue;
        int nx = c->nodes[i].x - 3;
        int ny = c->nodes[i].y - 3;
        int nw = g_gate_w[c->nodes[i].type] + 6;
        int nh = g_gate_h[c->nodes[i].type] + 6;
        if (y >= ny && y <= ny + nh && xb >= nx && xa <= nx + nw) {
            return 1;
        }
    }
    return 0;
}

static int vseg_hits_other_node(const struct Circuit *c, int src, int dst,
                                int x, int y0, int y1) {
    int ya = ag_min(y0, y1), yb = ag_max(y0, y1);
    for (int i = 0; i < c->n_nodes; ++i) {
        if (i == src || i == dst) continue;
        int nx = c->nodes[i].x - 3;
        int ny = c->nodes[i].y - 3;
        int nw = g_gate_w[c->nodes[i].type] + 6;
        int nh = g_gate_h[c->nodes[i].type] + 6;
        if (x >= nx && x <= nx + nw && yb >= ny && ya <= ny + nh) {
            return 1;
        }
    }
    return 0;
}

static void compute_wire_path(const struct Circuit *c, int widx, struct WirePath *wp) {
    const struct Wire *w = &c->wires[widx];
    int x0, y0, x1, y1;
    node_out_pin(&c->nodes[w->src], &x0, &y0);
    node_in_pin(&c->nodes[w->dst], w->dst_pin, &x1, &y1);

    if (x1 >= x0 + 14) {
        int cand[3];
        cand[0] = ag_clamp((x0 + x1) / 2 + (((widx % 5) - 2) * 4), x0 + 8, x1 - 8);
        cand[1] = ag_clamp(x1 - 18 - (widx % 3) * 5, x0 + 8, x1 - 8);
        cand[2] = ag_clamp(x0 + 18 + (widx % 3) * 5, x0 + 8, x1 - 8);

        for (int ci = 0; ci < 3; ++ci) {
            int midx = cand[ci];
            int blocked = hseg_hits_other_node(c, w->src, w->dst, x0 + 2, midx, y0) ||
                          vseg_hits_other_node(c, w->src, w->dst, midx, y0, y1) ||
                          hseg_hits_other_node(c, w->src, w->dst, midx, x1 - 2, y1);
            if (!blocked) {
                wp->n_pts = 4;
                wp->x[0] = x0;   wp->y[0] = y0;
                wp->x[1] = midx; wp->y[1] = y0;
                wp->x[2] = midx; wp->y[2] = y1;
                wp->x[3] = x1;   wp->y[3] = y1;
                return;
            }
        }

        /* Detour neatly through clean horizontal PCB bus lanes below chips */
        int lane = (w->dst_pin >= 0 && w->dst_pin < 4) ? w->dst_pin : (widx & 3);
        int bus_y = 206 + lane * 14;
        if (bus_y > BOARD_WORK_BOT - 8) bus_y = BOARD_WORK_BOT - 8;
        int rx = x0 + 10 + (lane & 1) * 4;
        int lx = x1 - 28 + lane * 6;
        if (lx < rx + 8) lx = x1 - 8;

        wp->n_pts = 6;
        wp->x[0] = x0; wp->y[0] = y0;
        wp->x[1] = rx; wp->y[1] = y0;
        wp->x[2] = rx; wp->y[2] = bus_y;
        wp->x[3] = lx; wp->y[3] = bus_y;
        wp->x[4] = lx; wp->y[4] = y1;
        wp->x[5] = x1; wp->y[5] = y1;
        return;
    }

    /* Backward / feedback wire (e.g. SR latch crossover or DFF/NOT loop) */
    int stub = 10 + (widx % 3) * 4;
    int rx = ag_min(x0 + stub, AG_W - 6);
    int lx = ag_max(x1 - stub, BOARD_X + 6);
    int midy;
    if (ag_abs(y1 - y0) >= 24) {
        midy = (y0 + y1) / 2 + ((widx & 1) ? 3 : -3);
    } else {
        midy = ag_max(y0, y1) + 22 + (widx % 3) * 5;
        if (midy > BOARD_WORK_BOT - 8) midy = ag_min(y0, y1) - 22;
    }

    wp->n_pts = 6;
    wp->x[0] = x0; wp->y[0] = y0;
    wp->x[1] = rx; wp->y[1] = y0;
    wp->x[2] = rx; wp->y[2] = midy;
    wp->x[3] = lx; wp->y[3] = midy;
    wp->x[4] = lx; wp->y[4] = y1;
    wp->x[5] = x1; wp->y[5] = y1;
}

static int point_near_orth_seg(int mx, int my, int x0, int y0, int x1, int y1, int tol) {
    if (x0 == x1) {
        int ya = ag_min(y0, y1) - tol, yb = ag_max(y0, y1) + tol;
        return ag_abs(mx - x0) <= tol && my >= ya && my <= yb;
    }
    if (y0 == y1) {
        int xa = ag_min(x0, x1) - tol, xb = ag_max(x0, x1) + tol;
        return ag_abs(my - y0) <= tol && mx >= xa && mx <= xb;
    }
    return 0;
}

static int find_wire_at(int mx, int my) {
    for (int i = g_ckt.n_wires - 1; i >= 0; --i) {
        struct WirePath wp;
        compute_wire_path(&g_ckt, i, &wp);
        for (int s = 0; s + 1 < wp.n_pts; ++s) {
            if (point_near_orth_seg(mx, my, wp.x[s], wp.y[s], wp.x[s + 1], wp.y[s + 1], 5)) {
                return i;
            }
        }
    }
    return -1;
}

/* =========================================================================
 * Gate Shape Renderers (Authentic Digital Logic Symbols)
 * ========================================================================= */

static void draw_hspan(int x0, int x1, int y, unsigned col) {
    if (x1 < x0) return;
    ag_rect(x0, y, x1 - x0 + 1, 1, col);
}

static void draw_and_shape(int x, int y, int w, int h, int inverted,
                           unsigned fill, unsigned border) {
    int bw = inverted ? (w - 6) : w;
    int r = h / 2;
    int flat_w = bw - r;
    if (flat_w < 8) flat_w = 8;
    int cx = x + flat_w;
    int cy = y + r;

    for (int dy = -r; dy <= r; ++dy) {
        int yy = cy + dy;
        if (yy < y || yy >= y + h) continue;
        int rem = r * r - dy * dy;
        int dx = rem > 0 ? (int)ag_isqrt((unsigned)rem) : 0;
        draw_hspan(x, cx + dx, yy, fill);
        ag_px(x, yy, border);
        ag_px(cx + dx, yy, border);
        if (yy == y || yy == y + h - 1) {
            draw_hspan(x, cx + dx, yy, border);
        }
    }
    if (inverted) {
        ag_fill_circle(x + w - 3, cy, 3, COL_PCB);
        ag_circle(x + w - 3, cy, 3, border);
    }
}

static void draw_or_shape(int x, int y, int w, int h, int is_xor, int inverted,
                          unsigned fill, unsigned border) {
    int xoff = is_xor ? 5 : 0;
    int bw = (inverted ? (w - 6) : w) - xoff;
    int half = h / 2;
    int cy = y + half;

    for (int j = 0; j < h; ++j) {
        int dy = j - half;
        int norm = (dy * dy * 100) / (half * half + 1); /* 0 at center, ~100 at top/bot */
        /* Left concave curve: bows right by 6px at center */
        int lx = x + xoff + ((100 - norm) * 6) / 100;
        /* Right ogive nose: full width at center, tapers to x + xoff + bw/3 at edges */
        int rx = x + xoff + (bw * (100 - (norm * 68) / 100)) / 100;
        if (rx < lx + 2) rx = lx + 2;
        draw_hspan(lx, rx, y + j, fill);
        ag_px(lx, y + j, border);
        ag_px(rx, y + j, border);
        if (j == 0 || j == h - 1) draw_hspan(lx, rx, y + j, border);
        if (is_xor) {
            int xl = x + ((100 - norm) * 6) / 100;
            ag_px(xl, y + j, border);
            ag_px(xl + 1, y + j, border);
        }
    }
    if (inverted) {
        ag_fill_circle(x + w - 3, cy, 3, COL_PCB);
        ag_circle(x + w - 3, cy, 3, border);
    }
}

static void draw_not_shape(int x, int y, int w, int h, unsigned fill, unsigned border) {
    int tw = w - 6;
    int cy = y + h / 2;
    ag_tri(x, y, x, y + h - 1, x + tw, cy, fill);
    ag_line(x, y, x, y + h - 1, border);
    ag_line(x, y, x + tw, cy, border);
    ag_line(x, y + h - 1, x + tw, cy, border);
    ag_fill_circle(x + w - 3, cy, 3, COL_PCB);
    ag_circle(x + w - 3, cy, 3, border);
}

static void draw_7seg_digit(int x, int y, int val, unsigned on_col, unsigned off_col) {
    unsigned char mask = g_hex7_seg[val & 15];
    unsigned glow = ag_blend(0x090e17u, on_col, 65);
    /* Segment coordinates inside a 38x58 display area */
    /* Horizontal segments: a (top), g (mid), d (bot) */
    int hy[3] = { y + 2, y + 27, y + 52 };
    int hbit[3] = { 0, 6, 3 };
    for (int i = 0; i < 3; ++i) {
        int lit = (mask & (1u << hbit[i])) != 0;
        unsigned c = lit ? on_col : off_col;
        if (lit) ag_rect(x + 5, hy[i] - 1, 26, 7, glow);
        ag_rect(x + 7, hy[i],     22, 5, c);
        ag_rect(x + 6, hy[i] + 1, 24, 3, c);
        ag_rect(x + 5, hy[i] + 2, 26, 1, c);
    }
    /* Vertical segments: f(top-L), b(top-R), e(bot-L), c(bot-R) */
    int vx[4] = { x + 2, x + 29, x + 2, x + 29 };
    int vy[4] = { y + 6, y + 6, y + 31, y + 31 };
    int vbit[4] = { 5, 1, 4, 2 };
    for (int i = 0; i < 4; ++i) {
        int lit = (mask & (1u << vbit[i])) != 0;
        unsigned c = lit ? on_col : off_col;
        if (lit) ag_rect(vx[i] - 1, vy[i] - 1, 7, 22, glow);
        ag_rect(vx[i],     vy[i] + 1, 5, 18, c);
        ag_rect(vx[i] + 1, vy[i],     3, 20, c);
    }
}

static void draw_pin_pad(int px, int py, int val, int selected, int is_out) {
    unsigned col = selected ? COL_PIN_SEL : (val ? COL_PIN_HI : COL_PIN_LO);
    if (selected) {
        ag_fill_circle(px, py, 5, ag_blend(COL_PCB, COL_PIN_SEL, 90));
    } else if (val) {
        ag_fill_circle(px, py, 4, COL_WIRE_GLOW);
    }
    ag_fill_circle(px, py, is_out ? 3 : 2, col);
    ag_circle(px, py, is_out ? 3 : 2, selected ? 0xffffffu : 0x0e1522u);
}

static void draw_node(int idx) {
    const struct Node *nd = &g_ckt.nodes[idx];
    int x = nd->x, y = nd->y;
    int w = g_gate_w[nd->type];
    int h = g_gate_h[nd->type];
    int hi = (nd->out != 0);
    int is_sel = (idx == g_sel_node || idx == g_move_node);

    unsigned fill = hi ? COL_GATE_HI : COL_GATE_BG;
    unsigned bd = is_sel ? COL_PIN_SEL : (hi ? COL_GATE_BD_HI : COL_GATE_BD);

    /* Label cleanly centered above chip */
    if (nd->label[0]) {
        int lw = ag_slen(nd->label) * 6;
        int lx = x + (w - lw) / 2;
        if (lx < BOARD_X + 2) lx = BOARD_X + 2;
        ag_text(lx, y - 10, nd->label, hi ? AG_TEXT : AG_MUTED);
    }

    switch (nd->type) {
    case G_INPUT: {
        ag_panel(x, y, w, h, hi ? 0x133036u : 0x151c2bu, bd);
        /* Toggle rocker track */
        ag_panel(x + 5, y + 6, w - 10, h - 12, AG_WELL, 0x2a3852u);
        int knob_x = hi ? (x + w - 21) : (x + 7);
        unsigned knob_c = hi ? COL_WIRE_HI : 0x526480u;
        ag_rect(knob_x, y + 8, 14, h - 16, knob_c);
        ag_text(hi ? (x + 9) : (x + w - 15), y + 10, hi ? "1" : "0",
                hi ? COL_WIRE_HI : AG_MUTED);
        break;
    }
    case G_CLOCK: {
        unsigned cbd = is_sel ? COL_PIN_SEL : (hi ? COL_CLK_HI : COL_GATE_BD);
        ag_panel(x, y, w, h, hi ? 0x112b3du : 0x151c2bu, cbd);
        /* Mini square-wave glyph */
        unsigned wc = hi ? COL_CLK_HI : AG_MUTED;
        int wy0 = y + 19, wy1 = y + 9;
        ag_line(x + 6,  wy0, x + 13, wy0, wc);
        ag_line(x + 13, wy0, x + 13, wy1, wc);
        ag_line(x + 13, wy1, x + 22, wy1, wc);
        ag_line(x + 22, wy1, x + 22, wy0, wc);
        ag_line(x + 22, wy0, x + 31, wy0, wc);
        ag_line(x + 31, wy0, x + 31, wy1, wc);
        ag_line(x + 31, wy1, x + 37, wy1, wc);
        /* Pulsing indicator dot */
        ag_fill_circle(x + w - 7, y + 7, 3, hi ? COL_CLK_HI : 0x26354du);
        break;
    }
    case G_AND:
        draw_and_shape(x, y, w, h, 0, fill, bd);
        ag_text(x + 9, y + 11, "AND", hi ? AG_TEXT : AG_MUTED);
        break;
    case G_NAND:
        draw_and_shape(x, y, w, h, 1, fill, bd);
        ag_text(x + 5, y + 11, "NAND", hi ? AG_TEXT : AG_MUTED);
        break;
    case G_OR:
        draw_or_shape(x, y, w, h, 0, 0, fill, bd);
        ag_text(x + 14, y + 11, "OR", hi ? AG_TEXT : AG_MUTED);
        break;
    case G_NOR:
        draw_or_shape(x, y, w, h, 0, 1, fill, bd);
        ag_text(x + 10, y + 11, "NOR", hi ? AG_TEXT : AG_MUTED);
        break;
    case G_XOR:
        draw_or_shape(x, y, w, h, 1, 0, fill, bd);
        ag_text(x + 14, y + 11, "XOR", hi ? AG_TEXT : AG_MUTED);
        break;
    case G_NOT:
        draw_not_shape(x, y, w, h, fill, bd);
        ag_text(x + 6, y + 9, "!", hi ? COL_WIRE_HI : AG_TEXT);
        break;
    case G_DFF: {
        ag_panel(x, y, w, h, fill, bd);
        /* IC top notch */
        ag_fill_circle(x + w / 2, y + 1, 3, COL_PCB);
        /* Pin markings: D, clock triangle >, Q */
        ag_text(x + 5, y + 9, "D", AG_MUTED);
        ag_line(x + 2, y + 24, x + 8, y + 28, COL_CLK_HI);
        ag_line(x + 8, y + 28, x + 2, y + 32, COL_CLK_HI);
        ag_text(x + w - 10, y + 16, "Q", hi ? COL_WIRE_HI : AG_MUTED);
        /* Large stored state readout in center */
        ag_text_s(x + 20, y + 13, hi ? "1" : "0", hi ? COL_WIRE_HI : 0x5c7091u, 2);
        break;
    }
    case G_LED: {
        static const unsigned led_bright[3] = { 0x22f578u, 0xff4558u, 0x38e8ffu };
        static const unsigned led_dark[3]   = { 0x133022u, 0x38151cu, 0x122b38u };
        int ci = nd->state % 3;
        if (ci < 0) ci = 0;
        unsigned col = hi ? led_bright[ci] : led_dark[ci];
        int cx = x + w / 2 + 2, cy = y + h / 2;
        ag_panel(x, y, w, h, 0x121826u, is_sel ? COL_PIN_SEL : AG_BORDER);
        if (hi) {
            ag_fill_circle(cx, cy, 12, ag_blend(0x121826u, col, 48));
            ag_fill_circle(cx, cy, 9,  ag_blend(0x121826u, col, 115));
        }
        ag_fill_circle(cx, cy, 7, col);
        ag_circle(cx, cy, 7, hi ? 0xffffffu : 0x3b4d6bu);
        /* Glass specular highlight */
        ag_rect(cx - 3, cy - 4, 2, 2, hi ? 0xffffffu : 0x627594u);
        break;
    }
    case G_HEX7: {
        int val = nd->out & 15;
        ag_panel(x, y, w, h, 0x090d16u, is_sel ? COL_PIN_SEL : AG_BORDER2);
        ag_frame(x + 2, y + 2, w - 4, h - 4, 0x1d2940u);
        /* Left input weight markings: 1, 2, 4, 8 */
        static const char *const wlbl[4] = { "1", "2", "4", "8" };
        for (int p = 0; p < 4; ++p) {
            int lit = (val >> p) & 1;
            ag_text(x + 5, y + 15 + p * 20, wlbl[p], lit ? COL_WIRE_HI : 0x4b5c78u);
        }
        /* Glowing 7-segment display */
        draw_7seg_digit(x + 24, y + 10, val, COL_WIRE_HI, 0x182234u);
        /* Hex + Decimal footer */
        char foot[16];
        foot[0] = '0'; foot[1] = 'x'; foot[2] = g_hex_chars[val];
        foot[3] = ' '; foot[4] = '('; foot[5] = 0;
        str_append_int(foot, (int)sizeof(foot), val);
        str_append_ch(foot, (int)sizeof(foot), ')');
        ag_text(x + 16, y + h - 14, foot, AG_ACCENT);
        break;
    }
    default:
        break;
    }

    /* Draw Input Pin Pads */
    int nin = g_gate_nin[nd->type];
    for (int p = 0; p < nin; ++p) {
        int px, py;
        node_in_pin(nd, p, &px, &py);
        int pv = sim_read_pin(&g_ckt, idx, p);
        draw_pin_pad(px, py, pv, 0, 0);
    }

    /* Draw Output Pin Pad */
    if (g_gate_nout[nd->type] > 0) {
        int ox, oy;
        node_out_pin(nd, &ox, &oy);
        draw_pin_pad(ox, oy, hi, (g_wire_src == idx), 1);
    }
}

/* =========================================================================
 * Wire Rendering
 * ========================================================================= */

static void draw_orth_seg(int x0, int y0, int x1, int y1, int thick, unsigned col) {
    if (x0 == x1) {
        int ya = ag_min(y0, y1), yb = ag_max(y0, y1);
        ag_rect(x0 - thick / 2, ya, thick, yb - ya + 1, col);
    } else if (y0 == y1) {
        int xa = ag_min(x0, x1), xb = ag_max(x0, x1);
        ag_rect(xa, y0 - thick / 2, xb - xa + 1, thick, col);
    } else {
        ag_line(x0, y0, x1, y1, col);
    }
}

static void draw_wires(void) {
    /* Pass 1: LOW wires first (background) */
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < g_ckt.n_wires; ++i) {
            int src = g_ckt.wires[i].src;
            int hi = (src >= 0 && src < g_ckt.n_nodes && g_ckt.nodes[src].out) ? 1 : 0;
            if (hi != pass) continue;

            int is_clk = (src >= 0 && src < g_ckt.n_nodes && g_ckt.nodes[src].type == G_CLOCK);
            unsigned core = hi ? (is_clk ? COL_CLK_HI : COL_WIRE_HI) : COL_WIRE_LO;
            unsigned glow = is_clk ? COL_CLK_GLOW : COL_WIRE_GLOW;

            struct WirePath wp;
            compute_wire_path(&g_ckt, i, &wp);
            if (hi) {
                for (int s = 0; s + 1 < wp.n_pts; ++s) {
                    draw_orth_seg(wp.x[s], wp.y[s], wp.x[s + 1], wp.y[s + 1], 3, glow);
                }
            }
            for (int s = 0; s + 1 < wp.n_pts; ++s) {
                draw_orth_seg(wp.x[s], wp.y[s], wp.x[s + 1], wp.y[s + 1], 1, core);
            }
            /* Corner solder dots for crisp schematic look */
            for (int k = 1; k + 1 < wp.n_pts; ++k) {
                ag_px(wp.x[k], wp.y[k], hi ? 0xffffffu : COL_WIRE_LO);
            }
        }
    }
}

/* =========================================================================
 * Sidebar Info / Truth Table Panel & Live Logic Analyzer
 * ========================================================================= */

static void draw_sidebar_info(void) {
    int x = 4, y = 222, w = 89, h = 116;
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);

    if (g_preset == PRESET_HALF_ADDER && !g_modified && g_ckt.n_nodes >= 6) {
        ag_text(x + 5, y + 5, g_ha_verified ? "TRUTH 4/4 OK" : "HALF ADDER",
                g_ha_verified ? AG_OK : AG_ACCENT);
        ag_rect(x + 4, y + 15, w - 8, 1, AG_BORDER);
        ag_text(x + 6, y + 19, "A B | S C", AG_MUTED);
        int cur_a = g_ckt.nodes[0].out ? 1 : 0;
        int cur_b = g_ckt.nodes[1].out ? 1 : 0;
        for (int r = 0; r < 4; ++r) {
            int a = (r >> 1) & 1, b = r & 1;
            int ry = y + 31 + r * 14;
            int act = (a == cur_a && b == cur_b);
            if (act) ag_rect(x + 3, ry - 2, w - 6, 11, 0x17344au);
            char line[16];
            line[0] = (char)('0' + a); line[1] = ' ';
            line[2] = (char)('0' + b); line[3] = ' ';
            line[4] = '|'; line[5] = ' ';
            line[6] = (char)('0' + (a ^ b)); line[7] = ' ';
            line[8] = (char)('0' + (a & b)); line[9] = 0;
            ag_text(x + 6, ry, line, act ? COL_WIRE_HI : AG_TEXT);
        }
        ag_text(x + 5, y + 92, "S = A ^ B", AG_MUTED);
        ag_text(x + 5, y + 103, "C = A & B", AG_MUTED);
    } else if (g_preset == PRESET_FULL_ADDER && !g_modified && g_ckt.n_nodes >= 10) {
        ag_text(x + 5, y + 5, g_fa_verified ? "TRUTH 8/8 OK" : "FULL ADDER",
                g_fa_verified ? AG_OK : AG_ACCENT);
        ag_rect(x + 4, y + 15, w - 8, 1, AG_BORDER);
        ag_text(x + 6, y + 18, "ABC | S Co", AG_MUTED);
        int cur_idx = ((g_ckt.nodes[0].out ? 1 : 0) << 2) |
                      ((g_ckt.nodes[1].out ? 1 : 0) << 1) |
                      (g_ckt.nodes[2].out ? 1 : 0);
        for (int r = 0; r < 8; ++r) {
            int a = (r >> 2) & 1, b = (r >> 1) & 1, ci = r & 1;
            int s = (a + b + ci) & 1, co = ((a + b + ci) >> 1) & 1;
            int ry = y + 29 + r * 10;
            int act = (r == cur_idx);
            if (act) ag_rect(x + 3, ry - 1, w - 6, 9, 0x17344au);
            char line[16];
            line[0] = (char)('0' + a);
            line[1] = (char)('0' + b);
            line[2] = (char)('0' + ci);
            line[3] = ' '; line[4] = '|'; line[5] = ' ';
            line[6] = (char)('0' + s); line[7] = ' ';
            line[8] = (char)('0' + co); line[9] = 0;
            ag_text(x + 6, ry, line, act ? COL_WIRE_HI : AG_TEXT);
        }
    } else if (g_preset == PRESET_LATCH && !g_modified && g_ckt.n_nodes >= 12) {
        ag_text(x + 5, y + 5, "STATE MEMORY", AG_ACCENT);
        ag_rect(x + 4, y + 15, w - 8, 1, AG_BORDER);
        int rv = g_ckt.nodes[0].out, sv = g_ckt.nodes[1].out;
        const char *mode = (!sv && !rv) ? "HOLD" : (sv && !rv) ? "SET" :
                           (!sv && rv) ? "RESET" : "BOTH=1";
        ag_text(x + 5, y + 20, "SR NOR:", AG_MUTED);
        ag_text(x + 49, y + 20, mode, (sv && rv) ? AG_DANGER : COL_WIRE_HI);
        ag_text(x + 5, y + 32, g_ckt.nodes[4].out ? "Q=1  /Q=0" : "Q=0  /Q=1", AG_TEXT);
        ag_rect(x + 4, y + 46, w - 8, 1, AG_BORDER);
        ag_text(x + 5, y + 52, "CLOCKED DFF:", AG_MUTED);
        ag_text(x + 5, y + 64, g_ckt.nodes[6].out ? "D = 1" : "D = 0", AG_TEXT);
        ag_text(x + 48, y + 64, g_ckt.nodes[7].out ? "CLK:1" : "CLK:0",
                g_ckt.nodes[7].out ? COL_CLK_HI : AG_MUTED);
        ag_text(x + 5, y + 76, g_ckt.nodes[10].out ? "Q_D = 1" : "Q_D = 0",
                g_ckt.nodes[10].out ? COL_WIRE_HI : AG_TEXT);
        ag_text(x + 5, y + 92, "Rising CLK", AG_MUTED);
        ag_text(x + 5, y + 102, "latches D->Q", AG_MUTED);
    } else if (g_preset == PRESET_COUNTER && !g_modified && g_ckt.n_nodes >= 14) {
        int val = g_ckt.nodes[13].out & 15;
        ag_text(x + 5, y + 5, "4-BIT COUNT", AG_ACCENT);
        ag_rect(x + 4, y + 15, w - 8, 1, AG_BORDER);
        char hx[12];
        hx[0] = '0'; hx[1] = 'x'; hx[2] = g_hex_chars[val]; hx[3] = 0;
        ag_text(x + 5, y + 21, "HEX:", AG_MUTED);
        ag_text_s(x + 34, y + 18, hx, COL_WIRE_HI, 2);
        char dec[16];
        dec[0] = 0;
        str_append(dec, (int)sizeof(dec), "DEC: ");
        str_append_int(dec, (int)sizeof(dec), val);
        ag_text(x + 5, y + 42, dec, AG_TEXT);
        char bin[16];
        bin[0] = 'B'; bin[1] = 'I'; bin[2] = 'N'; bin[3] = ':'; bin[4] = ' ';
        bin[5] = (char)('0' + ((val >> 3) & 1));
        bin[6] = (char)('0' + ((val >> 2) & 1));
        bin[7] = (char)('0' + ((val >> 1) & 1));
        bin[8] = (char)('0' + (val & 1));
        bin[9] = 0;
        ag_text(x + 5, y + 56, bin, COL_CLK_HI);
        ag_rect(x + 4, y + 70, w - 8, 1, AG_BORDER);
        char cyc[20];
        cyc[0] = 0;
        str_append(cyc, (int)sizeof(cyc), "CLK# ");
        str_append_int(cyc, (int)sizeof(cyc), (long)g_clk_cycles);
        ag_text(x + 5, y + 77, cyc, AG_MUTED);
        ag_text(x + 5, y + 91, "Space:Pause", AG_MUTED);
        ag_text(x + 5, y + 102, "T:Step +1", AG_MUTED);
    } else {
        ag_text(x + 5, y + 5, "CIRCUIT INFO", AG_ACCENT);
        ag_rect(x + 4, y + 15, w - 8, 1, AG_BORDER);
        char line[24];
        line[0] = 0;
        str_append(line, (int)sizeof(line), "Gates: ");
        str_append_int(line, (int)sizeof(line), g_ckt.n_nodes);
        str_append(line, (int)sizeof(line), "/32");
        ag_text(x + 5, y + 22, line, AG_TEXT);

        line[0] = 0;
        str_append(line, (int)sizeof(line), "Wires: ");
        str_append_int(line, (int)sizeof(line), g_ckt.n_wires);
        str_append(line, (int)sizeof(line), "/64");
        ag_text(x + 5, y + 34, line, AG_TEXT);

        ag_rect(x + 4, y + 48, w - 8, 1, AG_BORDER);
        if (g_sel_node >= 0 && g_sel_node < g_ckt.n_nodes) {
            const struct Node *nd = &g_ckt.nodes[g_sel_node];
            ag_text(x + 5, y + 54, g_type_names[nd->type], COL_WIRE_HI);
            ag_text(x + 5, y + 66, nd->label, AG_TEXT);
            line[0] = 0;
            str_append(line, (int)sizeof(line), "OUT: ");
            str_append_int(line, (int)sizeof(line), nd->out);
            ag_text(x + 5, y + 78, line, nd->out ? COL_WIRE_HI : AG_MUTED);
        } else {
            ag_text(x + 5, y + 56, "Click out->in", AG_MUTED);
            ag_text(x + 5, y + 68, "pins to wire.", AG_MUTED);
            ag_text(x + 5, y + 84, "Click INPUT", AG_MUTED);
            ag_text(x + 5, y + 96, "to toggle 0/1", AG_MUTED);
        }
    }
}

static void draw_logic_analyzer(void) {
    int x = BOARD_X + 4;
    int y = ANALYZER_Y;
    int w = BOARD_W - 8;
    int h = ANALYZER_H - 2;
    ag_panel(x, y, w, h, 0x090d16u, AG_BORDER);

    int wave_x = x + 46;
    int wave_w = w - 52;
    int step_px = wave_w / TRACE_LEN;
    if (step_px < 2) step_px = 2;

    /* Subtle vertical timing grid */
    for (int gx = wave_x; gx < x + w - 4; gx += step_px * 8) {
        ag_rect(gx, y + 2, 1, h - 4, 0x151e30u);
    }

    if (g_trace_count == 0) {
        ag_text(wave_x + 8, y + h / 2 - 3, "LOGIC ANALYZER - add gates to inspect live signals", AG_MUTED);
        return;
    }

    int start = (g_trace_filled < TRACE_LEN) ? 0 : g_trace_head;
    for (int ch = 0; ch < g_trace_count; ++ch) {
        int ni = g_trace_nodes[ch];
        if (ni < 0 || ni >= g_ckt.n_nodes) continue;
        const struct Node *nd = &g_ckt.nodes[ni];
        int ry = y + 3 + ch * 10;
        int y_hi = ry + 1;
        int y_lo = ry + 8;

        unsigned ch_col = (nd->type == G_CLOCK) ? COL_CLK_HI :
                          (nd->type == G_LED)   ? COL_WIRE_HI : AG_ACCENT;
        ag_text_clip(x + 4, ry + 1, 38, nd->label, nd->out ? ch_col : AG_MUTED);
        ag_rect(wave_x - 3, ry, 1, 9, 0x1e2a40u);

        int prev_v = -1;
        for (int s = 0; s < g_trace_filled; ++s) {
            int idx = (start + s) % TRACE_LEN;
            int v = g_trace_buf[ch][idx] ? 1 : 0;
            int sx = wave_x + s * step_px;
            if (sx + step_px >= x + w - 2) break;
            int sy = v ? y_hi : y_lo;
            if (prev_v >= 0 && prev_v != v) {
                ag_rect(sx, y_hi, 1, y_lo - y_hi + 1, ch_col);
            }
            ag_rect(sx, sy, step_px, 1, v ? ch_col : 0x32425eu);
            if (v) {
                ag_rect(sx, y_hi + 1, step_px, y_lo - y_hi - 1, ag_blend(0x090d16u, ch_col, 24));
            }
            prev_v = v;
        }
    }
}

/* =========================================================================
 * Main Screen Renderer
 * ========================================================================= */

static void render_frame(void) {
    /* 1. Clear background */
    ag_clear(AG_BG);

    /* 2. Top Studio Bar */
    ag_grad_h(0, 0, AG_W, TOP_H, 0x161d2bu, 0x1e2942u);
    ag_rect(0, TOP_H - 1, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, COL_WIRE_HI);
    ag_text(14, 8, "CircuitLab", AG_TEXT);

    static const char *const plabels[4] = { "1:H-Add", "2:F-Add", "3:Latch", "4:Count" };
    for (int i = 0; i < 4; ++i) {
        ag_button(r_preset[i].x, r_preset[i].y, r_preset[i].w, r_preset[i].h,
                  plabels[i], (g_preset == i + 1 && !g_modified), AG_ACCENT, 0, -1, -1);
    }
    ag_rect(312, 4, 1, 16, AG_BORDER);

    ag_button(r_run.x, r_run.y, r_run.w, r_run.h,
              g_running ? "Pause" : "Run", g_running, g_running ? AG_OK : AG_WARN, 0, -1, -1);
    ag_button(r_step.x, r_step.y, r_step.w, r_step.h, "Step", 0, AG_ACCENT, 0, -1, -1);
    ag_button(r_clear.x, r_clear.y, r_clear.w, r_clear.h, "Clear", 0, AG_DANGER, 0, -1, -1);
    ag_button(r_save.x, r_save.y, r_save.w, r_save.h, "Save", 0, AG_OK, 0, -1, -1);
    ag_button(r_load.x, r_load.y, r_load.w, r_load.h, "Load", 0, AG_ACCENT, 0, -1, -1);
    ag_button(r_bmp.x, r_bmp.y, r_bmp.w, r_bmp.h, "BMP", 0, AG_ACCENT2, 0, -1, -1);

    static const char *const spd_lbl[3] = { "CLK 1Hz", "CLK 2Hz", "CLK 4Hz" };
    ag_button(r_speed.x, r_speed.y, r_speed.w, r_speed.h,
              spd_lbl[g_clk_speed], 0, COL_CLK_HI, 0, -1, -1);

    /* 3. Left Component & Tool Sidebar */
    ag_rect(0, TOP_H, SIDE_W, AG_H - TOP_H - STAT_H, AG_PANEL);
    ag_rect(SIDE_W - 1, TOP_H, 1, AG_H - TOP_H - STAT_H, AG_BORDER);

    ag_text(6, 28, "TOOLS", AG_MUTED);
    static const char *const tlbl[4] = { "Use", "Wire", "Move", "Del" };
    static const unsigned tcol[4] = { AG_ACCENT, COL_PIN_SEL, AG_ACCENT2, AG_DANGER };
    for (int i = 0; i < 4; ++i) {
        ag_button(r_tools[i].x, r_tools[i].y, r_tools[i].w, r_tools[i].h,
                  tlbl[i], (g_tool == i), tcol[i], 0, -1, -1);
    }

    ag_rect(4, 79, SIDE_W - 9, 1, AG_BORDER);
    ag_text(6, 83, "ADD GATE", AG_MUTED);
    for (int gt = 0; gt < G_COUNT; ++gt) {
        struct Rect gr = palette_gate_rect(gt);
        int act = (g_tool == TOOL_PLACE && g_place_type == gt);
        ag_button(gr.x, gr.y, gr.w, gr.h, g_type_short[gt], act, COL_WIRE_HI, 0, -1, -1);
    }

    draw_sidebar_info();

    /* 4. Breadboard PCB Canvas */
    ag_rect(BOARD_X, BOARD_Y, BOARD_W, AG_H - TOP_H - STAT_H, COL_PCB);

    /* Breadboard tie-point grid */
    for (int gy = BOARD_Y + 12; gy < BOARD_WORK_BOT; gy += 16) {
        for (int gx = BOARD_X + 12; gx < AG_W - 4; gx += 16) {
            int major = (((gx - BOARD_X) % 64) == 12 && ((gy - BOARD_Y) % 64) == 12);
            ag_px(gx, gy, major ? COL_PCB_DOT2 : COL_PCB_DOT);
            if (major) {
                ag_px(gx + 1, gy, COL_PCB_DOT);
                ag_px(gx, gy + 1, COL_PCB_DOT);
            }
        }
    }

    /* Power (+5V) and Ground (GND) Breadboard Rails */
    ag_rect(BOARD_X + 6, BOARD_Y + 5, BOARD_W - 12, 1, 0x5c202cu);
    ag_text(BOARD_X + 6, BOARD_Y + 8, "+5V", 0x823444u);
    ag_rect(BOARD_X + 6, BOARD_WORK_BOT - 2, BOARD_W - 12, 1, 0x1c3659u);
    ag_text(BOARD_X + 6, BOARD_WORK_BOT - 10, "GND", 0x325785u);

    /* Preset-specific schematic section hint */
    if (g_preset == PRESET_LATCH && !g_modified) {
        for (int dx = BOARD_X + 12; dx < AG_W - 12; dx += 8) {
            ag_rect(dx, 160, 4, 1, 0x22304au);
        }
        ag_text(BOARD_X + 436, 36, "SR NOR LATCH", 0x4b6388u);
        ag_text(BOARD_X + 426, 166, "CLOCKED D-FF", 0x4b6388u);
    }

    /* Mode banner on top-right of breadboard when placing / wiring / moving */
    if (g_tool == TOOL_PLACE) {
        char hint[48];
        hint[0] = 0;
        str_append(hint, (int)sizeof(hint), "DROP: ");
        str_append(hint, (int)sizeof(hint), g_type_names[g_place_type]);
        int hw = ag_slen(hint) * 6 + 10;
        ag_panel(AG_W - hw - 8, BOARD_Y + 8, hw, 15, 0x102a36u, COL_WIRE_HI);
        ag_text(AG_W - hw - 3, BOARD_Y + 12, hint, COL_WIRE_HI);
    } else if (g_wire_src >= 0 && g_wire_src < g_ckt.n_nodes) {
        char hint[48];
        hint[0] = 0;
        str_append(hint, (int)sizeof(hint), "WIRE FROM ");
        str_append(hint, (int)sizeof(hint), g_ckt.nodes[g_wire_src].label);
        str_append(hint, (int)sizeof(hint), " -> IN PIN");
        int hw = ag_slen(hint) * 6 + 10;
        ag_panel(AG_W - hw - 8, BOARD_Y + 8, hw, 15, 0x2d240eu, COL_PIN_SEL);
        ag_text(AG_W - hw - 3, BOARD_Y + 12, hint, COL_PIN_SEL);
    } else if (g_tool == TOOL_MOVE && g_move_node >= 0 && g_move_node < g_ckt.n_nodes) {
        const char *hint = "CLICK BOARD TO MOVE GATE";
        int hw = ag_slen(hint) * 6 + 10;
        ag_panel(AG_W - hw - 8, BOARD_Y + 8, hw, 15, 0x27173au, AG_ACCENT2);
        ag_text(AG_W - hw - 3, BOARD_Y + 12, hint, AG_ACCENT2);
    } else if (g_tool == TOOL_DEL) {
        const char *hint = "DELETE MODE: CLICK GATE/WIRE";
        int hw = ag_slen(hint) * 6 + 10;
        ag_panel(AG_W - hw - 8, BOARD_Y + 8, hw, 15, 0x331419u, AG_DANGER);
        ag_text(AG_W - hw - 3, BOARD_Y + 12, hint, AG_DANGER);
    }

    /* Wires underneath gates */
    draw_wires();

    /* Logic Gates & Displays */
    for (int i = 0; i < g_ckt.n_nodes; ++i) {
        draw_node(i);
    }

    /* 5. Live 5-Channel Logic Analyzer Strip */
    draw_logic_analyzer();

    /* 6. Bottom Status Bar */
    ag_statusbar(g_status, "Space:Run T:Step 1-4:Preset Q:Quit");
}

/* =========================================================================
 * Interactive Mouse & Keyboard Handlers
 * ========================================================================= */

static int find_output_pin_at(int mx, int my) {
    int best = -1, best_d2 = 10 * 10;
    for (int i = 0; i < g_ckt.n_nodes; ++i) {
        if (g_gate_nout[g_ckt.nodes[i].type] <= 0) continue;
        int ox, oy;
        node_out_pin(&g_ckt.nodes[i], &ox, &oy);
        int dx = mx - ox, dy = my - oy;
        int d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

static int find_input_pin_at(int mx, int my, int *pin_out) {
    int best = -1, best_pin = -1, best_d2 = 10 * 10;
    for (int i = 0; i < g_ckt.n_nodes; ++i) {
        int nin = g_gate_nin[g_ckt.nodes[i].type];
        for (int p = 0; p < nin; ++p) {
            int px, py;
            node_in_pin(&g_ckt.nodes[i], p, &px, &py);
            int dx = mx - px, dy = my - py;
            int d2 = dx * dx + dy * dy;
            if (d2 <= best_d2) {
                best_d2 = d2;
                best = i;
                best_pin = p;
            }
        }
    }
    if (best >= 0 && pin_out) *pin_out = best_pin;
    return best;
}

static int find_node_body_at(int mx, int my) {
    for (int i = g_ckt.n_nodes - 1; i >= 0; --i) {
        const struct Node *nd = &g_ckt.nodes[i];
        if (ag_hit(mx, my, nd->x - 2, nd->y - 2,
                   g_gate_w[nd->type] + 4, g_gate_h[nd->type] + 4)) {
            return i;
        }
    }
    return -1;
}

static void handle_board_click(int mx, int my) {
    /* Place Gate Mode */
    if (g_tool == TOOL_PLACE) {
        if (g_ckt.n_nodes >= MAX_NODES) {
            set_status("Limit reached: max 32 gates");
            g_tool = TOOL_USE;
            return;
        }
        int w = g_gate_w[g_place_type];
        int h = g_gate_h[g_place_type];
        int gx = ((mx - w / 2 + 4) / 8) * 8;
        int gy = ((my - h / 2 + 4) / 8) * 8;
        gx = ag_clamp(gx, BOARD_X + 8, AG_W - w - 8);
        gy = ag_clamp(gy, BOARD_Y + 12, BOARD_WORK_BOT - h - 6);

        char lbl[LABEL_MAX];
        lbl[0] = 0;
        if (g_place_type == G_INPUT) {
            str_append(lbl, LABEL_MAX, "IN");
            str_append_int(lbl, LABEL_MAX, g_ckt.n_nodes + 1);
        } else if (g_place_type == G_LED) {
            str_append(lbl, LABEL_MAX, "L");
            str_append_int(lbl, LABEL_MAX, g_ckt.n_nodes + 1);
        } else {
            ag_scpy(lbl, g_type_names[g_place_type], LABEL_MAX);
        }
        int idx = ckt_add_node(&g_ckt, g_place_type, gx, gy, 0, lbl);
        if (idx >= 0) {
            g_sel_node = idx;
            g_modified = 1;
            sim_init_sync(&g_ckt);
            trace_sample();
            char msg[80];
            msg[0] = 0;
            str_append(msg, (int)sizeof(msg), "Placed ");
            str_append(msg, (int)sizeof(msg), g_type_names[g_place_type]);
            str_append(msg, (int)sizeof(msg), " - click pins to wire");
            set_status(msg);
        }
        return;
    }

    /* Delete Mode */
    if (g_tool == TOOL_DEL) {
        int ni = find_node_body_at(mx, my);
        if (ni >= 0) {
            char msg[80];
            msg[0] = 0;
            str_append(msg, (int)sizeof(msg), "Deleted gate ");
            str_append(msg, (int)sizeof(msg), g_ckt.nodes[ni].label);
            ckt_delete_node(&g_ckt, ni);
            g_sel_node = -1;
            g_wire_src = -1;
            g_move_node = -1;
            g_modified = 1;
            sim_evaluate(&g_ckt);
            trace_sample();
            set_status(msg);
            return;
        }
        int wi = find_wire_at(mx, my);
        if (wi >= 0) {
            ckt_delete_wire(&g_ckt, wi);
            g_modified = 1;
            sim_evaluate(&g_ckt);
            trace_sample();
            set_status("Deleted wire");
            return;
        }
        set_status("Click a gate or wire to delete");
        return;
    }

    /* Move Mode */
    if (g_tool == TOOL_MOVE) {
        if (g_move_node < 0) {
            int ni = find_node_body_at(mx, my);
            if (ni >= 0) {
                g_move_node = ni;
                g_sel_node = ni;
                set_status("Click destination on breadboard to move gate");
            }
        } else {
            int w = g_gate_w[g_ckt.nodes[g_move_node].type];
            int h = g_gate_h[g_ckt.nodes[g_move_node].type];
            int gx = ((mx - w / 2 + 4) / 8) * 8;
            int gy = ((my - h / 2 + 4) / 8) * 8;
            g_ckt.nodes[g_move_node].x = ag_clamp(gx, BOARD_X + 8, AG_W - w - 8);
            g_ckt.nodes[g_move_node].y = ag_clamp(gy, BOARD_Y + 12, BOARD_WORK_BOT - h - 6);
            g_move_node = -1;
            g_modified = 1;
            set_status("Moved gate");
        }
        return;
    }

    /* Wiring (active in TOOL_WIRE or directly via pin click in TOOL_USE) */
    if (g_wire_src >= 0) {
        int pin = -1;
        int dst = find_input_pin_at(mx, my, &pin);
        /* Allow clicking the body of a 1-input gate (NOT/LED) as a friendly target */
        if (dst < 0) {
            int b = find_node_body_at(mx, my);
            if (b >= 0 && b != g_wire_src && g_gate_nin[g_ckt.nodes[b].type] == 1) {
                dst = b;
                pin = 0;
            }
        }
        if (dst >= 0 && pin >= 0) {
            if (ckt_add_wire(&g_ckt, g_wire_src, dst, pin) >= 0) {
                g_modified = 1;
                sim_evaluate(&g_ckt);
                trace_sample();
                char msg[80];
                msg[0] = 0;
                str_append(msg, (int)sizeof(msg), "Wired ");
                str_append(msg, (int)sizeof(msg), g_ckt.nodes[g_wire_src].label);
                str_append(msg, (int)sizeof(msg), " -> ");
                str_append(msg, (int)sizeof(msg), g_ckt.nodes[dst].label);
                set_status(msg);
            } else {
                set_status("Wire failed (max 64 wires)");
            }
            g_wire_src = -1;
            return;
        }
        /* Clicking another output pin switches wire source; clicking empty cancels */
        int osrc = find_output_pin_at(mx, my);
        if (osrc >= 0) {
            g_wire_src = osrc;
            set_status("Wiring source switched - click an input pin");
        } else {
            g_wire_src = -1;
            set_status("Wiring cancelled");
        }
        return;
    }

    /* Starting a wire from an output pin (works in both USE and WIRE mode!) */
    int osrc = find_output_pin_at(mx, my);
    if (osrc >= 0) {
        g_wire_src = osrc;
        g_sel_node = osrc;
        char msg[80];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "Wiring from ");
        str_append(msg, (int)sizeof(msg), g_ckt.nodes[osrc].label);
        str_append(msg, (int)sizeof(msg), " -> click an input pin");
        set_status(msg);
        return;
    }

    if (g_tool == TOOL_WIRE) {
        /* In explicit Wire mode, clicking a gate body with 1 output starts wire from it */
        int bi = find_node_body_at(mx, my);
        if (bi >= 0 && g_gate_nout[g_ckt.nodes[bi].type] > 0) {
            g_wire_src = bi;
            g_sel_node = bi;
            set_status("Wire started - now click destination input pin");
        } else {
            set_status("Click an output pin (right side of a gate) first");
        }
        return;
    }

    /* TOOL_USE: interactive clicking on gates (toggle INPUT, pulse CLOCK, cycle LED) */
    int ni = find_node_body_at(mx, my);
    if (ni >= 0) {
        g_sel_node = ni;
        struct Node *nd = &g_ckt.nodes[ni];
        if (nd->type == G_INPUT) {
            nd->state ^= 1;
            sim_evaluate(&g_ckt);
            trace_sample();
            char msg[80];
            msg[0] = 0;
            str_append(msg, (int)sizeof(msg), "Switch ");
            str_append(msg, (int)sizeof(msg), nd->label);
            str_append(msg, (int)sizeof(msg), nd->state ? " = HIGH (1)" : " = LOW (0)");
            set_status(msg);
        } else if (nd->type == G_CLOCK) {
            nd->state ^= 1;
            if (nd->state) g_clk_cycles++;
            sim_evaluate(&g_ckt);
            trace_sample();
            set_status(nd->state ? "Clock toggled HIGH (rising edge)" : "Clock toggled LOW");
        } else if (nd->type == G_LED) {
            nd->state = (nd->state + 1) % 3;
            static const char *const cname[3] = { "LED color: Green", "LED color: Red", "LED color: Cyan" };
            set_status(cname[nd->state]);
        } else {
            char msg[80];
            msg[0] = 0;
            str_append(msg, (int)sizeof(msg), g_type_names[nd->type]);
            str_append_ch(msg, (int)sizeof(msg), ' ');
            str_append(msg, (int)sizeof(msg), nd->label);
            str_append(msg, (int)sizeof(msg), "  OUT=");
            str_append_int(msg, (int)sizeof(msg), nd->out);
            set_status(msg);
        }
    } else {
        g_sel_node = -1;
    }
}

static void handle_click(int mx, int my) {
    /* 1. Topbar Preset Buttons */
    for (int i = 0; i < 4; ++i) {
        if (hit_rect(mx, my, r_preset[i])) {
            load_preset(i + 1);
            return;
        }
    }

    /* 2. Topbar Action Buttons */
    if (hit_rect(mx, my, r_run)) {
        g_running = !g_running;
        set_status(g_running ? "Clock oscillator RUNNING" : "Clock oscillator PAUSED (press T to step)");
        return;
    }
    if (hit_rect(mx, my, r_step)) {
        g_running = 0;
        sim_step_clock_pulse(&g_ckt, 1);
        set_status("Stepped clock (+1 rising edge)");
        return;
    }
    if (hit_rect(mx, my, r_clear)) {
        g_preset = PRESET_CUSTOM;
        g_modified = 1;
        g_wire_src = -1;
        g_move_node = -1;
        g_sel_node = -1;
        g_clk_cycles = 0;
        ckt_clear(&g_ckt);
        trace_reset();
        set_status("Breadboard cleared - pick a gate from ADD GATE");
        return;
    }
    if (hit_rect(mx, my, r_save)) {
        action_save_ckt();
        return;
    }
    if (hit_rect(mx, my, r_load)) {
        action_load_ckt();
        return;
    }
    if (hit_rect(mx, my, r_bmp)) {
        render_frame();
        char saved[64];
        long rc = save_bmp_unique("/home/user/circuitlab", saved, (int)sizeof(saved));
        if (rc >= 0) {
            char msg[96];
            msg[0] = 0;
            str_append(msg, (int)sizeof(msg), "Exported BMP: ");
            str_append(msg, (int)sizeof(msg), saved);
            set_status(msg);
        } else {
            set_status("BMP export failed");
        }
        return;
    }
    if (hit_rect(mx, my, r_speed)) {
        g_clk_speed = (g_clk_speed + 1) % 3;
        static const char *const smsg[3] = { "Clock speed: 1 Hz", "Clock speed: 2 Hz", "Clock speed: 4 Hz" };
        set_status(smsg[g_clk_speed]);
        return;
    }

    /* 3. Left Sidebar Tools */
    for (int i = 0; i < 4; ++i) {
        if (hit_rect(mx, my, r_tools[i])) {
            g_tool = i;
            g_wire_src = -1;
            g_move_node = -1;
            static const char *const tmsg[4] = {
                "Use mode: click switches to toggle or pins to wire",
                "Wire mode: click output pin -> input pin",
                "Move mode: click gate, then click destination",
                "Delete mode: click any gate or wire to remove"
            };
            set_status(tmsg[i]);
            return;
        }
    }

    /* 4. Left Sidebar Add-Gate Palette */
    for (int gt = 0; gt < G_COUNT; ++gt) {
        if (hit_rect(mx, my, palette_gate_rect(gt))) {
            g_tool = TOOL_PLACE;
            g_place_type = gt;
            g_wire_src = -1;
            g_move_node = -1;
            char msg[80];
            msg[0] = 0;
            str_append(msg, (int)sizeof(msg), "Click breadboard to place ");
            str_append(msg, (int)sizeof(msg), g_type_names[gt]);
            set_status(msg);
            return;
        }
    }

    /* 5. Breadboard Interaction */
    if (mx >= BOARD_X && my >= BOARD_Y && my < BOARD_WORK_BOT) {
        handle_board_click(mx, my);
    }
}

static void handle_key(int k) {
    if (k >= '1' && k <= '4') {
        load_preset(k - '0');
    } else if (k == ' ') {
        g_running = !g_running;
        set_status(g_running ? "Clock oscillator RUNNING" : "Clock oscillator PAUSED");
    } else if (k == 't' || k == 'T') {
        g_running = 0;
        sim_step_clock_pulse(&g_ckt, 1);
        set_status("Stepped clock (+1 rising edge)");
    } else if (k == 'w' || k == 'W') {
        g_tool = TOOL_WIRE;
        g_wire_src = -1;
        set_status("Wire mode: click output pin -> input pin");
    } else if (k == 'u' || k == 'U') {
        g_tool = TOOL_USE;
        g_wire_src = -1;
        g_move_node = -1;
        set_status("Use mode");
    } else if (k == 'm' || k == 'M') {
        g_tool = TOOL_MOVE;
        g_move_node = -1;
        set_status("Move mode: click gate then destination");
    } else if (k == 'd' || k == 'D') {
        g_tool = TOOL_DEL;
        g_wire_src = -1;
        set_status("Delete mode: click gate or wire");
    } else if (k == 'c' || k == 'C') {
        g_preset = PRESET_CUSTOM;
        g_modified = 1;
        g_wire_src = -1;
        g_move_node = -1;
        g_sel_node = -1;
        ckt_clear(&g_ckt);
        trace_reset();
        set_status("Breadboard cleared");
    } else if (k == 's' || k == 'S') {
        action_save_ckt();
    } else if (k == 'l' || k == 'L') {
        action_load_ckt();
    } else if (k == 'b' || k == 'B') {
        render_frame();
        char saved[64];
        long rc = save_bmp_unique("/home/user/circuitlab", saved, (int)sizeof(saved));
        set_status(rc >= 0 ? "Exported BMP screenshot" : "BMP export failed");
    } else if (k == '\b') {
        g_wire_src = -1;
        g_move_node = -1;
        g_tool = TOOL_USE;
        set_status("Cancelled tool");
    }
}

/* =========================================================================
 * CLI Help & Self-Test
 * ========================================================================= */

static void print_help(void) {
    vibe_print("CircuitLab - VibeOS Digital Logic Gate & Breadboard Simulator\n");
    vibe_print("Usage:\n");
    vibe_print("  circuitlab               Launch interactive 640x360 simulator\n");
    vibe_print("  circuitlab <file.ckt>    Open a saved .ckt circuit file\n");
    vibe_print("  circuitlab --self-test   Verify truth tables, presets, and .ckt save/load\n");
    vibe_print("  circuitlab --help        Show this help message\n");
    vibe_print("\nControls:\n");
    vibe_print("  1..4   Load presets (Half Adder, Full Adder, SR/DFF Latch, 4-Bit Counter)\n");
    vibe_print("  Space  Pause / Resume clock oscillator\n");
    vibe_print("  T      Step clock (+1 rising edge)\n");
    vibe_print("  U/W/M/D  Switch tool (Use / Wire / Move / Delete)\n");
    vibe_print("  S / L  Save / Load /home/user/circuit.ckt\n");
    vibe_print("  B      Export screenshot to /home/user/circuitlab.bmp\n");
    vibe_print("  Q/Esc  Quit\n");
}

static int run_self_test(void) {
    if (!verify_half_adder()) {
        vibe_print("circuitlab: FAIL half-adder truth table\n");
        return 1;
    }
    if (!verify_full_adder()) {
        vibe_print("circuitlab: FAIL full-adder truth table\n");
        return 1;
    }
    if (!verify_latch()) {
        vibe_print("circuitlab: FAIL SR/DFF latch\n");
        return 1;
    }
    if (!verify_counter4()) {
        vibe_print("circuitlab: FAIL 4-bit binary counter\n");
        return 1;
    }

    /* Serialize Full Adder and save to /home/user/circuitlab-test.ckt */
    struct Circuit c, loaded;
    build_full_adder(&c, 1, 1, 1);
    int len = serialize_ckt(&c, g_ckt_io, (int)sizeof(g_ckt_io));
    if (len <= 0) {
        vibe_print("circuitlab: FAIL serialize\n");
        return 1;
    }

    const char *test_path = "/home/user/circuitlab-test.ckt";
    long rc = vibe_save_file(test_path, g_ckt_io, (unsigned)len);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("circuitlab: FAIL save ");
        vibe_print(test_path);
        vibe_print("\n");
        return 1;
    }

    /* Read back and verify round-trip parse + simulation */
    long rlen = vibe_read_file(test_path, g_ckt_io, (unsigned)(sizeof(g_ckt_io) - 1u));
    if (rlen <= 0) {
        vibe_print("circuitlab: FAIL read-back\n");
        return 1;
    }
    g_ckt_io[rlen] = 0;
    if (!parse_ckt(g_ckt_io, &loaded)) {
        vibe_print("circuitlab: FAIL parse round-trip\n");
        return 1;
    }
    if (loaded.n_nodes != c.n_nodes || loaded.n_wires != c.n_wires) {
        vibe_print("circuitlab: FAIL count mismatch\n");
        return 1;
    }
    /* Verify loaded Full Adder evaluates 1+1+1 -> SUM=1, Cout=1 */
    if (loaded.nodes[8].out != 1 || loaded.nodes[9].out != 1) {
        vibe_print("circuitlab: FAIL loaded simulation\n");
        return 1;
    }

    vibe_print("circuitlab: OK\n");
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
            vibe_print("circuitlab: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_help();
            return 1;
        }
    }

    if (ag_init() < 0) {
        vibe_print("circuitlab: failed to open 640x360 canvas\n");
        return 1;
    }

    /* Run startup truth-table verification for sidebar badges */
    g_ha_verified = verify_half_adder();
    g_fa_verified = verify_full_adder();

    if (open_path && load_ckt_from_path(open_path)) {
        char msg[96];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "Opened ");
        str_append(msg, (int)sizeof(msg), open_path);
        set_status(msg);
    } else {
        load_preset(PRESET_HALF_ADDER);
    }

    static const unsigned half_period_ms[3] = { 500u, 250u, 125u };
    unsigned long last_clk_ms = (unsigned long)vibe_clock_ms();
    int dirty = 1;

    while (1) {
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k <= 0) break;
            if (k == 'q' || k == 'Q' || k == 27) {
                quit = 1;
                break;
            }
            handle_key((int)k);
            dirty = 1;
        }
        if (quit) break;

        while (vibe_click() > 0) {
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            handle_click(mx, my);
            dirty = 1;
        }

        unsigned long now = (unsigned long)vibe_clock_ms();
        if (g_running && ckt_has_clock(&g_ckt)) {
            unsigned long dt = (unsigned long)(unsigned int)(now - last_clk_ms);
            if (dt >= (unsigned long)half_period_ms[g_clk_speed]) {
                last_clk_ms = now;
                sim_toggle_clocks(&g_ckt);
                trace_sample();
                dirty = 1;
            }
        } else {
            last_clk_ms = now;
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
