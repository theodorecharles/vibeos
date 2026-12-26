/* VibeTuring — Interactive Universal Turing Machine Simulator, Animated
 * Bidirectional Tape Visualizer & State-Transition Graph Explorer for VibeOS
 * (x86-64 ELF64, 640x360).
 *
 * Pure freestanding C99/GNU11, zero host libc, pure integer arithmetic.
 *
 * Studio Features (640x360):
 *   - Real 256-cell bidirectional Turing Tape with animated mechanical
 *     sprocket strip, smooth camera glide, cell-write glow flashes, centered
 *     glowing Read/Write Head, interactive click-to-cycle cells ('0'/'1'/'_'),
 *     and a full 256-cell Tape Overview Minimap
 *   - Visual State-Transition Diagram with curved bidirectional arcs,
 *     obstacle-avoiding Bezier edges, self-loops, glowing active state halo,
 *     double-ring terminal states, and animated travelling transition spark
 *   - Scrollable Transition Rule Table with live fired & next-rule indicators
 *     plus non-blank tape output inspector
 *   - 5 Classic Preloaded Verified Turing Machines (1..5):
 *       1. Binary Incrementer        (10111 -> 11000)
 *       2. Binary Palindrome Verifier (ACCEPT 10101 / REJECT 10110)
 *       3. Unary Adder               (111+11 -> 11111)
 *       4. 3-State Busy Beaver       (exact 13 steps, 6 ones)
 *       5. 4-State Busy Beaver       (exact 107 steps, 13 ones)
 *   - Controls: Run/Pause (Space), Step (n), Speed slider (1..30 steps/f),
 *     Reset (r), Fast Run-to-Halt (f), Alternate Input (a), Export Trace
 *     /home/user/turing.txt (e) & BMP /home/user/vibeturing.bmp (s)
 *   - CLI: --help, --self-test (saves /home/user/vibeturing-test.bmp,
 *     prints "vibeturing: OK", exits 0)
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* -------------------------------------------------------------------------
 * Palette Extensions (ArtCraft Dark Studio + Mechanical Neon Telemetry)
 * ------------------------------------------------------------------------- */
#define VT_CYAN         0x38bdf8u
#define VT_CYAN_BRT     0x7dd3fcu
#define VT_CYAN_DEEP    0x0e2f44u
#define VT_AMBER        0xf59e0bu
#define VT_AMBER_BRT    0xfde68au
#define VT_AMBER_DEEP   0x3d2308u
#define VT_EMERALD      0x22c55eu
#define VT_EMERALD_BRT  0x86efacu
#define VT_EMERALD_DEEP 0x103522u
#define VT_ROSE         0xf43f5eu
#define VT_ROSE_BRT     0xfda4afu
#define VT_ROSE_DEEP    0x40121eu
#define VT_VIOLET       0xa855f7u
#define VT_SLATE_CELL   0x152236u
#define VT_BLANK_CELL   0x0d121du
#define VT_ONE_CELL     0x0f3246u
#define VT_PLUS_CELL    0x37210du
#define VT_TRACK_BG     0x090d15u
#define VT_GRID_DOT     0x1a2438u
#define VT_EDGE_DIM     0x45587au
#define VT_ROW_ALT      0x111725u
#define VT_ROW_FIRED    0x35250cu
#define VT_ROW_NEXT     0x102c42u
#define VT_ROW_SEL      0x221d3bu

/* -------------------------------------------------------------------------
 * Engine & UI Geometry Constants
 * ------------------------------------------------------------------------- */
#define TAPE_LEN        256
#define TAPE_CENTER     128
#define MAX_STATES      8
#define MAX_RULES       24
#define MACHINE_COUNT   5
#define TRACE_MAX       256
#define TRACE_BUF_CAP   32768
#define TM_MAX_STEPS    100000
#define TM_FAST_LIMIT   2000

/* Tape Strip Layout */
#define TAPE_PX         6
#define TAPE_PY         50
#define TAPE_PW         628
#define TAPE_PH         87
#define TRACK_X         12
#define TRACK_Y         68
#define TRACK_W         616
#define TRACK_H         54
#define CELL_W          38
#define CELL_H          36
#define CELL_STRIDE     40
#define CELL_Y          77
#define HEAD_CX         320
#define MINI_X          12
#define MINI_Y          125
#define MINI_W          512
#define MINI_H          9

/* Split Workspace Layout */
#define GRAPH_PX        6
#define GRAPH_PY        140
#define GRAPH_PW        359
#define GRAPH_PH        169
#define GC_X            10
#define GC_Y            157
#define GC_W            351
#define GC_H            148

#define TABLE_PX        369
#define TABLE_PY        140
#define TABLE_PW        265
#define TABLE_PH        169
#define TABLE_ROW_Y     171
#define TABLE_ROW_H     13
#define TABLE_VIS_ROWS  9

/* Control Deck Layout */
#define CTRL_PX         6
#define CTRL_PY         312
#define CTRL_PW         628
#define CTRL_PH         28

/* State Kind Flags */
enum {
    ST_NORMAL = 0,
    ST_HALT   = 1,
    ST_ACCEPT = 2,
    ST_REJECT = 3
};

/* Self-loop Orientation */
enum {
    LOOP_TOP    = 0,
    LOOP_BOTTOM = 1,
    LOOP_LEFT   = 2,
    LOOP_RIGHT  = 3
};

/* Execution Status */
typedef enum {
    TM_READY = 0,
    TM_RUNNING,
    TM_PAUSED,
    TM_HALTED,
    TM_ACCEPTED,
    TM_REJECTED,
    TM_BOUNDS,
    TM_LIMIT
} TmStatus;

/* -------------------------------------------------------------------------
 * Machine & Runtime Data Structures
 * ------------------------------------------------------------------------- */
typedef struct {
    const char *name;
    const char *role;
    short x;            /* relative to GC_X (0..350) */
    short y;            /* relative to GC_Y (0..147) */
    unsigned char kind; /* ST_* */
    unsigned char loop_dir;
} TmStateDef;

typedef struct {
    unsigned char from_st;
    char read_sym;
    char write_sym;
    signed char move_dir; /* -1 = L, +1 = R, 0 = S */
    unsigned char to_st;
} TmRule;

typedef struct {
    const char *tab_label;
    const char *title;
    const char *subtitle;
    const char *init_tape;
    const char *alt_tape;
    const char *alt_btn;
    short init_offset;    /* offset relative to TAPE_CENTER */
    short alt_offset;
    unsigned char start_st;
    unsigned char blank_is_zero;
    unsigned char has_plus;
    unsigned char node_radius;
    unsigned char num_states;
    unsigned char num_rules;
    TmStateDef states[MAX_STATES];
    TmRule rules[MAX_RULES];
} TmMachineDef;

typedef struct {
    int step;
    unsigned char from_st;
    unsigned char to_st;
    char read_sym;
    char write_sym;
    signed char move_dir;
    short head_before;
    short head_after;
    char snap[22]; /* 21 chars + NUL */
} TraceEntry;

typedef struct {
    int machine_idx;
    int use_alt_input;
    char tape[TAPE_LEN];
    unsigned char cell_flash[TAPE_LEN];
    int head;
    int cam_fp;          /* head * 256 smooth camera */
    int cur_state;
    int steps;
    TmStatus status;
    int last_rule;       /* index into rules[], or -1 */
    int last_from_st;
    int last_to_st;
    signed char last_dir;
    int edge_glow;       /* 0..255 decay timer */
    int speed;           /* 1..30 steps/frame */
    int rule_scroll;
    int selected_rule;   /* user-clicked rule, or -1 */
    int focus_state;     /* user-clicked state, or -1 */
    int tape_edited;
    int pending_bmp_export;
    int trace_count;
    TraceEntry trace[TRACE_MAX];
    char toast[72];
    unsigned toast_color;
    unsigned long toast_until_ms;
    int dirty;
} VtApp;

static VtApp vt;
static char *vt_trace_buf = (char *)0;

/* -------------------------------------------------------------------------
 * 5 Classic Verified Preloaded Turing Machines
 * ------------------------------------------------------------------------- */
static const TmMachineDef vt_machines[MACHINE_COUNT] = {
    /* 1. Binary Incrementer (10111 -> 11000) */
    {
        "1:BinInc",
        "1. Binary Incrementer",
        "10111 -> 11000 (carry + rewind)",
        "10111",
        "11111",
        "11111",
        -2, -2,
        0, 0, 0, 15,
        4, 9,
        {
            { "q0",   "SEEK",   58,  84, ST_NORMAL, LOOP_TOP },
            { "q1",   "CARRY", 168,  84, ST_NORMAL, LOOP_TOP },
            { "q2",   "REW",   278,  58, ST_NORMAL, LOOP_TOP },
            { "HALT", "DONE",  278, 120, ST_HALT,   LOOP_BOTTOM }
        },
        {
            { 0, '0', '0',  1, 0 },
            { 0, '1', '1',  1, 0 },
            { 0, '_', '_', -1, 1 },
            { 1, '1', '0', -1, 1 },
            { 1, '0', '1', -1, 2 },
            { 1, '_', '1', -1, 2 },
            { 2, '0', '0', -1, 2 },
            { 2, '1', '1', -1, 2 },
            { 2, '_', '_',  1, 3 }
        }
    },

    /* 2. Binary Palindrome Verifier (ACCEPT 10101 / REJECT 10110) */
    {
        "2:Palindr",
        "2. Binary Palindrome",
        "ACCEPT 10101 / REJECT 10110",
        "10101",
        "10110",
        "10110",
        -2, -2,
        0, 0, 0, 13,
        8, 18,
        {
            { "q0",  "READ",  40,  74, ST_NORMAL, LOOP_LEFT },
            { "q1",  "SK0",  122,  36, ST_NORMAL, LOOP_TOP },
            { "q2",  "SK1",  122, 112, ST_NORMAL, LOOP_BOTTOM },
            { "q3",  "CK0",  214,  36, ST_NORMAL, LOOP_TOP },
            { "q4",  "CK1",  214, 112, ST_NORMAL, LOOP_BOTTOM },
            { "q5",  "BACK", 156,  74, ST_NORMAL, LOOP_RIGHT },
            { "ACC", "YES",  310,  44, ST_ACCEPT, LOOP_TOP },
            { "REJ", "NO",   310, 106, ST_REJECT, LOOP_BOTTOM }
        },
        {
            { 0, '0', '_',  1, 1 },
            { 0, '1', '_',  1, 2 },
            { 0, '_', '_',  1, 6 },
            { 1, '0', '0',  1, 1 },
            { 1, '1', '1',  1, 1 },
            { 1, '_', '_', -1, 3 },
            { 2, '0', '0',  1, 2 },
            { 2, '1', '1',  1, 2 },
            { 2, '_', '_', -1, 4 },
            { 3, '0', '_', -1, 5 },
            { 3, '_', '_',  1, 6 },
            { 3, '1', '1',  1, 7 },
            { 4, '1', '_', -1, 5 },
            { 4, '_', '_',  1, 6 },
            { 4, '0', '0',  1, 7 },
            { 5, '0', '0', -1, 5 },
            { 5, '1', '1', -1, 5 },
            { 5, '_', '_',  1, 0 }
        }
    },

    /* 3. Unary Adder (111+11 -> 11111) */
    {
        "3:Unary+",
        "3. Unary Adder",
        "111+11 -> 11111 (bridge & trim)",
        "111+11",
        "11+1111",
        "2+4",
        -3, -3,
        0, 0, 1, 15,
        5, 9,
        {
            { "q0",   "FIND+",  52,  78, ST_NORMAL, LOOP_TOP },
            { "q1",   "SEEK",  148,  48, ST_NORMAL, LOOP_TOP },
            { "q2",   "TRIM",  264,  48, ST_NORMAL, LOOP_TOP },
            { "q3",   "REW",   264, 110, ST_NORMAL, LOOP_BOTTOM },
            { "HALT", "SUM",   148, 110, ST_HALT,   LOOP_BOTTOM }
        },
        {
            { 0, '1', '1',  1, 0 },
            { 0, '+', '1',  1, 1 },
            { 0, '_', '_', -1, 4 },
            { 1, '1', '1',  1, 1 },
            { 1, '_', '_', -1, 2 },
            { 2, '1', '_', -1, 3 },
            { 2, '_', '_',  1, 4 },
            { 3, '1', '1', -1, 3 },
            { 3, '_', '_',  1, 4 }
        }
    },

    /* 4. 3-State Busy Beaver (Lin-Rado champion: 13 steps, 6 ones) */
    {
        "4:BB-3",
        "4. 3-State Busy Beaver",
        "Champion: 13 steps, 6 ones (0=_)",
        "",
        "",
        "Clear",
        0, 0,
        0, 1, 0, 15,
        4, 6,
        {
            { "A",    "ST-A",  66,  78, ST_NORMAL, LOOP_LEFT },
            { "B",    "ST-B", 184,  46, ST_NORMAL, LOOP_TOP },
            { "C",    "ST-C", 184, 114, ST_NORMAL, LOOP_BOTTOM },
            { "HALT", "6x1",  294, 114, ST_HALT,   LOOP_BOTTOM }
        },
        {
            { 0, '0', '1',  1, 1 },
            { 0, '1', '1', -1, 2 },
            { 1, '0', '1', -1, 0 },
            { 1, '1', '1',  1, 1 },
            { 2, '0', '1', -1, 1 },
            { 2, '1', '1',  1, 3 }
        }
    },

    /* 5. 4-State Busy Beaver (Brady champion: 107 steps, 13 ones) */
    {
        "5:BB-4",
        "5. 4-State Busy Beaver",
        "Champion: 107 steps, 13 ones (0=_)",
        "",
        "",
        "Clear",
        0, 0,
        0, 1, 0, 15,
        5, 8,
        {
            { "A",    "ST-A",  60,  50, ST_NORMAL, LOOP_LEFT },
            { "B",    "ST-B", 180,  42, ST_NORMAL, LOOP_TOP },
            { "C",    "ST-C", 294,  46, ST_NORMAL, LOOP_TOP },
            { "D",    "ST-D", 180, 110, ST_NORMAL, LOOP_BOTTOM },
            { "HALT", "13x1", 294, 110, ST_HALT,   LOOP_BOTTOM }
        },
        {
            { 0, '0', '1',  1, 1 },
            { 0, '1', '1', -1, 1 },
            { 1, '0', '1', -1, 0 },
            { 1, '1', '0', -1, 2 },
            { 2, '0', '1',  1, 4 },
            { 2, '1', '1', -1, 3 },
            { 3, '0', '1',  1, 3 },
            { 3, '1', '0',  1, 0 }
        }
    }
};

