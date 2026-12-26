/* VibeRegex — Interactive Regular Expression Engine, Live Match/Group
 * Highlighter & Pattern Tester Studio for VibeOS (x86-64 ELF64, 640x360).
 *
 * Pure freestanding C99/GNU11, zero host libc, pure integer arithmetic.
 *
 * Engine Features:
 *   - Recursive-descent compiler -> NFA bytecode VM (iterative explicit
 *     choice & undo stacks; zero risk of call-stack overflow)
 *   - Literals, dot '.', anchors '^' & '$', word boundaries '\b' & '\B'
 *   - Greedy & lazy quantifiers: *, +, ?, *?, +?, ??, {m}, {m,}, {m,n}, {m,n}?
 *   - Character classes [...] & negated [^...] with ranges & embedded escapes
 *   - Escapes: \d, \D, \w, \W, \s, \S, \b, \B, \n, \r, \t, \., \\, etc.
 *   - Alternation a|b, capturing groups (...) up to 8 groups ($1..$8),
 *     and non-capturing groups (?:...)
 *   - Zero-width loop progress guard + strict VM step-limit protection
 *     against catastrophic backtracking
 *
 * Studio Features (640x360):
 *   - Syntax-colored Pattern Input Box + Editable Multi-Line Corpus Box
 *   - 6 One-Click Pattern Presets (Email/Handle, IPv4, #RRGGBB, ISO Date,
 *     Vibe 0.1 fn Signatures, Log [ERROR|WARN] Lines)
 *   - Flags: Case-Insensitive (i), Global All Matches (g), Multiline (m)
 *   - Live Cyan/Amber Match Highlighter + Colored Capture Group Underlines
 *   - Right Match & Capture Group Inspector ($0..$8 offsets & substrings)
 *   - Interactive Click-to-Insert Regex Cheat-Sheet
 *   - Export Report /home/user/regex.txt & BMP /home/user/viberegex.bmp
 *   - CLI: --help, --self-test (exports /home/user/viberegex-test.bmp)
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* -------------------------------------------------------------------------
 * Palette Extensions (ArtCraft Dark Studio + Cyan/Amber Neon Accents)
 * ------------------------------------------------------------------------- */
#define VR_CYAN        0x38bdf8u
#define VR_CYAN_BRT    0x7dd3fcu
#define VR_CYAN_BG     0x0d344du
#define VR_CYAN_BG_SEL 0x164e70u
#define VR_AMBER       0xf59e0bu
#define VR_AMBER_BRT   0xfde68au
#define VR_AMBER_BG    0x452608u
#define VR_AMBER_BG_S  0x61360bu
#define VR_EMERALD     0x4ade80u
#define VR_VIOLET      0xc084fcu
#define VR_ROSE        0xf43f5eu
#define VR_GOLD        0xfbbf24u
#define VR_ORANGE      0xfb923cu
#define VR_TEAL        0x2dd4bfu
#define VR_PINK        0xf472b6u
#define VR_LAVENDER    0xd8b4feu
#define VR_DARK_WELL   0x090d14u
#define VR_GUTTER_BG   0x0d131eu
#define VR_ROW_SEL     0x1c2b42u
#define VR_ROW_ALT     0x111724u

static const unsigned vr_grp_colors[9] = {
    VR_CYAN,     /* $0 full match */
    VR_EMERALD,  /* $1 */
    VR_VIOLET,   /* $2 */
    VR_ROSE,     /* $3 */
    VR_GOLD,     /* $4 */
    VR_CYAN_BRT, /* $5 */
    VR_ORANGE,   /* $6 */
    VR_TEAL,     /* $7 */
    VR_PINK      /* $8 */
};

/* -------------------------------------------------------------------------
 * Engine & UI Capacity Constants
 * ------------------------------------------------------------------------- */
#define RE_MAX_GROUPS     8
#define RE_MAX_SLOTS      ((RE_MAX_GROUPS + 1) * 2) /* 18 */
#define RE_MAX_INST       512
#define RE_MAX_CLASSES    64
#define RE_MAX_GUARDS     32
#define RE_MAX_CHOICES    2048
#define RE_MAX_UNDO       8192
#define RE_MAX_STEPS      40000
#define RE_TOTAL_STEPS    200000
#define RE_MAX_MATCHES    128
#define RE_MAX_REPEAT     32
#define RE_MAX_DEPTH      32
#define RE_MAX_ALTS       48

#define RE_FLAG_ICASE     1
#define RE_FLAG_GLOBAL    2
#define RE_FLAG_MULTILINE 4

#define PAT_MAX           128
#define CORPUS_MAX        1536
#define MAX_VIS_LINES     128
#define CORPUS_COLS       58
#define CORPUS_VIS_ROWS   16
#define CORPUS_ROW_H      13
#define REPORT_CAP        12288
#define PRESET_COUNT      6
#define CHEAT_COUNT       12

enum {
    FOCUS_NONE    = 0,
    FOCUS_PATTERN = 1,
    FOCUS_CORPUS  = 2
};

/* -------------------------------------------------------------------------
 * Freestanding String & Buffer Formatting Helpers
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

static int buf_str_n(char *dst, int pos, int cap, const char *s, int n) {
    for (int i = 0; i < n && s && pos < cap - 1; ++i) {
        char c = s[i];
        if (c == '\n') {
            pos = buf_ch(dst, pos, cap, '\\');
            pos = buf_ch(dst, pos, cap, 'n');
        } else if (c == '\r') {
            pos = buf_ch(dst, pos, cap, '\\');
            pos = buf_ch(dst, pos, cap, 'r');
        } else if (c == '\t') {
            pos = buf_ch(dst, pos, cap, '\\');
            pos = buf_ch(dst, pos, cap, 't');
        } else if ((unsigned char)c < 32 || (unsigned char)c > 126) {
            pos = buf_ch(dst, pos, cap, '?');
        } else {
            pos = buf_ch(dst, pos, cap, c);
        }
    }
    return pos;
}

static int buf_int(char *dst, int pos, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    return buf_str(dst, pos, cap, tmp);
}

static int is_digit_ch(unsigned char c) {
    return c >= '0' && c <= '9';
}

static int is_word_ch(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

static int is_space_ch(unsigned char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
           c == '\f' || c == '\v';
}

static unsigned char fold_lower(unsigned char c) {
    return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + 32) : c;
}

/* -------------------------------------------------------------------------
 * Regular Expression Bytecode Compiler & Iterative Backtracking VM
 * ------------------------------------------------------------------------- */
typedef enum {
    OP_CHAR = 0,
    OP_ANY,
    OP_CLASS,
    OP_BOL,
    OP_EOL,
    OP_WB,
    OP_NWB,
    OP_SPLIT,
    OP_JMP,
    OP_SAVE,
    OP_GUARD_INIT,
    OP_GUARD_MARK_PLUS,
    OP_GUARD_MARK_STAR,
    OP_GUARD_REQ,
    OP_MATCH
} ReOp;

typedef struct {
    unsigned char op;
    unsigned char arg;
    short x;
    short y;
} ReInst;

typedef struct {
    unsigned char bits[32];
} ReClass;

typedef struct {
    ReInst code[RE_MAX_INST];
    int code_len;
    ReClass classes[RE_MAX_CLASSES];
    int class_count;
    int num_groups;
    int num_guards;
    int flags;
    int valid;
    int err_pos;
    char err_msg[64];
} ReProg;

typedef struct {
    int start;
    int end;
    int cap_s[RE_MAX_GROUPS + 1];
    int cap_e[RE_MAX_GROUPS + 1];
    int line_no;
    int col_no;
} ReMatch;

typedef struct {
    int pc;
    int sp;
    int undo_top;
} ReChoice;

typedef struct {
    unsigned char kind; /* 0 = caps, 1 = guards */
    unsigned char slot;
    short pad;
    int old_val;
} ReUndo;

typedef struct {
    ReChoice choices[RE_MAX_CHOICES];
    ReUndo undos[RE_MAX_UNDO];
} ReVmMem;

typedef struct {
    const char *pat;
    int len;
    int pos;
    int depth;
    ReProg *prog;
} ReCompiler;

static void cls_clear(ReClass *c) {
    for (int i = 0; i < 32; ++i) c->bits[i] = 0;
}

static void cls_set(ReClass *c, unsigned char ch) {
    c->bits[ch >> 3] = (unsigned char)(c->bits[ch >> 3] | (unsigned char)(1u << (ch & 7u)));
}

static int cls_test(const ReClass *c, unsigned char ch) {
    return (int)((c->bits[ch >> 3] >> (ch & 7u)) & 1u);
}

static void cls_add_pred(ReClass *c, int (*pred)(unsigned char), int neg) {
    for (int ch = 0; ch < 256; ++ch) {
        int hit = pred((unsigned char)ch);
        if (neg ? !hit : hit) cls_set(c, (unsigned char)ch);
    }
}

static void cls_fold_icase(ReClass *c) {
    for (int ch = 'a'; ch <= 'z'; ++ch) {
        unsigned char lo = (unsigned char)ch;
        unsigned char hi = (unsigned char)(ch - 32);
        if (cls_test(c, lo) || cls_test(c, hi)) {
            cls_set(c, lo);
            cls_set(c, hi);
        }
    }
}

static void cls_invert(ReClass *c) {
    for (int i = 0; i < 32; ++i) {
        c->bits[i] = (unsigned char)(~c->bits[i]);
    }
}

static int re_fail(ReCompiler *c, int pos, const char *msg) {
    if (c->prog->err_pos < 0) {
        c->prog->err_pos = pos;
        ag_scpy(c->prog->err_msg, msg, (int)sizeof(c->prog->err_msg));
    }
    return -1;
}

static int re_emit(ReCompiler *c, ReOp op, unsigned char arg, int x, int y) {
    if (c->prog->code_len >= RE_MAX_INST) {
        return re_fail(c, c->pos, "Pattern too complex (inst limit)");
    }
    int idx = c->prog->code_len++;
    c->prog->code[idx].op = (unsigned char)op;
    c->prog->code[idx].arg = arg;
    c->prog->code[idx].x = (short)x;
    c->prog->code[idx].y = (short)y;
    return idx;
}

static int re_add_class(ReCompiler *c, const ReClass *cls) {
    if (c->prog->class_count >= RE_MAX_CLASSES) {
        return re_fail(c, c->pos, "Too many character classes");
    }
    int idx = c->prog->class_count++;
    for (int i = 0; i < 32; ++i) c->prog->classes[idx].bits[i] = cls->bits[i];
    return idx;
}

/* Shift bytecode [at .. code_len) right by count instructions, adjusting
 * internal jump/split targets that lie at or after 'at'. */
static int re_insert_gap(ReCompiler *c, int at, int count) {
    if (c->prog->code_len + count > RE_MAX_INST) {
        return re_fail(c, c->pos, "Pattern too complex (inst limit)");
    }
    for (int i = c->prog->code_len - 1; i >= at; --i) {
        ReInst inst = c->prog->code[i];
        if (inst.op == OP_JMP || inst.op == OP_SPLIT) {
            if (inst.x >= at) inst.x = (short)(inst.x + count);
            if (inst.op == OP_SPLIT && inst.y >= at) inst.y = (short)(inst.y + count);
        }
        c->prog->code[i + count] = inst;
    }
    c->prog->code_len += count;
    return 0;
}

/* Append a relocated copy of bytecode [src_start .. src_start + src_len). */
static int re_clone_range(ReCompiler *c, int src_start, int src_len) {
    if (c->prog->code_len + src_len > RE_MAX_INST) {
        return re_fail(c, c->pos, "Pattern too complex (repeat limit)");
    }
    int dst_start = c->prog->code_len;
    int delta = dst_start - src_start;
    for (int i = 0; i < src_len; ++i) {
        ReInst inst = c->prog->code[src_start + i];
        if (inst.op == OP_JMP || inst.op == OP_SPLIT) {
            if (inst.x >= src_start) inst.x = (short)(inst.x + delta);
            if (inst.op == OP_SPLIT && inst.y >= src_start) inst.y = (short)(inst.y + delta);
        }
        c->prog->code[dst_start + i] = inst;
    }
    c->prog->code_len += src_len;
    return dst_start;
}

static int parse_alt(ReCompiler *c);

/* Parse an escape inside [...]. Returns:
 *   0..255 : literal character value
 *   256    : already added a shorthand class (\d,\D,\w,\W,\s,\S) to cls
 *   -1     : compile error */
static int parse_class_escape(ReCompiler *c, ReClass *cls) {
    int esc_pos = c->pos;
    if (c->pos >= c->len) {
        return re_fail(c, esc_pos > 0 ? esc_pos - 1 : 0, "Trailing backslash in [...]");
    }
    char ch = c->pat[c->pos++];
    switch (ch) {
    case 'd': cls_add_pred(cls, is_digit_ch, 0); return 256;
    case 'D': cls_add_pred(cls, is_digit_ch, 1); return 256;
    case 'w': cls_add_pred(cls, is_word_ch, 0);  return 256;
    case 'W': cls_add_pred(cls, is_word_ch, 1);  return 256;
    case 's': cls_add_pred(cls, is_space_ch, 0); return 256;
    case 'S': cls_add_pred(cls, is_space_ch, 1); return 256;
    case 'n': return '\n';
    case 'r': return '\r';
    case 't': return '\t';
    default:  return (unsigned char)ch;
    }
}

static int parse_char_class(ReCompiler *c) {
    int open_pos = c->pos;
    c->pos++; /* consume '[' */
    ReClass cls;
    cls_clear(&cls);

    int negate = 0;
    if (c->pos < c->len && c->pat[c->pos] == '^') {
        negate = 1;
        c->pos++;
    }

    int first = 1;
    int closed = 0;
    while (c->pos < c->len) {
        if (!first && c->pat[c->pos] == ']') {
            c->pos++;
            closed = 1;
            break;
        }
        first = 0;

        int item_pos = c->pos;
        int start_ch = -1;
        if (c->pat[c->pos] == '\\') {
            c->pos++;
            start_ch = parse_class_escape(c, &cls);
            if (start_ch < 0) return -1;
        } else {
            start_ch = (unsigned char)c->pat[c->pos++];
        }

        if (start_ch == 256) {
            /* Shorthand class already populated; cannot start a range */
            continue;
        }

        /* Check for range a-z */
        if (c->pos + 1 < c->len && c->pat[c->pos] == '-' && c->pat[c->pos + 1] != ']') {
            c->pos++; /* consume '-' */
            int end_ch = -1;
            if (c->pat[c->pos] == '\\') {
                c->pos++;
                end_ch = parse_class_escape(c, &cls);
                if (end_ch < 0) return -1;
            } else {
                end_ch = (unsigned char)c->pat[c->pos++];
            }
            if (end_ch == 256) {
                return re_fail(c, item_pos, "Invalid range endpoint in [...]");
            }
            if (start_ch > end_ch) {
                return re_fail(c, item_pos, "Reversed range in [...]");
            }
            for (int ch = start_ch; ch <= end_ch; ++ch) {
                cls_set(&cls, (unsigned char)ch);
            }
        } else {
            cls_set(&cls, (unsigned char)start_ch);
        }
    }

    if (!closed) {
        return re_fail(c, open_pos, "Unclosed '[' character class");
    }
    if (c->prog->flags & RE_FLAG_ICASE) {
        cls_fold_icase(&cls);
    }
    if (negate) {
        cls_invert(&cls);
    }

    int cid = re_add_class(c, &cls);
    if (cid < 0) return -1;
    return re_emit(c, OP_CLASS, (unsigned char)cid, 0, 0) < 0 ? -1 : 0;
}

