/* VibeType — Interactive Typing Speed Studio, Live WPM/Accuracy Telemetry
 * Dashboard & Visual QWERTY Keyboard Trainer for VibeOS x86-64 ELF64.
 * 640x360 software framebuffer via art_gfx.h; freestanding C99, zero libc,
 * pure integer arithmetic. */

#include "vibe_util.h"
#include "art_gfx.h"

/* -------------------------------------------------------------------------
 * Constants & Layout Geometry (640 x 360)
 * ------------------------------------------------------------------------- */
#define VT_DECK_COUNT     4
#define VT_PASS_COUNT     4
#define VT_MAX_TEXT       512
#define VT_MAX_LINES      12
#define VT_HIST_MAX       48
#define VT_PATH_CAP       128
#define VT_IO_CAP         4096

/* Vertical layout bands */
#define VT_TOPBAR_Y       0
#define VT_TOPBAR_H       24
#define VT_TOOLBAR_Y      24
#define VT_TOOLBAR_H      23
#define VT_DASH_Y         50
#define VT_DASH_H         52
#define VT_STAGE_Y        106
#define VT_STAGE_H        112
#define VT_KB_Y           222
#define VT_KB_H           117
#define VT_STATUS_Y       342
#define VT_STATUS_H       18

/* Typing stage metrics */
#define VT_STAGE_X        6
#define VT_STAGE_W        628
#define VT_WELL_X         12
#define VT_WELL_Y         124
#define VT_WELL_W         616
#define VT_WELL_H         89
#define VT_GUTTER_W       18
#define VT_TEXT_X         (VT_WELL_X + VT_GUTTER_W + 4)
#define VT_TEXT_Y         (VT_WELL_Y + 6)
#define VT_CELL_W         8
#define VT_ROW_H          15
#define VT_VIS_ROWS       5

/* VibeType Extended Studio Palette */
#define VT_EMERALD        0x22c55eu
#define VT_EMERALD_BRT    0x4ade80u
#define VT_EMERALD_BG     0x0d261bu
#define VT_CORAL          0xf43f5eu
#define VT_CORAL_BRT      0xff6b81u
#define VT_CORAL_BG       0x30121bu
#define VT_CYAN_BRT       0x7dd3fcu
#define VT_CYAN_BG        0x113652u
#define VT_GOLD           0xfbbf24u
#define VT_UPCOMING_CUR   0x94a3b8u
#define VT_UPCOMING_DIM   0x586982u
#define VT_ACTIVE_LINE_BG 0x101827u
#define VT_KEY_TOP        0x2b364fu
#define VT_KEY_SHADOW     0x0d121du

/* Flash states for visual keyboard keys */
#define VT_FLASH_NONE     0
#define VT_FLASH_HIT      1
#define VT_FLASH_MISS     2
#define VT_FLASH_UTIL     3

/* Special key identifiers */
#define VT_KEY_NONE      -1
#define VT_SPECIAL_BKSP   1
#define VT_SPECIAL_TAB    2
#define VT_SPECIAL_CAPS   3
#define VT_SPECIAL_ENTER  4
#define VT_SPECIAL_LSHIFT 5
#define VT_SPECIAL_RSHIFT 6
#define VT_SPECIAL_CTRL   7
#define VT_SPECIAL_ALT    8
#define VT_SPECIAL_SPACE  9

/* -------------------------------------------------------------------------
 * Practice Decks: 4 Decks x 4 Multi-Line Passages (Pure ASCII)
 * ------------------------------------------------------------------------- */
typedef struct {
    const char *title;
    const char *text;
} VtPassage;

typedef struct {
    const char *name;
    const char *short_name;
    unsigned accent;
    VtPassage passages[VT_PASS_COUNT];
} VtDeck;

static const VtDeck vt_decks[VT_DECK_COUNT] = {
    {
        "VibeOS Shell", "VibeOS Shell", AG_ACCENT,
        {
            {
                "Filesystem & Native Tools",
                "ls /bin /share /home/user\n"
                "wc /share/life.vibe /share/orbit.vibe\n"
                "grep -n fn /share/ui_demo.vibe\n"
                "hash /share/palette.c"
            },
            {
                "Build & Run Pipeline",
                "cc /share/palette.c /home/user/palette\n"
                "run /home/user/palette\n"
                "vibe build /share/synth.vibe /home/user/synth\n"
                "run /home/user/synth"
            },
            {
                "Diagnostics & Archives",
                "sysdiag --summary\n"
                "bench64 --quick\n"
                "vpak create /home/user/pack.vpk /share/orbit.vibe\n"
                "hex /home/user/pack.vpk 0 64"
            },
            {
                "Search, Sort & Diff",
                "search64 /share canvas\n"
                "sort /home/user/notes.txt\n"
                "diff /share/ui_demo.c /share/palette.c\n"
                "run vibetype --self-test"
            }
        }
    },
    {
        "Vibe 0.1 Code", "Vibe 0.1 Code", AG_ACCENT2,
        {
            {
                "Clamp Percentage",
                "fn clamp_pct(value: i32) -> i32 {\n"
                "  if value < 0 { return 0; }\n"
                "  if value > 100 { return 100; }\n"
                "  value\n"
                "}"
            },
            {
                "Mutable Buffer Borrow",
                "fn clear_grid(grid: &mut Buffer) {\n"
                "  for i in 0..grid.len() {\n"
                "    grid.set(i, 0);\n"
                "  }\n"
                "}"
            },
            {
                "Count Alive Cells",
                "fn count_alive(grid: &Buffer) -> i32 {\n"
                "  let mut total = 0;\n"
                "  for i in 0..grid.len() { if grid.get(i) > 0 { total += 1; } }\n"
                "  total\n"
                "}"
            },
            {
                "Euclidean GCD & Grid Index",
                "fn gcd(a: i32, b: i32) -> i32 {\n"
                "  if b == 0 { return a; }\n"
                "  gcd(b, a % b)\n"
                "}\n"
                "fn idx(x: i32, y: i32) -> i32 { y * 44 + x }"
            }
        }
    },
    {
        "C Systems", "C Systems", VT_EMERALD,
        {
            {
                "RGB Pack & Clamp",
                "unsigned rgb_pack(int r, int g, int b) {\n"
                "  r = r < 0 ? 0 : (r > 255 ? 255 : r);\n"
                "  g = g < 0 ? 0 : (g > 255 ? 255 : g);\n"
                "  return ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;\n"
                "}"
            },
            {
                "Freestanding Syscall Write",
                "long write_str(const char *s) {\n"
                "  unsigned len = 0;\n"
                "  while (s[len]) ++len;\n"
                "  return vibe_write(1, s, len);\n"
                "}"
            },
            {
                "Integer Square Root",
                "unsigned isqrt_u32(unsigned n) {\n"
                "  unsigned x = n, y = (x + 1u) >> 1;\n"
                "  while (y < x) { x = y; y = (x + n / x) >> 1; }\n"
                "  return x;\n"
                "}"
            },
            {
                "Ring Buffer Push",
                "int ring_push(int *buf, int cap, int *head, int val) {\n"
                "  int next = (*head + 1) % cap;\n"
                "  buf[*head] = val;\n"
                "  *head = next; return next;\n"
                "}"
            }
        }
    },
    {
        "Prose Classics", "Prose Classics", AG_WARN,
        {
            {
                "Pangram Cadence",
                "The quick brown fox jumps over the lazy dog near the quiet river.\n"
                "Pack my box with five dozen liquor jugs before dawn arrives.\n"
                "Sphinx of black quartz, judge my vow with steady rhythm and poise.\n"
                "Watch each key glow cyan as your fingers glide across home row."
            },
            {
                "Craft of Computing",
                "Simplicity is a prerequisite for reliability in every small system.\n"
                "Read each line with care, type with steady cadence, and avoid haste.\n"
                "Accuracy builds real speed faster than frantic edits ever can.\n"
                "Every clean character adds momentum to your typing flow."
            },
            {
                "Voyage by Starlight",
                "Clear skies arched above the harbor while the lantern glowed softly.\n"
                "Every keystroke is a small compass bearing across an open sea.\n"
                "Keep your hands relaxed on the home row and let the words unfold.\n"
                "Steady rhythm turns difficult passages into effortless motion."
            },
            {
                "Engines of Thought",
                "A well tuned machine answers the hand with immediate clarity.\n"
                "When software stays small, direct, and honest, every cycle counts.\n"
                "Practice daily to turn deliberate motion into effortless fluency.\n"
                "Trust your eyes ahead of the cursor and let accuracy lead speed."
            }
        }
    }
};

/* -------------------------------------------------------------------------
 * Visual QWERTY Keyboard Layout (5 Rows, Total Row Width = 612 px)
 * ------------------------------------------------------------------------- */
typedef struct {
    unsigned char row;
    short x;
    short w;
    char base_ch;
    char shift_ch;
    unsigned char special;
    unsigned char right_hand;
    const char *label;
} VtKeyDef;

#define VT_KB_ORIGIN_X    14
#define VT_KB_ORIGIN_Y    227
#define VT_KB_KEY_H       19
#define VT_KB_ROW_STEP    22
#define VT_KB_TOTAL_W     612

/* 14 + 14 + 13 + 12 + 3 = 56 interactive keys (+ legend pill on row 4) */
#define VT_KEY_COUNT      56
#define VT_IDX_BKSP       13
#define VT_IDX_TAB        14
#define VT_IDX_ENTER      40
#define VT_IDX_LSHIFT     41
#define VT_IDX_RSHIFT     52
#define VT_IDX_SPACE      55