/* -------------------------------------------------------------------------
 * Freestanding String & Formatting Helpers
 * ------------------------------------------------------------------------- */
static int buf_ch(char *dst, int pos, int cap, char c) {
    if (pos < cap - 1) {
        dst[pos++] = c;
        dst[pos] = 0;
    }
    return pos;
}

static int buf_str(char *dst, int pos, int cap, const char *s) {
    while (s && *s && pos < cap - 1) {
        dst[pos++] = *s++;
    }
    if (cap > 0) dst[pos] = 0;
    return pos;
}

static int buf_int(char *dst, int pos, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    return buf_str(dst, pos, cap, tmp);
}

static int buf_signed(char *dst, int pos, int cap, int v) {
    if (v > 0) pos = buf_ch(dst, pos, cap, '+');
    return buf_int(dst, pos, cap, (long)v);
}

static int buf_pad_str(char *dst, int pos, int cap, const char *s, int width) {
    int len = ag_slen(s);
    pos = buf_str(dst, pos, cap, s);
    for (int i = len; i < width; ++i) pos = buf_ch(dst, pos, cap, ' ');
    return pos;
}

static int buf_pad_int(char *dst, int pos, int cap, long v, int width) {
    char tmp[24];
    int len = ag_int_str(tmp, v);
    for (int i = len; i < width; ++i) pos = buf_ch(dst, pos, cap, ' ');
    return buf_str(dst, pos, cap, tmp);
}

static const char *dir_str(signed char d) {
    if (d < 0) return "L";
    if (d > 0) return "R";
    return "S";
}

static const char *status_label(TmStatus st) {
    switch (st) {
    case TM_READY:    return "READY";
    case TM_RUNNING:  return "RUNNING";
    case TM_PAUSED:   return "PAUSED";
    case TM_HALTED:   return "HALTED";
    case TM_ACCEPTED: return "ACCEPT";
    case TM_REJECTED: return "REJECT";
    case TM_BOUNDS:   return "TAPE EDGE";
    case TM_LIMIT:    return "STEP LIMIT";
    }
    return "READY";
}

static unsigned status_color(TmStatus st) {
    switch (st) {
    case TM_READY:    return VT_CYAN;
    case TM_RUNNING:  return VT_AMBER;
    case TM_PAUSED:   return VT_AMBER;
    case TM_HALTED:   return VT_EMERALD;
    case TM_ACCEPTED: return VT_EMERALD_BRT;
    case TM_REJECTED: return VT_ROSE;
    case TM_BOUNDS:   return VT_ROSE;
    case TM_LIMIT:    return VT_ROSE;
    }
    return VT_CYAN;
}

static int tm_is_finished(TmStatus st) {
    return st == TM_HALTED || st == TM_ACCEPTED ||
           st == TM_REJECTED || st == TM_BOUNDS || st == TM_LIMIT;
}

/* -------------------------------------------------------------------------
 * Buffer Allocation & Toast Notifications
 * ------------------------------------------------------------------------- */