static int parse_escape_atom(ReCompiler *c) {
    int slash_pos = c->pos;
    c->pos++; /* consume '\' */
    if (c->pos >= c->len) {
        return re_fail(c, slash_pos, "Trailing backslash");
    }
    char ch = c->pat[c->pos++];
    ReClass cls;
    cls_clear(&cls);

    switch (ch) {
    case 'd':
        cls_add_pred(&cls, is_digit_ch, 0);
        break;
    case 'D':
        cls_add_pred(&cls, is_digit_ch, 1);
        break;
    case 'w':
        cls_add_pred(&cls, is_word_ch, 0);
        break;
    case 'W':
        cls_add_pred(&cls, is_word_ch, 1);
        break;
    case 's':
        cls_add_pred(&cls, is_space_ch, 0);
        break;
    case 'S':
        cls_add_pred(&cls, is_space_ch, 1);
        break;
    case 'b':
        return re_emit(c, OP_WB, 0, 0, 0) < 0 ? -1 : 0;
    case 'B':
        return re_emit(c, OP_NWB, 0, 0, 0) < 0 ? -1 : 0;
    case 'n':
        return re_emit(c, OP_CHAR, (unsigned char)'\n', 0, 0) < 0 ? -1 : 0;
    case 'r':
        return re_emit(c, OP_CHAR, (unsigned char)'\r', 0, 0) < 0 ? -1 : 0;
    case 't':
        return re_emit(c, OP_CHAR, (unsigned char)'\t', 0, 0) < 0 ? -1 : 0;
    default:
        return re_emit(c, OP_CHAR, (unsigned char)ch, 0, 0) < 0 ? -1 : 0;
    }

    int cid = re_add_class(c, &cls);
    if (cid < 0) return -1;
    return re_emit(c, OP_CLASS, (unsigned char)cid, 0, 0) < 0 ? -1 : 0;
}

static int parse_atom(ReCompiler *c) {
    if (c->pos >= c->len) return -1;
    char ch = c->pat[c->pos];

    if (ch == '(') {
        int open_pos = c->pos;
        c->pos++;
        if (++c->depth > RE_MAX_DEPTH) {
            return re_fail(c, open_pos, "Parentheses nesting too deep");
        }
        int capturing = 1;
        int grp_idx = 0;
        if (c->pos < c->len && c->pat[c->pos] == '?') {
            if (c->pos + 1 < c->len && c->pat[c->pos + 1] == ':') {
                capturing = 0;
                c->pos += 2;
            } else {
                return re_fail(c, c->pos, "Unsupported (?...) syntax");
            }
        }
        if (capturing) {
            if (c->prog->num_groups >= RE_MAX_GROUPS) {
                return re_fail(c, open_pos, "Max 8 capture groups exceeded");
            }
            grp_idx = ++c->prog->num_groups;
            if (re_emit(c, OP_SAVE, (unsigned char)(grp_idx * 2), 0, 0) < 0) return -1;
        }
        if (parse_alt(c) < 0) return -1;
        if (c->pos >= c->len || c->pat[c->pos] != ')') {
            return re_fail(c, open_pos, "Unclosed '(' group");
        }
        c->pos++;
        if (capturing) {
            if (re_emit(c, OP_SAVE, (unsigned char)(grp_idx * 2 + 1), 0, 0) < 0) return -1;
        }
        c->depth--;
        return 0;
    }

    if (ch == '[') return parse_char_class(c);
    if (ch == '\\') return parse_escape_atom(c);
    if (ch == '.') {
        c->pos++;
        return re_emit(c, OP_ANY, 0, 0, 0) < 0 ? -1 : 0;
    }
    if (ch == '^') {
        c->pos++;
        return re_emit(c, OP_BOL, 0, 0, 0) < 0 ? -1 : 0;
    }
    if (ch == '$') {
        c->pos++;
        return re_emit(c, OP_EOL, 0, 0, 0) < 0 ? -1 : 0;
    }

    c->pos++;
    return re_emit(c, OP_CHAR, (unsigned char)ch, 0, 0) < 0 ? -1 : 0;
}

/* Wrap bytecode [start .. code_len) with '*' (0 or more). */
static int wrap_star(ReCompiler *c, int start, int lazy) {
    if (c->prog->num_guards >= RE_MAX_GUARDS) {
        return re_fail(c, c->pos, "Too many loop quantifiers");
    }
    int g = c->prog->num_guards++;
    if (re_insert_gap(c, start, 2) < 0) return -1;
    if (re_emit(c, OP_GUARD_REQ, (unsigned char)g, 0, 0) < 0) return -1;
    if (re_emit(c, OP_JMP, 0, start, 0) < 0) return -1;
    int after = c->prog->code_len;
    c->prog->code[start].op = OP_SPLIT;
    c->prog->code[start].arg = 0;
    c->prog->code[start].x = (short)(lazy ? after : (start + 1));
    c->prog->code[start].y = (short)(lazy ? (start + 1) : after);
    c->prog->code[start + 1].op = OP_GUARD_MARK_STAR;
    c->prog->code[start + 1].arg = (unsigned char)g;
    c->prog->code[start + 1].x = 0;
    c->prog->code[start + 1].y = 0;
    return 0;
}

/* Wrap bytecode [start .. code_len) with '+' (1 or more). */
static int wrap_plus(ReCompiler *c, int start, int lazy) {
    if (c->prog->num_guards >= RE_MAX_GUARDS) {
        return re_fail(c, c->pos, "Too many loop quantifiers");
    }
    int g = c->prog->num_guards++;
    if (re_insert_gap(c, start, 2) < 0) return -1;
    c->prog->code[start].op = OP_GUARD_INIT;
    c->prog->code[start].arg = (unsigned char)g;
    c->prog->code[start].x = 0;
    c->prog->code[start].y = 0;
    c->prog->code[start + 1].op = OP_GUARD_MARK_PLUS;
    c->prog->code[start + 1].arg = (unsigned char)g;
    c->prog->code[start + 1].x = 0;
    c->prog->code[start + 1].y = 0;
    if (re_emit(c, OP_GUARD_REQ, (unsigned char)g, 0, 0) < 0) return -1;
    int after = c->prog->code_len + 1;
    int x = lazy ? after : (start + 1);
    int y = lazy ? (start + 1) : after;
    if (re_emit(c, OP_SPLIT, 0, x, y) < 0) return -1;
    return 0;
}

/* Wrap bytecode [start .. code_len) with '?' (0 or 1). */
static int wrap_quest(ReCompiler *c, int start, int lazy) {
    if (re_insert_gap(c, start, 1) < 0) return -1;
    int after = c->prog->code_len;
    c->prog->code[start].op = OP_SPLIT;
    c->prog->code[start].arg = 0;
    c->prog->code[start].x = (short)(lazy ? after : (start + 1));
    c->prog->code[start].y = (short)(lazy ? (start + 1) : after);
    return 0;
}

/* Try to parse {m}, {m,}, or {m,n} at c->pos.
 * Returns 1 if parsed, 0 if not a quantifier (c->pos restored), -1 on error. */
static int try_parse_braces(ReCompiler *c, int *out_min, int *out_max, int *out_has_max) {
    if (c->pos >= c->len || c->pat[c->pos] != '{') return 0;
    int save = c->pos;
    int p = c->pos + 1;
    if (p >= c->len || !is_digit_ch((unsigned char)c->pat[p])) return 0;

    int vmin = 0;
    while (p < c->len && is_digit_ch((unsigned char)c->pat[p])) {
        if (vmin < 1000) vmin = vmin * 10 + (c->pat[p] - '0');
        p++;
    }

    int vmax = vmin;
    int has_max = 1;
    if (p < c->len && c->pat[p] == ',') {
        p++;
        if (p < c->len && c->pat[p] == '}') {
            has_max = 0;
        } else if (p < c->len && is_digit_ch((unsigned char)c->pat[p])) {
            vmax = 0;
            while (p < c->len && is_digit_ch((unsigned char)c->pat[p])) {
                if (vmax < 1000) vmax = vmax * 10 + (c->pat[p] - '0');
                p++;
            }
        } else {
            return 0; /* not a valid quantifier; treat '{' as literal */
        }
    }

    if (p >= c->len || c->pat[p] != '}') return 0;
    c->pos = p + 1;

    if (vmin > RE_MAX_REPEAT || (has_max && vmax > RE_MAX_REPEAT)) {
        return re_fail(c, save, "Repeat count exceeds max (32)");
    }
    if (has_max && vmax < vmin) {
        return re_fail(c, save, "Invalid {m,n} range (m > n)");
    }
    *out_min = vmin;
    *out_max = vmax;
    *out_has_max = has_max;
    return 1;
}

static int parse_piece(ReCompiler *c) {
    int atom_start = c->prog->code_len;
    if (parse_atom(c) < 0) return -1;
    int atom_end = c->prog->code_len;
    int atom_len = atom_end - atom_start;

    if (c->pos >= c->len) return 0;

    char q = c->pat[c->pos];
    if (q == '*' || q == '+' || q == '?') {
        c->pos++;
        int lazy = 0;
        if (c->pos < c->len && c->pat[c->pos] == '?') {
            lazy = 1;
            c->pos++;
        }
        if (q == '*') return wrap_star(c, atom_start, lazy);
        if (q == '+') return wrap_plus(c, atom_start, lazy);
        return wrap_quest(c, atom_start, lazy);
    }

    if (q == '{') {
        int rmin = 0, rmax = 0, has_max = 0;
        int br = try_parse_braces(c, &rmin, &rmax, &has_max);
        if (br < 0) return -1;
        if (br == 0) return 0;

        int lazy = 0;
        if (c->pos < c->len && c->pat[c->pos] == '?') {
            lazy = 1;
            c->pos++;
        }

        if (has_max && rmin == 0 && rmax == 0) {
            c->prog->code_len = atom_start;
            return 0;
        }
        if (!has_max && rmin == 0) return wrap_star(c, atom_start, lazy);
        if (!has_max && rmin == 1) return wrap_plus(c, atom_start, lazy);

        if (!has_max) {
            /* {m,} with m >= 2: emit (m-2) mandatory clones, then 1 clone wrapped in '+' */
            for (int k = 1; k < rmin - 1; ++k) {
                if (re_clone_range(c, atom_start, atom_len) < 0) return -1;
            }
            int tail_start = re_clone_range(c, atom_start, atom_len);
            if (tail_start < 0) return -1;
            return wrap_plus(c, tail_start, lazy);
        }

        /* Bounded {m,n} with n >= 1 */
        int opt_splits[RE_MAX_REPEAT + 1];
        int opt_count = 0;

        if (rmin >= 1) {
            for (int k = 1; k < rmin; ++k) {
                if (re_clone_range(c, atom_start, atom_len) < 0) return -1;
            }
            for (int k = rmin; k < rmax; ++k) {
                int sp_idx = re_emit(c, OP_SPLIT, 0, 0, 0);
                if (sp_idx < 0) return -1;
                opt_splits[opt_count++] = sp_idx;
                if (re_clone_range(c, atom_start, atom_len) < 0) return -1;
            }
        } else {
            /* m == 0, n >= 1 */
            if (re_insert_gap(c, atom_start, 1) < 0) return -1;
            opt_splits[opt_count++] = atom_start;
            int src0 = atom_start + 1;
            for (int k = 1; k < rmax; ++k) {
                int sp_idx = re_emit(c, OP_SPLIT, 0, 0, 0);
                if (sp_idx < 0) return -1;
                opt_splits[opt_count++] = sp_idx;
                if (re_clone_range(c, src0, atom_len) < 0) return -1;
            }
        }

        int end_pc = c->prog->code_len;
        for (int k = 0; k < opt_count; ++k) {
            int sp_idx = opt_splits[k];
            c->prog->code[sp_idx].op = OP_SPLIT;
            c->prog->code[sp_idx].arg = 0;
            c->prog->code[sp_idx].x = (short)(lazy ? end_pc : (sp_idx + 1));
            c->prog->code[sp_idx].y = (short)(lazy ? (sp_idx + 1) : end_pc);
        }
    }

    return 0;
}

static int parse_concat(ReCompiler *c) {
    while (c->pos < c->len) {
        char ch = c->pat[c->pos];
        if (ch == '|' || ch == ')') break;
        if (ch == '*' || ch == '+' || ch == '?') {
            return re_fail(c, c->pos, "Nothing to repeat");
        }
        if (parse_piece(c) < 0) return -1;
    }
    return 0;
}

static int parse_alt(ReCompiler *c) {
    int jmp_patches[RE_MAX_ALTS];
    int jmp_count = 0;
    int branch_start = c->prog->code_len;

    if (parse_concat(c) < 0) return -1;

    while (c->pos < c->len && c->pat[c->pos] == '|') {
        if (jmp_count >= RE_MAX_ALTS) {
            return re_fail(c, c->pos, "Too many '|' alternations");
        }
        c->pos++; /* consume '|' */
        if (re_insert_gap(c, branch_start, 1) < 0) return -1;
        int jmp_idx = re_emit(c, OP_JMP, 0, -1, 0);
        if (jmp_idx < 0) return -1;
        jmp_patches[jmp_count++] = jmp_idx;

        int next_branch = c->prog->code_len;
        c->prog->code[branch_start].op = OP_SPLIT;
        c->prog->code[branch_start].arg = 0;
        c->prog->code[branch_start].x = (short)(branch_start + 1);
        c->prog->code[branch_start].y = (short)next_branch;

        branch_start = next_branch;
        if (parse_concat(c) < 0) return -1;
    }

    int end_pc = c->prog->code_len;
    for (int i = 0; i < jmp_count; ++i) {
        c->prog->code[jmp_patches[i]].x = (short)end_pc;
    }
    return 0;
}

static int re_compile(ReProg *prog, const char *pat, int flags) {
    vu_memset(prog, 0, sizeof(*prog));
    prog->flags = flags;
    prog->err_pos = -1;

    ReCompiler c;
    c.pat = pat ? pat : "";
    c.len = ag_slen(c.pat);
    c.pos = 0;
    c.depth = 0;
    c.prog = prog;

    if (re_emit(&c, OP_SAVE, 0, 0, 0) < 0) return 0;
    if (parse_alt(&c) < 0) return 0;
    if (c.pos < c.len) {
        if (c.pat[c.pos] == ')') re_fail(&c, c.pos, "Unmatched ')'");
        else re_fail(&c, c.pos, "Unexpected trailing token");
        return 0;
    }
    if (re_emit(&c, OP_SAVE, 1, 0, 0) < 0) return 0;
    if (re_emit(&c, OP_MATCH, 0, 0, 0) < 0) return 0;

    prog->valid = 1;
    return 1;
}