static const VtKeyDef vt_keys[VT_KEY_COUNT] = {
    /* Row 0: Number row (13 * 38 + 13 * 3 + 79 = 612) */
    {0,   0, 38, '`', '~', 0, 0, "`"},
    {0,  41, 38, '1', '!', 0, 0, "1"},
    {0,  82, 38, '2', '@', 0, 0, "2"},
    {0, 123, 38, '3', '#', 0, 0, "3"},
    {0, 164, 38, '4', '$', 0, 0, "4"},
    {0, 205, 38, '5', '%', 0, 0, "5"},
    {0, 246, 38, '6', '^', 0, 1, "6"},
    {0, 287, 38, '7', '&', 0, 1, "7"},
    {0, 328, 38, '8', '*', 0, 1, "8"},
    {0, 369, 38, '9', '(', 0, 1, "9"},
    {0, 410, 38, '0', ')', 0, 1, "0"},
    {0, 451, 38, '-', '_', 0, 1, "-"},
    {0, 492, 38, '=', '+', 0, 1, "="},
    {0, 533, 79, '\b', '\b', VT_SPECIAL_BKSP, 1, "BKSP"},

    /* Row 1: QWERTY row (58 + 12 * 38 + 59 + 13 * 3 = 612) */
    {1,   0, 58, '\t', '\t', VT_SPECIAL_TAB, 0, "TAB"},
    {1,  61, 38, 'q', 'Q', 0, 0, "Q"},
    {1, 102, 38, 'w', 'W', 0, 0, "W"},
    {1, 143, 38, 'e', 'E', 0, 0, "E"},
    {1, 184, 38, 'r', 'R', 0, 0, "R"},
    {1, 225, 38, 't', 'T', 0, 0, "T"},
    {1, 266, 38, 'y', 'Y', 0, 1, "Y"},
    {1, 307, 38, 'u', 'U', 0, 1, "U"},
    {1, 348, 38, 'i', 'I', 0, 1, "I"},
    {1, 389, 38, 'o', 'O', 0, 1, "O"},
    {1, 430, 38, 'p', 'P', 0, 1, "P"},
    {1, 471, 38, '[', '{', 0, 1, "["},
    {1, 512, 38, ']', '}', 0, 1, "]"},
    {1, 553, 59, '\\', '|', 0, 1, "\\"},

    /* Row 2: Home row (68 + 11 * 38 + 90 + 12 * 3 = 612) */
    {2,   0, 68,   0,   0, VT_SPECIAL_CAPS, 0, "CAPS"},
    {2,  71, 38, 'a', 'A', 0, 0, "A"},
    {2, 112, 38, 's', 'S', 0, 0, "S"},
    {2, 153, 38, 'd', 'D', 0, 0, "D"},
    {2, 194, 38, 'f', 'F', 0, 0, "F"},
    {2, 235, 38, 'g', 'G', 0, 0, "G"},
    {2, 276, 38, 'h', 'H', 0, 1, "H"},
    {2, 317, 38, 'j', 'J', 0, 1, "J"},
    {2, 358, 38, 'k', 'K', 0, 1, "K"},
    {2, 399, 38, 'l', 'L', 0, 1, "L"},
    {2, 440, 38, ';', ':', 0, 1, ";"},
    {2, 481, 38, '\'', '"', 0, 1, "'"},
    {2, 522, 90, '\n', '\n', VT_SPECIAL_ENTER, 1, "ENTER"},

    /* Row 3: Shift row (88 + 10 * 38 + 111 + 11 * 3 = 612) */
    {3,   0, 88,   0,   0, VT_SPECIAL_LSHIFT, 0, "SHIFT"},
    {3,  91, 38, 'z', 'Z', 0, 0, "Z"},
    {3, 132, 38, 'x', 'X', 0, 0, "X"},
    {3, 173, 38, 'c', 'C', 0, 0, "C"},
    {3, 214, 38, 'v', 'V', 0, 0, "V"},
    {3, 255, 38, 'b', 'B', 0, 0, "B"},
    {3, 296, 38, 'n', 'N', 0, 1, "N"},
    {3, 337, 38, 'm', 'M', 0, 1, "M"},
    {3, 378, 38, ',', '<', 0, 1, ","},
    {3, 419, 38, '.', '>', 0, 1, "."},
    {3, 460, 38, '/', '?', 0, 1, "/"},
    {3, 501, 111,  0,   0, VT_SPECIAL_RSHIFT, 1, "SHIFT"},

    /* Row 4: Modifiers + Spacebar (54 + 3 + 46 + 3 + 280 = 386; legend = 389..612) */
    {4,   0, 54,   0,   0, VT_SPECIAL_CTRL, 0, "CTRL"},
    {4,  57, 46,   0,   0, VT_SPECIAL_ALT,  0, "ALT"},
    {4, 106, 280, ' ', ' ', VT_SPECIAL_SPACE, 0, "SPACE"}
};

/* -------------------------------------------------------------------------
 * Persistent & Live Application State
 * ------------------------------------------------------------------------- */
typedef struct {
    int best_wpm;
    int best_acc;
    int best_combo;
    int sessions;
    int last_deck;
    int last_passage;
    int last_wpm;
    int last_raw_wpm;
    int last_acc;
    int last_combo;
    int last_errors;
    int last_chars;
    int last_ms;
    int deck_best[VT_DECK_COUNT];
} VtStats;

typedef struct {
    int hits;
    int misses;
    int flash_kind;
    vu_u32 flash_until;
} VtKeyTelemetry;

typedef struct {
    int deck_idx;
    int pass_idx;
    const char *passage;
    const char *title;
    int plen;

    /* Precomputed line layout */
    int line_start[VT_MAX_LINES];
    int line_len[VT_MAX_LINES];
    int line_has_nl[VT_MAX_LINES];
    int line_count;
    int scroll_row;

    /* Live typing buffer & counters */
    char typed[VT_MAX_TEXT];
    int pos;
    int total_strokes;
    int correct_strokes;
    int error_strokes;
    int combo;
    int best_combo;
    int new_pb;

    /* Timing */
    int started;
    int finished;
    vu_u32 start_ms;
    vu_u32 end_ms;
    vu_u32 last_sample_ms;
    int last_sample_pos;

    /* WPM Sparkline history */
    int wpm_hist[VT_HIST_MAX];
    int wpm_hist_count;
    int wpm_peak;

    /* Visual key accuracy heat & transient flashes */
    VtKeyTelemetry key_tel[VT_KEY_COUNT];

    /* Persistent session stats */
    VtStats stats;

    /* Status toast */
    char toast[96];
    unsigned toast_color;
    vu_u32 toast_until;
} VtState;

static VtState vt;
static char vt_io_buf[VT_IO_CAP];

/* -------------------------------------------------------------------------
 * String & Integer Formatting Helpers (Zero libc)
 * ------------------------------------------------------------------------- */
static void vt_append_str(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void vt_append_int(char *dst, int cap, long val) {
    char tmp[24];
    ag_int_str(tmp, val);
    vt_append_str(dst, cap, tmp);
}

static void vt_fmt_mmss(char *dst, int cap, vu_u32 ms) {
    unsigned secs = (unsigned)(ms / 1000u);
    unsigned mins = secs / 60u;
    unsigned rem = secs % 60u;
    if (mins > 99u) mins = 99u;
    dst[0] = 0;
    vt_append_int(dst, cap, (long)mins);
    vt_append_str(dst, cap, ":");
    if (rem < 10u) vt_append_str(dst, cap, "0");
    vt_append_int(dst, cap, (long)rem);
}

static void vt_set_toast(const char *msg, unsigned color, vu_u32 now_ms, vu_u32 dur_ms) {
    ag_scpy(vt.toast, msg, (int)sizeof(vt.toast));
    vt.toast_color = color;
    vt.toast_until = now_ms + dur_ms;
}

static int vt_time_before(vu_u32 a, vu_u32 b) {
    return (int)(a - b) < 0;
}

/* -------------------------------------------------------------------------
 * Pure Integer WPM & Accuracy Math
 * ------------------------------------------------------------------------- */
/* Standard WPM: 1 word = 5 characters -> (chars * 60000) / (5 * elapsed_ms)
 *             = (chars * 12000 + elapsed_ms / 2) / elapsed_ms */
static int vt_calc_wpm(int chars, vu_u32 elapsed_ms) {
    if (chars <= 0 || elapsed_ms == 0u) return 0;
    vu_u64 num = (vu_u64)(unsigned)chars * 12000ull + (vu_u64)(elapsed_ms / 2u);
    vu_u64 res = num / (vu_u64)elapsed_ms;
    if (res > 999ull) res = 999ull;
    return (int)res;
}

/* Accuracy % in [0..100]; never rounds up to 100% if any error occurred. */
static int vt_calc_acc(int correct, int total) {
    if (total <= 0) return 100;
    if (correct <= 0) return 0;
    if (correct >= total) return 100;
    vu_u64 num = (vu_u64)(unsigned)correct * 100ull + (vu_u64)(unsigned)(total / 2);
    int pct = (int)(num / (vu_u64)(unsigned)total);
    if (pct >= 100 && correct < total) pct = 99;
    return ag_clamp(pct, 0, 100);
}

static int vt_count_matched(void) {
    int m = 0;
    for (int i = 0; i < vt.pos; ++i) {
        if (vt.typed[i] == vt.passage[i]) ++m;
    }
    return m;
}

static int vt_count_uncorrected(void) {
    int e = 0;
    for (int i = 0; i < vt.pos; ++i) {
        if (vt.typed[i] != vt.passage[i]) ++e;
    }
    return e;
}

static vu_u32 vt_elapsed_ms(vu_u32 now_ms) {
    if (!vt.started) return 0u;
    if (vt.finished) return (vu_u32)(vt.end_ms - vt.start_ms);
    return (vu_u32)(now_ms - vt.start_ms);
}

static int vt_live_wpm(vu_u32 now_ms) {
    vu_u32 el = vt_elapsed_ms(now_ms);
    if (el == 0u) return 0;
    if (!vt.finished && vt.pos <= 1 && el < 250u) return 0;
    return vt_calc_wpm(vt_count_matched(), el);
}

static int vt_live_raw_wpm(vu_u32 now_ms) {
    vu_u32 el = vt_elapsed_ms(now_ms);
    if (el == 0u) return 0;
    if (!vt.finished && vt.pos <= 1 && el < 250u) return 0;
    return vt_calc_wpm(vt.pos, el);
}

/* -------------------------------------------------------------------------
 * QWERTY Key Lookup & Mapping
 * ------------------------------------------------------------------------- */
static int vt_find_key_for_char(char ch, int *needs_shift) {
    if (needs_shift) *needs_shift = 0;
    if (ch == '\r') ch = '\n';
    for (int i = 0; i < VT_KEY_COUNT; ++i) {
        if (vt_keys[i].base_ch == ch && ch != 0) {
            if (needs_shift) *needs_shift = 0;
            return i;
        }
        if (vt_keys[i].shift_ch == ch && ch != 0) {
            if (needs_shift) *needs_shift = (vt_keys[i].shift_ch != vt_keys[i].base_ch);
            return i;
        }
    }
    return VT_KEY_NONE;
}

/* -------------------------------------------------------------------------
 * Stats File Serialization, Parsing & Versioned VibeFS I/O
 * ------------------------------------------------------------------------- */
static int vt_serialize_stats(const VtStats *s, char *out, int cap) {
    if (!s || !out || cap < 64) return 0;
    out[0] = 0;
    vt_append_str(out, cap, "vibetype_stats_v1\n");
    vt_append_str(out, cap, "best_wpm=");     vt_append_int(out, cap, s->best_wpm);     vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "best_acc=");     vt_append_int(out, cap, s->best_acc);     vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "best_combo=");   vt_append_int(out, cap, s->best_combo);   vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "sessions=");     vt_append_int(out, cap, s->sessions);     vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "last_deck=");    vt_append_int(out, cap, s->last_deck);    vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "last_passage="); vt_append_int(out, cap, s->last_passage); vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "last_wpm=");     vt_append_int(out, cap, s->last_wpm);     vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "last_raw_wpm="); vt_append_int(out, cap, s->last_raw_wpm); vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "last_acc=");     vt_append_int(out, cap, s->last_acc);     vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "last_combo=");   vt_append_int(out, cap, s->last_combo);   vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "last_errors=");  vt_append_int(out, cap, s->last_errors);  vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "last_chars=");   vt_append_int(out, cap, s->last_chars);   vt_append_str(out, cap, "\n");
    vt_append_str(out, cap, "last_ms=");      vt_append_int(out, cap, s->last_ms);      vt_append_str(out, cap, "\n");
    for (int d = 0; d < VT_DECK_COUNT; ++d) {
        vt_append_str(out, cap, "deck");
        vt_append_int(out, cap, d);
        vt_append_str(out, cap, "_best=");
        vt_append_int(out, cap, s->deck_best[d]);
        vt_append_str(out, cap, "\n");
    }
    return ag_slen(out);
}