static int vt_alloc_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!vt_trace_buf) {
        vt_trace_buf = (char *)vibe_alloc((unsigned)TRACE_BUF_CAP);
        if (!vt_trace_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

static void vt_toast(const char *msg, unsigned color, unsigned long now_ms) {
    ag_scpy(vt.toast, msg, (int)sizeof(vt.toast));
    vt.toast_color = color;
    vt.toast_until_ms = now_ms + 3200ul;
    vt.dirty = 1;
}

/* -------------------------------------------------------------------------
 * Universal Turing Machine Core Engine
 * ------------------------------------------------------------------------- */
static const TmMachineDef *tm_cur_machine(void) {
    int idx = ag_clamp(vt.machine_idx, 0, MACHINE_COUNT - 1);
    return &vt_machines[idx];
}

static int tm_find_rule(const TmMachineDef *m, int state, char sym) {
    for (int i = 0; i < (int)m->num_rules; ++i) {
        const TmRule *r = &m->rules[i];
        if ((int)r->from_st == state && r->read_sym == sym) {
            return i;
        }
    }
    if (m->blank_is_zero && sym == '_') {
        for (int i = 0; i < (int)m->num_rules; ++i) {
            const TmRule *r = &m->rules[i];
            if ((int)r->from_st == state && r->read_sym == '0') {
                return i;
            }
        }
    }
    return -1;
}

static void tm_ensure_rule_visible(int r_idx) {
    const TmMachineDef *m = tm_cur_machine();
    if (r_idx < 0 || r_idx >= (int)m->num_rules) return;
    int max_scroll = ag_max(0, (int)m->num_rules - TABLE_VIS_ROWS);
    if (r_idx < vt.rule_scroll) {
        vt.rule_scroll = r_idx;
    } else if (r_idx >= vt.rule_scroll + TABLE_VIS_ROWS) {
        vt.rule_scroll = r_idx - TABLE_VIS_ROWS + 1;
    }
    vt.rule_scroll = ag_clamp(vt.rule_scroll, 0, max_scroll);
}

static void tm_load_machine(int idx, int use_alt) {
    idx = ag_clamp(idx, 0, MACHINE_COUNT - 1);
    vt.machine_idx = idx;
    vt.use_alt_input = use_alt ? 1 : 0;
    const TmMachineDef *m = &vt_machines[idx];

    for (int i = 0; i < TAPE_LEN; ++i) {
        vt.tape[i] = '_';
        vt.cell_flash[i] = 0;
    }

    const char *src = vt.use_alt_input ? m->alt_tape : m->init_tape;
    int off = vt.use_alt_input ? (int)m->alt_offset : (int)m->init_offset;
    int start_pos = ag_clamp(TAPE_CENTER + off, 0, TAPE_LEN - 1);
    if (src) {
        for (int i = 0; src[i] && start_pos + i < TAPE_LEN; ++i) {
            vt.tape[start_pos + i] = src[i];
        }
    }

    vt.head = start_pos;
    vt.cam_fp = vt.head * 256;
    vt.cur_state = (int)m->start_st;
    vt.steps = 0;
    vt.status = TM_READY;
    vt.last_rule = -1;
    vt.last_from_st = -1;
    vt.last_to_st = -1;
    vt.last_dir = 0;
    vt.edge_glow = 0;
    vt.rule_scroll = 0;
    vt.selected_rule = -1;
    vt.focus_state = -1;
    vt.tape_edited = 0;
    vt.trace_count = 0;
    vt.dirty = 1;
}

static void tm_load_custom_tape(int idx, const char *str, int rel_offset) {
    tm_load_machine(idx, 0);
    for (int i = 0; i < TAPE_LEN; ++i) vt.tape[i] = '_';
    int start_pos = ag_clamp(TAPE_CENTER + rel_offset, 0, TAPE_LEN - 1);
    if (str) {
        for (int i = 0; str[i] && start_pos + i < TAPE_LEN; ++i) {
            vt.tape[start_pos + i] = str[i];
        }
    }
    vt.head = start_pos;
    vt.cam_fp = vt.head * 256;
    vt.dirty = 1;
}

static int tm_count_ones(void) {
    int n = 0;
    for (int i = 0; i < TAPE_LEN; ++i) {
        if (vt.tape[i] == '1') ++n;
    }
    return n;
}

static void tm_extract_output(char *out, int cap) {
    int lo = TAPE_LEN, hi = -1;
    for (int i = 0; i < TAPE_LEN; ++i) {
        if (vt.tape[i] != '_') {
            if (i < lo) lo = i;
            if (i > hi) hi = i;
        }
    }
    if (hi < lo || cap <= 1) {
        if (cap > 0) out[0] = 0;
        return;
    }
    int k = 0;
    for (int i = lo; i <= hi && k < cap - 1; ++i) {
        out[k++] = vt.tape[i];
    }
    out[k] = 0;
}

static int tm_step(void) {
    const TmMachineDef *m = tm_cur_machine();
    if (tm_is_finished(vt.status)) return 0;

    unsigned char cur_kind = m->states[vt.cur_state].kind;
    if (cur_kind != ST_NORMAL) {
        if (cur_kind == ST_ACCEPT) vt.status = TM_ACCEPTED;
        else if (cur_kind == ST_REJECT) vt.status = TM_REJECTED;
        else vt.status = TM_HALTED;
        return 0;
    }

    if (vt.steps >= TM_MAX_STEPS) {
        vt.status = TM_LIMIT;
        return 0;
    }

    char sym = vt.tape[vt.head];
    int r_idx = tm_find_rule(m, vt.cur_state, sym);
    if (r_idx < 0) {
        vt.status = TM_REJECTED;
        vt.last_rule = -1;
        return 0;
    }

    const TmRule *r = &m->rules[r_idx];
    int head_before = vt.head;
    int from_st = vt.cur_state;
    int next_head = vt.head + (int)r->move_dir;

    /* Apply write */
    vt.tape[vt.head] = r->write_sym;
    vt.cell_flash[vt.head] = 255;

    /* Record transition state */
    vt.steps++;
    vt.last_rule = r_idx;
    vt.last_from_st = from_st;
    vt.last_to_st = (int)r->to_st;
    vt.last_dir = r->move_dir;
    vt.edge_glow = 255;
    vt.cur_state = (int)r->to_st;

    if (next_head < 0 || next_head >= TAPE_LEN) {
        vt.status = TM_BOUNDS;
        next_head = ag_clamp(next_head, 0, TAPE_LEN - 1);
    }
    vt.head = next_head;

    /* Append trace entry if capacity remains */
    if (vt.trace_count < TRACE_MAX) {
        TraceEntry *te = &vt.trace[vt.trace_count++];
        te->step = vt.steps;
        te->from_st = (unsigned char)from_st;
        te->to_st = r->to_st;
        te->read_sym = sym;
        te->write_sym = r->write_sym;
        te->move_dir = r->move_dir;
        te->head_before = (short)(head_before - TAPE_CENTER);
        te->head_after = (short)(vt.head - TAPE_CENTER);
        int base = ag_clamp(vt.head - 10, 0, TAPE_LEN - 21);
        for (int i = 0; i < 21; ++i) {
            te->snap[i] = vt.tape[base + i];
        }
        te->snap[21] = 0;
    }

    /* Check terminal state */
    if (vt.status != TM_BOUNDS) {
        unsigned char nk = m->states[vt.cur_state].kind;
        if (nk == ST_HALT) vt.status = TM_HALTED;
        else if (nk == ST_ACCEPT) vt.status = TM_ACCEPTED;
        else if (nk == ST_REJECT) vt.status = TM_REJECTED;
    }

    tm_ensure_rule_visible(r_idx);
    vt.dirty = 1;
    return !tm_is_finished(vt.status);
}

static void tm_run_to_halt(int limit) {
    if (tm_is_finished(vt.status)) {
        tm_load_machine(vt.machine_idx, vt.use_alt_input);
    }
    vt.status = TM_RUNNING;
    int ran = 0;
    while (!tm_is_finished(vt.status) && ran < limit) {
        tm_step();
        ++ran;
    }
    if (!tm_is_finished(vt.status)) {
        vt.status = TM_PAUSED;
    }
    vt.cam_fp = vt.head * 256;
    vt.dirty = 1;
}

static char tm_cycle_symbol(const TmMachineDef *m, char cur) {
    if (m->has_plus) {
        if (cur == '_') return '1';
        if (cur == '1') return '+';
        if (cur == '+') return '0';
        return '_';
    }
    if (cur == '_') return '0';
    if (cur == '0') return '1';
    return '_';
}

static void tm_click_cell(int idx, unsigned long now_ms) {
    if (idx < 0 || idx >= TAPE_LEN) return;
    const TmMachineDef *m = tm_cur_machine();
    char nv = tm_cycle_symbol(m, vt.tape[idx]);
    vt.tape[idx] = nv;
    vt.cell_flash[idx] = 230;
    vt.tape_edited = 1;

    /* If machine had already halted, prepare for fresh run on edited tape */
    if (tm_is_finished(vt.status)) {
        vt.cur_state = (int)m->start_st;
        vt.steps = 0;
        vt.status = TM_READY;
        vt.last_rule = -1;
        vt.last_from_st = -1;
        vt.last_to_st = -1;
        vt.edge_glow = 0;
        vt.trace_count = 0;
    }

    char msg[48];
    int p = 0;
    p = buf_str(msg, p, (int)sizeof(msg), "Cell ");
    p = buf_signed(msg, p, (int)sizeof(msg), idx - TAPE_CENTER);
    p = buf_str(msg, p, (int)sizeof(msg), " -> '");
    p = buf_ch(msg, p, (int)sizeof(msg), nv);
    p = buf_ch(msg, p, (int)sizeof(msg), '\'');
    vt_toast(msg, VT_CYAN_BRT, now_ms);
}

/* -------------------------------------------------------------------------
 * Trace & BMP Export Helpers
 * ------------------------------------------------------------------------- */
static int build_trace_text(char *out, int cap) {
    const TmMachineDef *m = tm_cur_machine();
    int p = 0;
    p = buf_str(out, p, cap, "=== VibeTuring Execution Trace ===\n");
    p = buf_str(out, p, cap, "Machine : ");
    p = buf_str(out, p, cap, m->title);
    p = buf_str(out, p, cap, " - ");
    p = buf_str(out, p, cap, m->subtitle);
    p = buf_ch(out, p, cap, '\n');

    p = buf_str(out, p, cap, "Status  : ");
    p = buf_str(out, p, cap, status_label(vt.status));
    p = buf_str(out, p, cap, " | State: ");
    p = buf_str(out, p, cap, m->states[vt.cur_state].name);
    p = buf_str(out, p, cap, " | Steps: ");
    p = buf_int(out, p, cap, (long)vt.steps);
    p = buf_str(out, p, cap, " | Head: ");
    p = buf_signed(out, p, cap, vt.head - TAPE_CENTER);
    p = buf_str(out, p, cap, " | Ones: ");
    p = buf_int(out, p, cap, (long)tm_count_ones());
    p = buf_ch(out, p, cap, '\n');

    char t_out[80];
    tm_extract_output(t_out, (int)sizeof(t_out));
    p = buf_str(out, p, cap, "Tape Out: ");
    p = buf_str(out, p, cap, t_out[0] ? t_out : "(blank)");
    p = buf_str(out, p, cap, "\n\nTransition Table:\n");

    for (int i = 0; i < (int)m->num_rules; ++i) {
        const TmRule *r = &m->rules[i];
        p = buf_str(out, p, cap, "  ");
        p = buf_pad_str(out, p, cap, m->states[r->from_st].name, 5);
        p = buf_ch(out, p, cap, r->read_sym);
        p = buf_str(out, p, cap, " -> ");
        p = buf_ch(out, p, cap, r->write_sym);
        p = buf_str(out, p, cap, ", ");
        p = buf_str(out, p, cap, dir_str(r->move_dir));
        p = buf_str(out, p, cap, ", ");
        p = buf_str(out, p, cap, m->states[r->to_st].name);
        p = buf_ch(out, p, cap, '\n');
    }

    p = buf_str(out, p, cap, "\nStep-by-Step Trace (");
    p = buf_int(out, p, cap, (long)vt.trace_count);
    p = buf_str(out, p, cap, " recorded):\n");
    p = buf_str(out, p, cap, "Step  From  Rd -> Wr Mv Next  Head  TapeWindow\n");
    p = buf_str(out, p, cap, "----  ----  --    -- -- ----  ----  ---------------------\n");

    for (int i = 0; i < vt.trace_count; ++i) {
        const TraceEntry *te = &vt.trace[i];
        p = buf_pad_int(out, p, cap, (long)te->step, 4);
        p = buf_str(out, p, cap, "  ");
        p = buf_pad_str(out, p, cap, m->states[te->from_st].name, 6);
        p = buf_ch(out, p, cap, te->read_sym);
        p = buf_str(out, p, cap, "  -> ");
        p = buf_ch(out, p, cap, te->write_sym);
        p = buf_str(out, p, cap, "  ");
        p = buf_str(out, p, cap, dir_str(te->move_dir));
        p = buf_str(out, p, cap, "  ");
        p = buf_pad_str(out, p, cap, m->states[te->to_st].name, 6);
        p = buf_pad_int(out, p, cap, (long)te->head_after, 4);
        p = buf_str(out, p, cap, "  ");
        p = buf_str(out, p, cap, te->snap);
        p = buf_ch(out, p, cap, '\n');
    }

    return p;
}

static void export_trace_txt(unsigned long now_ms) {
    if (!vt_trace_buf) return;
    int len = build_trace_text(vt_trace_buf, TRACE_BUF_CAP);
    const char *base_path = "/home/user/turing.txt";
    long rc = vibe_save_file(base_path, vt_trace_buf, (unsigned)len);
    if (rc >= 0) {
        vt_toast("Exported trace -> /home/user/turing.txt", VT_EMERALD, now_ms);
        return;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 9; ++n) {
            char alt[48];
            int k = 0;
            k = buf_str(alt, k, (int)sizeof(alt), "/home/user/turing-");
            k = buf_int(alt, k, (int)sizeof(alt), (long)n);
            k = buf_str(alt, k, (int)sizeof(alt), ".txt");
            rc = vibe_save_file(alt, vt_trace_buf, (unsigned)len);
            if (rc >= 0) {
                char msg[64];
                int m = 0;
                m = buf_str(msg, m, (int)sizeof(msg), "Exported trace -> ");
                m = buf_str(msg, m, (int)sizeof(msg), alt);
                vt_toast(msg, VT_EMERALD, now_ms);
                return;
            }
        }
        vt_toast("Trace exists: /home/user/turing.txt", VT_AMBER, now_ms);
        return;
    }
    vt_toast("Trace export failed", VT_ROSE, now_ms);
}

static void export_screenshot_bmp(unsigned long now_ms) {
    const char *base_path = "/home/user/vibeturing.bmp";
    long rc = ag_save_bmp_region(base_path, 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        vt_toast("Saved BMP -> /home/user/vibeturing.bmp", VT_EMERALD, now_ms);
        return;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 9; ++n) {
            char alt[48];
            int k = 0;
            k = buf_str(alt, k, (int)sizeof(alt), "/home/user/vibeturing-");
            k = buf_int(alt, k, (int)sizeof(alt), (long)n);
            k = buf_str(alt, k, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, 0, 0, AG_W, AG_H);
            if (rc >= 0) {
                char msg[64];
                int m = 0;
                m = buf_str(msg, m, (int)sizeof(msg), "Saved BMP -> ");
                m = buf_str(msg, m, (int)sizeof(msg), alt);
                vt_toast(msg, VT_EMERALD, now_ms);
                return;
            }
        }
        vt_toast("BMP exists: /home/user/vibeturing.bmp", VT_AMBER, now_ms);
        return;
    }
    vt_toast("BMP save failed", VT_ROSE, now_ms);
}

/* -------------------------------------------------------------------------
 * Pure-Integer Custom Drawing Helpers
 * ------------------------------------------------------------------------- */
static void vt_glow_circle(int cx, int cy, int r, unsigned rgb, int alpha) {
    if (r <= 0 || alpha <= 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)AG_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, AG_W - 1);
        unsigned *row = ag_fb + y * AG_W;
        for (int x = x0; x <= x1; ++x) {
            row[x] = ag_blend(row[x], rgb, alpha);
        }
    }
}

static void vt_text_center(int cx, int y, const char *s, unsigned rgb, int scale) {
    int len = ag_slen(s);
    if (len <= 0) return;
    int w = len * 6 * scale - scale;
    ag_text_s(cx - w / 2, y, s, rgb, scale);
}

static void vt_clip_rect(int x, int y, int w, int h, int cx0, int cy0, int cx1, int cy1, unsigned rgb) {
    int x0 = ag_max(x, cx0);
    int y0 = ag_max(y, cy0);
    int x1 = ag_min(x + w, cx1);
    int y1 = ag_min(y + h, cy1);
    if (x1 > x0 && y1 > y0) ag_rect(x0, y0, x1 - x0, y1 - y0, rgb);
}

static void vt_clip_frame(int x, int y, int w, int h, int cx0, int cy0, int cx1, int cy1, unsigned rgb) {
    vt_clip_rect(x, y, w, 1, cx0, cy0, cx1, cy1, rgb);
    vt_clip_rect(x, y + h - 1, w, 1, cx0, cy0, cx1, cy1, rgb);
    vt_clip_rect(x, y, 1, h, cx0, cy0, cx1, cy1, rgb);
    vt_clip_rect(x + w - 1, y, 1, h, cx0, cy0, cx1, cy1, rgb);
}

static void vt_clip_char(int x, int y, char ch, unsigned rgb, int scale,
                         int cx0, int cy0, int cx1, int cy1) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126 || scale < 1) return;
    const unsigned char *col = ag_font5x7[c - 32];
    for (int i = 0; i < 5; ++i) {
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) {
                vt_clip_rect(x + i * scale, y + j * scale, scale, scale,
                             cx0, cy0, cx1, cy1, rgb);
            }
        }
    }
}

static void vt_clip_text_center(int cx, int y, const char *s, unsigned rgb, int scale,
                                int cx0, int cy0, int cx1, int cy1) {
    int len = ag_slen(s);
    if (len <= 0) return;
    int w = len * 6 * scale - scale;
    int x = cx - w / 2;
    for (int i = 0; i < len; ++i) {
        vt_clip_char(x + i * 6 * scale, y, s[i], rgb, scale, cx0, cy0, cx1, cy1);
    }
}

static void vt_draw_arrowhead(int tip_x, int tip_y, int dx256, int dy256, unsigned rgb) {
    int bx = tip_x - (dx256 * 7) / 256;
    int by = tip_y - (dy256 * 7) / 256;
    int wx = (-dy256 * 4) / 256;
    int wy = (dx256 * 4) / 256;
    ag_tri(tip_x, tip_y, bx + wx, by + wy, bx - wx, by - wy, rgb);
}