/* Execute compiled NFA starting anchored at start_sp.
 * Returns 1 on match, 0 on no match, -1 if step/stack limit hit. */
static int re_exec_at(const ReProg *prog, ReVmMem *vm,
                      const char *text, int text_len, int start_sp,
                      int max_steps, int *steps_out, ReMatch *out_match) {
    int caps[RE_MAX_SLOTS];
    int guards[RE_MAX_GUARDS];
    for (int i = 0; i < RE_MAX_SLOTS; ++i) caps[i] = -1;
    for (int i = 0; i < prog->num_guards; ++i) guards[i] = -2;

    int choice_top = 0;
    int undo_top = 0;
    int pc = 0;
    int sp = start_sp;
    int steps = 0;
    int icase = (prog->flags & RE_FLAG_ICASE) != 0;
    int mline = (prog->flags & RE_FLAG_MULTILINE) != 0;

    for (;;) {
        if (++steps > max_steps) {
            if (steps_out) *steps_out += steps;
            return -1;
        }
        ReInst inst = prog->code[pc];

        switch ((ReOp)inst.op) {
        case OP_CHAR: {
            if (sp >= text_len) goto backtrack;
            unsigned char tc = (unsigned char)text[sp];
            unsigned char mc = inst.arg;
            if (icase) {
                tc = fold_lower(tc);
                mc = fold_lower(mc);
            }
            if (tc != mc) goto backtrack;
            sp++;
            pc++;
            break;
        }
        case OP_ANY:
            if (sp >= text_len || text[sp] == '\n') goto backtrack;
            sp++;
            pc++;
            break;

        case OP_CLASS:
            if (sp >= text_len) goto backtrack;
            if (!cls_test(&prog->classes[inst.arg], (unsigned char)text[sp])) {
                goto backtrack;
            }
            sp++;
            pc++;
            break;

        case OP_BOL:
            if (!(sp == 0 || (mline && sp > 0 && text[sp - 1] == '\n'))) {
                goto backtrack;
            }
            pc++;
            break;

        case OP_EOL:
            if (!(sp == text_len || (mline && sp < text_len && text[sp] == '\n'))) {
                goto backtrack;
            }
            pc++;
            break;

        case OP_WB: {
            int lw = (sp > 0) ? is_word_ch((unsigned char)text[sp - 1]) : 0;
            int rw = (sp < text_len) ? is_word_ch((unsigned char)text[sp]) : 0;
            if (lw == rw) goto backtrack;
            pc++;
            break;
        }
        case OP_NWB: {
            int lw = (sp > 0) ? is_word_ch((unsigned char)text[sp - 1]) : 0;
            int rw = (sp < text_len) ? is_word_ch((unsigned char)text[sp]) : 0;
            if (lw != rw) goto backtrack;
            pc++;
            break;
        }
        case OP_JMP:
            pc = inst.x;
            break;

        case OP_SPLIT:
            if (choice_top >= RE_MAX_CHOICES) {
                if (steps_out) *steps_out += steps;
                return -1;
            }
            vm->choices[choice_top].pc = inst.y;
            vm->choices[choice_top].sp = sp;
            vm->choices[choice_top].undo_top = undo_top;
            choice_top++;
            pc = inst.x;
            break;

        case OP_SAVE: {
            int slot = inst.arg;
            if (choice_top > 0) {
                if (undo_top >= RE_MAX_UNDO) {
                    if (steps_out) *steps_out += steps;
                    return -1;
                }
                vm->undos[undo_top].kind = 0;
                vm->undos[undo_top].slot = (unsigned char)slot;
                vm->undos[undo_top].old_val = caps[slot];
                undo_top++;
            }
            caps[slot] = sp;
            pc++;
            break;
        }
        case OP_GUARD_INIT: {
            int g = inst.arg;
            if (choice_top > 0) {
                if (undo_top >= RE_MAX_UNDO) {
                    if (steps_out) *steps_out += steps;
                    return -1;
                }
                vm->undos[undo_top].kind = 1;
                vm->undos[undo_top].slot = (unsigned char)g;
                vm->undos[undo_top].old_val = guards[g];
                undo_top++;
            }
            guards[g] = -2;
            pc++;
            break;
        }
        case OP_GUARD_MARK_PLUS: {
            int g = inst.arg;
            int nv = (guards[g] == -2) ? -1 : sp;
            if (choice_top > 0) {
                if (undo_top >= RE_MAX_UNDO) {
                    if (steps_out) *steps_out += steps;
                    return -1;
                }
                vm->undos[undo_top].kind = 1;
                vm->undos[undo_top].slot = (unsigned char)g;
                vm->undos[undo_top].old_val = guards[g];
                undo_top++;
            }
            guards[g] = nv;
            pc++;
            break;
        }
        case OP_GUARD_MARK_STAR: {
            int g = inst.arg;
            if (choice_top > 0) {
                if (undo_top >= RE_MAX_UNDO) {
                    if (steps_out) *steps_out += steps;
                    return -1;
                }
                vm->undos[undo_top].kind = 1;
                vm->undos[undo_top].slot = (unsigned char)g;
                vm->undos[undo_top].old_val = guards[g];
                undo_top++;
            }
            guards[g] = sp;
            pc++;
            break;
        }
        case OP_GUARD_REQ: {
            int g = inst.arg;
            if (guards[g] >= 0 && sp == guards[g]) goto backtrack;
            pc++;
            break;
        }
        case OP_MATCH:
            if (steps_out) *steps_out += steps;
            if (out_match) {
                out_match->start = caps[0];
                out_match->end = caps[1];
                for (int g = 0; g <= RE_MAX_GROUPS; ++g) {
                    out_match->cap_s[g] = caps[g * 2];
                    out_match->cap_e[g] = caps[g * 2 + 1];
                }
            }
            return 1;
        }
        continue;

    backtrack:
        if (choice_top == 0) {
            if (steps_out) *steps_out += steps;
            return 0;
        }
        choice_top--;
        pc = vm->choices[choice_top].pc;
        sp = vm->choices[choice_top].sp;
        int target_undo = vm->choices[choice_top].undo_top;
        while (undo_top > target_undo) {
            undo_top--;
            if (vm->undos[undo_top].kind == 0) {
                caps[vm->undos[undo_top].slot] = vm->undos[undo_top].old_val;
            } else {
                guards[vm->undos[undo_top].slot] = vm->undos[undo_top].old_val;
            }
        }
    }
}

static void offset_to_line_col(const char *text, int off, int *line_out, int *col_out) {
    int ln = 1, col = 1;
    for (int i = 0; i < off && text[i]; ++i) {
        if (text[i] == '\n') { ln++; col = 1; }
        else col++;
    }
    *line_out = ln;
    *col_out = col;
}

static int re_find_all(const ReProg *prog, ReVmMem *vm,
                       const char *text, int text_len,
                       ReMatch *matches, int max_matches,
                       int *total_steps_out, int *limit_hit_out) {
    int count = 0;
    int total_steps = 0;
    int limit_hit = 0;

    if (!prog || !prog->valid) {
        if (total_steps_out) *total_steps_out = 0;
        if (limit_hit_out) *limit_hit_out = 0;
        return 0;
    }

    int global = (prog->flags & RE_FLAG_GLOBAL) != 0;
    int pos = 0;

    while (pos <= text_len && count < max_matches) {
        int found = 0;
        ReMatch m;
        for (int start = pos; start <= text_len; ++start) {
            int rem = RE_TOTAL_STEPS - total_steps;
            if (rem <= 0) {
                limit_hit = 1;
                break;
            }
            int budget = rem < RE_MAX_STEPS ? rem : RE_MAX_STEPS;
            int rc = re_exec_at(prog, vm, text, text_len, start, budget, &total_steps, &m);
            if (rc < 0) {
                limit_hit = 1;
                break;
            }
            if (rc > 0) {
                offset_to_line_col(text, m.start, &m.line_no, &m.col_no);
                matches[count++] = m;
                found = 1;
                if (m.end > m.start) pos = m.end;
                else pos = m.end + 1;
                break;
            }
        }
        if (limit_hit || !found || !global) break;
    }

    if (total_steps_out) *total_steps_out = total_steps;
    if (limit_hit_out) *limit_hit_out = limit_hit;
    return count;
}

/* -------------------------------------------------------------------------
 * 6 One-Click Pattern Presets & Interactive Cheat-Sheet
 * ------------------------------------------------------------------------- */
typedef struct {
    const char *btn_label;
    const char *title;
    const char *pattern;
    int flags;
    const char *corpus;
} VrPreset;

static const VrPreset vr_presets[PRESET_COUNT] = {
    {
        "1:Email/At",
        "Email & @Handle Extractor",
        "([\\w.-]+)@([\\w-]+)\\.([a-zA-Z]{2,6})|\\B@(\\w+)",
        RE_FLAG_GLOBAL | RE_FLAG_MULTILINE,
        "From: alice.dev@vibeos.org (cc: @kernel_bot)\n"
        "To: bob-99@studio.io, ops_team@net.dev\n"
        "Reply: support@vibe-os.net via @sysadmin\n"
        "Skip: plain_text, missing@, @, foo@bar\n"
        "Ping: @ted or build@ci.local for reports\n"
        "Maintainer: core.x64@vibeos.org (@dev_lead)\n"
        "Security: sec_alerts@vibeos.org (no-reply)\n"
        "Reviewers: @gfx_eng, @audio_dsp, @net_stack\n"
        "Archive: release.2026@mirror.edu (verified)\n"
        "Bad samples: user@.com, @, a@b.c, x@y.123"
    },
    {
        "2:IPv4",
        "IPv4 Address Octet Parser",
        "\\b(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\b",
        RE_FLAG_GLOBAL | RE_FLAG_MULTILINE,
        "eth0: inet 192.168.1.42/24 brd 192.168.1.255\n"
        "lo0:  inet 127.0.0.1/8 gateway 10.0.2.2\n"
        "dns:  nameserver 8.8.8.8 backup 1.1.1.1\n"
        "skip: 9999.1.2.3 or 10.0.1 or ver 2.4.18\n"
        "route: 172.16.0.1 -> 10.0.2.15 metric 100\n"
        "ntp:  peer 198.51.100.77 stratum 2\n"
        "dhcp: lease 192.168.50.104 from 192.168.50.1\n"
        "vpn0: tunnel 10.8.0.1 peer 203.0.113.9\n"
        "acl:  allow 192.0.2.55 deny 0.0.0.0"
    },
    {
        "3:#RRGGBB",
        "Hex Color #RRGGBB Channel Splitter",
        "#([0-9a-fA-F]{2})([0-9a-fA-F]{2})([0-9a-fA-F]{2})\\b",
        RE_FLAG_GLOBAL | RE_FLAG_MULTILINE,
        "/* VibeOS ArtCraft Studio Theme Tokens */\n"
        "bg:      #10141d;   panel:   #181f2d;\n"
        "surface: #212a3d;   border:  #2e3a54;\n"
        "accent:  #38bdf8;   violet:  #a855f7;\n"
        "ok:      #22c55e;   amber:   #f59e0b;\n"
        "danger:  #ef4444;   rose:    #f43f5e;\n"
        "teal:    #2dd4bf;   gold:    #fbbf24;\n"
        "text:    #e8eef8;   muted:   #8899b4;\n"
        "skip:    #12345  #GGGGGG  #1234567  #fff"
    },
    {
        "4:ISO Date",
        "ISO-8601 Date YYYY-MM-DD Extractor",
        "\\b(\\d{4})-(\\d{2})-(\\d{2})\\b",
        RE_FLAG_GLOBAL | RE_FLAG_MULTILINE,
        "release_v1: 2025-11-04 (initial i386 kernel)\n"
        "release_v2: 2026-06-19 (ELF64 Ring-3 apps)\n"
        "net_stack:  2026-09-08 (TCP/HTTP/TLS 1.3)\n"
        "art_suite:  2026-11-30 (640x360 studio apps)\n"
        "snapshot:   2026-12-25 23:26:42Z build=ok\n"
        "archive:    2024-02-29 leap-day checkpoint\n"
        "milestone:  2027-01-15 next graphics drop\n"
        "audit_log:  2026-10-01..2026-10-31 verified\n"
        "invalid:    26-12-25  2026/12/25  2026-1-5"
    },
    {
        "5:Vibe fn",
        "Vibe 0.1 Function Signature Parser",
        "^fn\\s+([a-zA-Z_]\\w*)\\(([^)]*)\\)(?:\\s*->\\s*([a-zA-Z_]\\w*))?",
        RE_FLAG_GLOBAL | RE_FLAG_MULTILINE,
        "// VibeOS Vibe 0.1 sample signatures\n"
        "fn idx(x: i32, y: i32) -> i32 {\n"
        "    y * 44 + x\n"
        "}\n"
        "fn clear_grid(grid: &mut Buffer) {\n"
        "fn copy_grid(src: &Buffer, dst: &mut Buffer) {\n"
        "fn count_alive(grid: &Buffer) -> i32 {\n"
        "fn clamp_pct(value: i32) -> i32 {\n"
        "fn flag_int(flag: bool) -> i32 {\n"
        "fn init_presets(table: &mut Buffer) {\n"
        "fn draw_bar(len: i32) {"
    },
    {
        "6:Log ERR",
        "System Log [ERROR|WARN] Filter",
        "^(\\d{4}-\\d{2}-\\d{2})\\s+(\\d{2}:\\d{2}:\\d{2})\\s+\\[(ERROR|WARN)\\]\\s+(.+)$",
        RE_FLAG_GLOBAL | RE_FLAG_MULTILINE,
        "2026-12-25 08:14:02 [INFO] kernel i386 boot ok\n"
        "2026-12-25 08:14:05 [WARN] disk latency 42ms ide0\n"
        "2026-12-25 08:14:09 [ERROR] timeout on eth0 ring\n"
        "2026-12-25 08:14:11 [DEBUG] elf64 cache flushed\n"
        "2026-12-25 08:14:15 [ERROR] auth failed user=root\n"
        "2026-12-25 08:14:19 [WARN] low entropy pool 18%\n"
        "2026-12-25 08:14:22 [INFO] ac97 mixer bus ready\n"
        "2026-12-25 08:14:27 [ERROR] tls handshake reset\n"
        "2026-12-25 08:14:31 [WARN] canvas fps drop 44Hz\n"
        "2026-12-25 08:14:35 [INFO] snapshot saved cleanly"
    }
};