static int vt_parse_stats(const char *buf, int len, VtStats *out) {
    if (!buf || len <= 0 || !out) return 0;
    vu_memset(out, 0, sizeof(*out));
    int pos = 0;
    int got_header = 0;

    while (pos < len) {
        int line_start = pos;
        while (pos < len && buf[pos] != '\n' && buf[pos] != '\r') ++pos;
        int line_end = pos;
        while (pos < len && (buf[pos] == '\n' || buf[pos] == '\r')) ++pos;
        if (line_end <= line_start) continue;

        char line[96];
        int l = line_end - line_start;
        if (l >= (int)sizeof(line)) l = (int)sizeof(line) - 1;
        for (int i = 0; i < l; ++i) line[i] = buf[line_start + i];
        line[l] = 0;

        if (!got_header) {
            if (!ag_streq(line, "vibetype_stats_v1")) return 0;
            got_header = 1;
            continue;
        }

        int eq = -1;
        for (int i = 0; i < l; ++i) {
            if (line[i] == '=') { eq = i; break; }
        }
        if (eq <= 0) continue;
        line[eq] = 0;
        const char *key = line;
        const char *val_s = line + eq + 1;
        vu_i64 v64 = 0;
        if (!vu_parse_i64(val_s, &v64)) continue;
        int v = (int)v64;

        if (ag_streq(key, "best_wpm")) out->best_wpm = v;
        else if (ag_streq(key, "best_acc")) out->best_acc = v;
        else if (ag_streq(key, "best_combo")) out->best_combo = v;
        else if (ag_streq(key, "sessions")) out->sessions = v;
        else if (ag_streq(key, "last_deck")) out->last_deck = v;
        else if (ag_streq(key, "last_passage")) out->last_passage = v;
        else if (ag_streq(key, "last_wpm")) out->last_wpm = v;
        else if (ag_streq(key, "last_raw_wpm")) out->last_raw_wpm = v;
        else if (ag_streq(key, "last_acc")) out->last_acc = v;
        else if (ag_streq(key, "last_combo")) out->last_combo = v;
        else if (ag_streq(key, "last_errors")) out->last_errors = v;
        else if (ag_streq(key, "last_chars")) out->last_chars = v;
        else if (ag_streq(key, "last_ms")) out->last_ms = v;
        else if (ag_streq(key, "deck0_best")) out->deck_best[0] = v;
        else if (ag_streq(key, "deck1_best")) out->deck_best[1] = v;
        else if (ag_streq(key, "deck2_best")) out->deck_best[2] = v;
        else if (ag_streq(key, "deck3_best")) out->deck_best[3] = v;
    }
    return got_header;
}

static void vt_make_versioned_path(char *out, int cap, const char *base_no_ext,
                                   const char *ext, int ver) {
    out[0] = 0;
    vt_append_str(out, cap, base_no_ext);
    if (ver > 1) {
        vt_append_str(out, cap, "-");
        vt_append_int(out, cap, ver);
    }
    vt_append_str(out, cap, ext);
}

static void vt_merge_stats(VtStats *dst, const VtStats *src) {
    if (src->best_wpm > dst->best_wpm) dst->best_wpm = src->best_wpm;
    if (src->best_acc > dst->best_acc) dst->best_acc = src->best_acc;
    if (src->best_combo > dst->best_combo) dst->best_combo = src->best_combo;
    if (src->sessions > dst->sessions) dst->sessions = src->sessions;
    for (int d = 0; d < VT_DECK_COUNT; ++d) {
        if (src->deck_best[d] > dst->deck_best[d]) dst->deck_best[d] = src->deck_best[d];
    }
}

/* Load persisted high scores across /home/user/vibetype[-N].stats */
static void vt_load_best_stats(void) {
    char path[VT_PATH_CAP];
    VtStats parsed;
    for (int v = 1; v <= 32; ++v) {
        vt_make_versioned_path(path, VT_PATH_CAP, "/home/user/vibetype", ".stats", v);
        long n = vibe_read_file(path, vt_io_buf, VT_IO_CAP - 1);
        if (n < 0) {
            if (v == 1) continue;
            break;
        }
        vt_io_buf[n] = 0;
        if (vt_parse_stats(vt_io_buf, (int)n, &parsed)) {
            vt_merge_stats(&vt.stats, &parsed);
        }
    }
}