static void vt_bezier_pt(int x0, int y0, int cx, int cy, int x2, int y2,
                         int t, int n, int *ox, int *oy) {
    int u = n - t;
    int d = n * n;
    *ox = (u * u * x0 + 2 * u * t * cx + t * t * x2) / d;
    *oy = (u * u * y0 + 2 * u * t * cy + t * t * y2) / d;
}

static void vt_line_clipped(int x0, int y0, int x1, int y1, int thick, unsigned rgb,
                            int bx0, int by0, int bx1, int by1) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (x0 >= bx0 && x0 < bx1 && y0 >= by0 && y0 < by1) {
            if (thick <= 1) {
                ag_px(x0, y0, rgb);
            } else {
                ag_px(x0, y0, rgb);
                if (x0 + 1 < bx1) ag_px(x0 + 1, y0, rgb);
                if (y0 + 1 < by1) ag_px(x0, y0 + 1, rgb);
                if (x0 - 1 >= bx0) ag_px(x0 - 1, y0, rgb);
                if (y0 - 1 >= by0) ag_px(x0, y0 - 1, rgb);
            }
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* -------------------------------------------------------------------------
 * UI Component 1: Top Bar & Preset Selector Row
 * ------------------------------------------------------------------------- */
static void render_topbar(void) {
    ag_grad_h(0, 0, AG_W, 24, 0x131b2bu, 0x1e2944u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, VT_CYAN);
    ag_text(14, 8, "VIBETURING", AG_TEXT);
    ag_text(84, 8, "Universal Turing Machine Studio", AG_MUTED);

    /* Status Pill */
    const char *st_txt = status_label(vt.status);
    unsigned st_col = status_color(vt.status);
    int sw = ag_slen(st_txt) * 6;
    int px = AG_W - sw - 28;
    ag_panel(px, 4, sw + 22, 16, ag_blend(AG_WELL, st_col, 36), st_col);
    ag_fill_circle(px + 7, 12, 3, st_col);
    ag_text(px + 14, 8, st_txt, 0xffffffu);
}

static int render_preset_bar(int clicked, int mx, int my, unsigned long now_ms) {
    static const int btn_w[MACHINE_COUNT] = { 96, 110, 104, 98, 104 };
    int x = 6;
    int y = 26;
    int h = 21;

    for (int i = 0; i < MACHINE_COUNT; ++i) {
        int active = (vt.machine_idx == i);
        unsigned acc = (i >= 3) ? VT_AMBER : VT_CYAN;
        if (ag_button(x, y, btn_w[i], h, vt_machines[i].tab_label,
                      active, acc, clicked, mx, my)) {
            tm_load_machine(i, 0);
            char msg[64];
            int p = 0;
            p = buf_str(msg, p, (int)sizeof(msg), "Loaded ");
            p = buf_str(msg, p, (int)sizeof(msg), vt_machines[i].title);
            vt_toast(msg, acc, now_ms);
        }
        x += btn_w[i] + 3;
    }

    /* Context Alternate Input / Clear Button */
    const TmMachineDef *m = tm_cur_machine();
    const char *alt_lbl = vt.use_alt_input ? m->init_tape : m->alt_btn;
    if (!alt_lbl || !alt_lbl[0]) alt_lbl = "Clear";
    if (ag_button(x + 1, y, 60, h, alt_lbl, vt.use_alt_input, VT_VIOLET, clicked, mx, my)) {
        if (m->alt_tape[0]) {
            tm_load_machine(vt.machine_idx, !vt.use_alt_input);
            char msg[64];
            int p = 0;
            p = buf_str(msg, p, (int)sizeof(msg), "Input tape -> ");
            p = buf_str(msg, p, (int)sizeof(msg),
                        vt.use_alt_input ? m->alt_tape : m->init_tape);
            vt_toast(msg, VT_VIOLET, now_ms);
        } else {
            tm_load_machine(vt.machine_idx, 0);
            vt_toast("Cleared 256-cell tape", VT_CYAN, now_ms);
        }
    }

    /* Quit Button */
    if (ag_button(594, y, 40, h, "Quit", 0, VT_ROSE, clicked, mx, my)) {
        return 1;
    }
    return 0;
}

/* -------------------------------------------------------------------------
 * UI Component 2: Animated Mechanical Bidirectional Tape Strip
 * ------------------------------------------------------------------------- */
static void render_tape_strip(int clicked, int mx, int my, unsigned long now_ms) {
    const TmMachineDef *m = tm_cur_machine();
    ag_panel(TAPE_PX, TAPE_PY, TAPE_PW, TAPE_PH, AG_PANEL, AG_BORDER2);

    /* Tape Header: Machine Title + Live Telemetry */
    char hdr[64];
    int p = 0;
    p = buf_str(hdr, p, (int)sizeof(hdr), m->title);
    p = buf_str(hdr, p, (int)sizeof(hdr), " | ");
    p = buf_str(hdr, p, (int)sizeof(hdr), m->subtitle);
    ag_text_clip(TAPE_PX + 7, TAPE_PY + 5, 345, hdr, AG_TEXT);

    /* Right Telemetry Counters */
    int tx = 360;
    char tb[24];
    ag_text(tx, TAPE_PY + 5, "STEP:", AG_MUTED);
    ag_int_str(tb, (long)vt.steps);
    ag_text(tx + 31, TAPE_PY + 5, tb, VT_AMBER_BRT);

    tx = 434;
    ag_text(tx, TAPE_PY + 5, "HEAD:", AG_MUTED);
    p = buf_signed(tb, 0, (int)sizeof(tb), vt.head - TAPE_CENTER);
    (void)p;
    ag_text(tx + 31, TAPE_PY + 5, tb, VT_CYAN_BRT);

    tx = 498;
    ag_text(tx, TAPE_PY + 5, "1s:", AG_MUTED);
    ag_int_str(tb, (long)tm_count_ones());
    ag_text(tx + 19, TAPE_PY + 5, tb, VT_EMERALD_BRT);

    tx = 548;
    ag_text(tx, TAPE_PY + 5, "ST:", AG_MUTED);
    unsigned st_col = status_color(vt.status);
    ag_panel(tx + 19, TAPE_PY + 3, 60, 11, ag_blend(AG_WELL, st_col, 48), st_col);
    vt_text_center(tx + 49, TAPE_PY + 5, m->states[vt.cur_state].name, 0xffffffu, 1);

    /* Mechanical Tape Track Well */
    ag_panel(TRACK_X, TRACK_Y, TRACK_W, TRACK_H, VT_TRACK_BG, AG_BORDER);
    int clip_x0 = TRACK_X + 2;
    int clip_x1 = TRACK_X + TRACK_W - 2;
    int clip_y0 = TRACK_Y + 1;
    int clip_y1 = TRACK_Y + TRACK_H - 1;

    /* Animated Mechanical Sprocket Holes (top & bottom rail) */
    int cam_px = (vt.cam_fp * CELL_STRIDE) >> 8;
    int sp_off = (cam_px % 16 + 16) % 16;
    for (int sx = TRACK_X + 4 - sp_off; sx < TRACK_X + TRACK_W - 4; sx += 16) {
        vt_clip_rect(sx, TRACK_Y + 2, 7, 3, clip_x0, clip_y0, clip_x1, clip_y1, 0x1d273au);
        vt_clip_rect(sx, TRACK_Y + TRACK_H - 5, 7, 3, clip_x0, clip_y0, clip_x1, clip_y1, 0x1d273au);
    }

    /* Render Visible Bidirectional Tape Cells */
    int center_cell = vt.cam_fp >> 8;
    int head_x0 = HEAD_CX - CELL_W / 2;
    unsigned head_col = status_color(vt.status);
    int pulse = (ag_sin256((int)((now_ms / 6ul) % 360ul)) + 256) >> 1; /* 0..256 */

    /* Soft Glow Aura Behind Centered Read/Write Head */
    ag_rect_a(head_x0 - 4, TRACK_Y + 2, CELL_W + 8, TRACK_H - 4,
              head_col, 24 + (pulse >> 4));

    for (int d = -9; d <= 9; ++d) {
        int ci = center_cell + d;
        if (ci < 0 || ci >= TAPE_LEN) continue;

        int cell_px_fp = (ci * 256 - vt.cam_fp) * CELL_STRIDE;
        int cell_cx = HEAD_CX + (cell_px_fp >> 8);
        int cx = cell_cx - CELL_W / 2;
        if (cx + CELL_W < clip_x0 || cx > clip_x1) continue;

        /* Hit test click to cycle symbol */
        if (clicked && mx >= clip_x0 && mx < clip_x1 &&
            ag_hit(mx, my, cx, CELL_Y, CELL_W, CELL_H)) {
            tm_click_cell(ci, now_ms);
        }

        char sym = vt.tape[ci];
        int is_head = (ci == vt.head);
        unsigned bg = VT_BLANK_CELL;
        unsigned bd = 0x25324au;
        unsigned fg = 0x3b4d6du;

        if (sym == '0') {
            bg = VT_SLATE_CELL;
            bd = 0x34527cu;
            fg = 0x93c5fdu;
        } else if (sym == '1') {
            bg = VT_ONE_CELL;
            bd = VT_CYAN;
            fg = 0xe0f7ffu;
        } else if (sym == '+') {
            bg = VT_PLUS_CELL;
            bd = VT_AMBER;
            fg = VT_AMBER_BRT;
        }

        /* Recent write flash glow */
        if (vt.cell_flash[ci] > 0) {
            int fl = (int)vt.cell_flash[ci];
            bg = ag_blend(bg, VT_AMBER, fl / 3);
            bd = ag_blend(bd, VT_AMBER_BRT, fl / 2);
        }

        if (is_head) {
            bg = ag_blend(bg, head_col, 48 + (pulse >> 4));
            bd = head_col;
        }

        vt_clip_rect(cx, CELL_Y, CELL_W, CELL_H, clip_x0, clip_y0, clip_x1, clip_y1, bg);
        vt_clip_frame(cx, CELL_Y, CELL_W, CELL_H, clip_x0, clip_y0, clip_x1, clip_y1, bd);
        if (sym == '1' || is_head) {
            vt_clip_rect(cx + 1, CELL_Y + 1, CELL_W - 2, 2,
                         clip_x0, clip_y0, clip_x1, clip_y1,
                         is_head ? head_col : ag_blend(bg, VT_CYAN, 110));
        }

        /* Cell signed index caption */
        char idx_s[8];
        buf_signed(idx_s, 0, (int)sizeof(idx_s), ci - TAPE_CENTER);
        vt_clip_text_center(cell_cx, CELL_Y + 3, idx_s,
                            is_head ? 0xffffffu : 0x526588u, 1,
                            clip_x0, clip_y0, clip_x1, clip_y1);

        /* Crisp 2x Symbol Glyph */
        char sym_s[2];
        sym_s[0] = sym;
        sym_s[1] = 0;
        vt_clip_text_center(cell_cx, CELL_Y + 14, sym_s, fg, 2,
                            clip_x0, clip_y0, clip_x1, clip_y1);
    }

    /* Animated Glowing Mechanical Read/Write Head Frame & Pointers */
    ag_frame(head_x0 - 2, CELL_Y - 2, CELL_W + 4, CELL_H + 4, head_col);
    ag_frame(head_x0 - 1, CELL_Y - 1, CELL_W + 2, CELL_H + 2,
             ag_blend(head_col, 0xffffffu, 80 + (pulse >> 2)));

    /* Top Mechanical Housing & Downward Pointer Triangle */
    ag_panel(HEAD_CX - 18, TRACK_Y - 3, 36, 9, AG_PANEL2, head_col);
    ag_tri(HEAD_CX - 6, TRACK_Y + 6, HEAD_CX + 6, TRACK_Y + 6, HEAD_CX, TRACK_Y + 11, head_col);
    ag_fill_circle(HEAD_CX, TRACK_Y + 1, 2, ag_blend(head_col, 0xffffffu, pulse >> 1));

    /* Last Move Direction Chevron on Head Housing */
    if (vt.last_dir < 0) {
        ag_text(HEAD_CX - 14, TRACK_Y - 2, "<", VT_AMBER_BRT);
    } else if (vt.last_dir > 0) {
        ag_text(HEAD_CX + 9, TRACK_Y - 2, ">", VT_AMBER_BRT);
    }

    /* Bottom Upward Pointer Triangle */
    ag_tri(HEAD_CX - 6, TRACK_Y + TRACK_H - 4, HEAD_CX + 6, TRACK_Y + TRACK_H - 4,
           HEAD_CX, TRACK_Y + TRACK_H - 9, head_col);

    /* Full 256-Cell Bidirectional Minimap Scrubber (2px per cell = 512px) */
    ag_panel(MINI_X, MINI_Y, MINI_W, MINI_H, AG_WELL, AG_BORDER);
    for (int i = 0; i < TAPE_LEN; ++i) {
        char c = vt.tape[i];
        if (c == '_') continue;
        unsigned col = (c == '1') ? VT_CYAN : ((c == '+') ? VT_AMBER : 0x5278b0u);
        ag_rect(MINI_X + i * 2, MINI_Y + 1, 2, MINI_H - 2, col);
    }
    /* Origin marker tick (cell 128) */
    ag_rect(MINI_X + TAPE_CENTER * 2, MINI_Y, 1, MINI_H, 0x3b4d6du);
    /* Head cursor on minimap */
    int mh = MINI_X + vt.head * 2;
    ag_rect(ag_clamp(mh - 1, MINI_X + 1, MINI_X + MINI_W - 4), MINI_Y + 1, 3, MINI_H - 2, 0xffffffu);

    /* Click minimap to move head when not running */
    if (clicked && vt.status != TM_RUNNING && ag_hit(mx, my, MINI_X, MINI_Y, MINI_W, MINI_H)) {
        int new_head = ag_clamp((mx - MINI_X) / 2, 0, TAPE_LEN - 1);
        vt.head = new_head;
        char msg[40];
        p = buf_str(msg, 0, (int)sizeof(msg), "Head -> cell ");
        p = buf_signed(msg, p, (int)sizeof(msg), new_head - TAPE_CENTER);
        vt_toast(msg, VT_CYAN, now_ms);
    }

    /* Tape Click Hint */
    ag_text(MINI_X + MINI_W + 6, MINI_Y + 1, "Click cell:0/1/_", AG_MUTED);
}

/* -------------------------------------------------------------------------
 * UI Component 3: Visual State-Transition Graph Explorer
 * ------------------------------------------------------------------------- */
static void build_edge_label(const TmMachineDef *m, int u, int v,
                             char *line1, char *line2) {
    int idxs[4];
    int cnt = 0;
    for (int i = 0; i < (int)m->num_rules && cnt < 4; ++i) {
        if ((int)m->rules[i].from_st == u && (int)m->rules[i].to_st == v) {
            idxs[cnt++] = i;
        }
    }
    line1[0] = 0;
    line2[0] = 0;
    if (cnt == 0) return;

    /* Compact merge if two rules both preserve symbol with same direction */
    if (cnt == 2) {
        const TmRule *a = &m->rules[idxs[0]];
        const TmRule *b = &m->rules[idxs[1]];
        if (a->read_sym == a->write_sym && b->read_sym == b->write_sym &&
            a->move_dir == b->move_dir) {
            int p = 0;
            p = buf_ch(line1, p, 16, a->read_sym);
            p = buf_ch(line1, p, 16, ',');
            p = buf_ch(line1, p, 16, b->read_sym);
            p = buf_ch(line1, p, 16, ':');
            p = buf_str(line1, p, 16, dir_str(a->move_dir));
            return;
        }
    }

    /* Format up to 2 crisp lines: "r:w,D" */
    for (int k = 0; k < cnt && k < 2; ++k) {
        const TmRule *r = &m->rules[idxs[k]];
        char *dst = (k == 0) ? line1 : line2;
        int p = 0;
        p = buf_ch(dst, p, 16, r->read_sym);
        p = buf_ch(dst, p, 16, ':');
        p = buf_ch(dst, p, 16, r->write_sym);
        p = buf_ch(dst, p, 16, ',');
        p = buf_str(dst, p, 16, dir_str(r->move_dir));
    }
}

static void draw_edge_pill(int cx, int cy, const char *l1, const char *l2,
                           int hi_fired, int hi_next, int hi_sel) {
    int w1 = ag_slen(l1) * 6;
    int w2 = ag_slen(l2) * 6;
    int tw = ag_max(w1, w2);
    if (tw <= 0) return;
    int lines = (l2[0] != 0) ? 2 : 1;
    int pw = tw + 6;
    int ph = lines == 2 ? 17 : 10;
    int px = ag_clamp(cx - pw / 2, GC_X + 2, GC_X + GC_W - pw - 2);
    int py = ag_clamp(cy - ph / 2, GC_Y + 2, GC_Y + GC_H - ph - 2);

    unsigned bg = 0x0d1422u;
    unsigned bd = 0x26344eu;
    unsigned fg = 0x9fb2d0u;

    if (hi_fired) {
        bg = VT_AMBER_DEEP;
        bd = VT_AMBER;
        fg = VT_AMBER_BRT;
    } else if (hi_sel) {
        bg = VT_ROW_SEL;
        bd = VT_VIOLET;
        fg = 0xe9d5ffu;
    } else if (hi_next) {
        bg = VT_CYAN_DEEP;
        bd = VT_CYAN;
        fg = VT_CYAN_BRT;
    }

    ag_panel(px, py, pw, ph, bg, bd);
    vt_text_center(px + pw / 2, py + 2, l1, fg, 1);
    if (lines == 2) {
        vt_text_center(px + pw / 2, py + 10, l2, fg, 1);
    }
}

typedef struct {
    int cx;
    int cy;
    char l1[16];
    char l2[16];
    unsigned char hi_fired;
    unsigned char hi_next;
    unsigned char hi_sel;
} EdgeLabelJob;

static void render_state_graph(int clicked, int mx, int my, unsigned long now_ms) {
    const TmMachineDef *m = tm_cur_machine();
    ag_panel(GRAPH_PX, GRAPH_PY, GRAPH_PW, GRAPH_PH, AG_PANEL, AG_BORDER);

    /* Header Bar */
    ag_text(GRAPH_PX + 7, GRAPH_PY + 5, "STATE TRANSITION GRAPH", AG_TEXT);
    if (vt.last_rule >= 0 && vt.last_rule < (int)m->num_rules) {
        const TmRule *r = &m->rules[vt.last_rule];
        char ftxt[32];
        int p = 0;
        p = buf_str(ftxt, p, (int)sizeof(ftxt), m->states[r->from_st].name);
        p = buf_ch(ftxt, p, (int)sizeof(ftxt), ',');
        p = buf_ch(ftxt, p, (int)sizeof(ftxt), r->read_sym);
        p = buf_str(ftxt, p, (int)sizeof(ftxt), "->");
        p = buf_ch(ftxt, p, (int)sizeof(ftxt), r->write_sym);
        p = buf_ch(ftxt, p, (int)sizeof(ftxt), ',');
        p = buf_str(ftxt, p, (int)sizeof(ftxt), dir_str(r->move_dir));
        p = buf_ch(ftxt, p, (int)sizeof(ftxt), ',');
        p = buf_str(ftxt, p, (int)sizeof(ftxt), m->states[r->to_st].name);
        int fw = ag_slen(ftxt) * 6;
        ag_panel(GRAPH_PX + GRAPH_PW - fw - 12, GRAPH_PY + 3, fw + 8, 11,
                 VT_AMBER_DEEP, VT_AMBER);
        ag_text(GRAPH_PX + GRAPH_PW - fw - 8, GRAPH_PY + 5, ftxt, VT_AMBER_BRT);
    } else {
        ag_text(GRAPH_PX + GRAPH_PW - 102, GRAPH_PY + 5, "Click node: rules", AG_MUTED);
    }

    /* Graph Canvas + Subtle Dot Grid */
    ag_panel(GC_X, GC_Y, GC_W, GC_H, 0x0a0f19u, AG_BORDER);
    for (int gy = GC_Y + 12; gy < GC_Y + GC_H - 4; gy += 16) {
        for (int gx = GC_X + 12; gx < GC_X + GC_W - 4; gx += 16) {
            ag_px(gx, gy, VT_GRID_DOT);
        }
    }

    int ns = (int)m->num_states;
    int R = (int)m->node_radius;
    int next_rule = tm_is_finished(vt.status)
                        ? -1
                        : tm_find_rule(m, vt.cur_state, vt.tape[vt.head]);

    /* Adjacency presence matrix */
    unsigned char adj[MAX_STATES][MAX_STATES];
    vu_memset(adj, 0, sizeof(adj));
    for (int i = 0; i < (int)m->num_rules; ++i) {
        adj[m->rules[i].from_st][m->rules[i].to_st] = 1;
    }

    /* Defer label pills until after curves & nodes */
    EdgeLabelJob labels[24];
    int label_count = 0;
    int bx0 = GC_X + 1, by0 = GC_Y + 1, bx1 = GC_X + GC_W - 1, by1 = GC_Y + GC_H - 1;
    int spark_phase = (int)((now_ms / 24ul) % 16ul);

    /* Draw All Directed Edges */
    for (int u = 0; u < ns; ++u) {
        for (int v = 0; v < ns; ++v) {
            if (!adj[u][v]) continue;

            int hi_fired = (vt.last_rule >= 0 && vt.last_from_st == u && vt.last_to_st == v);
            int hi_next = (next_rule >= 0 &&
                           (int)m->rules[next_rule].from_st == u &&
                           (int)m->rules[next_rule].to_st == v);
            int hi_sel = (vt.selected_rule >= 0 &&
                          (int)m->rules[vt.selected_rule].from_st == u &&
                          (int)m->rules[vt.selected_rule].to_st == v);

            unsigned col = VT_EDGE_DIM;
            int thick = 1;
            if (hi_fired) {
                col = ag_blend(VT_AMBER, VT_AMBER_BRT, vt.edge_glow >> 1);
                thick = 2;
            } else if (hi_sel) {
                col = VT_VIOLET;
                thick = 2;
            } else if (hi_next) {
                col = VT_CYAN;
                thick = 2;
            }

            int x0 = GC_X + m->states[u].x;
            int y0 = GC_Y + m->states[u].y;

            if (u == v) {
                /* Self-loop arc protruding outward in state's loop_dir */
                int dir = (int)m->states[u].loop_dir;
                int dx = 0, dy = 0;
                if (dir == LOOP_TOP) dy = -1;
                else if (dir == LOOP_BOTTOM) dy = 1;
                else if (dir == LOOP_LEFT) dx = -1;
                else dx = 1;
                int px = -dy, py = dx;

                int span = (R <= 13) ? (R + 11) : (R + 15);
                int arm = (R <= 13) ? 15 : 19;
                int sx = x0 + dx * (R - 2) - px * 6;
                int sy = y0 + dy * (R - 2) - py * 6;
                int ex = x0 + dx * (R - 1) + px * 6;
                int ey = y0 + dy * (R - 1) + py * 6;
                int c1x = x0 + dx * (span + 8) - px * arm;
                int c1y = y0 + dy * (span + 8) - py * arm;
                int c2x = x0 + dx * (span + 8) + px * arm;
                int c2y = y0 + dy * (span + 8) + py * arm;

                int prev_x = sx, prev_y = sy;
                int last_tx = 0, last_ty = 0;
                int spark_x = sx, spark_y = sy;

                for (int t = 1; t <= 16; ++t) {
                    int w = 16 - t;
                    int denom = 16 * 16 * 16;
                    int nx = (w * w * w * sx + 3 * w * w * t * c1x +
                              3 * w * t * t * c2x + t * t * t * ex) / denom;
                    int ny = (w * w * w * sy + 3 * w * w * t * c1y +
                              3 * w * t * t * c2y + t * t * t * ey) / denom;
                    vt_line_clipped(prev_x, prev_y, nx, ny, thick, col, bx0, by0, bx1, by1);
                    if (t == spark_phase) { spark_x = nx; spark_y = ny; }
                    if (t == 16) { last_tx = nx - prev_x; last_ty = ny - prev_y; }
                    prev_x = nx;
                    prev_y = ny;
                }

                int tlen = (int)ag_isqrt((unsigned)(last_tx * last_tx + last_ty * last_ty));
                if (tlen > 0) {
                    vt_draw_arrowhead(ex, ey, (last_tx * 256) / tlen, (last_ty * 256) / tlen, col);
                }
                if (hi_fired) {
                    vt_glow_circle(spark_x, spark_y, 4, VT_AMBER, 130);
                    ag_fill_circle(spark_x, spark_y, 2, 0xffffffu);
                }

                if (label_count < 24) {
                    EdgeLabelJob *jb = &labels[label_count++];
                    int loff = (R <= 13) ? (R + 17) : (R + 21);
                    jb->cx = x0 + dx * (loff + 2);
                    jb->cy = y0 + dy * loff;
                    if (dir == LOOP_LEFT) jb->cx -= 8;
                    if (dir == LOOP_RIGHT) jb->cx += 10;
                    build_edge_label(m, u, v, jb->l1, jb->l2);
                    jb->hi_fired = (unsigned char)hi_fired;
                    jb->hi_next = (unsigned char)hi_next;
                    jb->hi_sel = (unsigned char)hi_sel;
                }
                continue;
            }

            /* Distinct nodes u -> v */
            int x2 = GC_X + m->states[v].x;
            int y2 = GC_Y + m->states[v].y;
            int dx = x2 - x0;
            int dy = y2 - y0;
            int len = (int)ag_isqrt((unsigned)(dx * dx + dy * dy));
            if (len < 1) len = 1;
            int px256 = (-dy * 256) / len;
            int py256 = (dx * 256) / len;

            /* Determine curvature: symmetric bend for bidirectional pairs, or dodge obstacles */
            int bend = 0;
            if (adj[v][u]) {
                bend = 24;
            } else {
                for (int k = 0; k < ns; ++k) {
                    if (k == u || k == v) continue;
                    int kx = GC_X + m->states[k].x;
                    int ky = GC_Y + m->states[k].y;
                    int proj = (kx - x0) * dx + (ky - y0) * dy;
                    if (proj > 0 && proj < len * len) {
                        int dperp = ((kx - x0) * (-dy) + (ky - y0) * dx) / len;
                        if (ag_abs(dperp) < R + 13) {
                            bend = (dperp >= 0) ? -34 : 34;
                            break;
                        }
                    }
                }
            }

            int cx = (x0 + x2) / 2 + (px256 * bend) / 256;
            int cy = (y0 + y2) / 2 + (py256 * bend) / 256;

            int pts_x[17], pts_y[17];
            for (int t = 0; t <= 16; ++t) {
                vt_bezier_pt(x0, y0, cx, cy, x2, y2, t, 16, &pts_x[t], &pts_y[t]);
            }

            int end_idx = 16;
            int tip_x = pts_x[16], tip_y = pts_y[16];
            int prev_tip_x = pts_x[15], prev_tip_y = pts_y[15];
            int r_end2 = (R + 2) * (R + 2);
            for (int t = 1; t <= 16; ++t) {
                int rx = pts_x[t] - x2;
                int ry = pts_y[t] - y2;
                if (rx * rx + ry * ry <= r_end2) {
                    end_idx = t;
                    tip_x = pts_x[t - 1];
                    tip_y = pts_y[t - 1];
                    /* Interpolate closer to exact rim */
                    int sx = pts_x[t] - pts_x[t - 1];
                    int sy = pts_y[t] - pts_y[t - 1];
                    for (int s = 1; s <= 4; ++s) {
                        int qx = pts_x[t - 1] + (sx * s) / 4;
                        int qy = pts_y[t - 1] + (sy * s) / 4;
                        int qdx = qx - x2, qdy = qy - y2;
                        if (qdx * qdx + qdy * qdy <= r_end2) break;
                        tip_x = qx;
                        tip_y = qy;
                    }
                    prev_tip_x = pts_x[t - 1];
                    prev_tip_y = pts_y[t - 1];
                    if (prev_tip_x == tip_x && prev_tip_y == tip_y && t >= 2) {
                        prev_tip_x = pts_x[t - 2];
                        prev_tip_y = pts_y[t - 2];
                    }
                    break;
                }
            }

            for (int t = 1; t < end_idx; ++t) {
                vt_line_clipped(pts_x[t - 1], pts_y[t - 1], pts_x[t], pts_y[t],
                                thick, col, bx0, by0, bx1, by1);
            }
            if (end_idx >= 1) {
                vt_line_clipped(pts_x[end_idx - 1], pts_y[end_idx - 1], tip_x, tip_y,
                                thick, col, bx0, by0, bx1, by1);
            }

            /* Arrowhead at rim of destination node */
            int adx = tip_x - prev_tip_x;
            int ady = tip_y - prev_tip_y;
            if (adx == 0 && ady == 0) { adx = x2 - cx; ady = y2 - cy; }
            int alen = (int)ag_isqrt((unsigned)(adx * adx + ady * ady));
            if (alen > 0) {
                vt_draw_arrowhead(tip_x, tip_y, (adx * 256) / alen, (ady * 256) / alen, col);
            }

            /* Travelling energy spark along fired edge */
            if (hi_fired) {
                int st_idx = ag_clamp((spark_phase * end_idx) / 16, 1, ag_max(1, end_idx - 1));
                vt_glow_circle(pts_x[st_idx], pts_y[st_idx], 4, VT_AMBER, 140);
                ag_fill_circle(pts_x[st_idx], pts_y[st_idx], 2, 0xffffffu);
            }

            if (label_count < 24) {
                EdgeLabelJob *jb = &labels[label_count++];
                int mid_x = pts_x[8];
                int mid_y = pts_y[8];
                int nudge = (bend > 0) ? 7 : ((bend < 0) ? -7 : -9);
                jb->cx = mid_x + (px256 * nudge) / 256;
                jb->cy = mid_y + (py256 * nudge) / 256;
                build_edge_label(m, u, v, jb->l1, jb->l2);
                jb->hi_fired = (unsigned char)hi_fired;
                jb->hi_next = (unsigned char)hi_next;
                jb->hi_sel = (unsigned char)hi_sel;
            }
        }
    }

    /* Start-state incoming indicator arrow */
    {
        const TmStateDef *st0 = &m->states[m->start_st];
        int sx = GC_X + st0->x;
        int sy = GC_Y + st0->y;
        int ax0 = ag_max(GC_X + 3, sx - R - 18);
        int ax1 = sx - R - 2;
        if (ax1 > ax0 + 3) {
            ag_line(ax0, sy, ax1, sy, VT_CYAN);
            ag_line(ax0, sy + 1, ax1, sy + 1, VT_CYAN);
            vt_draw_arrowhead(ax1, sy, 256, 0, VT_CYAN);
        }
    }

    /* Draw State Nodes */
    int pulse = (ag_sin256((int)((now_ms / 5ul) % 360ul)) + 256) >> 1;
    for (int i = 0; i < ns; ++i) {
        const TmStateDef *st = &m->states[i];
        int nx = GC_X + st->x;
        int ny = GC_Y + st->y;
        int is_active = (i == vt.cur_state);
        int is_focus = (i == vt.focus_state);

        /* Click node to jump/highlight its rules in table */
        if (clicked) {
            int dx = mx - nx, dy = my - ny;
            if (dx * dx + dy * dy <= (R + 3) * (R + 3)) {
                vt.focus_state = (vt.focus_state == i) ? -1 : i;
                for (int r = 0; r < (int)m->num_rules; ++r) {
                    if ((int)m->rules[r].from_st == i) {
                        tm_ensure_rule_visible(r);
                        vt.selected_rule = r;
                        break;
                    }
                }
                char msg[48];
                int p = buf_str(msg, 0, (int)sizeof(msg), "State ");
                p = buf_str(msg, p, (int)sizeof(msg), st->name);
                p = buf_str(msg, p, (int)sizeof(msg), " (");
                p = buf_str(msg, p, (int)sizeof(msg), st->role);
                p = buf_ch(msg, p, (int)sizeof(msg), ')');
                vt_toast(msg, VT_CYAN_BRT, now_ms);
            }
        }

        unsigned accent = VT_CYAN;
        unsigned fill = AG_PANEL2;
        unsigned ring = AG_BORDER2;
        unsigned txt_col = AG_TEXT;

        if (st->kind == ST_HALT || st->kind == ST_ACCEPT) {
            accent = VT_EMERALD;
            fill = is_active ? VT_EMERALD_DEEP : 0x12261du;
            ring = is_active ? VT_EMERALD_BRT : VT_EMERALD;
        } else if (st->kind == ST_REJECT) {
            accent = VT_ROSE;
            fill = is_active ? VT_ROSE_DEEP : 0x2a141cu;
            ring = is_active ? VT_ROSE_BRT : VT_ROSE;
        } else if (is_active) {
            accent = (vt.status == TM_RUNNING) ? VT_AMBER : VT_CYAN;
            fill = (vt.status == TM_RUNNING) ? VT_AMBER_DEEP : VT_CYAN_DEEP;
            ring = accent;
            txt_col = 0xffffffu;
        } else if (is_focus) {
            ring = VT_VIOLET;
            fill = VT_ROW_SEL;
        }

        /* Pulsing multi-ring radial halo on Active State */
        if (is_active) {
            vt_glow_circle(nx, ny, R + 8, accent, 26 + (pulse >> 4));
            vt_glow_circle(nx, ny, R + 4, accent, 55 + (pulse >> 3));
        }

        ag_fill_circle(nx, ny, R, fill);
        ag_circle(nx, ny, R, ring);
        if (is_active) {
            ag_circle(nx, ny, R + 1, ag_blend(ring, 0xffffffu, 90));
        }
        /* Standard Automata Double Ring for Terminal/Halt States */
        if (st->kind != ST_NORMAL) {
            ag_circle(nx, ny, R - 3, ring);
        }

        /* State Name Centered Inside Node */
        vt_text_center(nx, ny - 3, st->name, txt_col, 1);
    }

    /* Draw Edge Label Pills Last (normal first, highlighted on top) */
    for (int pass = 0; pass < 2; ++pass) {
        for (int i = 0; i < label_count; ++i) {
            int is_hi = labels[i].hi_fired || labels[i].hi_next || labels[i].hi_sel;
            if ((pass == 0 && is_hi) || (pass == 1 && !is_hi)) continue;
            draw_edge_pill(labels[i].cx, labels[i].cy, labels[i].l1, labels[i].l2,
                           labels[i].hi_fired, labels[i].hi_next, labels[i].hi_sel);
        }
    }
}

/* -------------------------------------------------------------------------
 * UI Component 4: Scrollable Transition Rule Table & Live Output Strip
 * ------------------------------------------------------------------------- */
static void render_rule_table(int clicked, int mx, int my, unsigned long now_ms) {
    const TmMachineDef *m = tm_cur_machine();
    ag_panel(TABLE_PX, TABLE_PY, TABLE_PW, TABLE_PH, AG_PANEL, AG_BORDER);

    int total = (int)m->num_rules;
    int max_scroll = ag_max(0, total - TABLE_VIS_ROWS);
    vt.rule_scroll = ag_clamp(vt.rule_scroll, 0, max_scroll);

    /* Header + Rule Count + Scroll Up/Down Buttons */
    ag_text(TABLE_PX + 7, TABLE_PY + 5, "TRANSITION RULES", AG_TEXT);
    char cnt_s[16];
    int p = buf_int(cnt_s, 0, (int)sizeof(cnt_s), (long)total);
    p = buf_str(cnt_s, p, (int)sizeof(cnt_s), "r");
    (void)p;
    ag_text(TABLE_PX + 114, TABLE_PY + 5, cnt_s, AG_MUTED);

    if (ag_button(TABLE_PX + TABLE_PW - 46, TABLE_PY + 2, 20, 13, "^",
                  0, VT_CYAN, clicked, mx, my)) {
        if (vt.rule_scroll > 0) vt.rule_scroll--;
    }
    if (ag_button(TABLE_PX + TABLE_PW - 24, TABLE_PY + 2, 20, 13, "v",
                  0, VT_CYAN, clicked, mx, my)) {
        if (vt.rule_scroll < max_scroll) vt.rule_scroll++;
    }

    /* Column Header Strip */
    int col_y = TABLE_PY + 17;
    ag_rect(TABLE_PX + 4, col_y, TABLE_PW - 8, 12, 0x121928u);
    ag_rect(TABLE_PX + 4, col_y + 12, TABLE_PW - 8, 1, AG_BORDER);
    ag_text(TABLE_PX + 14, col_y + 3, "ST", AG_MUTED);
    ag_text(TABLE_PX + 54, col_y + 3, "RD", AG_MUTED);
    ag_text(TABLE_PX + 96, col_y + 3, "WR", AG_MUTED);
    ag_text(TABLE_PX + 128, col_y + 3, "MV", AG_MUTED);
    ag_text(TABLE_PX + 162, col_y + 3, "NEXT", AG_MUTED);

    /* Next rule that will fire on Step */
    int next_rule = tm_is_finished(vt.status)
                        ? -1
                        : tm_find_rule(m, vt.cur_state, vt.tape[vt.head]);

    /* Scrollable Rows */
    int list_w = TABLE_PW - 16;
    for (int row = 0; row < TABLE_VIS_ROWS; ++row) {
        int r_idx = vt.rule_scroll + row;
        int ry = TABLE_ROW_Y + row * TABLE_ROW_H;
        if (r_idx >= total) break;

        const TmRule *r = &m->rules[r_idx];
        int is_fired = (r_idx == vt.last_rule);
        int is_next = (r_idx == next_rule);
        int is_sel = (r_idx == vt.selected_rule);

        if (clicked && ag_hit(mx, my, TABLE_PX + 4, ry, list_w, TABLE_ROW_H)) {
            vt.selected_rule = (vt.selected_rule == r_idx) ? -1 : r_idx;
            vt.focus_state = (int)r->from_st;
            char msg[48];
            p = buf_str(msg, 0, (int)sizeof(msg), "Rule #");
            p = buf_int(msg, p, (int)sizeof(msg), (long)(r_idx + 1));
            p = buf_str(msg, p, (int)sizeof(msg), ": ");
            p = buf_str(msg, p, (int)sizeof(msg), m->states[r->from_st].name);
            p = buf_ch(msg, p, (int)sizeof(msg), ',');
            p = buf_ch(msg, p, (int)sizeof(msg), r->read_sym);
            p = buf_str(msg, p, (int)sizeof(msg), " -> ");
            p = buf_str(msg, p, (int)sizeof(msg), m->states[r->to_st].name);
            vt_toast(msg, VT_VIOLET, now_ms);
        }

        unsigned bg = (row & 1) ? VT_ROW_ALT : AG_WELL;
        unsigned fg = AG_TEXT;
        if (is_fired) {
            bg = VT_ROW_FIRED;
            fg = VT_AMBER_BRT;
        } else if (is_next) {
            bg = VT_ROW_NEXT;
            fg = VT_CYAN_BRT;
        } else if (is_sel) {
            bg = VT_ROW_SEL;
            fg = 0xe9d5ffu;
        }

        ag_rect(TABLE_PX + 4, ry, list_w, TABLE_ROW_H - 1, bg);
        if (is_fired) {
            ag_rect(TABLE_PX + 4, ry, 3, TABLE_ROW_H - 1, VT_AMBER);
            ag_char(TABLE_PX + 8, ry + 3, '*', VT_AMBER_BRT, 1);
        } else if (is_next) {
            ag_rect(TABLE_PX + 4, ry, 3, TABLE_ROW_H - 1, VT_CYAN);
            ag_char(TABLE_PX + 8, ry + 3, '>', VT_CYAN_BRT, 1);
        } else if (is_sel) {
            ag_rect(TABLE_PX + 4, ry, 3, TABLE_ROW_H - 1, VT_VIOLET);
        }

        ag_text_clip(TABLE_PX + 15, ry + 3, 36, m->states[r->from_st].name, fg);
        ag_char(TABLE_PX + 57, ry + 3, r->read_sym,
                r->read_sym == '1' ? VT_CYAN_BRT : (r->read_sym == '+' ? VT_AMBER_BRT : fg), 1);
        ag_text(TABLE_PX + 72, ry + 3, "->", AG_MUTED);
        ag_char(TABLE_PX + 99, ry + 3, r->write_sym,
                r->write_sym == '1' ? VT_EMERALD_BRT : (r->write_sym == '0' ? 0x93c5fdu : fg), 1);
        ag_text(TABLE_PX + 131, ry + 3, dir_str(r->move_dir),
                r->move_dir > 0 ? VT_CYAN : VT_AMBER);

        unsigned n_col = fg;
        unsigned char nk = m->states[r->to_st].kind;
        if (nk == ST_HALT || nk == ST_ACCEPT) n_col = VT_EMERALD_BRT;
        else if (nk == ST_REJECT) n_col = VT_ROSE_BRT;
        ag_text_clip(TABLE_PX + 162, ry + 3, 44, m->states[r->to_st].name, n_col);

        /* Rule index subtle right tag */
        char idx_s[8];
        ag_int_str(idx_s, (long)(r_idx + 1));
        ag_text(TABLE_PX + list_w - 16, ry + 3, idx_s, 0x4b5c7bu);
    }

    /* Vertical Scrollbar Track & Thumb */
    int sb_x = TABLE_PX + TABLE_PW - 10;
    int sb_y = TABLE_ROW_Y;
    int sb_h = TABLE_VIS_ROWS * TABLE_ROW_H - 1;
    ag_panel(sb_x, sb_y, 7, sb_h, AG_WELL, AG_BORDER);
    if (total > TABLE_VIS_ROWS && max_scroll > 0) {
        int thumb_h = ag_max(16, (sb_h * TABLE_VIS_ROWS) / total);
        int thumb_y = sb_y + 1 + ((sb_h - thumb_h - 2) * vt.rule_scroll) / max_scroll;
        ag_rect(sb_x + 1, thumb_y, 5, thumb_h, VT_CYAN);
        if (clicked && ag_hit(mx, my, sb_x - 2, sb_y, 11, sb_h)) {
            int rel = ag_clamp(my - sb_y, 0, sb_h - 1);
            vt.rule_scroll = (rel * max_scroll) / ag_max(1, sb_h - 1);
        }
    } else {
        ag_rect(sb_x + 1, sb_y + 1, 5, sb_h - 2, 0x26344eu);
    }

    /* Live Non-Blank Tape Output Summary Strip */
    int oy = TABLE_PY + TABLE_PH - 19;
    ag_panel(TABLE_PX + 4, oy, TABLE_PW - 8, 15, AG_WELL, AG_BORDER);
    ag_text(TABLE_PX + 8, oy + 4, "OUT:", AG_MUTED);
    char out_s[40];
    tm_extract_output(out_s, (int)sizeof(out_s));
    const char *show_out = out_s[0] ? out_s : "(blank)";
    unsigned out_col = (vt.status == TM_ACCEPTED || vt.status == TM_HALTED)
                           ? VT_EMERALD_BRT
                           : (vt.status == TM_REJECTED ? VT_ROSE_BRT : VT_CYAN_BRT);
    ag_text_clip(TABLE_PX + 35, oy + 4, TABLE_PW - 46, show_out, out_col);
}

/* -------------------------------------------------------------------------
 * UI Component 5: Transport & Control Deck + Status Bar
 * ------------------------------------------------------------------------- */
static void toggle_run_pause(void) {
    if (vt.status == TM_RUNNING) {
        vt.status = TM_PAUSED;
    } else {
        if (tm_is_finished(vt.status)) {
            tm_load_machine(vt.machine_idx, vt.use_alt_input);
        }
        vt.status = TM_RUNNING;
    }
    vt.dirty = 1;
}

static void render_controls(int clicked, int mx, int my, unsigned long now_ms) {
    ag_panel(CTRL_PX, CTRL_PY, CTRL_PW, CTRL_PH, AG_PANEL, AG_BORDER);

    int y = CTRL_PY + 4;
    int h = 20;

    /* Run / Pause */
    int is_run = (vt.status == TM_RUNNING);
    if (ag_button(10, y, 86, h, is_run ? "Pause [Spc]" : "Run [Spc]",
                  is_run, is_run ? VT_AMBER : VT_EMERALD, clicked, mx, my)) {
        toggle_run_pause();
    }

    /* Single Step */
    if (ag_button(100, y, 62, h, "Step [N]", 0, VT_CYAN, clicked, mx, my)) {
        if (vt.status == TM_RUNNING) vt.status = TM_PAUSED;
        if (tm_is_finished(vt.status)) {
            vt_toast("Machine halted - press R to reset", VT_AMBER, now_ms);
        } else {
            tm_step();
            if (!tm_is_finished(vt.status)) vt.status = TM_PAUSED;
        }
    }

    /* Reset */
    if (ag_button(166, y, 64, h, "Reset [R]", 0, VT_CYAN, clicked, mx, my)) {
        tm_load_machine(vt.machine_idx, vt.use_alt_input);
        vt_toast("Machine reset", VT_CYAN, now_ms);
    }

    /* Speed Slider (1..30 steps/f) */
    if (ag_slider(236, y, 150, h, "Spd st/f", &vt.speed, 1, 30, clicked, mx, my)) {
        vt.dirty = 1;
    }

    /* Export Trace */
    if (ag_button(392, y, 76, h, "Trace [E]", 0, VT_EMERALD, clicked, mx, my)) {
        export_trace_txt(now_ms);
    }

    /* Export BMP (deferred until full frame including statusbar is drawn) */
    if (ag_button(472, y, 70, h, "BMP [S]", 0, VT_VIOLET, clicked, mx, my)) {
        vt.pending_bmp_export = 1;
    }

    /* Fast Run-to-Halt */
    if (ag_button(546, y, 82, h, "Fast [F]", 0, VT_AMBER, clicked, mx, my)) {
        tm_run_to_halt(TM_FAST_LIMIT);
        char msg[64];
        int p = buf_str(msg, 0, (int)sizeof(msg), status_label(vt.status));
        p = buf_str(msg, p, (int)sizeof(msg), " in ");
        p = buf_int(msg, p, (int)sizeof(msg), (long)vt.steps);
        p = buf_str(msg, p, (int)sizeof(msg), " steps (");
        p = buf_int(msg, p, (int)sizeof(msg), (long)tm_count_ones());
        p = buf_str(msg, p, (int)sizeof(msg), " ones)");
        vt_toast(msg, status_color(vt.status), now_ms);
    }
}

static void render_statusbar(unsigned long now_ms) {
    char right[32];
    int p = buf_str(right, 0, (int)sizeof(right), "SPD:");
    p = buf_int(right, p, (int)sizeof(right), (long)vt.speed);
    p = buf_str(right, p, (int)sizeof(right), "st/f | 256c");

    if (vt.toast[0] && now_ms < vt.toast_until_ms) {
        ag_rect(0, AG_H - 18, AG_W, 18, 0x0d121bu);
        ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);
        ag_rect(6, AG_H - 14, 4, 10, vt.toast_color);
        ag_text_clip(14, AG_H - 12, AG_W - 140, vt.toast, vt.toast_color);
        int rw = ag_slen(right) * 6;
        ag_text(AG_W - rw - 8, AG_H - 12, right, AG_TEXT);
    } else {
        ag_statusbar("1-5:Preset Spc:Run N:Step R:Reset F:Fast +/-:Spd E:Trace S:BMP Q/Esc:Quit",
                     right);
    }
}