typedef struct {
    const char *token;
    const char *desc;
    const char *insert;
    unsigned color;
} VrCheatItem;

static const VrCheatItem vr_cheat[CHEAT_COUNT] = {
    { ".",     "any (!\\n)",  ".",       VR_ROSE },
    { "^ $",   "line edge",   "^$",      VR_ROSE },
    { "* +",   "0+ / 1+",     "+",       VR_CYAN },
    { "? {}",  "opt / cnt",   "{1,3}",   VR_CYAN },
    { "\\d",   "digit 0-9",   "\\d+",    VR_EMERALD },
    { "\\w",   "word char",   "\\w+",    VR_EMERALD },
    { "\\s",   "whitespace",  "\\s+",    VR_EMERALD },
    { "\\b",   "word edge",   "\\b",     VR_EMERALD },
    { "[a-z]", "char class",  "[a-z]",   VR_VIOLET },
    { "[^x]",  "neg class",   "[^ ]+",   VR_VIOLET },
    { "(...)", "group $1",    "()",      VR_GOLD },
    { "a|b",   "either",      "|",       VR_ROSE }
};

/* -------------------------------------------------------------------------
 * Application State & Dynamic Workspace Buffers
 * ------------------------------------------------------------------------- */
typedef struct {
    int start;
    int len;
    int logical_ln;
    int is_cont;
} VisLine;

typedef struct {
    char pattern[PAT_MAX];
    int pat_len;
    int pat_cursor;
    int pat_scroll;

    char corpus[CORPUS_MAX];
    int corpus_len;
    int corpus_cursor;
    int corpus_scroll;

    int flags;
    int active_preset;
    int focus;
    int dirty;

    ReProg prog;
    ReMatch matches[RE_MAX_MATCHES];
    int match_count;
    int total_steps;
    int step_limit_hit;

    int selected_match;
    int match_list_scroll;
    int group_scroll;

    VisLine vis_lines[MAX_VIS_LINES];
    int vis_line_count;

    short char_match[CORPUS_MAX];
    signed char char_group[CORPUS_MAX];

    char toast[96];
    unsigned toast_color;
    unsigned long toast_until_ms;
} VrState;

static VrState vr;
static ReVmMem *vr_vm_mem = (ReVmMem *)0;
static char *vr_report_buf = (char *)0;

static int vr_alloc_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!vr_vm_mem) {
        vr_vm_mem = (ReVmMem *)vibe_alloc((unsigned)sizeof(ReVmMem));
        if (!vr_vm_mem) return -VIBE_ENOMEM;
    }
    if (!vr_report_buf) {
        vr_report_buf = (char *)vibe_alloc((unsigned)REPORT_CAP);
        if (!vr_report_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

static void vr_toast(const char *msg, unsigned color, unsigned long now_ms) {
    ag_scpy(vr.toast, msg, (int)sizeof(vr.toast));
    vr.toast_color = color;
    vr.toast_until_ms = now_ms + 3200ul;
    vr.dirty = 1;
}

/* -------------------------------------------------------------------------
 * Visual Line Layout & Live Regex Evaluation
 * ------------------------------------------------------------------------- */
static void rebuild_vis_lines(void) {
    vr.vis_line_count = 0;
    int i = 0;
    int ln = 1;
    while (i <= vr.corpus_len && vr.vis_line_count < MAX_VIS_LINES) {
        int nl = i;
        while (nl < vr.corpus_len && vr.corpus[nl] != '\n') nl++;
        if (nl == i) {
            VisLine *vl = &vr.vis_lines[vr.vis_line_count++];
            vl->start = i;
            vl->len = 0;
            vl->logical_ln = ln;
            vl->is_cont = 0;
        } else {
            int pos = i;
            int cont = 0;
            while (pos < nl && vr.vis_line_count < MAX_VIS_LINES) {
                int chunk = nl - pos;
                if (chunk > CORPUS_COLS) chunk = CORPUS_COLS;
                VisLine *vl = &vr.vis_lines[vr.vis_line_count++];
                vl->start = pos;
                vl->len = chunk;
                vl->logical_ln = ln;
                vl->is_cont = cont;
                pos += chunk;
                cont = 1;
            }
        }
        if (nl >= vr.corpus_len) break;
        i = nl + 1;
        ln++;
    }
    if (vr.vis_line_count == 0) {
        vr.vis_lines[0].start = 0;
        vr.vis_lines[0].len = 0;
        vr.vis_lines[0].logical_ln = 1;
        vr.vis_lines[0].is_cont = 0;
        vr.vis_line_count = 1;
    }
    int max_scr = ag_max(0, vr.vis_line_count - CORPUS_VIS_ROWS);
    vr.corpus_scroll = ag_clamp(vr.corpus_scroll, 0, max_scr);
}

static void rebuild_char_maps(void) {
    for (int i = 0; i < CORPUS_MAX; ++i) {
        vr.char_match[i] = -1;
        vr.char_group[i] = 0;
    }
    for (int m = 0; m < vr.match_count; ++m) {
        int s = ag_clamp(vr.matches[m].start, 0, vr.corpus_len);
        int e = ag_clamp(vr.matches[m].end, 0, vr.corpus_len);
        for (int i = s; i < e; ++i) {
            if (vr.char_match[i] < 0) vr.char_match[i] = (short)m;
        }
    }
    if (vr.selected_match >= 0 && vr.selected_match < vr.match_count) {
        const ReMatch *sel = &vr.matches[vr.selected_match];
        for (int g = 1; g <= vr.prog.num_groups; ++g) {
            int gs = sel->cap_s[g];
            int ge = sel->cap_e[g];
            if (gs >= 0 && ge > gs) {
                gs = ag_clamp(gs, 0, vr.corpus_len);
                ge = ag_clamp(ge, 0, vr.corpus_len);
                for (int i = gs; i < ge; ++i) {
                    vr.char_group[i] = (signed char)g;
                }
            }
        }
    }
}

static void ensure_selected_match_visible(void) {
    if (vr.match_count <= 0) {
        vr.selected_match = -1;
        vr.match_list_scroll = 0;
        return;
    }
    vr.selected_match = ag_clamp(vr.selected_match, 0, vr.match_count - 1);
    if (vr.selected_match < vr.match_list_scroll) {
        vr.match_list_scroll = vr.selected_match;
    } else if (vr.selected_match >= vr.match_list_scroll + 5) {
        vr.match_list_scroll = vr.selected_match - 4;
    }
    int max_ms = ag_max(0, vr.match_count - 5);
    vr.match_list_scroll = ag_clamp(vr.match_list_scroll, 0, max_ms);

    /* Ensure the selected match is scrolled into view in the corpus */
    int off = vr.matches[vr.selected_match].start;
    for (int r = 0; r < vr.vis_line_count; ++r) {
        int s = vr.vis_lines[r].start;
        int e = s + vr.vis_lines[r].len;
        if (off >= s && off <= e) {
            if (r < vr.corpus_scroll) vr.corpus_scroll = r;
            else if (r >= vr.corpus_scroll + CORPUS_VIS_ROWS) {
                vr.corpus_scroll = r - CORPUS_VIS_ROWS + 1;
            }
            break;
        }
    }
    rebuild_char_maps();
}

static void ensure_pat_cursor_visible(void) {
    const int vis_chars = 63;
    vr.pat_cursor = ag_clamp(vr.pat_cursor, 0, vr.pat_len);
    if (vr.pat_cursor < vr.pat_scroll) vr.pat_scroll = vr.pat_cursor;
    if (vr.pat_cursor > vr.pat_scroll + vis_chars - 1) {
        vr.pat_scroll = vr.pat_cursor - vis_chars + 1;
    }
    int max_sc = ag_max(0, vr.pat_len - vis_chars + 2);
    vr.pat_scroll = ag_clamp(vr.pat_scroll, 0, max_sc);
}

static void ensure_corpus_cursor_visible(void) {
    vr.corpus_cursor = ag_clamp(vr.corpus_cursor, 0, vr.corpus_len);
    for (int r = 0; r < vr.vis_line_count; ++r) {
        int s = vr.vis_lines[r].start;
        int e = s + vr.vis_lines[r].len;
        int is_last_of_line = (r + 1 >= vr.vis_line_count) ||
                              (!vr.vis_lines[r + 1].is_cont);
        if (vr.corpus_cursor >= s &&
            (vr.corpus_cursor < e || (vr.corpus_cursor == e && is_last_of_line))) {
            if (r < vr.corpus_scroll) vr.corpus_scroll = r;
            else if (r >= vr.corpus_scroll + CORPUS_VIS_ROWS) {
                vr.corpus_scroll = r - CORPUS_VIS_ROWS + 1;
            }
            break;
        }
    }
}

static void recompute_all(void) {
    vr.pat_len = ag_slen(vr.pattern);
    vr.corpus_len = ag_slen(vr.corpus);
    rebuild_vis_lines();

    vr.match_count = 0;
    vr.total_steps = 0;
    vr.step_limit_hit = 0;

    if (vr.pat_len == 0) {
        vu_memset(&vr.prog, 0, sizeof(vr.prog));
        vr.prog.err_pos = -1;
        vr.prog.valid = 0;
        vr.selected_match = -1;
        vr.match_list_scroll = 0;
        vr.group_scroll = 0;
        rebuild_char_maps();
        vr.dirty = 1;
        return;
    }

    if (re_compile(&vr.prog, vr.pattern, vr.flags)) {
        vr.match_count = re_find_all(&vr.prog, vr_vm_mem,
                                     vr.corpus, vr.corpus_len,
                                     vr.matches, RE_MAX_MATCHES,
                                     &vr.total_steps, &vr.step_limit_hit);
        if (vr.match_count > 0) {
            if (vr.selected_match < 0 || vr.selected_match >= vr.match_count) {
                vr.selected_match = 0;
            }
        } else {
            vr.selected_match = -1;
        }
    } else {
        vr.selected_match = -1;
    }

    vr.group_scroll = 0;
    int max_ms = ag_max(0, vr.match_count - 5);
    vr.match_list_scroll = ag_clamp(vr.match_list_scroll, 0, max_ms);
    rebuild_char_maps();
    ensure_pat_cursor_visible();
    vr.dirty = 1;
}

static void load_preset(int idx) {
    idx = ag_clamp(idx, 0, PRESET_COUNT - 1);
    vr.active_preset = idx;
    ag_scpy(vr.pattern, vr_presets[idx].pattern, (int)sizeof(vr.pattern));
    ag_scpy(vr.corpus, vr_presets[idx].corpus, (int)sizeof(vr.corpus));
    vr.flags = vr_presets[idx].flags;
    vr.pat_len = ag_slen(vr.pattern);
    vr.pat_cursor = vr.pat_len;
    vr.pat_scroll = 0;
    vr.corpus_len = ag_slen(vr.corpus);
    vr.corpus_cursor = 0;
    vr.corpus_scroll = 0;
    vr.selected_match = 0;
    vr.match_list_scroll = 0;
    vr.group_scroll = 0;
    recompute_all();
}

/* -------------------------------------------------------------------------
 * Pattern & Corpus Text Editing Helpers
 * ------------------------------------------------------------------------- */
static void pat_insert_str(const char *s) {
    int slen = ag_slen(s);
    if (slen <= 0) return;
    if (vr.pat_len + slen >= PAT_MAX) return;
    vr.pat_cursor = ag_clamp(vr.pat_cursor, 0, vr.pat_len);
    for (int i = vr.pat_len; i >= vr.pat_cursor; --i) {
        vr.pattern[i + slen] = vr.pattern[i];
    }
    for (int i = 0; i < slen; ++i) {
        vr.pattern[vr.pat_cursor + i] = s[i];
    }
    vr.pat_len += slen;
    vr.pat_cursor += slen;
    /* Place caret inside inserted empty "()" for convenience */
    if (slen == 2 && s[0] == '(' && s[1] == ')') vr.pat_cursor--;
    vr.active_preset = -1;
    ensure_pat_cursor_visible();
    recompute_all();
}

static void pat_insert_ch(char ch) {
    char s[2];
    s[0] = ch;
    s[1] = 0;
    pat_insert_str(s);
}

static void pat_backspace(void) {
    if (vr.pat_cursor <= 0 || vr.pat_len <= 0) return;
    for (int i = vr.pat_cursor - 1; i < vr.pat_len; ++i) {
        vr.pattern[i] = vr.pattern[i + 1];
    }
    vr.pat_cursor--;
    vr.pat_len--;
    vr.active_preset = -1;
    ensure_pat_cursor_visible();
    recompute_all();
}

static void pat_delete_fwd(void) {
    if (vr.pat_cursor < 0 || vr.pat_cursor >= vr.pat_len) return;
    for (int i = vr.pat_cursor; i < vr.pat_len; ++i) {
        vr.pattern[i] = vr.pattern[i + 1];
    }
    vr.pat_len--;
    vr.active_preset = -1;
    ensure_pat_cursor_visible();
    recompute_all();
}

static void corpus_insert_ch(char ch) {
    if (vr.corpus_len + 1 >= CORPUS_MAX) return;
    vr.corpus_cursor = ag_clamp(vr.corpus_cursor, 0, vr.corpus_len);
    for (int i = vr.corpus_len; i >= vr.corpus_cursor; --i) {
        vr.corpus[i + 1] = vr.corpus[i];
    }
    vr.corpus[vr.corpus_cursor] = ch;
    vr.corpus_len++;
    vr.corpus_cursor++;
    recompute_all();
    ensure_corpus_cursor_visible();
}

static void corpus_backspace(void) {
    if (vr.corpus_cursor <= 0 || vr.corpus_len <= 0) return;
    for (int i = vr.corpus_cursor - 1; i < vr.corpus_len; ++i) {
        vr.corpus[i] = vr.corpus[i + 1];
    }
    vr.corpus_cursor--;
    vr.corpus_len--;
    recompute_all();
    ensure_corpus_cursor_visible();
}

static void corpus_delete_fwd(void) {
    if (vr.corpus_cursor < 0 || vr.corpus_cursor >= vr.corpus_len) return;
    for (int i = vr.corpus_cursor; i < vr.corpus_len; ++i) {
        vr.corpus[i] = vr.corpus[i + 1];
    }
    vr.corpus_len--;
    recompute_all();
    ensure_corpus_cursor_visible();
}

/* -------------------------------------------------------------------------
 * Versioned File Export (/home/user/regex.txt & /home/user/viberegex.bmp)
 * ------------------------------------------------------------------------- */
static void make_versioned_path(char *out, int cap,
                                const char *base, const char *ext, int num) {
    int p = 0;
    p = buf_str(out, p, cap, base);
    if (num > 1) {
        p = buf_ch(out, p, cap, '-');
        p = buf_int(out, p, cap, num);
    }
    buf_str(out, p, cap, ext);
}

static void export_report_txt(unsigned long now_ms) {
    if (!vr_report_buf) return;
    char *b = vr_report_buf;
    int cap = REPORT_CAP;
    int p = 0;

    p = buf_str(b, p, cap, "============================================================\n");
    p = buf_str(b, p, cap, "  VibeRegex - Regular Expression Engine & Studio Report\n");
    p = buf_str(b, p, cap, "============================================================\n\n");

    p = buf_str(b, p, cap, "Pattern : /");
    p = buf_str(b, p, cap, vr.pattern);
    p = buf_str(b, p, cap, "/");
    if (vr.flags & RE_FLAG_ICASE)     p = buf_ch(b, p, cap, 'i');
    if (vr.flags & RE_FLAG_GLOBAL)    p = buf_ch(b, p, cap, 'g');
    if (vr.flags & RE_FLAG_MULTILINE) p = buf_ch(b, p, cap, 'm');
    p = buf_ch(b, p, cap, '\n');

    p = buf_str(b, p, cap, "Flags   : Case-Insensitive=");
    p = buf_str(b, p, cap, (vr.flags & RE_FLAG_ICASE) ? "ON" : "OFF");
    p = buf_str(b, p, cap, ", Global=");
    p = buf_str(b, p, cap, (vr.flags & RE_FLAG_GLOBAL) ? "ON" : "OFF");
    p = buf_str(b, p, cap, ", Multiline=");
    p = buf_str(b, p, cap, (vr.flags & RE_FLAG_MULTILINE) ? "ON" : "OFF");
    p = buf_ch(b, p, cap, '\n');

    if (vr.pat_len == 0) {
        p = buf_str(b, p, cap, "Compile : EMPTY PATTERN\n");
    } else if (!vr.prog.valid) {
        p = buf_str(b, p, cap, "Compile : ERROR at col ");
        p = buf_int(b, p, cap, vr.prog.err_pos + 1);
        p = buf_str(b, p, cap, " - ");
        p = buf_str(b, p, cap, vr.prog.err_msg);
        p = buf_ch(b, p, cap, '\n');
    } else {
        p = buf_str(b, p, cap, "Compile : OK (");
        p = buf_int(b, p, cap, vr.prog.code_len);
        p = buf_str(b, p, cap, " bytecode insts, ");
        p = buf_int(b, p, cap, vr.prog.num_groups);
        p = buf_str(b, p, cap, " capture groups)\n");
        p = buf_str(b, p, cap, "Summary : ");
        p = buf_int(b, p, cap, vr.match_count);
        p = buf_str(b, p, cap, " match(es), ");
        p = buf_int(b, p, cap, vr.total_steps);
        p = buf_str(b, p, cap, " VM steps");
        if (vr.step_limit_hit) p = buf_str(b, p, cap, " [STEP LIMIT REACHED]");
        p = buf_ch(b, p, cap, '\n');
    }

    p = buf_str(b, p, cap, "\n--- Test Corpus (");
    p = buf_int(b, p, cap, vr.corpus_len);
    p = buf_str(b, p, cap, " bytes) ---\n");
    p = buf_str(b, p, cap, vr.corpus);
    p = buf_str(b, p, cap, "\n\n--- Matches & Capture Groups ---\n");

    if (vr.match_count == 0) {
        p = buf_str(b, p, cap, "(no matches)\n");
    } else {
        for (int i = 0; i < vr.match_count; ++i) {
            const ReMatch *m = &vr.matches[i];
            p = buf_str(b, p, cap, "Match #");
            p = buf_int(b, p, cap, i + 1);
            p = buf_str(b, p, cap, " [");
            p = buf_int(b, p, cap, m->start);
            p = buf_str(b, p, cap, "..");
            p = buf_int(b, p, cap, m->end);
            p = buf_str(b, p, cap, "] (L");
            p = buf_int(b, p, cap, m->line_no);
            p = buf_str(b, p, cap, ":C");
            p = buf_int(b, p, cap, m->col_no);
            p = buf_str(b, p, cap, ") $0=\"");
            p = buf_str_n(b, p, cap, vr.corpus + m->start, m->end - m->start);
            p = buf_str(b, p, cap, "\"\n");

            for (int g = 1; g <= vr.prog.num_groups; ++g) {
                p = buf_str(b, p, cap, "    $");
                p = buf_int(b, p, cap, g);
                if (m->cap_s[g] >= 0 && m->cap_e[g] >= m->cap_s[g]) {
                    p = buf_str(b, p, cap, " [");
                    p = buf_int(b, p, cap, m->cap_s[g]);
                    p = buf_str(b, p, cap, "..");
                    p = buf_int(b, p, cap, m->cap_e[g]);
                    p = buf_str(b, p, cap, "] = \"");
                    p = buf_str_n(b, p, cap, vr.corpus + m->cap_s[g],
                                  m->cap_e[g] - m->cap_s[g]);
                    p = buf_str(b, p, cap, "\"\n");
                } else {
                    p = buf_str(b, p, cap, " = (unset)\n");
                }
            }
        }
    }

    char path[96];
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_versioned_path(path, (int)sizeof(path), "/home/user/regex", ".txt", n);
        rc = vibe_save_file(path, b, (unsigned)p);
        if (rc != -VIBE_EEXIST) break;
    }

    if (rc >= 0) {
        char msg[96];
        int mp = 0;
        mp = buf_str(msg, mp, (int)sizeof(msg), "Saved ");
        mp = buf_str(msg, mp, (int)sizeof(msg), path);
        mp = buf_str(msg, mp, (int)sizeof(msg), " (");
        mp = buf_int(msg, mp, (int)sizeof(msg), p);
        buf_str(msg, mp, (int)sizeof(msg), "B)");
        vr_toast(msg, AG_OK, now_ms);
    } else {
        vr_toast("Report export failed (VibeFS)", AG_DANGER, now_ms);
    }
}

static int render_frame(int clicked, int mx, int my, unsigned long now_ms);

static void export_screenshot_bmp(unsigned long now_ms) {
    render_frame(0, -1, -1, now_ms);
    char path[96];
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_versioned_path(path, (int)sizeof(path), "/home/user/viberegex", ".bmp", n);
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc != -VIBE_EEXIST) break;
    }
    if (rc > 54) {
        char msg[96];
        int mp = 0;
        mp = buf_str(msg, mp, (int)sizeof(msg), "Saved ");
        mp = buf_str(msg, mp, (int)sizeof(msg), path);
        mp = buf_str(msg, mp, (int)sizeof(msg), " (");
        mp = buf_int(msg, mp, (int)sizeof(msg), rc);
        buf_str(msg, mp, (int)sizeof(msg), "B)");
        vr_toast(msg, AG_OK, now_ms);
    } else {
        vr_toast("BMP export failed (VibeFS)", AG_DANGER, now_ms);
    }
}