static long vt_save_stats_versioned(char *saved_path, int saved_cap) {
    int len = vt_serialize_stats(&vt.stats, vt_io_buf, VT_IO_CAP);
    if (len <= 0) return -VIBE_EINVAL;

    char cand[VT_PATH_CAP];
    for (int v = 1; v <= 99; ++v) {
        vt_make_versioned_path(cand, VT_PATH_CAP, "/home/user/vibetype", ".stats", v);
        long rc = vibe_save_file(cand, vt_io_buf, (unsigned)len);
        if (rc >= 0) {
            if (saved_path) ag_scpy(saved_path, cand, saved_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long vt_save_bmp_versioned(char *saved_path, int saved_cap) {
    char cand[VT_PATH_CAP];
    for (int v = 1; v <= 99; ++v) {
        vt_make_versioned_path(cand, VT_PATH_CAP, "/home/user/vibetype", ".bmp", v);
        long rc = ag_save_bmp_region(cand, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            if (saved_path) ag_scpy(saved_path, cand, saved_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* -------------------------------------------------------------------------
 * Passage Loading & Line Layout
 * ------------------------------------------------------------------------- */
static void vt_build_lines(void) {
    vt.line_count = 0;
    int start = 0;
    for (int i = 0; i <= vt.plen && vt.line_count < VT_MAX_LINES; ++i) {
        if (i == vt.plen || vt.passage[i] == '\n') {
            int r = vt.line_count++;
            vt.line_start[r] = start;
            vt.line_len[r] = i - start;
            vt.line_has_nl[r] = (i < vt.plen && vt.passage[i] == '\n') ? 1 : 0;
            start = i + 1;
        }
    }
    if (vt.line_count == 0) {
        vt.line_count = 1;
        vt.line_start[0] = 0;
        vt.line_len[0] = 0;
        vt.line_has_nl[0] = 0;
    }
}

static int vt_row_for_pos(int p) {
    for (int r = 0; r < vt.line_count; ++r) {
        int end = vt.line_start[r] + vt.line_len[r] + vt.line_has_nl[r];
        if (p < end || r == vt.line_count - 1) return r;
    }
    return vt.line_count - 1;
}

static void vt_sync_scroll(void) {
    int r = vt_row_for_pos(vt.pos);
    if (r < vt.scroll_row) vt.scroll_row = r;
    if (r >= vt.scroll_row + VT_VIS_ROWS) vt.scroll_row = r - VT_VIS_ROWS + 1;
    int max_scroll = ag_max(0, vt.line_count - VT_VIS_ROWS);
    vt.scroll_row = ag_clamp(vt.scroll_row, 0, max_scroll);
}

static void vt_load_passage(int deck, int pass) {
    vt.deck_idx = ((deck % VT_DECK_COUNT) + VT_DECK_COUNT) % VT_DECK_COUNT;
    vt.pass_idx = ((pass % VT_PASS_COUNT) + VT_PASS_COUNT) % VT_PASS_COUNT;
    vt.title = vt_decks[vt.deck_idx].passages[vt.pass_idx].title;
    vt.passage = vt_decks[vt.deck_idx].passages[vt.pass_idx].text;
    vt.plen = ag_slen(vt.passage);
    if (vt.plen >= VT_MAX_TEXT) vt.plen = VT_MAX_TEXT - 1;

    vu_memset(vt.typed, 0, sizeof(vt.typed));
    vt.pos = 0;
    vt.total_strokes = 0;
    vt.correct_strokes = 0;
    vt.error_strokes = 0;
    vt.combo = 0;
    vt.best_combo = 0;
    vt.new_pb = 0;
    vt.started = 0;
    vt.finished = 0;
    vt.start_ms = 0u;
    vt.end_ms = 0u;
    vt.last_sample_ms = 0u;
    vt.last_sample_pos = 0;
    vt.wpm_hist_count = 0;
    vt.wpm_peak = 0;
    vt.scroll_row = 0;

    vt_build_lines();
}

/* -------------------------------------------------------------------------
 * WPM Sparkline Sampling & Completion Accounting
 * ------------------------------------------------------------------------- */
static void vt_push_wpm_sample(int wpm) {
    if (wpm < 0) wpm = 0;
    if (wpm > 999) wpm = 999;
    if (vt.wpm_hist_count < VT_HIST_MAX) {
        vt.wpm_hist[vt.wpm_hist_count++] = wpm;
    } else {
        for (int i = 1; i < VT_HIST_MAX; ++i) vt.wpm_hist[i - 1] = vt.wpm_hist[i];
        vt.wpm_hist[VT_HIST_MAX - 1] = wpm;
    }
    if (wpm > vt.wpm_peak) vt.wpm_peak = wpm;
}

static void vt_maybe_sample_wpm(vu_u32 now_ms, int force) {
    if (!vt.started) return;
    vu_u32 el = vt_elapsed_ms(now_ms);
    if (!force && el < 350u) return;
    vu_u32 dt = (vu_u32)(now_ms - vt.last_sample_ms);
    int dpos = vt.pos - vt.last_sample_pos;
    if (force || dt >= 1000u || (dpos >= 6 && dt >= 300u)) {
        int w = vt_calc_wpm(vt_count_matched(), el > 0u ? el : 1u);
        vt_push_wpm_sample(w);
        vt.last_sample_ms = now_ms;
        vt.last_sample_pos = vt.pos;
    }
}

static void vt_record_completion(vu_u32 now_ms, int auto_save) {
    vt.finished = 1;
    vt.end_ms = now_ms;
    vu_u32 el = vt_elapsed_ms(now_ms);
    if (el == 0u) el = 1u;

    int matched = vt_count_matched();
    int wpm = vt_calc_wpm(matched, el);
    int raw_wpm = vt_calc_wpm(vt.pos, el);
    int acc = vt_calc_acc(vt.correct_strokes, vt.total_strokes);

    vt_push_wpm_sample(wpm);

    vt.stats.sessions++;
    vt.stats.last_deck = vt.deck_idx;
    vt.stats.last_passage = vt.pass_idx;
    vt.stats.last_wpm = wpm;
    vt.stats.last_raw_wpm = raw_wpm;
    vt.stats.last_acc = acc;
    vt.stats.last_combo = vt.best_combo;
    vt.stats.last_errors = vt.error_strokes;
    vt.stats.last_chars = matched;
    vt.stats.last_ms = (int)el;

    vt.new_pb = 0;
    if (wpm > vt.stats.best_wpm) {
        vt.stats.best_wpm = wpm;
        vt.new_pb = 1;
    }
    if (acc > vt.stats.best_acc) vt.stats.best_acc = acc;
    if (vt.best_combo > vt.stats.best_combo) vt.stats.best_combo = vt.best_combo;
    if (wpm > vt.stats.deck_best[vt.deck_idx]) {
        vt.stats.deck_best[vt.deck_idx] = wpm;
    }

    if (auto_save) {
        char saved[VT_PATH_CAP];
        long rc = vt_save_stats_versioned(saved, VT_PATH_CAP);
        if (rc >= 0) {
            char msg[96];
            msg[0] = 0;
            vt_append_str(msg, (int)sizeof(msg), vt.new_pb ? "NEW PB! Saved " : "Complete! Saved ");
            vt_append_str(msg, (int)sizeof(msg), saved);
            vt_set_toast(msg, vt.new_pb ? VT_GOLD : VT_EMERALD_BRT, now_ms, 4000u);
        } else {
            vt_set_toast("Passage complete! Press Enter for next or Ctrl+S to export.",
                         VT_EMERALD_BRT, now_ms, 4000u);
        }
    }
}

/* -------------------------------------------------------------------------
 * Typing Engine Input Handlers
 * ------------------------------------------------------------------------- */
static void vt_flash_key(int key_idx, int kind, vu_u32 now_ms, vu_u32 dur_ms) {
    if (key_idx < 0 || key_idx >= VT_KEY_COUNT) return;
    vt.key_tel[key_idx].flash_kind = kind;
    vt.key_tel[key_idx].flash_until = now_ms + dur_ms;
}

static void vt_type_char(char ch, vu_u32 now_ms, int auto_save_on_done) {
    if (vt.finished || vt.pos >= vt.plen) return;

    if (!vt.started) {
        vt.started = 1;
        vt.start_ms = now_ms;
        vt.last_sample_ms = now_ms;
        vt.last_sample_pos = 0;
    }

    char expected = vt.passage[vt.pos];
    int exp_shift = 0;
    int exp_key = vt_find_key_for_char(expected, &exp_shift);
    int pressed_key = vt_find_key_for_char(ch, (int *)0);

    vt.typed[vt.pos] = ch;
    vt.pos++;
    vt.total_strokes++;

    if (ch == expected) {
        vt.correct_strokes++;
        vt.combo++;
        if (vt.combo > vt.best_combo) vt.best_combo = vt.combo;
        if (exp_key >= 0) {
            vt.key_tel[exp_key].hits++;
            vt_flash_key(exp_key, VT_FLASH_HIT, now_ms, 180u);
        }
    } else {
        vt.error_strokes++;
        vt.combo = 0;
        if (exp_key >= 0) {
            vt.key_tel[exp_key].misses++;
        }
        if (pressed_key >= 0) {
            vt_flash_key(pressed_key, VT_FLASH_MISS, now_ms, 240u);
        } else if (exp_key >= 0) {
            vt_flash_key(exp_key, VT_FLASH_MISS, now_ms, 240u);
        }
    }

    vt_sync_scroll();

    if (vt.pos >= vt.plen) {
        vt_record_completion(now_ms, auto_save_on_done);
    } else {
        vt_maybe_sample_wpm(now_ms, 0);
    }
}

static void vt_backspace(vu_u32 now_ms) {
    if (vt.finished || vt.pos <= 0) return;
    vt.pos--;
    vt.typed[vt.pos] = 0;
    vt_flash_key(VT_IDX_BKSP, VT_FLASH_UTIL, now_ms, 150u);
    vt_sync_scroll();
}

/* Forward declaration for export helper */
static void vt_render_frame(vu_u32 now_ms, int caret_on);

static void vt_snapshot_live_stats(vu_u32 now_ms) {
    if (vt.started && !vt.finished) {
        vu_u32 el = vt_elapsed_ms(now_ms);
        vt.stats.last_deck = vt.deck_idx;
        vt.stats.last_passage = vt.pass_idx;
        vt.stats.last_wpm = vt_live_wpm(now_ms);
        vt.stats.last_raw_wpm = vt_live_raw_wpm(now_ms);
        vt.stats.last_acc = vt_calc_acc(vt.correct_strokes, vt.total_strokes);
        vt.stats.last_combo = vt.best_combo;
        vt.stats.last_errors = vt.error_strokes;
        vt.stats.last_chars = vt_count_matched();
        vt.stats.last_ms = (int)el;
    }
}

static void vt_trigger_save_stats(vu_u32 now_ms) {
    vt_snapshot_live_stats(now_ms);
    char saved[VT_PATH_CAP];
    long rc = vt_save_stats_versioned(saved, VT_PATH_CAP);
    if (rc >= 0) {
        char msg[96];
        msg[0] = 0;
        vt_append_str(msg, (int)sizeof(msg), "Saved stats -> ");
        vt_append_str(msg, (int)sizeof(msg), saved);
        vt_set_toast(msg, VT_EMERALD_BRT, now_ms, 3500u);
    } else {
        vt_set_toast("Save stats failed (VibeFS full or read-only)", VT_CORAL_BRT, now_ms, 3500u);
    }
}

static void vt_trigger_export(vu_u32 now_ms) {
    vt_snapshot_live_stats(now_ms);
    /* Refresh framebuffer so BMP reflects the exact current telemetry state */
    vt_render_frame(now_ms, 1);

    char bmp_path[VT_PATH_CAP];
    char st_path[VT_PATH_CAP];
    bmp_path[0] = 0;
    st_path[0] = 0;

    long rc_bmp = vt_save_bmp_versioned(bmp_path, VT_PATH_CAP);
    long rc_st = vt_save_stats_versioned(st_path, VT_PATH_CAP);

    char msg[96];
    msg[0] = 0;
    if (rc_bmp >= 0 && rc_st >= 0) {
        vt_append_str(msg, (int)sizeof(msg), "Exported ");
        vt_append_str(msg, (int)sizeof(msg), bmp_path);
        vt_append_str(msg, (int)sizeof(msg), " + .stats");
        vt_set_toast(msg, AG_ACCENT, now_ms, 4000u);
    } else if (rc_bmp >= 0) {
        vt_append_str(msg, (int)sizeof(msg), "Exported ");
        vt_append_str(msg, (int)sizeof(msg), bmp_path);
        vt_set_toast(msg, AG_ACCENT, now_ms, 4000u);
    } else {
        vt_set_toast("Export failed (check /home/user space)", VT_CORAL_BRT, now_ms, 3500u);
    }
}

/* Returns -1 to quit cleanly, 1 if state changed, 0 if ignored. */
static int vt_handle_key(int k, vu_u32 now_ms, int auto_save) {
    if (k == 27 || k == 3) return -1; /* Esc or Ctrl+C -> Quit */

    if (k == 19) { /* Ctrl+S -> Export summary BMP + stats */
        vt_trigger_export(now_ms);
        return 1;
    }
    if (k == 18) { /* Ctrl+R -> Restart current passage */
        vt_load_passage(vt.deck_idx, vt.pass_idx);
        vt_set_toast("Passage restarted.", AG_ACCENT, now_ms, 1800u);
        return 1;
    }
    if (k == '\t') { /* Tab -> Switch practice deck */
        vt_flash_key(VT_IDX_TAB, VT_FLASH_UTIL, now_ms, 180u);
        vt_load_passage((vt.deck_idx + 1) % VT_DECK_COUNT, 0);
        char msg[96];
        msg[0] = 0;
        vt_append_str(msg, (int)sizeof(msg), "Deck: ");
        vt_append_str(msg, (int)sizeof(msg), vt_decks[vt.deck_idx].name);
        vt_set_toast(msg, vt_decks[vt.deck_idx].accent, now_ms, 2000u);
        return 1;
    }
    if (k == '\b' || k == 127) {
        vt_backspace(now_ms);
        return 1;
    }
    if (k == '\n' || k == '\r') {
        if (vt.finished) {
            vt_load_passage(vt.deck_idx, (vt.pass_idx + 1) % VT_PASS_COUNT);
            vt_set_toast("Next passage loaded.", AG_ACCENT, now_ms, 1800u);
            return 1;
        }
        vt_type_char('\n', now_ms, auto_save);
        return 1;
    }
    if (k >= 32 && k <= 126) {
        /* Never hijack printable keys like 'q' or 's' while typing! */
        if (!vt.finished) {
            vt_type_char((char)k, now_ms, auto_save);
            return 1;
        }
        return 0;
    }
    return 0;
}

/* -------------------------------------------------------------------------
 * Toolbar Button Geometry (shared by draw & click)
 * ------------------------------------------------------------------------- */
typedef struct {
    int x, y, w, h;
} VtRect;

static const VtRect vt_deck_btn[VT_DECK_COUNT] = {
    {   6, 26, 84, 18 }, /* VibeOS Shell */
    {  93, 26, 90, 18 }, /* Vibe 0.1 Code */
    { 186, 26, 66, 18 }, /* C Systems */
    { 255, 26, 96, 18 }  /* Prose Classics */
};

static const VtRect vt_btn_prev   = { 357, 26, 18, 18 };
static const VtRect vt_pill_pass  = { 377, 26, 26, 18 };
static const VtRect vt_btn_next   = { 405, 26, 18, 18 };
static const VtRect vt_btn_retry  = { 430, 26, 44, 18 };
static const VtRect vt_btn_save   = { 478, 26, 44, 18 };
static const VtRect vt_btn_export = { 526, 26, 54, 18 };
static const VtRect vt_btn_quit   = { 584, 26, 50, 18 };

static int vt_hit_rect(VtRect r, int mx, int my) {
    return ag_hit(mx, my, r.x, r.y, r.w, r.h);
}

/* Returns -1 to quit cleanly, 1 if handled, 0 otherwise. */
static int vt_handle_click(int mx, int my, vu_u32 now_ms) {
    /* Deck switch buttons */
    for (int d = 0; d < VT_DECK_COUNT; ++d) {
        if (vt_hit_rect(vt_deck_btn[d], mx, my)) {
            vt_load_passage(d, 0);
            char msg[96];
            msg[0] = 0;
            vt_append_str(msg, (int)sizeof(msg), "Switched to ");
            vt_append_str(msg, (int)sizeof(msg), vt_decks[d].name);
            vt_set_toast(msg, vt_decks[d].accent, now_ms, 2000u);
            return 1;
        }
    }

    if (vt_hit_rect(vt_btn_prev, mx, my)) {
        vt_load_passage(vt.deck_idx, (vt.pass_idx + VT_PASS_COUNT - 1) % VT_PASS_COUNT);
        return 1;
    }
    if (vt_hit_rect(vt_btn_next, mx, my) || vt_hit_rect(vt_pill_pass, mx, my)) {
        vt_load_passage(vt.deck_idx, (vt.pass_idx + 1) % VT_PASS_COUNT);
        return 1;
    }
    if (vt_hit_rect(vt_btn_retry, mx, my)) {
        vt_load_passage(vt.deck_idx, vt.pass_idx);
        vt_set_toast("Passage reset.", AG_ACCENT, now_ms, 1600u);
        return 1;
    }
    if (vt_hit_rect(vt_btn_save, mx, my)) {
        vt_trigger_save_stats(now_ms);
        return 1;
    }
    if (vt_hit_rect(vt_btn_export, mx, my)) {
        vt_trigger_export(now_ms);
        return 1;
    }
    if (vt_hit_rect(vt_btn_quit, mx, my)) {
        return -1;
    }

    /* Interactive On-Screen QWERTY Keyboard click support */
    if (my >= VT_KB_ORIGIN_Y && my < VT_KB_ORIGIN_Y + 5 * VT_KB_ROW_STEP) {
        char expected = (!vt.finished && vt.pos < vt.plen) ? vt.passage[vt.pos] : 0;
        for (int i = 0; i < VT_KEY_COUNT; ++i) {
            int kx = VT_KB_ORIGIN_X + vt_keys[i].x;
            int ky = VT_KB_ORIGIN_Y + (int)vt_keys[i].row * VT_KB_ROW_STEP;
            if (ag_hit(mx, my, kx, ky, vt_keys[i].w, VT_KB_KEY_H)) {
                if (vt_keys[i].special == VT_SPECIAL_TAB) {
                    return vt_handle_key('\t', now_ms, 1);
                }
                if (vt_keys[i].special == VT_SPECIAL_BKSP) {
                    return vt_handle_key('\b', now_ms, 1);
                }
                if (vt_keys[i].special == VT_SPECIAL_ENTER) {
                    return vt_handle_key('\n', now_ms, 1);
                }
                if (vt_keys[i].base_ch != 0) {
                    char ch = (expected != 0 && expected == vt_keys[i].shift_ch)
                              ? vt_keys[i].shift_ch : vt_keys[i].base_ch;
                    return vt_handle_key((int)(unsigned char)ch, now_ms, 1);
                }
                return 0;
            }
        }
    }

    /* Clicking completion banner advances to next passage */
    if (vt.finished && ag_hit(mx, my, VT_WELL_X, VT_WELL_Y + VT_WELL_H - 22, VT_WELL_W, 22)) {
        vt_load_passage(vt.deck_idx, (vt.pass_idx + 1) % VT_PASS_COUNT);
        return 1;
    }

    return 0;
}

/* -------------------------------------------------------------------------
 * Rendering: Top Bar & Deck/Action Toolbar
 * ------------------------------------------------------------------------- */
static void vt_draw_toolbar(vu_u32 now_ms) {
    char badge[32];
    badge[0] = 0;
    if (vt.finished) {
        vt_append_str(badge, (int)sizeof(badge), "DONE ");
        vt_append_int(badge, (int)sizeof(badge), vt_live_wpm(now_ms));
        vt_append_str(badge, (int)sizeof(badge), " WPM");
    } else if (vt.started) {
        vt_append_str(badge, (int)sizeof(badge), "LIVE ");
        vt_append_int(badge, (int)sizeof(badge), vt_live_wpm(now_ms));
        vt_append_str(badge, (int)sizeof(badge), " WPM");
    } else {
        vt_append_str(badge, (int)sizeof(badge), "READY  PB ");
        vt_append_int(badge, (int)sizeof(badge), vt.stats.best_wpm);
    }
    ag_topbar("VibeType", "Typing Speed & Code Studio", badge);

    /* Toolbar background band */
    ag_rect(0, VT_TOOLBAR_Y, AG_W, VT_TOOLBAR_H, 0x131a27u);
    ag_rect(0, VT_TOOLBAR_Y + VT_TOOLBAR_H - 1, AG_W, 1, AG_BORDER);

    for (int d = 0; d < VT_DECK_COUNT; ++d) {
        ag_button(vt_deck_btn[d].x, vt_deck_btn[d].y, vt_deck_btn[d].w, vt_deck_btn[d].h,
                  vt_decks[d].short_name, vt.deck_idx == d, vt_decks[d].accent, 0, 0, 0);
    }

    ag_button(vt_btn_prev.x, vt_btn_prev.y, vt_btn_prev.w, vt_btn_prev.h,
              "<", 0, AG_ACCENT, 0, 0, 0);

    char pbuf[8];
    pbuf[0] = (char)('1' + vt.pass_idx);
    pbuf[1] = '/';
    pbuf[2] = (char)('0' + VT_PASS_COUNT);
    pbuf[3] = 0;
    ag_panel(vt_pill_pass.x, vt_pill_pass.y, vt_pill_pass.w, vt_pill_pass.h,
             AG_WELL, AG_BORDER);
    ag_text(vt_pill_pass.x + 4, vt_pill_pass.y + 6, pbuf, AG_TEXT);

    ag_button(vt_btn_next.x, vt_btn_next.y, vt_btn_next.w, vt_btn_next.h,
              ">", 0, AG_ACCENT, 0, 0, 0);

    ag_button(vt_btn_retry.x, vt_btn_retry.y, vt_btn_retry.w, vt_btn_retry.h,
              "Retry", 0, AG_ACCENT, 0, 0, 0);
    ag_button(vt_btn_save.x, vt_btn_save.y, vt_btn_save.w, vt_btn_save.h,
              "Save", 0, VT_EMERALD, 0, 0, 0);
    ag_button(vt_btn_export.x, vt_btn_export.y, vt_btn_export.w, vt_btn_export.h,
              "Export", 0, AG_ACCENT2, 0, 0, 0);
    ag_button(vt_btn_quit.x, vt_btn_quit.y, vt_btn_quit.w, vt_btn_quit.h,
              "Quit", 1, VT_CORAL, 0, 0, 0);
}

/* -------------------------------------------------------------------------
 * Rendering: Telemetry Dashboard & Live WPM History Sparkline
 * ------------------------------------------------------------------------- */
static void vt_draw_metric_card(int x, int y, int w, int h, const char *label,
                                const char *big_val, unsigned val_col,
                                const char *sub_left, const char *sub_right,
                                unsigned accent) {
    ag_panel(x, y, w, h, AG_PANEL, AG_BORDER);
    ag_rect(x + 1, y + 1, w - 2, 2, accent);
    ag_text(x + 7, y + 6, label, AG_MUTED);
    ag_text_s(x + 7, y + 17, big_val, val_col, 2);
    if (sub_left && sub_left[0]) {
        ag_text_clip(x + 7, y + h - 11, w - 12, sub_left, AG_MUTED);
    }
    if (sub_right && sub_right[0]) {
        int rw = ag_slen(sub_right) * 6;
        ag_text(x + w - rw - 6, y + h - 11, sub_right, AG_TEXT);
    }
}

static void vt_draw_sparkline_card(int x, int y, int w, int h) {
    ag_panel(x, y, w, h, AG_PANEL, AG_BORDER);
    ag_rect(x + 1, y + 1, w - 2, 2, AG_ACCENT);
    ag_text(x + 7, y + 6, "WPM SPARKLINE", AG_MUTED);

    char pk[24];
    pk[0] = 0;
    if (vt.wpm_hist_count > 0) {
        vt_append_str(pk, (int)sizeof(pk), "PEAK ");
        vt_append_int(pk, (int)sizeof(pk), vt.wpm_peak);
    } else {
        vt_append_str(pk, (int)sizeof(pk), "DECK PB ");
        vt_append_int(pk, (int)sizeof(pk), vt.stats.deck_best[vt.deck_idx]);
    }
    int pkw = ag_slen(pk) * 6;
    ag_text(x + w - pkw - 7, y + 6, pk, AG_ACCENT);

    int gx = x + 6;
    int gy = y + 16;
    int gw = w - 12;
    int gh = h - 21;
    ag_panel(gx, gy, gw, gh, AG_WELL, 0x202a3eu);

    /* Determine dynamic ceiling */
    int y_max = 60;
    if (vt.wpm_peak > 60) {
        y_max = ((vt.wpm_peak + 19) / 20) * 20;
    }

    /* Subtle horizontal gridlines */
    int mid_y = gy + gh / 2;
    for (int px = gx + 2; px < gx + gw - 2; px += 4) {
        ag_px(px, mid_y, 0x1e293bu);
    }

    if (vt.wpm_hist_count <= 0) {
        ag_text(gx + 34, gy + (gh - 7) / 2, "Start typing to chart WPM...", 0x475569u);
        return;
    }

    int plot_x = gx + 4;
    int plot_w = gw - 8;
    int plot_top = gy + 3;
    int plot_bot = gy + gh - 3;
    int plot_h = plot_bot - plot_top;
    if (plot_h < 4) plot_h = 4;

    int count = vt.wpm_hist_count;
    int prev_x = 0, prev_y = 0;
    for (int i = 0; i < count; ++i) {
        int sx = (count == 1)
                 ? (plot_x + plot_w / 2)
                 : (plot_x + (i * (plot_w - 1)) / (count - 1));
        int v = ag_clamp(vt.wpm_hist[i], 0, y_max);
        int sy = plot_bot - (v * plot_h) / y_max;

        /* Soft vertical area fill under each segment */
        if (i > 0) {
            int dx = sx - prev_x;
            if (dx < 1) dx = 1;
            for (int fx = prev_x; fx <= sx; ++fx) {
                int fy = prev_y + ((sy - prev_y) * (fx - prev_x)) / dx;
                if (fy < plot_bot) {
                    ag_rect_a(fx, fy, 1, plot_bot - fy, AG_ACCENT, 42);
                }
            }
            ag_line(prev_x, prev_y, sx, sy, AG_ACCENT);
        } else {
            ag_rect_a(sx - 1, sy, 3, plot_bot - sy, AG_ACCENT, 55);
        }
        prev_x = sx;
        prev_y = sy;
    }

    /* Glowing marker on the latest sample */
    ag_fill_circle(prev_x, prev_y, 2, VT_CYAN_BRT);
    ag_px(prev_x, prev_y, 0xffffffu);

    /* Subtle top scale tag */
    char top_lbl[12];
    ag_int_str(top_lbl, y_max);
    ag_text(gx + 3, gy + 2, top_lbl, 0x475569u);
}

static void vt_draw_telemetry(vu_u32 now_ms) {
    int wpm = vt_live_wpm(now_ms);
    int raw = vt_live_raw_wpm(now_ms);
    int acc = vt_calc_acc(vt.correct_strokes, vt.total_strokes);
    int uncorr = vt_count_uncorrected();
    vu_u32 el = vt_elapsed_ms(now_ms);

    /* 1. WPM Card */
    char v_wpm[16], sub_wpm[24], sub_pb[16];
    ag_int_str(v_wpm, wpm);
    sub_wpm[0] = 0;
    vt_append_str(sub_wpm, (int)sizeof(sub_wpm), "RAW ");
    vt_append_int(sub_wpm, (int)sizeof(sub_wpm), raw);
    sub_pb[0] = 0;
    vt_append_str(sub_pb, (int)sizeof(sub_pb), "PB ");
    vt_append_int(sub_pb, (int)sizeof(sub_pb), vt.stats.best_wpm);
    unsigned wpm_col = (vt.new_pb && vt.finished) ? VT_GOLD : AG_ACCENT;
    vt_draw_metric_card(6, VT_DASH_Y, 96, VT_DASH_H, "LIVE WPM",
                        v_wpm, wpm_col, sub_wpm, sub_pb, wpm_col);

    /* 2. Accuracy Card */
    char v_acc[16], sub_err[24];
    v_acc[0] = 0;
    vt_append_int(v_acc, (int)sizeof(v_acc), acc);
    vt_append_str(v_acc, (int)sizeof(v_acc), "%");
    sub_err[0] = 0;
    vt_append_str(sub_err, (int)sizeof(sub_err), "ERR ");
    vt_append_int(sub_err, (int)sizeof(sub_err), vt.error_strokes);
    if (uncorr > 0) {
        vt_append_str(sub_err, (int)sizeof(sub_err), " (");
        vt_append_int(sub_err, (int)sizeof(sub_err), uncorr);
        vt_append_str(sub_err, (int)sizeof(sub_err), "!)");
    }
    unsigned acc_col = acc >= 95 ? VT_EMERALD_BRT : (acc >= 85 ? AG_WARN : VT_CORAL_BRT);
    vt_draw_metric_card(106, VT_DASH_Y, 92, VT_DASH_H, "ACCURACY",
                        v_acc, acc_col, sub_err, (const char *)0, acc_col);

    /* 3. Combo Streak Card */
    char v_cmb[16], sub_cmb[24];
    v_cmb[0] = 0;
    vt_append_int(v_cmb, (int)sizeof(v_cmb), vt.combo);
    vt_append_str(v_cmb, (int)sizeof(v_cmb), "x");
    sub_cmb[0] = 0;
    vt_append_str(sub_cmb, (int)sizeof(sub_cmb), "BEST ");
    vt_append_int(sub_cmb, (int)sizeof(sub_cmb), vt.best_combo);
    unsigned cmb_col = vt.combo >= 30 ? VT_GOLD : (vt.combo >= 10 ? AG_ACCENT2 : AG_TEXT);
    vt_draw_metric_card(202, VT_DASH_Y, 90, VT_DASH_H, "COMBO",
                        v_cmb, cmb_col, sub_cmb, (const char *)0, AG_ACCENT2);

    /* 4. Elapsed Timer & Passage Progress Card */
    int tx = 296, tw = 102;
    ag_panel(tx, VT_DASH_Y, tw, VT_DASH_H, AG_PANEL, AG_BORDER);
    ag_rect(tx + 1, VT_DASH_Y + 1, tw - 2, 2, vt_decks[vt.deck_idx].accent);
    ag_text(tx + 7, VT_DASH_Y + 6, "ELAPSED", AG_MUTED);

    int pct = (vt.plen > 0) ? (vt.pos * 100) / vt.plen : 0;
    char pct_s[12];
    pct_s[0] = 0;
    vt_append_int(pct_s, (int)sizeof(pct_s), pct);
    vt_append_str(pct_s, (int)sizeof(pct_s), "%");
    int pct_w = ag_slen(pct_s) * 6;
    ag_text(tx + tw - pct_w - 6, VT_DASH_Y + 6, pct_s, AG_TEXT);

    char tbuf[16];
    vt_fmt_mmss(tbuf, (int)sizeof(tbuf), el);
    ag_text_s(tx + 7, VT_DASH_Y + 17, tbuf, AG_TEXT, 2);

    /* Crisp progress bar along bottom of Timer card */
    int bx = tx + 7, by = VT_DASH_Y + VT_DASH_H - 11, bw = tw - 14, bh = 6;
    ag_panel(bx, by, bw, bh, AG_WELL, AG_BORDER);
    int fill_w = ((bw - 2) * pct) / 100;
    if (fill_w > 0) {
        ag_rect(bx + 1, by + 1, fill_w, bh - 2,
                vt.finished ? VT_EMERALD : vt_decks[vt.deck_idx].accent);
    }

    /* 5. WPM History Sparkline */
    vt_draw_sparkline_card(402, VT_DASH_Y, 232, VT_DASH_H);
}

/* -------------------------------------------------------------------------
 * Rendering: Live Typing Stage
 * ------------------------------------------------------------------------- */
static void vt_draw_return_glyph(int x, int y, unsigned rgb) {
    /* Mini 5x7 return arrow: vertical stem on right + bottom shaft + arrowhead */
    ag_rect(x + 4, y + 1, 1, 4, rgb);
    ag_rect(x + 1, y + 4, 4, 1, rgb);
    ag_px(x + 2, y + 3, rgb);
    ag_px(x + 2, y + 5, rgb);
    ag_px(x + 0, y + 4, rgb);
}

static void vt_draw_stage(vu_u32 now_ms, int caret_on) {
    ag_panel(VT_STAGE_X, VT_STAGE_Y, VT_STAGE_W, VT_STAGE_H, AG_PANEL, AG_BORDER);

    /* Stage Header Strip */
    unsigned dcol = vt_decks[vt.deck_idx].accent;
    ag_rect(VT_STAGE_X + 6, VT_STAGE_Y + 4, 4, 10, dcol);

    char hdr[80];
    hdr[0] = 0;
    vt_append_str(hdr, (int)sizeof(hdr), vt_decks[vt.deck_idx].name);
    vt_append_str(hdr, (int)sizeof(hdr), " #");
    vt_append_int(hdr, (int)sizeof(hdr), vt.pass_idx + 1);
    vt_append_str(hdr, (int)sizeof(hdr), " - ");
    vt_append_str(hdr, (int)sizeof(hdr), vt.title);
    ag_text_clip(VT_STAGE_X + 14, VT_STAGE_Y + 6, 410, hdr, AG_TEXT);

    /* Right side of stage header: Next char prompt & progress */
    char rinfo[48];
    rinfo[0] = 0;
    if (vt.finished) {
        vt_append_str(rinfo, (int)sizeof(rinfo), "COMPLETE  [Enter: Next]");
    } else {
        char nxt = vt.passage[vt.pos];
        vt_append_str(rinfo, (int)sizeof(rinfo), "NEXT: ");
        if (nxt == ' ') vt_append_str(rinfo, (int)sizeof(rinfo), "SPACE");
        else if (nxt == '\n') vt_append_str(rinfo, (int)sizeof(rinfo), "ENTER");
        else {
            char one[4];
            one[0] = '\''; one[1] = nxt; one[2] = '\''; one[3] = 0;
            vt_append_str(rinfo, (int)sizeof(rinfo), one);
        }
        vt_append_str(rinfo, (int)sizeof(rinfo), "  ");
        vt_append_int(rinfo, (int)sizeof(rinfo), vt.pos);
        vt_append_str(rinfo, (int)sizeof(rinfo), "/");
        vt_append_int(rinfo, (int)sizeof(rinfo), vt.plen);
    }
    int rw = ag_slen(rinfo) * 6;
    ag_text(VT_STAGE_X + VT_STAGE_W - rw - 8, VT_STAGE_Y + 6, rinfo,
            vt.finished ? VT_EMERALD_BRT : AG_ACCENT);

    /* Typing Well */
    ag_panel(VT_WELL_X, VT_WELL_Y, VT_WELL_W, VT_WELL_H, AG_WELL, 0x222c42u);
    /* Left line-number gutter */
    ag_rect(VT_WELL_X + 1, VT_WELL_Y + 1, VT_GUTTER_W, VT_WELL_H - 2, 0x0e131eu);
    ag_rect(VT_WELL_X + 1 + VT_GUTTER_W, VT_WELL_Y + 1, 1, VT_WELL_H - 2, 0x1d273au);

    int cur_row = vt_row_for_pos(vt.pos);
    int max_cols = (VT_WELL_W - VT_GUTTER_W - 10) / VT_CELL_W;

    for (int v = 0; v < VT_VIS_ROWS; ++v) {
        int r = vt.scroll_row + v;
        if (r >= vt.line_count) break;

        int ry = VT_TEXT_Y + v * VT_ROW_H;
        int is_cur_line = (!vt.finished && r == cur_row);

        if (is_cur_line) {
            ag_rect(VT_WELL_X + VT_GUTTER_W + 2, ry - 1,
                    VT_WELL_W - VT_GUTTER_W - 3, VT_ROW_H - 1, VT_ACTIVE_LINE_BG);
        }

        /* Gutter line number */
        char lnum[6];
        ag_int_str(lnum, r + 1);
        ag_text(VT_WELL_X + 6, ry + 3, lnum, is_cur_line ? AG_ACCENT : 0x475569u);

        int lstart = vt.line_start[r];
        int llen = vt.line_len[r];
        int draw_count = llen + vt.line_has_nl[r];

        for (int c = 0; c < draw_count && c < max_cols; ++c) {
            int idx = lstart + c;
            char exp_ch = vt.passage[idx];
            int cx = VT_TEXT_X + c * VT_CELL_W;

            if (idx < vt.pos) {
                /* Already typed character */
                char got_ch = vt.typed[idx];
                if (got_ch == exp_ch) {
                    ag_rect(cx, ry, VT_CELL_W, VT_ROW_H - 2, VT_EMERALD_BG);
                    if (exp_ch == '\n') {
                        vt_draw_return_glyph(cx + 1, ry + 3, VT_EMERALD);
                    } else if (exp_ch != ' ') {
                        ag_char(cx + 1, ry + 3, exp_ch, VT_EMERALD_BRT, 1);
                    }
                } else {
                    /* Coral error cell + vivid 2px coral underline */
                    ag_rect(cx, ry, VT_CELL_W, VT_ROW_H - 2, VT_CORAL_BG);
                    ag_rect(cx, ry + 11, VT_CELL_W, 2, VT_CORAL);
                    if (exp_ch == '\n') {
                        vt_draw_return_glyph(cx + 1, ry + 3, VT_CORAL_BRT);
                    } else if (exp_ch == ' ') {
                        char show = (got_ch >= 33 && got_ch <= 126) ? got_ch : '_';
                        ag_char(cx + 1, ry + 3, show, VT_CORAL_BRT, 1);
                    } else {
                        ag_char(cx + 1, ry + 3, exp_ch, VT_CORAL_BRT, 1);
                    }
                }
            } else if (idx == vt.pos && !vt.finished) {
                /* Bright cyan active cursor */
                unsigned cbg = caret_on ? VT_CYAN_BG : 0x0d263au;
                ag_rect(cx, ry, VT_CELL_W, VT_ROW_H - 2, cbg);
                ag_rect(cx, ry + 11, VT_CELL_W, 2, AG_ACCENT);
                if (caret_on) {
                    ag_rect(cx, ry, 2, VT_ROW_H - 2, VT_CYAN_BRT);
                }
                if (exp_ch == '\n') {
                    vt_draw_return_glyph(cx + 1, ry + 3, 0xffffffu);
                } else if (exp_ch == ' ') {
                    ag_rect(cx + 2, ry + 7, 4, 2, VT_CYAN_BRT);
                } else {
                    ag_char(cx + 1, ry + 3, exp_ch, 0xffffffu, 1);
                }
            } else {
                /* Upcoming text */
                unsigned fg = is_cur_line ? VT_UPCOMING_CUR : VT_UPCOMING_DIM;
                if (exp_ch == '\n') {
                    vt_draw_return_glyph(cx + 1, ry + 3, 0x334155u);
                } else if (exp_ch != ' ') {
                    ag_char(cx + 1, ry + 3, exp_ch, fg, 1);
                }
            }
        }
    }

    /* Completion Banner overlaid neatly along the bottom strip of the well */
    if (vt.finished) {
        int by = VT_WELL_Y + VT_WELL_H - 20;
        ag_rect_a(VT_WELL_X + 1, by, VT_WELL_W - 2, 19, 0x091522u, 225);
        unsigned bcol = vt.new_pb ? VT_GOLD : VT_EMERALD;
        ag_frame(VT_WELL_X + 1, by, VT_WELL_W - 2, 19, bcol);

        char sum[104];
        sum[0] = 0;
        vt_append_str(sum, (int)sizeof(sum), vt.new_pb ? "NEW PERSONAL BEST!  " : "PASSAGE COMPLETE!  ");
        vt_append_int(sum, (int)sizeof(sum), vt_live_wpm(now_ms));
        vt_append_str(sum, (int)sizeof(sum), " WPM  |  ");
        vt_append_int(sum, (int)sizeof(sum), vt_calc_acc(vt.correct_strokes, vt.total_strokes));
        vt_append_str(sum, (int)sizeof(sum), "% ACC  |  ");
        vt_append_int(sum, (int)sizeof(sum), vt.best_combo);
        vt_append_str(sum, (int)sizeof(sum), "x COMBO");
        ag_text(VT_WELL_X + 10, by + 6, sum, bcol);

        const char *hint = "[Enter: Next]  [Ctrl+S: Export]";
        int hw = ag_slen(hint) * 6;
        ag_text(VT_WELL_X + VT_WELL_W - hw - 10, by + 6, hint, AG_TEXT);
    }
}

/* -------------------------------------------------------------------------
 * Rendering: Visual On-Screen QWERTY Keyboard (Next Key, Flash & Heat)
 * ------------------------------------------------------------------------- */
static unsigned vt_key_heat_color(int idx, int *has_heat) {
    int h = vt.key_tel[idx].hits;
    int m = vt.key_tel[idx].misses;
    int tot = h + m;
    if (tot <= 0) {
        if (has_heat) *has_heat = 0;
        return 0u;
    }
    if (has_heat) *has_heat = 1;
    int acc = vt_calc_acc(h, tot);
    if (acc >= 95) return VT_EMERALD;
    if (acc >= 80) return AG_WARN;
    return VT_CORAL;
}

static void vt_draw_keyboard(vu_u32 now_ms) {
    ag_panel(VT_STAGE_X, VT_KB_Y, VT_STAGE_W, VT_KB_H, AG_PANEL, AG_BORDER);

    int next_key = VT_KEY_NONE;
    int next_shift = 0;
    int shift_key_idx = VT_KEY_NONE;
    char next_ch = 0;

    if (!vt.finished && vt.pos < vt.plen) {
        next_ch = vt.passage[vt.pos];
        next_key = vt_find_key_for_char(next_ch, &next_shift);
        if (next_key >= 0 && next_shift) {
            /* Highlight opposite-hand Shift key for proper touch-typing form */
            shift_key_idx = vt_keys[next_key].right_hand ? VT_IDX_LSHIFT : VT_IDX_RSHIFT;
        }
    }

    for (int i = 0; i < VT_KEY_COUNT; ++i) {
        const VtKeyDef *kd = &vt_keys[i];
        int kx = VT_KB_ORIGIN_X + kd->x;
        int ky = VT_KB_ORIGIN_Y + (int)kd->row * VT_KB_ROW_STEP;
        int kw = kd->w;
        int kh = VT_KB_KEY_H;

        int has_heat = 0;
        unsigned heat_col = vt_key_heat_color(i, &has_heat);

        int flashing = (vt.key_tel[i].flash_kind != VT_FLASH_NONE &&
                        vt_time_before(now_ms, vt.key_tel[i].flash_until));
        int is_next = (i == next_key);
        int is_shift_hint = (i == shift_key_idx);

        unsigned bg = AG_PANEL2;
        unsigned bd = AG_BORDER;
        unsigned fg = AG_TEXT;
        unsigned top_edge = VT_KEY_TOP;
        int pressed_drop = 0;

        /* Layer 1: Accuracy heat tint */
        if (has_heat) {
            bg = ag_blend(AG_PANEL2, heat_col, 72);
            bd = ag_blend(AG_BORDER, heat_col, 130);
        }

        /* Layer 2: Shift companion hint */
        if (is_shift_hint) {
            bg = ag_blend(AG_PANEL2, AG_ACCENT2, 115);
            bd = AG_ACCENT;
            fg = 0xffffffu;
            top_edge = AG_ACCENT;
        }

        /* Layer 3: Exact next key highlight in cyan */
        if (is_next) {
            bg = ag_blend(AG_PANEL2, AG_ACCENT, 135);
            bd = VT_CYAN_BRT;
            fg = 0xffffffu;
            top_edge = VT_CYAN_BRT;
        }

        /* Layer 4: Live hit/miss flash (highest priority) */
        if (flashing) {
            pressed_drop = 1;
            if (vt.key_tel[i].flash_kind == VT_FLASH_HIT) {
                bg = ag_blend(AG_PANEL2, VT_EMERALD, 185);
                bd = VT_EMERALD_BRT;
                fg = 0xffffffu;
                top_edge = VT_EMERALD_BRT;
            } else if (vt.key_tel[i].flash_kind == VT_FLASH_MISS) {
                bg = ag_blend(AG_PANEL2, VT_CORAL, 195);
                bd = VT_CORAL_BRT;
                fg = 0xffffffu;
                top_edge = VT_CORAL_BRT;
            } else {
                bg = ag_blend(AG_PANEL2, AG_ACCENT, 130);
                bd = AG_ACCENT;
                fg = 0xffffffu;
                top_edge = AG_ACCENT;
            }
        }

        /* Tactile beveled mechanical keycap */
        ag_rect(kx, ky + kh - 1, kw, 2, VT_KEY_SHADOW);
        int dy = pressed_drop ? 1 : 0;
        ag_panel(kx, ky + dy, kw, kh - dy, bg, bd);
        ag_rect(kx + 1, ky + dy + 1, kw - 2, 1, top_edge);

        /* Persistent 2px accuracy heat strip at bottom of keycap */
        if (has_heat) {
            ag_rect(kx + 3, ky + kh - 3, kw - 6, 2, heat_col);
        }

        /* Keycap Legend: show shifted glyph prominently when Shift is required */
        char dyn_lbl[4];
        const char *lbl = kd->label;
        if (is_next && next_shift && kd->shift_ch >= 33 && kd->shift_ch <= 126) {
            dyn_lbl[0] = kd->shift_ch;
            dyn_lbl[1] = 0;
            lbl = dyn_lbl;
        } else if (kd->special == 0 && kd->shift_ch != 0 && kd->shift_ch != kd->base_ch &&
                   !(kd->base_ch >= 'a' && kd->base_ch <= 'z')) {
            /* Subtle secondary shifted symbol in top-right of punctuation/digit keys */
            ag_char(kx + kw - 8, ky + dy + 2, kd->shift_ch,
                    is_next ? VT_CYAN_BRT : 0x5c6f89u, 1);
        }

        int lw = ag_slen(lbl) * 6;
        int tx = kx + (kw - lw) / 2;
        int ty = ky + dy + (kh - 7) / 2;
        if (kd->special == 0 && !(kd->base_ch >= 'a' && kd->base_ch <= 'z') &&
            kd->shift_ch != kd->base_ch && !(is_next && next_shift)) {
            tx = kx + 6; /* Offset left slightly to avoid shifted top-right symbol */
        }
        ag_text(tx, ty, lbl, fg);

        /* Tactile homing nubs on F and J keys */
        if (kd->base_ch == 'f' || kd->base_ch == 'j') {
            ag_rect(kx + kw / 2 - 4, ky + kh - 4, 8, 1, is_next ? 0xffffffu : AG_MUTED);
        }
    }

    /* Row 4 Right-Side Key Legend Pill (x = 14 + 389 = 403, w = 223, h = 19) */
    int lx = VT_KB_ORIGIN_X + 389;
    int ly = VT_KB_ORIGIN_Y + 4 * VT_KB_ROW_STEP;
    int lw_box = VT_KB_TOTAL_W - 389;
    ag_panel(lx, ly, lw_box, VT_KB_KEY_H, AG_WELL, AG_BORDER);

    int cx = lx + 12;
    int sy = ly + 6;
    ag_rect(cx, sy, 6, 7, AG_ACCENT);   cx += 9;
    ag_text(cx, sy, "NEXT", AG_TEXT);   cx += 31;
    ag_rect(cx, sy, 6, 7, VT_EMERALD);  cx += 9;
    ag_text(cx, sy, "95+", AG_MUTED);   cx += 26;
    ag_rect(cx, sy, 6, 7, AG_WARN);     cx += 9;
    ag_text(cx, sy, "80+", AG_MUTED);   cx += 26;
    ag_rect(cx, sy, 6, 7, VT_CORAL);    cx += 9;
    ag_text(cx, sy, "<80", AG_MUTED);   cx += 26;
    ag_text(cx, sy, "HEAT", 0x64748bu);
}

/* -------------------------------------------------------------------------
 * Rendering: Status Bar & Full Frame
 * ------------------------------------------------------------------------- */
static void vt_draw_statusbar(vu_u32 now_ms) {
    char right[48];
    right[0] = 0;
    vt_append_str(right, (int)sizeof(right), "BEST ");
    vt_append_int(right, (int)sizeof(right), vt.stats.best_wpm);
    vt_append_str(right, (int)sizeof(right), " WPM | ");
    vt_append_int(right, (int)sizeof(right), vt.stats.best_acc);
    vt_append_str(right, (int)sizeof(right), "% | RUNS ");
    vt_append_int(right, (int)sizeof(right), vt.stats.sessions);

    int toast_live = (vt.toast[0] && vt_time_before(now_ms, vt.toast_until));
    ag_rect(0, VT_STATUS_Y, AG_W, VT_STATUS_H, 0x0d121bu);
    ag_rect(0, VT_STATUS_Y, AG_W, 1, AG_BORDER);

    if (toast_live) {
        ag_text_clip(8, VT_STATUS_Y + 6, AG_W - 190, vt.toast, vt.toast_color);
    } else {
        ag_text_clip(8, VT_STATUS_Y + 6, AG_W - 190,
                     "Tab: Deck | Bksp: Fix | Ctrl+R: Reset | Ctrl+S: Export | Esc: Quit",
                     AG_MUTED);
    }

    int rw = ag_slen(right) * 6;
    ag_text(AG_W - rw - 8, VT_STATUS_Y + 6, right, AG_TEXT);
}

static void vt_render_frame(vu_u32 now_ms, int caret_on) {
    ag_clear(AG_BG);
    vt_draw_toolbar(now_ms);
    vt_draw_telemetry(now_ms);
    vt_draw_stage(now_ms, caret_on);
    vt_draw_keyboard(now_ms);
    vt_draw_statusbar(now_ms);
}

/* -------------------------------------------------------------------------
 * CLI: --help and --self-test
 * ------------------------------------------------------------------------- */
static void vt_print_help(void) {
    vibe_print(
        "VibeType - Typing Speed Studio, Telemetry Dashboard & QWERTY Trainer (640x360)\n"
        "Usage:\n"
        "  run vibetype               Launch interactive typing studio\n"
        "  run vibetype --self-test   Verify WPM/accuracy math, stats & BMP export\n"
        "  run vibetype --help        Show this help message\n"
        "Practice Decks (4 passages each):\n"
        "  VibeOS Shell | Vibe 0.1 Code | C Systems | Prose Classics\n"
        "Controls:\n"
        "  Type passage directly (Backspace corrects, Enter matches line breaks)\n"
        "  Tab: Switch deck   Ctrl+R: Restart   Ctrl+S / Export: Save BMP & stats\n"
        "  Esc or Quit button: Exit cleanly\n"
    );
}

static int vt_run_self_test(void) {
    /* 1. Allocate headless framebuffer & BMP scratch (no canvas syscall required) */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) { vibe_print("vibetype: FAIL alloc fb\n"); return 1; }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) { vibe_print("vibetype: FAIL alloc scratch\n"); return 1; }
    }

    /* 2. Verify pure integer WPM & Accuracy formulas against exact known cases */
    if (vt_calc_wpm(50, 10000u) != 60 ||
        vt_calc_wpm(100, 15000u) != 80 ||
        vt_calc_wpm(75, 12000u) != 75 ||
        vt_calc_wpm(0, 10000u) != 0 ||
        vt_calc_wpm(50, 0u) != 0 ||
        vt_calc_acc(48, 50) != 96 ||
        vt_calc_acc(50, 50) != 100 ||
        vt_calc_acc(299, 300) != 99 ||
        vt_calc_acc(0, 0) != 100) {
        vibe_print("vibetype: FAIL formula check\n");
        return 1;
    }

    /* 3. Verify all 4 decks x 4 passages & full QWERTY key coverage */
    for (int d = 0; d < VT_DECK_COUNT; ++d) {
        for (int p = 0; p < VT_PASS_COUNT; ++p) {
            const char *txt = vt_decks[d].passages[p].text;
            int len = ag_slen(txt);
            if (len < 60 || len >= VT_MAX_TEXT) {
                vibe_print("vibetype: FAIL passage length\n");
                return 1;
            }
            for (int i = 0; i < len; ++i) {
                char c = txt[i];
                if (c != '\n' && (c < 32 || c > 126)) {
                    vibe_print("vibetype: FAIL non-ASCII passage\n");
                    return 1;
                }
                if (vt_find_key_for_char(c, (int *)0) < 0) {
                    vibe_print("vibetype: FAIL unmapped key\n");
                    return 1;
                }
            }
        }
    }

    /* 4. Simulate typing Deck 0 Passage 0 with known timing (20,000 ms) & errors:
     *    - Index 10: mistyped (left uncorrected)
     *    - Index 20: mistyped -> Backspaced -> corrected
     *    - Index 30: mistyped (left uncorrected)
     *    All other chars typed accurately with monotonically advancing clock. */
    vu_memset(&vt, 0, sizeof(vt));
    vt_load_passage(0, 0);
    int n = vt.plen;
    vu_u32 t0 = 10000u;
    vu_u32 dur = 20000u;

    for (int i = 0; i < n; ++i) {
        vu_u32 ti = t0 + (vu_u32)(((vu_u64)(unsigned)i * (vu_u64)dur) / (vu_u64)(unsigned)(n - 1));
        char exp = vt.passage[i];
        char wrong = (exp == 'z') ? 'x' : 'z';

        if (i == 10 || i == 30) {
            vt_handle_key((int)(unsigned char)wrong, ti, 0);
        } else if (i == 20) {
            vt_handle_key((int)(unsigned char)wrong, ti, 0);
            vt_handle_key('\b', ti + 5u, 0);
            vt_handle_key((int)(unsigned char)exp, ti + 10u, 0);
        } else {
            vt_handle_key((int)(unsigned char)exp, ti, 0);
        }
    }

    int expected_matched = n - 2;
    int expected_strokes = n + 1;
    int expected_wpm = vt_calc_wpm(expected_matched, dur);
    int expected_raw = vt_calc_wpm(n, dur);
    int expected_acc = vt_calc_acc(expected_matched, expected_strokes);
    int expected_combo = n - 31; /* Indices 31..n-1 are all correct */

    if (!vt.finished || vt.pos != n ||
        vt.total_strokes != expected_strokes ||
        vt.correct_strokes != expected_matched ||
        vt.error_strokes != 3 ||
        vt_count_matched() != expected_matched ||
        vt_count_uncorrected() != 2 ||
        (vu_u32)(vt.end_ms - vt.start_ms) != dur ||
        vt.stats.last_wpm != expected_wpm ||
        vt.stats.last_raw_wpm != expected_raw ||
        vt.stats.last_acc != expected_acc ||
        vt.best_combo != expected_combo ||
        vt.wpm_hist_count < 5) {
        vibe_print("vibetype: FAIL simulation telemetry mismatch\n");
        return 1;
    }

    /* Verify key accuracy heat sums match total correct/error strokes */
    int sum_hits = 0, sum_misses = 0;
    for (int i = 0; i < VT_KEY_COUNT; ++i) {
        sum_hits += vt.key_tel[i].hits;
        sum_misses += vt.key_tel[i].misses;
    }
    if (sum_hits != vt.correct_strokes || sum_misses != vt.error_strokes) {
        vibe_print("vibetype: FAIL key heat sum mismatch\n");
        return 1;
    }

    /* 5. Serialize & save /home/user/vibetype-test.stats and verify round-trip */
    const char *st_path = "/home/user/vibetype-test.stats";
    int slen = vt_serialize_stats(&vt.stats, vt_io_buf, VT_IO_CAP);
    if (slen <= 0) {
        vibe_print("vibetype: FAIL serialize stats\n");
        return 1;
    }
    VtStats check_st;
    if (!vt_parse_stats(vt_io_buf, slen, &check_st) ||
        check_st.best_wpm != expected_wpm ||
        check_st.best_acc != expected_acc ||
        check_st.best_combo != expected_combo) {
        vibe_print("vibetype: FAIL stats roundtrip parse\n");
        return 1;
    }

    long w_st = vibe_save_file(st_path, vt_io_buf, (unsigned)slen);
    if (w_st < 0 && w_st != -VIBE_EEXIST) {
        vibe_print("vibetype: FAIL save test stats\n");
        return 1;
    }
    long r_st = vibe_read_file(st_path, vt_io_buf, VT_IO_CAP - 1);
    if (r_st <= 0) {
        vibe_print("vibetype: FAIL readback test stats\n");
        return 1;
    }
    vt_io_buf[r_st] = 0;
    if (!vt_parse_stats(vt_io_buf, (int)r_st, &check_st) || check_st.best_wpm <= 0) {
        vibe_print("vibetype: FAIL parse readback stats\n");
        return 1;
    }

    /* 6. Render full 640x360 dashboard & export /home/user/vibetype-test.bmp */
    vt_render_frame(t0 + dur, 1);
    unsigned palette_seen[16];
    int distinct = 0;
    for (int i = 0; i < AG_W * AG_H && distinct < 12; i += 7) {
        unsigned px = ag_fb[i];
        int found = 0;
        for (int j = 0; j < distinct; ++j) {
            if (palette_seen[j] == px) { found = 1; break; }
        }
        if (!found) palette_seen[distinct++] = px;
    }
    if (distinct < 8) {
        vibe_print("vibetype: FAIL rendered frame blank\n");
        return 1;
    }

    const char *bmp_path = "/home/user/vibetype-test.bmp";
    long w_bmp = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (w_bmp < 54 && w_bmp != -VIBE_EEXIST) {
        vibe_print("vibetype: FAIL save test bmp\n");
        return 1;
    }

    /* Verify valid 24-bit BMP header on disk */
    long r_bmp = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
    if (r_bmp < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd16(ag_io_scratch + 28) != 24u ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u) {
        vibe_print("vibetype: FAIL bmp readback invalid\n");
        return 1;
    }

    vibe_print("vibetype: wpm=");
    vibe_print_uint((unsigned long)expected_wpm);
    vibe_print(" acc=");
    vibe_print_uint((unsigned long)expected_acc);
    vibe_print("% combo=");
    vibe_print_uint((unsigned long)expected_combo);
    vibe_print(" samples=");
    vibe_print_uint((unsigned long)vt.wpm_hist_count);
    vibe_print(" bmp=");
    vibe_print_uint((unsigned long)r_bmp);
    vibe_print("B\nvibetype: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point & Interactive Frame Loop
 * ------------------------------------------------------------------------- */
int main(int argc, char **argv) {
    /* Silence unused static table warning from shared art_gfx.h under -Werror */
    (void)ag_sin_q;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vt_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vt_run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibetype: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            vt_print_help();
            return 1;
        }
    }

    vu_memset(&vt, 0, sizeof(vt));
    vt_load_best_stats();
    vt_load_passage(0, 0);

    if (ag_init() < 0) {
        vibe_print("vibetype: canvas unavailable\n");
        return 1;
    }

    long clk0 = vibe_clock_ms();
    vu_u32 now_ms = (clk0 >= 0) ? (vu_u32)clk0 : 0u;
    vt_set_toast("Ready! Type the passage above, Tab to switch decks, Ctrl+S to export.",
                 AG_ACCENT, now_ms, 4500u);

    int running = 1;
    int need_redraw = 1;
    int last_caret = 1;
    unsigned last_sec = 0u;
    int had_flash = 0;
    int had_toast = 1;

    while (running) {
        long clk = vibe_clock_ms();
        now_ms = (clk >= 0) ? (vu_u32)clk : now_ms;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            int act = vt_handle_key((int)k, now_ms, 1);
            if (act < 0) { running = 0; break; }
            if (act > 0) need_redraw = 1;
        }
        if (!running) break;

        /* Drain mouse click queue */
        for (;;) {
            long cl = vibe_click();
            if (cl < 0) { running = 0; break; }
            if (cl == 0) break;
            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            int act = vt_handle_click(mx, my, now_ms);
            if (act < 0) { running = 0; break; }
            if (act > 0) need_redraw = 1;
        }
        if (!running) break;

        /* Periodic live WPM sparkline sampling & elapsed second tick */
        if (vt.started && !vt.finished) {
            vt_maybe_sample_wpm(now_ms, 0);
            unsigned cur_sec = (unsigned)(vt_elapsed_ms(now_ms) / 1000u);
            if (cur_sec != last_sec) {
                last_sec = cur_sec;
                need_redraw = 1;
            }
        } else {
            last_sec = 0u;
        }

        /* Active cursor blink */
        int caret_on = ((now_ms / 500u) % 2u == 0u);
        if (!vt.finished && caret_on != last_caret) {
            last_caret = caret_on;
            need_redraw = 1;
        }

        /* Redraw cleanly when key flashes or status toasts expire */
        int any_flash = 0;
        for (int i = 0; i < VT_KEY_COUNT; ++i) {
            if (vt.key_tel[i].flash_kind != VT_FLASH_NONE) {
                if (vt_time_before(now_ms, vt.key_tel[i].flash_until)) {
                    any_flash = 1;
                } else {
                    vt.key_tel[i].flash_kind = VT_FLASH_NONE;
                    need_redraw = 1;
                }
            }
        }
        if (had_flash && !any_flash) need_redraw = 1;
        had_flash = any_flash;

        int toast_on = (vt.toast[0] && vt_time_before(now_ms, vt.toast_until));
        if (had_toast && !toast_on) need_redraw = 1;
        had_toast = toast_on;

        if (need_redraw) {
            vt_render_frame(now_ms, caret_on);
            if (ag_present() < 0) break;
            need_redraw = 0;
        }

        vibe_sleep(16);
    }

    return 0;
}