/* -------------------------------------------------------------------------
 * Full Frame Renderer
 * ------------------------------------------------------------------------- */
static int render_frame(int clicked, int mx, int my, unsigned long now_ms) {
    ag_clear(AG_BG);
    render_topbar();
    int want_quit = render_preset_bar(clicked, mx, my, now_ms);
    render_tape_strip(clicked, mx, my, now_ms);
    render_state_graph(clicked, mx, my, now_ms);
    render_rule_table(clicked, mx, my, now_ms);
    render_controls(clicked, mx, my, now_ms);
    render_statusbar(now_ms);
    return want_quit;
}

/* -------------------------------------------------------------------------
 * Keyboard Input Handler
 * ------------------------------------------------------------------------- */
static int handle_key(int k, unsigned long now_ms) {
    if (k == 27 || k == 'q' || k == 'Q') return 1;

    if (k >= '1' && k <= '5') {
        int idx = k - '1';
        tm_load_machine(idx, 0);
        char msg[64];
        int p = buf_str(msg, 0, (int)sizeof(msg), "Loaded ");
        p = buf_str(msg, p, (int)sizeof(msg), vt_machines[idx].title);
        vt_toast(msg, idx >= 3 ? VT_AMBER : VT_CYAN, now_ms);
        return 0;
    }

    if (k == ' ') {
        toggle_run_pause();
        return 0;
    }

    if (k == 'n' || k == 'N') {
        if (vt.status == TM_RUNNING) vt.status = TM_PAUSED;
        if (tm_is_finished(vt.status)) {
            vt_toast("Machine halted - press R to reset", VT_AMBER, now_ms);
        } else {
            tm_step();
            if (!tm_is_finished(vt.status)) vt.status = TM_PAUSED;
        }
        return 0;
    }

    if (k == 'r' || k == 'R') {
        tm_load_machine(vt.machine_idx, vt.use_alt_input);
        vt_toast("Machine reset", VT_CYAN, now_ms);
        return 0;
    }

    if (k == 'f' || k == 'F') {
        tm_run_to_halt(TM_FAST_LIMIT);
        char msg[64];
        int p = buf_str(msg, 0, (int)sizeof(msg), status_label(vt.status));
        p = buf_str(msg, p, (int)sizeof(msg), " in ");
        p = buf_int(msg, p, (int)sizeof(msg), (long)vt.steps);
        p = buf_str(msg, p, (int)sizeof(msg), " steps");
        vt_toast(msg, status_color(vt.status), now_ms);
        return 0;
    }

    if (k == 'a' || k == 'A') {
        const TmMachineDef *m = tm_cur_machine();
        if (m->alt_tape[0]) {
            tm_load_machine(vt.machine_idx, !vt.use_alt_input);
            char msg[64];
            int p = buf_str(msg, 0, (int)sizeof(msg), "Input tape -> ");
            p = buf_str(msg, p, (int)sizeof(msg),
                        vt.use_alt_input ? m->alt_tape : m->init_tape);
            vt_toast(msg, VT_VIOLET, now_ms);
        }
        return 0;
    }

    if (k == 'e' || k == 'E' || k == 5) {
        export_trace_txt(now_ms);
        return 0;
    }

    if (k == 's' || k == 'S' || k == 19) {
        vt.pending_bmp_export = 1;
        return 0;
    }

    if (k == '+' || k == '=') {
        vt.speed = ag_clamp(vt.speed + 1, 1, 30);
        return 0;
    }
    if (k == '-' || k == '_') {
        vt.speed = ag_clamp(vt.speed - 1, 1, 30);
        return 0;
    }

    /* Scroll transition rule table */
    if (k == 'j' || k == 'J' || k == ']') {
        int max_scroll = ag_max(0, (int)tm_cur_machine()->num_rules - TABLE_VIS_ROWS);
        if (vt.rule_scroll < max_scroll) vt.rule_scroll++;
        return 0;
    }
    if (k == 'k' || k == 'K' || k == '[') {
        if (vt.rule_scroll > 0) vt.rule_scroll--;
        return 0;
    }

    /* Nudge head left/right when paused/ready */
    if (k == ',' && vt.status != TM_RUNNING) {
        if (vt.head > 0) vt.head--;
        return 0;
    }
    if (k == '.' && vt.status != TM_RUNNING) {
        if (vt.head < TAPE_LEN - 1) vt.head++;
        return 0;
    }

    /* Cycle cell directly under head with 't' or Enter */
    if ((k == 't' || k == 'T') && vt.status != TM_RUNNING) {
        tm_click_cell(vt.head, now_ms);
        return 0;
    }

    return 0;
}