/* -------------------------------------------------------------------------
 * Pattern Syntax Coloring Helper
 * ------------------------------------------------------------------------- */
static void compute_pattern_colors(const char *pat, int len, unsigned *cols) {
    int in_class = 0;
    int class_first = 0;
    for (int i = 0; i < len; ++i) {
        char c = pat[i];
        if (in_class) {
            if (c == '\\' && i + 1 < len) {
                cols[i] = VR_EMERALD;
                cols[i + 1] = VR_EMERALD;
                i++;
                class_first = 0;
                continue;
            }
            if (class_first && c == '^') {
                cols[i] = VR_ROSE;
                class_first = 0;
                continue;
            }
            if (!class_first && c == ']') {
                cols[i] = VR_VIOLET;
                in_class = 0;
                continue;
            }
            if (c == '-') cols[i] = VR_CYAN;
            else cols[i] = VR_LAVENDER;
            class_first = 0;
        } else {
            if (c == '\\' && i + 1 < len) {
                cols[i] = VR_EMERALD;
                cols[i + 1] = VR_EMERALD;
                i++;
            } else if (c == '[') {
                cols[i] = VR_VIOLET;
                in_class = 1;
                class_first = 1;
            } else if (c == '(' || c == ')') {
                cols[i] = VR_GOLD;
            } else if (c == '*' || c == '+' || c == '?' || c == '{' || c == '}') {
                cols[i] = VR_CYAN;
            } else if (c == '^' || c == '$' || c == '.' || c == '|') {
                cols[i] = VR_ROSE;
            } else {
                cols[i] = AG_TEXT;
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * Studio UI Renderer (640 x 360)
 * ------------------------------------------------------------------------- */
static int render_frame(int clicked, int mx, int my, unsigned long now_ms) {
    int want_quit = 0;
    int blink_on = ((now_ms / 450ul) & 1ul) == 0ul;

    ag_clear(AG_BG);

    /* 1. Topbar (y = 0..23) */
    ag_grad_h(0, 0, AG_W, 24, 0x151d2du, 0x1f2b45u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, VR_CYAN);
    ag_text(14, 8, "VibeRegex", AG_TEXT);
    ag_text(74, 8, "Regex Engine & Capture Studio", AG_MUTED);

    /* Status summary badge in topbar */
    char badge[40];
    int bp = 0;
    unsigned badge_col = VR_CYAN;
    if (vr.pat_len == 0) {
        ag_scpy(badge, "IDLE", (int)sizeof(badge));
        badge_col = AG_MUTED;
    } else if (!vr.prog.valid) {
        bp = buf_str(badge, bp, (int)sizeof(badge), "ERR @");
        buf_int(badge, bp, (int)sizeof(badge), vr.prog.err_pos + 1);
        badge_col = AG_DANGER;
    } else if (vr.step_limit_hit) {
        bp = buf_int(badge, bp, (int)sizeof(badge), vr.match_count);
        buf_str(badge, bp, (int)sizeof(badge), " HIT | STEP LIMIT");
        badge_col = AG_WARN;
    } else {
        bp = buf_int(badge, bp, (int)sizeof(badge), vr.match_count);
        bp = buf_str(badge, bp, (int)sizeof(badge), " HIT | ");
        bp = buf_int(badge, bp, (int)sizeof(badge), vr.prog.num_groups);
        bp = buf_str(badge, bp, (int)sizeof(badge), " GRP | ");
        bp = buf_int(badge, bp, (int)sizeof(badge), vr.total_steps);
        buf_str(badge, bp, (int)sizeof(badge), "st");
        badge_col = vr.match_count > 0 ? VR_EMERALD : AG_MUTED;
    }
    int bw = ag_slen(badge) * 6 + 10;
    int bx = 496 - bw;
    if (bx < 256) { bx = 256; bw = 496 - bx; }
    ag_panel(bx, 4, bw, 16, VR_DARK_WELL, AG_BORDER);
    ag_text_clip(bx + 5, 8, bw - 8, badge, badge_col);

    /* Topbar Export & Quit buttons */
    if (ag_button(500, 4, 38, 16, "Txt", 0, VR_EMERALD, clicked, mx, my)) {
        export_report_txt(now_ms);
    }
    if (ag_button(542, 4, 38, 16, "Bmp", 0, VR_VIOLET, clicked, mx, my)) {
        export_screenshot_bmp(now_ms);
    }
    if (ag_button(584, 4, 50, 16, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
    }

    /* 2. Preset Bar (y = 26..44, 6 one-click presets) */
    ag_text(8, 32, "PRESET", AG_MUTED);
    for (int i = 0; i < PRESET_COUNT; ++i) {
        int px = 48 + i * 98;
        int pw = (i == PRESET_COUNT - 1) ? 96 : 95;
        if (ag_button(px, 26, pw, 18, vr_presets[i].btn_label,
                      vr.active_preset == i, VR_CYAN, clicked, mx, my)) {
            load_preset(i);
            vr_toast(vr_presets[i].title, VR_CYAN, now_ms);
        }
    }

    /* 3. Pattern Input Box & Flags Bar (y = 47..77) */
    unsigned pat_outer_bd = (vr.focus == FOCUS_PATTERN) ? VR_CYAN : AG_BORDER;
    ag_panel(6, 47, 628, 30, AG_PANEL, pat_outer_bd);

    /* Pattern Well (x = 10..444, y = 50..74) */
    int well_x = 10, well_y = 50, well_w = 434, well_h = 24;
    unsigned well_bd = AG_BORDER;
    if (vr.pat_len > 0 && !vr.prog.valid) well_bd = AG_DANGER;
    else if (vr.focus == FOCUS_PATTERN) well_bd = VR_CYAN;
    ag_panel(well_x, well_y, well_w, well_h, VR_DARK_WELL, well_bd);
    if (vr.focus == FOCUS_PATTERN) {
        ag_rect(well_x + 1, well_y + 1, 2, well_h - 2, VR_CYAN);
    }

    /* Pattern click handling -> focus + place cursor */
    int pat_tx = well_x + 14;
    if (clicked && ag_hit(mx, my, well_x, well_y, well_w, well_h)) {
        vr.focus = FOCUS_PATTERN;
        int col = (mx - pat_tx + 3) / 6;
        if (col < 0) col = 0;
        vr.pat_cursor = ag_clamp(vr.pat_scroll + col, 0, vr.pat_len);
        ensure_pat_cursor_visible();
        vr.dirty = 1;
    }

    /* Draw '/' delimiter, syntax-highlighted pattern, closing '/flags' */
    ag_char(well_x + 6, well_y + 8, '/', VR_CYAN, 1);
    unsigned pat_cols[PAT_MAX];
    compute_pattern_colors(vr.pattern, vr.pat_len, pat_cols);

    const int pat_vis_chars = 63;
    if (vr.pat_len == 0 && vr.focus != FOCUS_PATTERN) {
        ag_text(pat_tx, well_y + 8, "Click here or press / to type regex pattern...", AG_MUTED);
    } else {
        int vis_end = ag_min(vr.pat_len, vr.pat_scroll + pat_vis_chars);
        for (int i = vr.pat_scroll; i < vis_end; ++i) {
            int cx = pat_tx + (i - vr.pat_scroll) * 6;
            if (!vr.prog.valid && vr.prog.err_pos == i) {
                ag_rect(cx - 1, well_y + 5, 7, 13, AG_DANGER);
                ag_char(cx, well_y + 8, vr.pattern[i], 0xffffffu, 1);
            } else {
                ag_char(cx, well_y + 8, vr.pattern[i], pat_cols[i], 1);
            }
        }
        /* Scroll indicators if pattern extends past edges */
        if (vr.pat_scroll > 0) {
            ag_rect(well_x + 12, well_y + 4, 2, 16, VR_AMBER);
        }
        if (vis_end < vr.pat_len) {
            ag_rect(well_x + well_w - 38, well_y + 4, 2, 16, VR_AMBER);
        }
        /* Blinking cursor caret */
        if (vr.focus == FOCUS_PATTERN && blink_on) {
            int rel = vr.pat_cursor - vr.pat_scroll;
            if (rel >= 0 && rel <= pat_vis_chars) {
                int caret_x = pat_tx + rel * 6 - 1;
                ag_rect(caret_x, well_y + 5, 2, 14, 0xffffffu);
            }
        }
    }

    /* Closing '/igm' indicator on right inside well */
    char flag_str[8];
    int fp = 0;
    flag_str[fp++] = '/';
    if (vr.flags & RE_FLAG_ICASE)     flag_str[fp++] = 'i';
    if (vr.flags & RE_FLAG_GLOBAL)    flag_str[fp++] = 'g';
    if (vr.flags & RE_FLAG_MULTILINE) flag_str[fp++] = 'm';
    flag_str[fp] = 0;
    ag_rect(well_x + well_w - 34, well_y + 2, 32, well_h - 4, VR_DARK_WELL);
    ag_text(well_x + well_w - 30, well_y + 8, flag_str, VR_AMBER);

    /* Flag Toggle Buttons & Clear Pattern (x = 448..630) */
    if (ag_button(448, 50, 48, 24, "i Case", (vr.flags & RE_FLAG_ICASE) != 0,
                  VR_AMBER, clicked, mx, my)) {
        vr.flags ^= RE_FLAG_ICASE;
        recompute_all();
    }
    if (ag_button(499, 50, 44, 24, "g All", (vr.flags & RE_FLAG_GLOBAL) != 0,
                  VR_CYAN, clicked, mx, my)) {
        vr.flags ^= RE_FLAG_GLOBAL;
        recompute_all();
    }
    if (ag_button(546, 50, 46, 24, "m Line", (vr.flags & RE_FLAG_MULTILINE) != 0,
                  VR_VIOLET, clicked, mx, my)) {
        vr.flags ^= RE_FLAG_MULTILINE;
        recompute_all();
    }
    if (ag_button(595, 50, 35, 24, "Clr", 0, AG_DANGER, clicked, mx, my)) {
        vr.pattern[0] = 0;
        vr.pat_len = 0;
        vr.pat_cursor = 0;
        vr.pat_scroll = 0;
        vr.active_preset = -1;
        vr.focus = FOCUS_PATTERN;
        recompute_all();
    }

    /* ---------------------------------------------------------------------
     * 4. LEFT PANEL: EDITABLE LIVE-HIGHLIGHTED TEST CORPUS (x=6..388, y=81..340)
     * --------------------------------------------------------------------- */
    int lp_x = 6, lp_y = 81, lp_w = 382, lp_h = 259;
    ag_panel(lp_x, lp_y, lp_w, lp_h, AG_PANEL,
             (vr.focus == FOCUS_CORPUS) ? VR_EMERALD : AG_BORDER);

    /* Corpus Header (y = 82..100) */
    ag_text(lp_x + 6, lp_y + 6, "CORPUS", AG_TEXT);
    if (vr.focus == FOCUS_CORPUS) {
        ag_panel(lp_x + 48, lp_y + 3, 52, 13, 0x0d2b1eu, VR_EMERALD);
        ag_text(lp_x + 53, lp_y + 6, "EDITING", VR_EMERALD);
    } else {
        ag_text(lp_x + 48, lp_y + 6, "(click to edit)", AG_MUTED);
    }

    /* Corpus header buttons: Reset, Clr, Up, Dn */
    if (ag_button(lp_x + 245, lp_y + 3, 44, 14, "Reset", 0, VR_CYAN, clicked, mx, my)) {
        int p = vr.active_preset >= 0 ? vr.active_preset : 0;
        ag_scpy(vr.corpus, vr_presets[p].corpus, (int)sizeof(vr.corpus));
        vr.corpus_cursor = 0;
        vr.corpus_scroll = 0;
        recompute_all();
    }
    if (ag_button(lp_x + 292, lp_y + 3, 32, 14, "Clr", 0, AG_DANGER, clicked, mx, my)) {
        vr.corpus[0] = 0;
        vr.corpus_len = 0;
        vr.corpus_cursor = 0;
        vr.corpus_scroll = 0;
        vr.focus = FOCUS_CORPUS;
        recompute_all();
    }
    if (ag_button(lp_x + 327, lp_y + 3, 24, 14, "Up", 0, AG_BORDER2, clicked, mx, my)) {
        if (vr.corpus_scroll > 0) { vr.corpus_scroll--; vr.dirty = 1; }
    }
    if (ag_button(lp_x + 354, lp_y + 3, 24, 14, "Dn", 0, AG_BORDER2, clicked, mx, my)) {
        int max_scr = ag_max(0, vr.vis_line_count - CORPUS_VIS_ROWS);
        if (vr.corpus_scroll < max_scr) { vr.corpus_scroll++; vr.dirty = 1; }
    }

    /* Corpus Text Well (x = 10..384, y = 101..311, h = 210) */
    int cw_x = lp_x + 4, cw_y = lp_y + 20, cw_w = lp_w - 8, cw_h = 210;
    int gutter_w = 20;
    int ctext_x = cw_x + gutter_w + 3;
    int ctext_y = cw_y + 2;

    ag_panel(cw_x, cw_y, cw_w, cw_h, VR_DARK_WELL,
             (vr.focus == FOCUS_CORPUS) ? VR_EMERALD : AG_BORDER);
    ag_rect(cw_x + 1, cw_y + 1, gutter_w, cw_h - 2, VR_GUTTER_BG);
    ag_rect(cw_x + gutter_w, cw_y + 1, 1, cw_h - 2, AG_BORDER);

    /* Corpus click handling -> focus + place cursor + select clicked match */
    if (clicked && ag_hit(mx, my, cw_x, cw_y, cw_w, cw_h)) {
        vr.focus = FOCUS_CORPUS;
        int rel_row = (my - ctext_y) / CORPUS_ROW_H;
        int row = ag_clamp(vr.corpus_scroll + rel_row, 0, vr.vis_line_count - 1);
        const VisLine *vl = &vr.vis_lines[row];
        int col = (mx - ctext_x + 3) / 6;
        col = ag_clamp(col, 0, vl->len);
        vr.corpus_cursor = vl->start + col;

        /* Select match under click if any */
        int hit_m = -1;
        if (vr.corpus_cursor < vr.corpus_len && vr.char_match[vr.corpus_cursor] >= 0) {
            hit_m = vr.char_match[vr.corpus_cursor];
        } else if (vr.corpus_cursor > 0 && vr.char_match[vr.corpus_cursor - 1] >= 0) {
            hit_m = vr.char_match[vr.corpus_cursor - 1];
        }
        if (hit_m >= 0) {
            vr.selected_match = hit_m;
            ensure_selected_match_visible();
        }
        vr.dirty = 1;
    }

    /* Render Visible Corpus Rows with Cyan/Amber Match Spans & Group Underlines */
    for (int r = 0; r < CORPUS_VIS_ROWS; ++r) {
        int vi = vr.corpus_scroll + r;
        int ry = ctext_y + r * CORPUS_ROW_H;
        if (vi >= vr.vis_line_count) break;
        const VisLine *vl = &vr.vis_lines[vi];

        /* Subtle alternating row band */
        if (r & 1) {
            ag_rect(cw_x + gutter_w + 1, ry, cw_w - gutter_w - 2, CORPUS_ROW_H, 0x0b1019u);
        }

        /* Gutter line number */
        if (!vl->is_cont) {
            char lnbuf[8];
            int ln = vl->logical_ln;
            if (ln < 10) { lnbuf[0] = ' '; lnbuf[1] = (char)('0' + ln); lnbuf[2] = 0; }
            else ag_int_str(lnbuf, ln);
            ag_text(cw_x + 4, ry + 3, lnbuf, AG_MUTED);
        } else {
            ag_char(cw_x + 10, ry + 3, '.', AG_BORDER2, 1);
        }

        /* Characters with live highlight spans */
        for (int c = 0; c < vl->len; ++c) {
            int idx = vl->start + c;
            int cx = ctext_x + c * 6;
            int m_idx = vr.char_match[idx];
            unsigned fg = AG_TEXT;

            if (m_idx >= 0) {
                int is_odd = (m_idx & 1) == 0;
                int is_sel = (m_idx == vr.selected_match);
                unsigned bg = is_odd ? (is_sel ? VR_CYAN_BG_SEL : VR_CYAN_BG)
                                     : (is_sel ? VR_AMBER_BG_S : VR_AMBER_BG);
                unsigned glow = is_odd ? VR_CYAN : VR_AMBER;
                fg = is_odd ? 0xe0f2feu : VR_AMBER_BRT;

                ag_rect(cx, ry + 1, 6, CORPUS_ROW_H - 2, bg);
                ag_rect(cx, ry + 1, 6, 1, is_sel ? 0xffffffu : glow);
                ag_rect(cx, ry + CORPUS_ROW_H - 2, 6, 1, glow);

                /* Left/Right vertical caps for match edges */
                if (idx == vr.matches[m_idx].start) {
                    ag_rect(cx, ry + 1, 1, CORPUS_ROW_H - 2, is_sel ? 0xffffffu : glow);
                }
                if (idx + 1 == vr.matches[m_idx].end) {
                    ag_rect(cx + 5, ry + 1, 1, CORPUS_ROW_H - 2, is_sel ? 0xffffffu : glow);
                }

                /* Selected match capture-group colored underline */
                int grp = vr.char_group[idx];
                if (grp > 0 && grp <= RE_MAX_GROUPS) {
                    ag_rect(cx, ry + CORPUS_ROW_H - 3, 6, 2, vr_grp_colors[grp]);
                }
            }

            ag_char(cx, ry + 3, vr.corpus[idx], fg, 1);
        }

        /* Draw zero-width match markers on this row (e.g. ^ or $ or \b) */
        for (int m = 0; m < vr.match_count; ++m) {
            if (vr.matches[m].start == vr.matches[m].end) {
                int zp = vr.matches[m].start;
                int is_last_of_line = (vi + 1 >= vr.vis_line_count) ||
                                      (!vr.vis_lines[vi + 1].is_cont);
                if (zp >= vl->start &&
                    (zp < vl->start + vl->len || (zp == vl->start + vl->len && is_last_of_line))) {
                    int zx = ctext_x + (zp - vl->start) * 6;
                    unsigned zc = (m == vr.selected_match) ? 0xffffffu
                                : ((m & 1) ? VR_AMBER : VR_CYAN);
                    ag_rect(zx - 1, ry + 1, 2, CORPUS_ROW_H - 2, zc);
                }
            }
        }

        /* Blinking corpus cursor caret */
        if (vr.focus == FOCUS_CORPUS && blink_on) {
            int is_last_of_line = (vi + 1 >= vr.vis_line_count) ||
                                  (!vr.vis_lines[vi + 1].is_cont);
            if (vr.corpus_cursor >= vl->start &&
                (vr.corpus_cursor < vl->start + vl->len ||
                 (vr.corpus_cursor == vl->start + vl->len && is_last_of_line))) {
                int caret_x = ctext_x + (vr.corpus_cursor - vl->start) * 6 - 1;
                ag_rect(caret_x, ry + 1, 2, CORPUS_ROW_H - 2, VR_EMERALD);
            }
        }
    }

    /* Corpus scrollbar indicator on right edge of well */
    if (vr.vis_line_count > CORPUS_VIS_ROWS) {
        int track_h = cw_h - 4;
        int thumb_h = ag_max(14, (track_h * CORPUS_VIS_ROWS) / vr.vis_line_count);
        int max_scr = vr.vis_line_count - CORPUS_VIS_ROWS;
        int thumb_y = cw_y + 2 + ((track_h - thumb_h) * vr.corpus_scroll) / max_scr;
        ag_rect(cw_x + cw_w - 4, cw_y + 2, 3, track_h, AG_PANEL);
        ag_rect(cw_x + cw_w - 4, thumb_y, 3, thumb_h, VR_CYAN);
    }

    /* Left Panel Footer: Compile Error Banner OR Match Color Legend & Stats */
    int lf_x = lp_x + 4, lf_y = lp_y + 233, lf_w = lp_w - 8, lf_h = 22;
    if (vr.pat_len > 0 && !vr.prog.valid) {
        ag_panel(lf_x, lf_y, lf_w, lf_h, 0x2f1118u, AG_DANGER);
        char eb[84];
        int ep = 0;
        ep = buf_str(eb, ep, (int)sizeof(eb), "SYNTAX ERR @col ");
        ep = buf_int(eb, ep, (int)sizeof(eb), vr.prog.err_pos + 1);
        ep = buf_str(eb, ep, (int)sizeof(eb), ": ");
        buf_str(eb, ep, (int)sizeof(eb), vr.prog.err_msg);
        ag_text_clip(lf_x + 6, lf_y + 7, lf_w - 10, eb, 0xfda4afu);
    } else if (vr.step_limit_hit) {
        ag_panel(lf_x, lf_y, lf_w, lf_h, 0x332208u, VR_AMBER);
        ag_text_clip(lf_x + 6, lf_y + 7, lf_w - 10,
                     "BACKTRACK GUARD: Step limit reached (safe abort)", VR_AMBER_BRT);
    } else {
        ag_panel(lf_x, lf_y, lf_w, lf_h, VR_DARK_WELL, AG_BORDER);
        /* Color chips */
        ag_rect(lf_x + 6, lf_y + 6, 8, 9, VR_CYAN_BG_SEL);
        ag_frame(lf_x + 6, lf_y + 6, 8, 9, VR_CYAN);
        ag_text(lf_x + 17, lf_y + 7, "Odd", VR_CYAN);

        ag_rect(lf_x + 42, lf_y + 6, 8, 9, VR_AMBER_BG_S);
        ag_frame(lf_x + 42, lf_y + 6, 8, 9, VR_AMBER);
        ag_text(lf_x + 53, lf_y + 7, "Even", VR_AMBER);

        ag_rect(lf_x + 84, lf_y + 12, 8, 3, VR_EMERALD);
        ag_text(lf_x + 95, lf_y + 7, "$1", VR_EMERALD);
        ag_rect(lf_x + 111, lf_y + 12, 8, 3, VR_VIOLET);
        ag_text(lf_x + 122, lf_y + 7, "$2", VR_VIOLET);
        ag_rect(lf_x + 138, lf_y + 12, 8, 3, VR_ROSE);
        ag_text(lf_x + 149, lf_y + 7, "$3", VR_ROSE);

        /* Right-aligned compact stats */
        char st[48];
        int sp = 0;
        sp = buf_str(st, sp, (int)sizeof(st), "Ch:");
        sp = buf_int(st, sp, (int)sizeof(st), vr.corpus_len);
        sp = buf_str(st, sp, (int)sizeof(st), " Op:");
        sp = buf_int(st, sp, (int)sizeof(st), vr.prog.code_len);
        sp = buf_str(st, sp, (int)sizeof(st), " St:");
        buf_int(st, sp, (int)sizeof(st), vr.total_steps);
        int sw = ag_slen(st) * 6;
        ag_text(lf_x + lf_w - sw - 6, lf_y + 7, st, AG_MUTED);
    }

    /* ---------------------------------------------------------------------
     * 5. TOP-RIGHT CARD: MATCH & CAPTURE GROUP INSPECTOR (x=392..634, y=81..253)
     * --------------------------------------------------------------------- */
    int rp_x = 392, rp_y = 81, rp_w = 242, rp_h = 172;
    ag_panel(rp_x, rp_y, rp_w, rp_h, AG_PANEL, AG_BORDER);
    ag_text(rp_x + 6, rp_y + 6, "MATCH INSPECTOR", VR_CYAN);

    /* Prev / Index / Next Match Controls */
    if (ag_button(rp_x + 150, rp_y + 3, 20, 14, "<", 0, VR_CYAN, clicked, mx, my)) {
        if (vr.match_count > 0) {
            vr.selected_match = (vr.selected_match <= 0)
                                ? (vr.match_count - 1) : (vr.selected_match - 1);
            vr.group_scroll = 0;
            ensure_selected_match_visible();
            vr.dirty = 1;
        }
    }
    char mcnt[16];
    int mp = 0;
    if (vr.match_count > 0 && vr.selected_match >= 0) {
        mp = buf_int(mcnt, mp, (int)sizeof(mcnt), vr.selected_match + 1);
        mp = buf_ch(mcnt, mp, (int)sizeof(mcnt), '/');
        buf_int(mcnt, mp, (int)sizeof(mcnt), vr.match_count);
    } else {
        ag_scpy(mcnt, "0/0", (int)sizeof(mcnt));
    }
    int mw = ag_slen(mcnt) * 6;
    ag_text(rp_x + 173 + (42 - mw) / 2, rp_y + 6, mcnt, AG_TEXT);

    if (ag_button(rp_x + 218, rp_y + 3, 20, 14, ">", 0, VR_CYAN, clicked, mx, my)) {
        if (vr.match_count > 0) {
            vr.selected_match = (vr.selected_match + 1) % vr.match_count;
            vr.group_scroll = 0;
            ensure_selected_match_visible();
            vr.dirty = 1;
        }
    }

    /* Match List Box (y = 100..167, 5 visible rows x 13px) */
    int ml_x = rp_x + 4, ml_y = rp_y + 19, ml_w = rp_w - 8, ml_h = 67;
    ag_panel(ml_x, ml_y, ml_w, ml_h, VR_DARK_WELL, AG_BORDER);

    if (vr.match_count == 0) {
        ag_text(ml_x + 8, ml_y + 28,
                (vr.pat_len == 0) ? "Enter a pattern above..."
                                  : (!vr.prog.valid ? "Fix syntax error above"
                                                    : "No matches in corpus"),
                AG_MUTED);
    } else {
        for (int r = 0; r < 5; ++r) {
            int mi = vr.match_list_scroll + r;
            if (mi >= vr.match_count) break;
            int ry = ml_y + 1 + r * 13;
            int is_sel = (mi == vr.selected_match);
            int is_odd = (mi & 1) == 0;
            unsigned pip = is_odd ? VR_CYAN : VR_AMBER;

            if (is_sel) {
                ag_rect(ml_x + 1, ry, ml_w - 2, 13, VR_ROW_SEL);
                ag_rect(ml_x + 1, ry, 2, 13, pip);
            } else if (r & 1) {
                ag_rect(ml_x + 1, ry, ml_w - 2, 13, VR_ROW_ALT);
            }

            if (clicked && ag_hit(mx, my, ml_x + 1, ry, ml_w - 2, 13)) {
                vr.selected_match = mi;
                vr.group_scroll = 0;
                ensure_selected_match_visible();
                vr.dirty = 1;
            }

            const ReMatch *m = &vr.matches[mi];
            ag_rect(ml_x + 5, ry + 3, 4, 7, pip);

            char row_s[48];
            int rp2 = 0;
            rp2 = buf_ch(row_s, rp2, (int)sizeof(row_s), '#');
            rp2 = buf_int(row_s, rp2, (int)sizeof(row_s), mi + 1);
            rp2 = buf_str(row_s, rp2, (int)sizeof(row_s), " [");
            rp2 = buf_int(row_s, rp2, (int)sizeof(row_s), m->start);
            rp2 = buf_str(row_s, rp2, (int)sizeof(row_s), "..");
            rp2 = buf_int(row_s, rp2, (int)sizeof(row_s), m->end);
            rp2 = buf_str(row_s, rp2, (int)sizeof(row_s), "] ");
            buf_str_n(row_s, rp2, (int)sizeof(row_s),
                      vr.corpus + m->start, m->end - m->start);
            ag_text_clip(ml_x + 12, ry + 3, ml_w - 16, row_s,
                         is_sel ? 0xffffffu : AG_TEXT);
        }
    }

    /* Capture Group Inspector Sub-Panel (y = 170..250, h = 80) */
    int cg_x = rp_x + 4, cg_y = rp_y + 89, cg_w = rp_w - 8, cg_h = 79;
    ag_panel(cg_x, cg_y, cg_w, cg_h, VR_DARK_WELL, AG_BORDER);

    if (vr.selected_match >= 0 && vr.selected_match < vr.match_count) {
        const ReMatch *sel = &vr.matches[vr.selected_match];
        char hdr[48];
        int hp = 0;
        hp = buf_str(hdr, hp, (int)sizeof(hdr), "CAPTURES #");
        hp = buf_int(hdr, hp, (int)sizeof(hdr), vr.selected_match + 1);
        hp = buf_str(hdr, hp, (int)sizeof(hdr), " L");
        hp = buf_int(hdr, hp, (int)sizeof(hdr), sel->line_no);
        hp = buf_str(hdr, hp, (int)sizeof(hdr), ":C");
        hp = buf_int(hdr, hp, (int)sizeof(hdr), sel->col_no);
        hp = buf_str(hdr, hp, (int)sizeof(hdr), " len=");
        buf_int(hdr, hp, (int)sizeof(hdr), sel->end - sel->start);

        ag_rect(cg_x + 1, cg_y + 1, cg_w - 2, 13, 0x131c2cu);
        ag_text_clip(cg_x + 5, cg_y + 4, cg_w - 40, hdr, VR_AMBER_BRT);

        /* Live hex color preview swatch when selected match is #RRGGBB */
        if (sel->end - sel->start == 7 && vr.corpus[sel->start] == '#') {
            unsigned rgb_val = 0;
            int hex_ok = 1;
            for (int h = 1; h < 7; ++h) {
                char hc = vr.corpus[sel->start + h];
                int d = -1;
                if (hc >= '0' && hc <= '9') d = hc - '0';
                else if (hc >= 'a' && hc <= 'f') d = 10 + (hc - 'a');
                else if (hc >= 'A' && hc <= 'F') d = 10 + (hc - 'A');
                if (d < 0) { hex_ok = 0; break; }
                rgb_val = (rgb_val << 4) | (unsigned)d;
            }
            if (hex_ok) {
                ag_rect(cg_x + cg_w - 24, cg_y + 3, 18, 9, rgb_val);
                ag_frame(cg_x + cg_w - 24, cg_y + 3, 18, 9, 0xffffffu);
            }
        }

        /* Group scroll toggle if > 5 groups (total slots $0..$N > 6) */
        int total_rows = vr.prog.num_groups + 1; /* $0 .. $num_groups */
        int vis_grows = 6;
        if (total_rows > vis_grows) {
            if (ag_button(cg_x + cg_w - 28, cg_y + 1, 26, 12,
                          vr.group_scroll == 0 ? "+G" : "-G", 0,
                          VR_VIOLET, clicked, mx, my)) {
                vr.group_scroll = (vr.group_scroll == 0) ? (total_rows - vis_grows) : 0;
                vr.dirty = 1;
            }
        } else {
            vr.group_scroll = 0;
        }

        for (int r = 0; r < vis_grows; ++r) {
            int g = vr.group_scroll + r;
            if (g > vr.prog.num_groups) break;
            int ry = cg_y + 15 + r * 10;
            unsigned gcol = vr_grp_colors[g];

            /* Colored tag $0..$8 */
            char gtag[4];
            gtag[0] = '$';
            gtag[1] = (char)('0' + g);
            gtag[2] = 0;
            ag_rect(cg_x + 4, ry + 1, 14, 8, ag_blend(VR_DARK_WELL, gcol, 60));
            ag_text(cg_x + 5, ry + 2, gtag, gcol);

            int gs = sel->cap_s[g];
            int ge = sel->cap_e[g];
            char val[48];
            int vp = 0;
            if (gs >= 0 && ge >= gs) {
                vp = buf_ch(val, vp, (int)sizeof(val), '[');
                vp = buf_int(val, vp, (int)sizeof(val), gs);
                vp = buf_str(val, vp, (int)sizeof(val), "..");
                vp = buf_int(val, vp, (int)sizeof(val), ge);
                vp = buf_str(val, vp, (int)sizeof(val), "] ");
                if (ge == gs) {
                    buf_str(val, vp, (int)sizeof(val), "(empty)");
                } else {
                    buf_str_n(val, vp, (int)sizeof(val), vr.corpus + gs, ge - gs);
                }
                ag_text_clip(cg_x + 21, ry + 2, cg_w - 24, val, AG_TEXT);
            } else {
                ag_text(cg_x + 21, ry + 2, "(unset)", AG_MUTED);
            }
        }
    } else {
        ag_rect(cg_x + 1, cg_y + 1, cg_w - 2, 13, 0x131c2cu);
        ag_text(cg_x + 5, cg_y + 4, "CAPTURE GROUPS ($0..$8)", AG_MUTED);
        ag_text(cg_x + 8, cg_y + 30, "Select a match to inspect", AG_MUTED);
        ag_text(cg_x + 8, cg_y + 44, "exact offsets & $1..$8 groups.", AG_MUTED);
    }

    /* ---------------------------------------------------------------------
     * 6. BOTTOM-RIGHT CARD: INTERACTIVE REGEX CHEAT-SHEET (x=392..634, y=256..340)
     * --------------------------------------------------------------------- */
    int cs_x = 392, cs_y = 256, cs_w = 242, cs_h = 84;
    ag_panel(cs_x, cs_y, cs_w, cs_h, AG_PANEL, AG_BORDER);
    ag_text(cs_x + 6, cs_y + 4, "REGEX CHEAT-SHEET", VR_VIOLET);
    ag_text(cs_x + 146, cs_y + 4, "click to insert", AG_MUTED);
    ag_rect(cs_x + 1, cs_y + 14, cs_w - 2, 1, AG_BORDER);

    for (int i = 0; i < CHEAT_COUNT; ++i) {
        int col = i & 1;
        int row = i >> 1;
        int bx2 = cs_x + 4 + col * 118;
        int by2 = cs_y + 16 + row * 11;
        int bw2 = 116;
        int bh2 = 10;

        ag_rect(bx2, by2, bw2, bh2, (row & 1) ? VR_ROW_ALT : VR_DARK_WELL);
        ag_text(bx2 + 3, by2 + 2, vr_cheat[i].token, vr_cheat[i].color);
        ag_text_clip(bx2 + 40, by2 + 2, bw2 - 42, vr_cheat[i].desc, AG_MUTED);

        if (clicked && ag_hit(mx, my, bx2, by2, bw2, bh2)) {
            vr.focus = FOCUS_PATTERN;
            pat_insert_str(vr_cheat[i].insert);
            char msg[48];
            int mp2 = 0;
            mp2 = buf_str(msg, mp2, (int)sizeof(msg), "Inserted token: ");
            buf_str(msg, mp2, (int)sizeof(msg), vr_cheat[i].insert);
            vr_toast(msg, vr_cheat[i].color, now_ms);
        }
    }

    /* ---------------------------------------------------------------------
     * 7. Status Bar (y = 342..359)
     * --------------------------------------------------------------------- */
    const char *left_msg = "Tab:Focus  1-6:Preset  i/g/m:Flags  [/]:Match  Ctrl+E:Txt  Ctrl+S:Bmp  Esc:Quit";
    unsigned left_col = AG_MUTED;
    if (vr.toast[0] != 0 && now_ms < vr.toast_until_ms) {
        left_msg = vr.toast;
        left_col = vr.toast_color;
    } else if (vr.focus == FOCUS_PATTERN) {
        left_msg = "PATTERN EDIT: Type regex  Bksp:Del  Tab:Corpus  Enter:Done  Ctrl+U:Clear";
        left_col = VR_CYAN_BRT;
    } else if (vr.focus == FOCUS_CORPUS) {
        left_msg = "CORPUS EDIT: Type text  Enter:Newline  Bksp:Del  Tab:Pattern  Ctrl+L:Done";
        left_col = VR_EMERALD;
    }

    ag_rect(0, AG_H - 18, AG_W, 18, 0x0d121bu);
    ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);
    ag_text_clip(8, AG_H - 12, AG_W - 132, left_msg, left_col);

    char right_msg[32];
    int rmp = 0;
    rmp = buf_str(right_msg, rmp, (int)sizeof(right_msg), "NFA-VM ");
    rmp = buf_int(right_msg, rmp, (int)sizeof(right_msg), vr.prog.code_len);
    rmp = buf_str(right_msg, rmp, (int)sizeof(right_msg), "i ");
    rmp = buf_int(right_msg, rmp, (int)sizeof(right_msg), vr.total_steps);
    buf_str(right_msg, rmp, (int)sizeof(right_msg), "s");
    int rw = ag_slen(right_msg) * 6;
    ag_text(AG_W - rw - 8, AG_H - 12, right_msg, AG_TEXT);

    return want_quit;
}

/* -------------------------------------------------------------------------
 * Keyboard Event Handling
 * ------------------------------------------------------------------------- */
static int handle_key(int k, unsigned long now_ms) {
    if (k == 27) return 1; /* Esc -> clean exit */

    /* Global Ctrl shortcuts work in every focus state */
    if (k == 5) { /* Ctrl+E -> Export /home/user/regex.txt */
        export_report_txt(now_ms);
        return 0;
    }
    if (k == 19) { /* Ctrl+S -> Export /home/user/viberegex.bmp */
        export_screenshot_bmp(now_ms);
        return 0;
    }

    if (vr.focus == FOCUS_PATTERN) {
        if (k == '\t') {
            vr.focus = FOCUS_CORPUS;
            return 0;
        }
        if (k == '\n' || k == '\r') {
            vr.focus = FOCUS_NONE;
            return 0;
        }
        if (k == '\b' || k == 127) {
            pat_backspace();
            return 0;
        }
        if (k == 4) { /* Ctrl+D forward delete */
            pat_delete_fwd();
            return 0;
        }
        if (k == 1) { /* Ctrl+A home */
            vr.pat_cursor = 0;
            ensure_pat_cursor_visible();
            return 0;
        }
        if (k == 21) { /* Ctrl+U clear pattern */
            vr.pattern[0] = 0;
            vr.pat_len = 0;
            vr.pat_cursor = 0;
            vr.pat_scroll = 0;
            vr.active_preset = -1;
            recompute_all();
            return 0;
        }
        if (k >= 32 && k <= 126) {
            pat_insert_ch((char)k);
        }
        return 0;
    }

    if (vr.focus == FOCUS_CORPUS) {
        if (k == '\t') {
            vr.focus = FOCUS_PATTERN;
            return 0;
        }
        if (k == 12) { /* Ctrl+L finish corpus editing */
            vr.focus = FOCUS_NONE;
            return 0;
        }
        if (k == '\n' || k == '\r') {
            corpus_insert_ch('\n');
            return 0;
        }
        if (k == '\b' || k == 127) {
            corpus_backspace();
            return 0;
        }
        if (k == 4) { /* Ctrl+D forward delete */
            corpus_delete_fwd();
            return 0;
        }
        if (k == 1) { /* Ctrl+A start of current line */
            while (vr.corpus_cursor > 0 && vr.corpus[vr.corpus_cursor - 1] != '\n') {
                vr.corpus_cursor--;
            }
            ensure_corpus_cursor_visible();
            return 0;
        }
        if (k >= 32 && k <= 126) {
            corpus_insert_ch((char)k);
        }
        return 0;
    }

    /* FOCUS_NONE: Studio command & navigation shortcuts */
    if (k == 'q' || k == 'Q') return 1;
    if (k >= '1' && k <= '6') {
        int idx = k - '1';
        load_preset(idx);
        vr_toast(vr_presets[idx].title, VR_CYAN, now_ms);
    } else if (k == '/' || k == '\n' || k == '\r' || k == '\t') {
        vr.focus = FOCUS_PATTERN;
        vr.pat_cursor = vr.pat_len;
        ensure_pat_cursor_visible();
    } else if (k == 'c' || k == 'C') {
        vr.focus = FOCUS_CORPUS;
    } else if (k == 'i' || k == 'I') {
        vr.flags ^= RE_FLAG_ICASE;
        recompute_all();
    } else if (k == 'g' || k == 'G') {
        vr.flags ^= RE_FLAG_GLOBAL;
        recompute_all();
    } else if (k == 'm' || k == 'M') {
        vr.flags ^= RE_FLAG_MULTILINE;
        recompute_all();
    } else if (k == 'n' || k == 'N' || k == ']' || k == '>') {
        if (vr.match_count > 0) {
            vr.selected_match = (vr.selected_match + 1) % vr.match_count;
            vr.group_scroll = 0;
            ensure_selected_match_visible();
        }
    } else if (k == 'p' || k == 'P' || k == '[' || k == '<') {
        if (vr.match_count > 0) {
            vr.selected_match = (vr.selected_match <= 0)
                                ? (vr.match_count - 1) : (vr.selected_match - 1);
            vr.group_scroll = 0;
            ensure_selected_match_visible();
        }
    } else if (k == 'e' || k == 'E') {
        export_report_txt(now_ms);
    } else if (k == 's' || k == 'S') {
        export_screenshot_bmp(now_ms);
    }
    return 0;
}

/* -------------------------------------------------------------------------
 * Self-Test Suite & CLI Usage
 * ------------------------------------------------------------------------- */
static void print_usage(void) {
    vibe_print(
        "VibeRegex - Interactive Regular Expression Engine & Studio (640x360)\n"
        "Usage: viberegex [options]\n"
        "  (no args)     Launch 640x360 interactive regex workbench\n"
        "  --self-test   Verify regex engine (literals, anchors, quantifiers,\n"
        "                classes, escapes, alternation, 8 capture groups,\n"
        "                backtracking step-limit), export /home/user/viberegex-test.bmp\n"
        "  --help, -h    Show this help message\n"
        "\n"
        "Interactive Controls:\n"
        "  1-6           Load preset (Email/At, IPv4, #RRGGBB, ISO Date, Vibe fn, Log)\n"
        "  / or Click    Edit Pattern box (Tab switches to Corpus, Enter finishes)\n"
        "  i / g / m     Toggle Case-Insensitive / Global / Multiline flags\n"
        "  [ / ]         Previous / Next match in Inspector\n"
        "  e / Ctrl+E    Export report to /home/user/regex.txt\n"
        "  s / Ctrl+S    Export screenshot to /home/user/viberegex.bmp\n"
        "  Esc / Quit    Exit cleanly\n"
    );
}

static int span_eq(const char *text, int s, int e, const char *expected) {
    int elen = ag_slen(expected);
    if (s < 0 || e < s || (e - s) != elen) return 0;
    for (int i = 0; i < elen; ++i) {
        if (text[s + i] != expected[i]) return 0;
    }
    return 1;
}

static int run_self_test(void) {
    if (vr_alloc_buffers() < 0) {
        vibe_print("viberegex: FAIL (vibe_alloc)\n");
        return 1;
    }

    ReProg p;
    ReMatch ms[RE_MAX_MATCHES];
    int steps = 0, limit_hit = 0, n = 0;

    /* 1. Literals & Case-Insensitive */
    const char *t1 = "Hello VibeOS vibe!";
    if (!re_compile(&p, "vibe", RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile literal)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t1, ag_slen(t1), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 1 || ms[0].start != 13 || ms[0].end != 17 || limit_hit) {
        vibe_print("viberegex: FAIL (literal case-sensitive)\n");
        return 1;
    }
    if (!re_compile(&p, "vibe", RE_FLAG_GLOBAL | RE_FLAG_ICASE)) {
        vibe_print("viberegex: FAIL (compile icase)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t1, ag_slen(t1), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 2 || !span_eq(t1, ms[0].start, ms[0].end, "Vibe") ||
        !span_eq(t1, ms[1].start, ms[1].end, "vibe")) {
        vibe_print("viberegex: FAIL (literal icase)\n");
        return 1;
    }

    /* 2. Dot '.' and Anchors '^' '$' (single-line & multiline) */
    const char *t2 = "vibe\nvobe\nxvibe\nvabex\nv9be";
    if (!re_compile(&p, "^v.be$", RE_FLAG_GLOBAL | RE_FLAG_MULTILINE)) {
        vibe_print("viberegex: FAIL (compile anchors)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t2, ag_slen(t2), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 3 || !span_eq(t2, ms[0].start, ms[0].end, "vibe") ||
        !span_eq(t2, ms[1].start, ms[1].end, "vobe") ||
        !span_eq(t2, ms[2].start, ms[2].end, "v9be")) {
        vibe_print("viberegex: FAIL (dot + multiline anchors)\n");
        return 1;
    }

    /* Non-multiline ^/$ should NOT match multi-line t2 */
    if (!re_compile(&p, "^v.be$", RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile non-multiline)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t2, ag_slen(t2), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 0) {
        vibe_print("viberegex: FAIL (non-multiline anchor)\n");
        return 1;
    }

    /* 3. Quantifiers: *, +, ?, lazy +?, {m,n} */
    const char *t3 = "ac abc abbbc axc";
    if (!re_compile(&p, "ab*c", RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile *)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t3, ag_slen(t3), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 3 || !span_eq(t3, ms[0].start, ms[0].end, "ac") ||
        !span_eq(t3, ms[1].start, ms[1].end, "abc") ||
        !span_eq(t3, ms[2].start, ms[2].end, "abbbc")) {
        vibe_print("viberegex: FAIL (quantifier *)\n");
        return 1;
    }

    const char *t3b = "<a><b><c>";
    if (!re_compile(&p, "<.+?>", RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile lazy +?)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t3b, ag_slen(t3b), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 3 || !span_eq(t3b, ms[0].start, ms[0].end, "<a>") ||
        !span_eq(t3b, ms[2].start, ms[2].end, "<c>")) {
        vibe_print("viberegex: FAIL (lazy +?)\n");
        return 1;
    }

    /* 4. Character classes [a-z0-9_] & negated [^...] (including ICASE negation) */
    const char *t4 = "foo_123 BAR baz9";
    if (!re_compile(&p, "[a-z0-9_]+", RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile class)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t4, ag_slen(t4), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 2 || !span_eq(t4, ms[0].start, ms[0].end, "foo_123") ||
        !span_eq(t4, ms[1].start, ms[1].end, "baz9")) {
        vibe_print("viberegex: FAIL (char class)\n");
        return 1;
    }

    const char *t4b = "bAaC";
    if (!re_compile(&p, "[^a]+", RE_FLAG_GLOBAL | RE_FLAG_ICASE)) {
        vibe_print("viberegex: FAIL (compile neg class)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t4b, ag_slen(t4b), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 2 || !span_eq(t4b, ms[0].start, ms[0].end, "b") ||
        !span_eq(t4b, ms[1].start, ms[1].end, "C")) {
        vibe_print("viberegex: FAIL (negated icase class)\n");
        return 1;
    }

    /* 5. Escapes \d+, \w+, \s+, \., \b & IPv4 capture groups */
    const char *t5 = "ip 192.168.1.42 bad 9999.1.2.3";
    if (!re_compile(&p, "\\b(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\.(\\d{1,3})\\b",
                    RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile ipv4)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t5, ag_slen(t5), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 1 || !span_eq(t5, ms[0].start, ms[0].end, "192.168.1.42") ||
        !span_eq(t5, ms[0].cap_s[1], ms[0].cap_e[1], "192") ||
        !span_eq(t5, ms[0].cap_s[2], ms[0].cap_e[2], "168") ||
        !span_eq(t5, ms[0].cap_s[3], ms[0].cap_e[3], "1") ||
        !span_eq(t5, ms[0].cap_s[4], ms[0].cap_e[4], "42")) {
        vibe_print("viberegex: FAIL (escapes + ipv4 captures)\n");
        return 1;
    }

    /* 6. Alternation a|b, non-capturing (?:...), nested & 8 capture groups */
    const char *t6 = "dog 42";
    if (!re_compile(&p, "^(cat|dog|fox)\\s+(\\d+)$", RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile alt)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t6, ag_slen(t6), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 1 || !span_eq(t6, ms[0].cap_s[1], ms[0].cap_e[1], "dog") ||
        !span_eq(t6, ms[0].cap_s[2], ms[0].cap_e[2], "42")) {
        vibe_print("viberegex: FAIL (alternation + captures)\n");
        return 1;
    }

    const char *t6b = "abcdefgh";
    if (!re_compile(&p, "(a)(b)(c)(d)(e)(f)(g)(h)", RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile 8 groups)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t6b, ag_slen(t6b), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 1 || p.num_groups != 8 ||
        !span_eq(t6b, ms[0].cap_s[1], ms[0].cap_e[1], "a") ||
        !span_eq(t6b, ms[0].cap_s[8], ms[0].cap_e[8], "h")) {
        vibe_print("viberegex: FAIL (8 capture groups)\n");
        return 1;
    }

    const char *t6c = "port=8080";
    if (!re_compile(&p, "(?:key:)?(([a-z]+)=(\\d+))", RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile nested groups)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t6c, ag_slen(t6c), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 1 || !span_eq(t6c, ms[0].cap_s[1], ms[0].cap_e[1], "port=8080") ||
        !span_eq(t6c, ms[0].cap_s[2], ms[0].cap_e[2], "port") ||
        !span_eq(t6c, ms[0].cap_s[3], ms[0].cap_e[3], "8080")) {
        vibe_print("viberegex: FAIL (nested capture groups)\n");
        return 1;
    }

    /* 7. Zero-width loop guard & Catastrophic backtracking step-limit */
    const char *t7a = "aaa";
    if (!re_compile(&p, "(a*)*", RE_FLAG_GLOBAL)) {
        vibe_print("viberegex: FAIL (compile zero-width loop)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t7a, ag_slen(t7a), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n < 1 || limit_hit || !span_eq(t7a, ms[0].start, ms[0].end, "aaa")) {
        vibe_print("viberegex: FAIL (zero-width loop guard)\n");
        return 1;
    }

    const char *t7b = "aaaaaaaaaaaaaaaaaaaaaaaaac";
    if (!re_compile(&p, "^(a+)+b$", 0)) {
        vibe_print("viberegex: FAIL (compile evil regex)\n");
        return 1;
    }
    n = re_find_all(&p, vr_vm_mem, t7b, ag_slen(t7b), ms, RE_MAX_MATCHES, &steps, &limit_hit);
    if (n != 0 || !limit_hit || steps > RE_MAX_STEPS + 64) {
        vibe_print("viberegex: FAIL (step-limit protection)\n");
        return 1;
    }

    /* 8. Compile error reporting */
    if (re_compile(&p, "([a-z", 0) || re_compile(&p, "abc)", 0) ||
        re_compile(&p, "*abc", 0) || re_compile(&p, "abc\\", 0)) {
        vibe_print("viberegex: FAIL (invalid pattern accepted)\n");
        return 1;
    }

    /* 9. Verify all 6 Presets compile cleanly & match expected counts */
    static const int min_expected[PRESET_COUNT] = { 8, 8, 8, 5, 5, 4 };
    for (int i = 0; i < PRESET_COUNT; ++i) {
        load_preset(i);
        if (!vr.prog.valid || vr.step_limit_hit || vr.match_count < min_expected[i]) {
            vibe_print("viberegex: FAIL (preset check)\n");
            return 1;
        }
    }

    /* 10. Offscreen render Preset 0 & export /home/user/viberegex-test.bmp */
    load_preset(0);
    render_frame(0, -1, -1, 0ul);

    const char *test_bmp = "/home/user/viberegex-test.bmp";
    long saved = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (saved == -VIBE_EEXIST) {
        saved = vibe_file_size(test_bmp);
    }
    if (saved <= 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
        vibe_print("viberegex: FAIL (save bmp)\n");
        return 1;
    }

    vibe_print("viberegex: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point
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
        vibe_print("viberegex: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (vr_alloc_buffers() < 0) {
        vibe_print("viberegex: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("viberegex: failed to open 640x360 canvas\n");
        return 1;
    }

    vu_memset(&vr, 0, sizeof(vr));
    vr.focus = FOCUS_NONE;
    load_preset(0);

    int running = 1;
    unsigned long last_blink = 0;
    int had_toast = 0;

    while (running) {
        unsigned long now_ms = (unsigned long)vibe_clock_ms();

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (handle_key((int)k, now_ms)) { running = 0; break; }
            vr.dirty = 1;
        }
        if (!running) break;

        /* Poll next mouse click */
        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            vr.dirty = 1;
        }

        /* Caret blink & toast expiration refresh */
        if (vr.focus != FOCUS_NONE) {
            unsigned long phase = now_ms / 450ul;
            if (phase != last_blink) {
                last_blink = phase;
                vr.dirty = 1;
            }
        }
        int cur_toast = (vr.toast[0] != 0 && now_ms < vr.toast_until_ms);
        if (cur_toast != had_toast) {
            had_toast = cur_toast;
            vr.dirty = 1;
        }

        if (vr.dirty || clicked) {
            int want_quit = render_frame(clicked, mx, my, now_ms);
            if (want_quit) break;
            if (clicked) {
                /* Re-render post-click state cleanly on the same frame */
                render_frame(0, -1, -1, now_ms);
            }
            vr.dirty = 0;
            if (ag_present() < 0) break;
        }

        vibe_sleep(20);
    }

    return 0;
}