/* -------------------------------------------------------------------------
 * CLI Usage & Self-Test Suite
 * ------------------------------------------------------------------------- */
static void print_usage(void) {
    vibe_print(
        "VibeTuring - Universal Turing Machine Simulator & Graph Explorer (640x360)\n"
        "Usage: vibeturing [options]\n"
        "  (no args)     Launch 640x360 interactive Turing Machine Studio\n"
        "  --self-test   Verify all 5 classic Turing machines (Binary Incrementer\n"
        "                10111->11000, Palindrome ACCEPT/REJECT, Unary Adder,\n"
        "                BB-3 6 ones, BB-4 107 steps & 13 ones), save\n"
        "                /home/user/vibeturing-test.bmp, print OK\n"
        "  --help, -h    Show this help message\n"
        "\n"
        "Interactive Controls:\n"
        "  1-5           Load machine (BinInc, Palindrome, Unary+, BB-3, BB-4)\n"
        "  Space         Run / Pause simulation\n"
        "  n             Single step\n"
        "  f             Fast run to halt\n"
        "  r             Reset current machine\n"
        "  a             Toggle alternate input (e.g. 10101 / 10110)\n"
        "  - / +         Adjust speed (1..30 steps/f)\n"
        "  Click cell    Cycle tape cell symbol ('0'/'1'/'_')\n"
        "  j/k or [/]    Scroll transition rule table\n"
        "  e             Export execution trace to /home/user/turing.txt\n"
        "  s             Export screenshot to /home/user/vibeturing.bmp\n"
        "  q / Esc       Exit cleanly\n"
    );
}

static int run_self_test(void) {
    if (vt_alloc_buffers() < 0) {
        vibe_print("vibeturing: FAIL (vibe_alloc)\n");
        return 1;
    }
    vu_memset(&vt, 0, sizeof(vt));
    vt.speed = 4;

    char out[80];

    /* 1. Binary Incrementer: 10111 -> 11000 (plus overflow 11111 -> 100000) */
    tm_load_machine(0, 0);
    tm_run_to_halt(TM_FAST_LIMIT);
    tm_extract_output(out, (int)sizeof(out));
    if (vt.status != TM_HALTED || vt.steps != 12 || !ag_streq(out, "11000")) {
        vibe_print("vibeturing: FAIL (bininc 10111)\n");
        return 1;
    }

    tm_load_machine(0, 1);
    tm_run_to_halt(TM_FAST_LIMIT);
    tm_extract_output(out, (int)sizeof(out));
    if (vt.status != TM_HALTED || !ag_streq(out, "100000")) {
        vibe_print("vibeturing: FAIL (bininc 11111)\n");
        return 1;
    }

    /* 2. Binary Palindrome Verifier: ACCEPT 10101, REJECT 10110, plus 1001 & 01 */
    tm_load_machine(1, 0); /* 10101 */
    tm_run_to_halt(TM_FAST_LIMIT);
    if (vt.status != TM_ACCEPTED) {
        vibe_print("vibeturing: FAIL (palindrome accept 10101)\n");
        return 1;
    }

    tm_load_machine(1, 1); /* 10110 */
    tm_run_to_halt(TM_FAST_LIMIT);
    if (vt.status != TM_REJECTED) {
        vibe_print("vibeturing: FAIL (palindrome reject 10110)\n");
        return 1;
    }

    tm_load_custom_tape(1, "1001", -2);
    tm_run_to_halt(TM_FAST_LIMIT);
    if (vt.status != TM_ACCEPTED) {
        vibe_print("vibeturing: FAIL (palindrome accept 1001)\n");
        return 1;
    }

    tm_load_custom_tape(1, "01", -1);
    tm_run_to_halt(TM_FAST_LIMIT);
    if (vt.status != TM_REJECTED) {
        vibe_print("vibeturing: FAIL (palindrome reject 01)\n");
        return 1;
    }

    /* 3. Unary Adder: 111+11 -> 11111 */
    tm_load_machine(2, 0);
    tm_run_to_halt(TM_FAST_LIMIT);
    tm_extract_output(out, (int)sizeof(out));
    if (vt.status != TM_HALTED || tm_count_ones() != 5 || !ag_streq(out, "11111")) {
        vibe_print("vibeturing: FAIL (unary adder 111+11)\n");
        return 1;
    }

    /* 4. 3-State Busy Beaver: exact 13 steps & 6 ones */
    tm_load_machine(3, 0);
    tm_run_to_halt(TM_FAST_LIMIT);
    tm_extract_output(out, (int)sizeof(out));
    if (vt.status != TM_HALTED || vt.steps != 13 ||
        tm_count_ones() != 6 || !ag_streq(out, "111111")) {
        vibe_print("vibeturing: FAIL (BB-3)\n");
        return 1;
    }

    /* 5. 4-State Busy Beaver: exact 107 steps & 13 ones */
    tm_load_machine(4, 0);
    tm_run_to_halt(TM_FAST_LIMIT);
    tm_extract_output(out, (int)sizeof(out));
    if (vt.status != TM_HALTED || vt.steps != 107 ||
        tm_count_ones() != 13 || !ag_streq(out, "10111111111111") ||
        vt.trace_count != 107) {
        vibe_print("vibeturing: FAIL (BB-4)\n");
        return 1;
    }

    /* 6. Verify trace text formatting & cell cycling */
    int trace_len = build_trace_text(vt_trace_buf, TRACE_BUF_CAP);
    if (trace_len < 500) {
        vibe_print("vibeturing: FAIL (trace format)\n");
        return 1;
    }
    if (tm_cycle_symbol(&vt_machines[0], '_') != '0' ||
        tm_cycle_symbol(&vt_machines[0], '0') != '1' ||
        tm_cycle_symbol(&vt_machines[0], '1') != '_') {
        vibe_print("vibeturing: FAIL (cell cycle)\n");
        return 1;
    }

    /* 7. Render BB-4 champion frame offscreen & save /home/user/vibeturing-test.bmp */
    render_frame(0, -1, -1, 1200ul);
    const char *test_bmp = "/home/user/vibeturing-test.bmp";
    long saved = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (saved == -VIBE_EEXIST) {
        saved = vibe_file_size(test_bmp);
    }
    if (saved <= 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
        vibe_print("vibeturing: FAIL (save bmp)\n");
        return 1;
    }

    vibe_print("vibeturing: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point & Main Studio Loop
 * ------------------------------------------------------------------------- */
int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibeturing: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (vt_alloc_buffers() < 0) {
        vibe_print("vibeturing: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibeturing: failed to open 640x360 canvas\n");
        return 1;
    }

    vu_memset(&vt, 0, sizeof(vt));
    vt.speed = 2;
    tm_load_machine(0, 0);

    int running = 1;
    unsigned long last_step_ms = 0;

    while (running) {
        unsigned long now_ms = (unsigned long)vibe_clock_ms();

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (handle_key((int)k, now_ms)) { running = 0; break; }
            vt.dirty = 1;
        }
        if (!running) break;

        /* Poll mouse click */
        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            vt.dirty = 1;
        }

        /* Advance simulation when running (speed = 1..30 steps/frame) */
        if (vt.status == TM_RUNNING) {
            unsigned long interval = (vt.speed == 1) ? 140ul : (vt.speed <= 3 ? 75ul : 35ul);
            if (now_ms - last_step_ms >= interval) {
                last_step_ms = now_ms;
                int batch = vt.speed;
                for (int s = 0; s < batch && vt.status == TM_RUNNING; ++s) {
                    tm_step();
                }
                if (batch >= 8) {
                    vt.cam_fp = vt.head * 256;
                }
                vt.dirty = 1;
            }
        }

        /* Smooth tape camera glide toward head */
        int target_fp = vt.head * 256;
        int diff = target_fp - vt.cam_fp;
        if (diff != 0) {
            if (ag_abs(diff) <= 10) {
                vt.cam_fp = target_fp;
            } else {
                vt.cam_fp += diff / 3;
            }
        }

        /* Decay cell write flashes & transition edge glow */
        for (int i = 0; i < TAPE_LEN; ++i) {
            if (vt.cell_flash[i] > 24) vt.cell_flash[i] = (unsigned char)(vt.cell_flash[i] - 24);
            else vt.cell_flash[i] = 0;
        }
        if (vt.edge_glow > 14) vt.edge_glow -= 14;
        else vt.edge_glow = 0;

        /* Render frame (live breathing glow & travelling spark) */
        int want_quit = render_frame(clicked, mx, my, now_ms);
        if (want_quit) break;
        if (clicked) {
            render_frame(0, -1, -1, now_ms);
        }
        if (vt.pending_bmp_export) {
            vt.pending_bmp_export = 0;
            export_screenshot_bmp(now_ms);
            render_frame(0, -1, -1, now_ms);
        }
        vt.dirty = 0;
        if (ag_present() < 0) break;

        vibe_sleep(25);
    }

    return 0;
}
