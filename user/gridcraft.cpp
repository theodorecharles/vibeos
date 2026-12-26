/* GridCraft - Native VibeOS Spreadsheet & Formula Workbook Studio (640x360)
 * Freestanding x86-64 C++17/C++23 ELF64 application, zero host libc/STL. */

#include "vibe_util.h"
#include "art_gfx.h"

namespace {

static constexpr int COLS = 10;              /* A..J */
static constexpr int ROWS = 32;              /* 1..32 */
static constexpr int CELL_TEXT_MAX = 31;     /* max raw chars per cell */
static constexpr int VIS_ROWS = 12;          /* rows visible in grid viewport */
static constexpr vu_i64 FP_SCALE = 1000LL;   /* fixed-point x1000 (milli-units) */
static constexpr vu_i64 FP_MAX = 9000000000000000LL; /* +/- 9 trillion */
static constexpr unsigned CSV_BUF_CAP = 65536u;

static constexpr const char *DEFAULT_CSV_PATH = "/home/user/sheet.csv";
static constexpr const char *SELFTEST_CSV_PATH = "/home/user/gridcraft-test.csv";

/* Layout constants (640x360) */
static constexpr int GRID_X = 4;
static constexpr int GRID_Y = 72;
static constexpr int ROW_HDR_W = 24;
static constexpr int COL_A_W = 86;
static constexpr int COL_N_W = 56;
static constexpr int COL_HDR_H = 16;
static constexpr int ROW_H = 14;
static constexpr int GRID_DATA_Y = GRID_Y + COL_HDR_H; /* 88 */
static constexpr int GRID_DATA_H = VIS_ROWS * ROW_H;   /* 168 -> bottom 256 */
static constexpr int SCROLL_X = 620;
static constexpr int SCROLL_W = 16;

static constexpr int DOCK_Y = 259;
static constexpr int DOCK_H = 81;
static constexpr int CHART_X = 4;
static constexpr int CHART_W = 426;
static constexpr int STATS_X = 434;
static constexpr int STATS_W = 202;

enum CellKind : vu_u8 {
    CELL_EMPTY = 0,
    CELL_TEXT  = 1,
    CELL_NUM   = 2,
    CELL_ERR   = 3
};

enum CellErr : vu_u8 {
    ERR_NONE  = 0,
    ERR_SYN   = 1,
    ERR_DIV0  = 2,
    ERR_REF   = 3,
    ERR_CYCLE = 4,
    ERR_NAME  = 5,
    ERR_VAL   = 6,
    ERR_OVER  = 7
};

enum EvalState : vu_u8 {
    EVAL_UNVISITED = 0,
    EVAL_VISITING  = 1,
    EVAL_DONE      = 2
};

struct Cell {
    char raw[CELL_TEXT_MAX + 1];
    char display[24];
    vu_i64 value;
    CellKind kind;
    CellErr err;
    EvalState state;
    vu_u8 is_formula;
};

struct Workbook {
    Cell cells[ROWS][COLS];
    int sel_row;
    int sel_col;
    int row_scroll;
    int chart_col;
    int editing;
    char edit_buf[CELL_TEXT_MAX + 1];
    int edit_len;
    char current_path[VIBE_PATH_MAX];
    char status_msg[96];
    char badge_msg[16];
    int recalc_count;
};

/* ---- String & Character Utilities ---- */

static inline bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static inline bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static inline bool is_alpha(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static inline char to_upper(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

static void str_copy_cap(char *dst, const char *src, int cap) {
    if (cap <= 0) return;
    int i = 0;
    while (src && src[i] && i < cap - 1) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = 0;
}

static void str_append(char *dst, int cap, const char *src) {
    if (cap <= 0 || !src) return;
    int len = 0;
    while (len < cap - 1 && dst[len]) ++len;
    int i = 0;
    while (src[i] && len < cap - 1) {
        dst[len++] = src[i++];
    }
    dst[len] = 0;
}

static void str_append_char(char *dst, int cap, char ch) {
    if (cap <= 1) return;
    int len = 0;
    while (len < cap - 1 && dst[len]) ++len;
    if (len < cap - 1) {
        dst[len++] = ch;
        dst[len] = 0;
    }
}

static void str_append_u64(char *dst, int cap, vu_u64 v) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ULL));
        v /= 10ULL;
    } while (v != 0ULL && n < 24);
    while (n > 0) {
        str_append_char(dst, cap, tmp[--n]);
    }
}

static bool str_starts_ci(const char *s, const char *prefix) {
    if (!s || !prefix) return false;
    while (*prefix) {
        if (to_upper(*s) != to_upper(*prefix)) return false;
        ++s;
        ++prefix;
    }
    return true;
}

static void format_cell_addr(int row, int col, char *out, int cap) {
    if (cap < 4) {
        if (cap > 0) out[0] = 0;
        return;
    }
    out[0] = (char)('A' + col);
    out[1] = 0;
    str_append_u64(out, cap, (vu_u64)(row + 1));
}

static const char *err_string(CellErr err) {
    switch (err) {
    case ERR_SYN:   return "#ERR!";
    case ERR_DIV0:  return "#DIV/0!";
    case ERR_REF:   return "#REF!";
    case ERR_CYCLE: return "#CYCLE!";
    case ERR_NAME:  return "#NAME?";
    case ERR_VAL:   return "#VALUE!";
    case ERR_OVER:  return "#OVER!";
    default:        return "#ERR!";
    }
}

/* ---- Fixed-Point Arithmetic (x1000, pure 64-bit integer, zero SSE/libgcc) ---- */

static CellErr fp_add(vu_i64 a, vu_i64 b, vu_i64 *out) {
    if ((b > 0 && a > FP_MAX - b) || (b < 0 && a < -FP_MAX - b)) {
        return ERR_OVER;
    }
    *out = a + b;
    return ERR_NONE;
}

static CellErr fp_sub(vu_i64 a, vu_i64 b, vu_i64 *out) {
    if ((b < 0 && a > FP_MAX + b) || (b > 0 && a < -FP_MAX + b)) {
        return ERR_OVER;
    }
    *out = a - b;
    return ERR_NONE;
}

static CellErr fp_mul(vu_i64 a, vu_i64 b, vu_i64 *out) {
    bool neg = (a < 0) != (b < 0);
    vu_u64 ua = (a < 0) ? (vu_u64)(-a) : (vu_u64)a;
    vu_u64 ub = (b < 0) ? (vu_u64)(-b) : (vu_u64)b;
    vu_u64 q1 = ua / 1000ULL, r1 = ua % 1000ULL;
    vu_u64 q2 = ub / 1000ULL, r2 = ub % 1000ULL;
    const vu_u64 max_u = (vu_u64)FP_MAX;
    const vu_u64 max_whole = max_u / 1000ULL;

    if (q1 != 0ULL && q2 > max_whole / q1) return ERR_OVER;
    vu_u64 prod_int = q1 * q2;
    if (prod_int > max_whole) return ERR_OVER;

    vu_u64 res = prod_int * 1000ULL;
    vu_u64 cross1 = q1 * r2;
    vu_u64 cross2 = q2 * r1;
    vu_u64 frac = (r1 * r2 + 500ULL) / 1000ULL;

    if (res > max_u - cross1) return ERR_OVER;
    res += cross1;
    if (res > max_u - cross2) return ERR_OVER;
    res += cross2;
    if (res > max_u - frac) return ERR_OVER;
    res += frac;

    *out = neg ? -(vu_i64)res : (vu_i64)res;
    return ERR_NONE;
}

static CellErr fp_div(vu_i64 a, vu_i64 b, vu_i64 *out) {
    if (b == 0) return ERR_DIV0;
    bool neg = (a < 0) != (b < 0);
    vu_u64 ua = (a < 0) ? (vu_u64)(-a) : (vu_u64)a;
    vu_u64 ub = (b < 0) ? (vu_u64)(-b) : (vu_u64)b;
    const vu_u64 max_u = (vu_u64)FP_MAX;
    const vu_u64 max_whole = max_u / 1000ULL;

    vu_u64 whole = ua / ub;
    vu_u64 rem = ua % ub;
    if (whole > max_whole) return ERR_OVER;

    vu_u64 frac = 0ULL;
    for (int i = 0; i < 3; ++i) {
        rem *= 10ULL;
        vu_u64 digit = rem / ub;
        rem %= ub;
        frac = frac * 10ULL + digit;
    }
    if (rem * 2ULL >= ub) {
        frac += 1ULL;
        if (frac >= 1000ULL) {
            frac -= 1000ULL;
            whole += 1ULL;
        }
    }
    if (whole > max_whole) return ERR_OVER;
    vu_u64 res = whole * 1000ULL + frac;
    if (res > max_u) return ERR_OVER;

    *out = neg ? -(vu_i64)res : (vu_i64)res;
    return ERR_NONE;
}

static CellErr fp_div_count(vu_i64 sum, int count, vu_i64 *out) {
    if (count <= 0) return ERR_DIV0;
    bool neg = sum < 0;
    vu_u64 usum = neg ? (vu_u64)(-sum) : (vu_u64)sum;
    vu_u64 ucnt = (vu_u64)count;
    vu_u64 q = usum / ucnt;
    vu_u64 r = usum % ucnt;
    if (r * 2ULL >= ucnt) q += 1ULL;
    if (q > (vu_u64)FP_MAX) return ERR_OVER;
    *out = neg ? -(vu_i64)q : (vu_i64)q;
    return ERR_NONE;
}

/* Parse unsigned decimal literal at s[pos..], advancing pos. */
static bool fp_parse_unsigned(const char *s, int *pos, vu_i64 *out, CellErr *err) {
    int i = *pos;
    bool has_digit = false;
    vu_u64 whole = 0ULL;
    const vu_u64 max_whole = (vu_u64)FP_MAX / 1000ULL;

    while (is_digit(s[i])) {
        has_digit = true;
        vu_u64 d = (vu_u64)(s[i] - '0');
        if (whole > (max_whole - d) / 10ULL) {
            *err = ERR_OVER;
            return false;
        }
        whole = whole * 10ULL + d;
        ++i;
    }

    vu_u64 frac = 0ULL;
    int frac_digits = 0;
    bool round_up = false;
    if (s[i] == '.') {
        ++i;
        while (is_digit(s[i])) {
            has_digit = true;
            vu_u64 d = (vu_u64)(s[i] - '0');
            if (frac_digits < 3) {
                frac = frac * 10ULL + d;
                ++frac_digits;
            } else if (frac_digits == 3) {
                if (d >= 5ULL) round_up = true;
                ++frac_digits;
            }
            ++i;
        }
    }

    if (!has_digit) {
        *err = ERR_SYN;
        return false;
    }

    int pad = frac_digits < 3 ? (3 - frac_digits) : 0;
    while (pad-- > 0) frac *= 10ULL;
    if (round_up) {
        frac += 1ULL;
        if (frac >= 1000ULL) {
            frac -= 1000ULL;
            whole += 1ULL;
        }
    }
    if (whole > max_whole) {
        *err = ERR_OVER;
        return false;
    }
    vu_u64 total = whole * 1000ULL + frac;
    if (total > (vu_u64)FP_MAX) {
        *err = ERR_OVER;
        return false;
    }
    *out = (vu_i64)total;
    *pos = i;
    *err = ERR_NONE;
    return true;
}

/* Parse an entire plain cell string as a signed decimal number. */
static bool fp_parse_plain(const char *s, vu_i64 *out) {
    if (!s) return false;
    int i = 0;
    while (is_space(s[i])) ++i;
    if (!s[i]) return false;
    bool neg = false;
    if (s[i] == '-') {
        neg = true;
        ++i;
    } else if (s[i] == '+') {
        ++i;
    }
    vu_i64 mag = 0;
    CellErr err = ERR_NONE;
    if (!fp_parse_unsigned(s, &i, &mag, &err)) return false;
    while (is_space(s[i])) ++i;
    if (s[i] != 0) return false;
    *out = neg ? -mag : mag;
    return true;
}

/* Format fixed-point number cleanly, stripping trailing fractional zeros. */
static void fp_format(vu_i64 v, char *out, int cap, int max_decimals) {
    if (cap <= 1) {
        if (cap == 1) out[0] = 0;
        return;
    }
    if (max_decimals < 0) max_decimals = 0;
    if (max_decimals > 3) max_decimals = 3;

    bool neg = v < 0;
    vu_u64 mag = neg ? ((vu_u64)(-(v + 1LL)) + 1ULL) : (vu_u64)v;

    /* Round to requested decimal places */
    if (max_decimals == 2) {
        mag = ((mag + 5ULL) / 10ULL) * 10ULL;
    } else if (max_decimals == 1) {
        mag = ((mag + 50ULL) / 100ULL) * 100ULL;
    } else if (max_decimals == 0) {
        mag = ((mag + 500ULL) / 1000ULL) * 1000ULL;
    }
    if (mag == 0ULL) neg = false;

    vu_u64 whole = mag / 1000ULL;
    unsigned frac = (unsigned)(mag % 1000ULL);

    out[0] = 0;
    if (neg) str_append_char(out, cap, '-');
    str_append_u64(out, cap, whole);

    if (frac != 0u && max_decimals > 0) {
        char fbuf[4];
        fbuf[0] = (char)('0' + (frac / 100u));
        fbuf[1] = (char)('0' + ((frac / 10u) % 10u));
        fbuf[2] = (char)('0' + (frac % 10u));
        fbuf[3] = 0;
        int flen = max_decimals;
        while (flen > 0 && fbuf[flen - 1] == '0') --flen;
        if (flen > 0) {
            str_append_char(out, cap, '.');
            for (int k = 0; k < flen; ++k) {
                str_append_char(out, cap, fbuf[k]);
            }
        }
    }
}

/* Format fixed-point to fit nicely within max_chars (reduces decimals if needed). */
static void fp_format_fit(vu_i64 v, char *out, int cap, int max_chars) {
    for (int dec = 3; dec >= 0; --dec) {
        fp_format(v, out, cap, dec);
        if ((int)vu_strlen(out) <= max_chars) return;
    }
    /* Still too wide: fill with '#' like standard spreadsheets */
    int n = max_chars < cap - 1 ? max_chars : cap - 1;
    for (int i = 0; i < n; ++i) out[i] = '#';
    out[n] = 0;
}

/* ---- Formula Recursive Descent Engine with Cycle Detection ---- */

static void eval_cell(Workbook *wb, int r, int c, int depth);

struct Parser {
    Workbook *wb;
    const char *src;
    int pos;
    int depth;
    CellErr err;

    void skip_ws() {
        while (is_space(src[pos])) ++pos;
    }
};

enum RefMatch {
    REF_NONE = 0,
    REF_OK = 1,
    REF_INVALID = 2
};

/* Check if src[pos..] starts with a cell reference like A1..J32. */
static RefMatch try_parse_ref(Parser *p, int *row_out, int *col_out) {
    p->skip_ws();
    int i = p->pos;
    int alpha_start = i;
    while (is_alpha(p->src[i])) ++i;
    int alpha_len = i - alpha_start;
    if (alpha_len == 0) return REF_NONE;

    /* Function call (e.g., SUM(...)) is not a cell ref */
    int j = i;
    while (is_space(p->src[j])) ++j;
    if (p->src[j] == '(') return REF_NONE;

    /* Must be immediately followed by digits to be a cell ref */
    int dig_start = i;
    while (is_digit(p->src[i])) ++i;
    int dig_len = i - dig_start;
    if (dig_len == 0) return REF_NONE;

    /* Followed by another letter -> not a valid ref (e.g. A1B) */
    if (is_alpha(p->src[i])) {
        p->pos = i;
        return REF_INVALID;
    }

    if (alpha_len != 1) {
        p->pos = i;
        return REF_INVALID;
    }

    char col_ch = to_upper(p->src[alpha_start]);
    int col = col_ch - 'A';
    int row_num = 0;
    for (int k = dig_start; k < dig_start + dig_len; ++k) {
        row_num = row_num * 10 + (p->src[k] - '0');
        if (row_num > 1000) break;
    }
    p->pos = i;
    if (col < 0 || col >= COLS || row_num < 1 || row_num > ROWS) {
        return REF_INVALID;
    }
    *col_out = col;
    *row_out = row_num - 1;
    return REF_OK;
}

static vu_i64 parse_expr(Parser *p);

enum FuncKind {
    FN_UNKNOWN = 0,
    FN_SUM,
    FN_AVG,
    FN_MIN,
    FN_MAX,
    FN_COUNT,
    FN_ABS,
    FN_ROUND
};

static FuncKind match_func(const char *name, int len) {
    char up[16];
    if (len <= 0 || len >= 15) return FN_UNKNOWN;
    for (int i = 0; i < len; ++i) up[i] = to_upper(name[i]);
    up[len] = 0;
    if (vu_strcmp(up, "SUM") == 0) return FN_SUM;
    if (vu_strcmp(up, "AVG") == 0 || vu_strcmp(up, "AVERAGE") == 0) return FN_AVG;
    if (vu_strcmp(up, "MIN") == 0) return FN_MIN;
    if (vu_strcmp(up, "MAX") == 0) return FN_MAX;
    if (vu_strcmp(up, "COUNT") == 0) return FN_COUNT;
    if (vu_strcmp(up, "ABS") == 0) return FN_ABS;
    if (vu_strcmp(up, "ROUND") == 0) return FN_ROUND;
    return FN_UNKNOWN;
}

struct AggAcc {
    vu_i64 sum;
    vu_i64 min_v;
    vu_i64 max_v;
    int count;
};

static CellErr agg_push(AggAcc *acc, vu_i64 v) {
    if (acc->count == 0) {
        acc->sum = v;
        acc->min_v = v;
        acc->max_v = v;
        acc->count = 1;
        return ERR_NONE;
    }
    CellErr e = fp_add(acc->sum, v, &acc->sum);
    if (e != ERR_NONE) return e;
    if (v < acc->min_v) acc->min_v = v;
    if (v > acc->max_v) acc->max_v = v;
    acc->count += 1;
    return ERR_NONE;
}

static CellErr eval_range_into(Parser *p, int r0, int c0, int r1, int c1, AggAcc *acc) {
    if (r0 > r1) { int t = r0; r0 = r1; r1 = t; }
    if (c0 > c1) { int t = c0; c0 = c1; c1 = t; }
    for (int r = r0; r <= r1; ++r) {
        for (int c = c0; c <= c1; ++c) {
            Cell &dep = p->wb->cells[r][c];
            if (dep.state == EVAL_VISITING) return ERR_CYCLE;
            if (dep.state == EVAL_UNVISITED) {
                eval_cell(p->wb, r, c, p->depth + 1);
            }
            if (dep.kind == CELL_ERR) return dep.err;
            if (dep.kind == CELL_NUM) {
                CellErr e = agg_push(acc, dep.value);
                if (e != ERR_NONE) return e;
            }
        }
    }
    return ERR_NONE;
}

static vu_i64 parse_func_call(Parser *p, FuncKind fn) {
    p->skip_ws();
    if (p->src[p->pos] != '(') {
        p->err = ERR_SYN;
        return 0;
    }
    ++p->pos;

    /* Single-argument scalar helpers */
    if (fn == FN_ABS || fn == FN_ROUND) {
        vu_i64 v = parse_expr(p);
        if (p->err != ERR_NONE) return 0;
        p->skip_ws();
        if (p->src[p->pos] != ')') {
            p->err = ERR_SYN;
            return 0;
        }
        ++p->pos;
        if (fn == FN_ABS) {
            return v < 0 ? -v : v;
        }
        /* FN_ROUND: round to nearest integer */
        if (v >= 0) return ((v + 500LL) / 1000LL) * 1000LL;
        return -(((-v + 500LL) / 1000LL) * 1000LL);
    }

    /* Aggregate functions: SUM, AVG, MIN, MAX, COUNT */
    AggAcc acc = {0, 0, 0, 0};
    p->skip_ws();
    if (p->src[p->pos] == ')') {
        p->err = ERR_SYN;
        return 0;
    }

    for (;;) {
        p->skip_ws();
        int saved = p->pos;
        int r0 = 0, c0 = 0;
        RefMatch m0 = try_parse_ref(p, &r0, &c0);
        if (m0 == REF_INVALID) {
            p->err = ERR_REF;
            return 0;
        }
        if (m0 == REF_OK) {
            p->skip_ws();
            if (p->src[p->pos] == ':') {
                ++p->pos;
                int r1 = 0, c1 = 0;
                RefMatch m1 = try_parse_ref(p, &r1, &c1);
                if (m1 != REF_OK) {
                    p->err = ERR_REF;
                    return 0;
                }
                CellErr re = eval_range_into(p, r0, c0, r1, c1, &acc);
                if (re != ERR_NONE) {
                    p->err = re;
                    return 0;
                }
            } else if (p->src[p->pos] == ',' || p->src[p->pos] == ')') {
                /* Single cell reference directly as aggregate arg (1x1 range) */
                CellErr re = eval_range_into(p, r0, c0, r0, c0, &acc);
                if (re != ERR_NONE) {
                    p->err = re;
                    return 0;
                }
            } else {
                /* Part of a larger expression like A1+5 */
                p->pos = saved;
                vu_i64 v = parse_expr(p);
                if (p->err != ERR_NONE) return 0;
                CellErr ae = agg_push(&acc, v);
                if (ae != ERR_NONE) { p->err = ae; return 0; }
            }
        } else {
            p->pos = saved;
            vu_i64 v = parse_expr(p);
            if (p->err != ERR_NONE) return 0;
            CellErr ae = agg_push(&acc, v);
            if (ae != ERR_NONE) { p->err = ae; return 0; }
        }

        p->skip_ws();
        if (p->src[p->pos] == ',') {
            ++p->pos;
            continue;
        }
        if (p->src[p->pos] == ')') {
            ++p->pos;
            break;
        }
        p->err = ERR_SYN;
        return 0;
    }

    switch (fn) {
    case FN_SUM:
        return acc.count > 0 ? acc.sum : 0;
    case FN_AVG: {
        vu_i64 res = 0;
        CellErr e = fp_div_count(acc.sum, acc.count, &res);
        if (e != ERR_NONE) { p->err = e; return 0; }
        return res;
    }
    case FN_MIN:
        return acc.count > 0 ? acc.min_v : 0;
    case FN_MAX:
        return acc.count > 0 ? acc.max_v : 0;
    case FN_COUNT:
        return (vu_i64)acc.count * FP_SCALE;
    default:
        p->err = ERR_NAME;
        return 0;
    }
}

static vu_i64 parse_primary(Parser *p) {
    if (p->err != ERR_NONE) return 0;
    p->skip_ws();
    char ch = p->src[p->pos];
    if (!ch) {
        p->err = ERR_SYN;
        return 0;
    }

    /* Parenthesized sub-expression */
    if (ch == '(') {
        ++p->pos;
        vu_i64 v = parse_expr(p);
        if (p->err != ERR_NONE) return 0;
        p->skip_ws();
        if (p->src[p->pos] != ')') {
            p->err = ERR_SYN;
            return 0;
        }
        ++p->pos;
        return v;
    }

    /* Numeric literal */
    if (is_digit(ch) || ch == '.') {
        vu_i64 v = 0;
        CellErr nerr = ERR_NONE;
        if (!fp_parse_unsigned(p->src, &p->pos, &v, &nerr)) {
            p->err = nerr;
            return 0;
        }
        return v;
    }

    /* Cell reference or function call */
    if (is_alpha(ch)) {
        int saved = p->pos;
        int r = 0, c = 0;
        RefMatch m = try_parse_ref(p, &r, &c);
        if (m == REF_INVALID) {
            p->err = ERR_REF;
            return 0;
        }
        if (m == REF_OK) {
            Cell &dep = p->wb->cells[r][c];
            if (dep.state == EVAL_VISITING) {
                p->err = ERR_CYCLE;
                return 0;
            }
            if (dep.state == EVAL_UNVISITED) {
                eval_cell(p->wb, r, c, p->depth + 1);
            }
            if (dep.kind == CELL_ERR) {
                p->err = dep.err;
                return 0;
            }
            if (dep.kind == CELL_EMPTY) return 0;
            if (dep.kind == CELL_NUM) return dep.value;
            p->err = ERR_VAL;
            return 0;
        }

        /* Try function call */
        p->pos = saved;
        int start = p->pos;
        while (is_alpha(p->src[p->pos])) ++p->pos;
        int len = p->pos - start;
        p->skip_ws();
        if (p->src[p->pos] == '(') {
            FuncKind fn = match_func(p->src + start, len);
            if (fn == FN_UNKNOWN) {
                p->err = ERR_NAME;
                return 0;
            }
            return parse_func_call(p, fn);
        }
        p->err = ERR_NAME;
        return 0;
    }

    p->err = ERR_SYN;
    return 0;
}

static vu_i64 parse_unary(Parser *p) {
    if (p->err != ERR_NONE) return 0;
    p->skip_ws();
    if (p->src[p->pos] == '+') {
        ++p->pos;
        return parse_unary(p);
    }
    if (p->src[p->pos] == '-') {
        ++p->pos;
        vu_i64 v = parse_unary(p);
        if (p->err != ERR_NONE) return 0;
        return -v;
    }
    return parse_primary(p);
}

static vu_i64 parse_term(Parser *p) {
    vu_i64 left = parse_unary(p);
    while (p->err == ERR_NONE) {
        p->skip_ws();
        char op = p->src[p->pos];
        if (op != '*' && op != '/') break;
        ++p->pos;
        vu_i64 right = parse_unary(p);
        if (p->err != ERR_NONE) return 0;
        vu_i64 res = 0;
        CellErr e = (op == '*') ? fp_mul(left, right, &res) : fp_div(left, right, &res);
        if (e != ERR_NONE) {
            p->err = e;
            return 0;
        }
        left = res;
    }
    return left;
}

static vu_i64 parse_expr(Parser *p) {
    vu_i64 left = parse_term(p);
    while (p->err == ERR_NONE) {
        p->skip_ws();
        char op = p->src[p->pos];
        if (op != '+' && op != '-') break;
        ++p->pos;
        vu_i64 right = parse_term(p);
        if (p->err != ERR_NONE) return 0;
        vu_i64 res = 0;
        CellErr e = (op == '+') ? fp_add(left, right, &res) : fp_sub(left, right, &res);
        if (e != ERR_NONE) {
            p->err = e;
            return 0;
        }
        left = res;
    }
    return left;
}

static void eval_cell(Workbook *wb, int r, int c, int depth) {
    Cell &cell = wb->cells[r][c];
    if (cell.state == EVAL_DONE) return;
    if (cell.state == EVAL_VISITING || depth > 64) {
        cell.kind = CELL_ERR;
        cell.err = ERR_CYCLE;
        cell.value = 0;
        str_copy_cap(cell.display, err_string(ERR_CYCLE), sizeof(cell.display));
        cell.state = EVAL_DONE;
        return;
    }

    cell.state = EVAL_VISITING;
    cell.err = ERR_NONE;
    cell.value = 0;
    cell.is_formula = 0;

    if (cell.raw[0] == 0) {
        cell.kind = CELL_EMPTY;
        cell.display[0] = 0;
        cell.state = EVAL_DONE;
        return;
    }

    if (cell.raw[0] == '=') {
        cell.is_formula = 1;
        Parser p;
        p.wb = wb;
        p.src = cell.raw + 1;
        p.pos = 0;
        p.depth = depth;
        p.err = ERR_NONE;

        vu_i64 val = parse_expr(&p);
        p.skip_ws();
        if (p.err == ERR_NONE && p.src[p.pos] != 0) {
            p.err = ERR_SYN;
        }
        if (p.err != ERR_NONE) {
            cell.kind = CELL_ERR;
            cell.err = p.err;
            cell.value = 0;
            str_copy_cap(cell.display, err_string(p.err), sizeof(cell.display));
        } else {
            cell.kind = CELL_NUM;
            cell.value = val;
            fp_format(val, cell.display, sizeof(cell.display), 3);
        }
        cell.state = EVAL_DONE;
        return;
    }

    /* Plain number or text label */
    vu_i64 num = 0;
    if (fp_parse_plain(cell.raw, &num)) {
        cell.kind = CELL_NUM;
        cell.value = num;
        fp_format(num, cell.display, sizeof(cell.display), 3);
    } else {
        cell.kind = CELL_TEXT;
        cell.value = 0;
        str_copy_cap(cell.display, cell.raw, sizeof(cell.display));
    }
    cell.state = EVAL_DONE;
}

static void recalc_all(Workbook *wb) {
    for (int r = 0; r < ROWS; ++r) {
        for (int c = 0; c < COLS; ++c) {
            wb->cells[r][c].state = EVAL_UNVISITED;
        }
    }
    for (int r = 0; r < ROWS; ++r) {
        for (int c = 0; c < COLS; ++c) {
            if (wb->cells[r][c].state == EVAL_UNVISITED) {
                eval_cell(wb, r, c, 0);
            }
        }
    }
    wb->recalc_count += 1;
}

static void clear_workbook(Workbook *wb) {
    for (int r = 0; r < ROWS; ++r) {
        for (int c = 0; c < COLS; ++c) {
            Cell &cell = wb->cells[r][c];
            cell.raw[0] = 0;
            cell.display[0] = 0;
            cell.value = 0;
            cell.kind = CELL_EMPTY;
            cell.err = ERR_NONE;
            cell.state = EVAL_DONE;
            cell.is_formula = 0;
        }
    }
}

static void set_cell_raw(Workbook *wb, int r, int c, const char *text) {
    if (r < 0 || r >= ROWS || c < 0 || c >= COLS) return;
    str_copy_cap(wb->cells[r][c].raw, text ? text : "", CELL_TEXT_MAX + 1);
}

/* ---- Starter Workbook: VibeOS Budget & Benchmark Studio ---- */

static void load_starter_workbook(Workbook *wb) {
    clear_workbook(wb);

    /* Row 1: Table headers */
    set_cell_raw(wb, 0, 0, "Subsystem");
    set_cell_raw(wb, 0, 1, "Budget");
    set_cell_raw(wb, 0, 2, "Actual");
    set_cell_raw(wb, 0, 3, "Delta");
    set_cell_raw(wb, 0, 4, "Use %");
    set_cell_raw(wb, 0, 5, "FPS");
    set_cell_raw(wb, 0, 6, "Score");
    set_cell_raw(wb, 0, 7, "Lat ms");
    set_cell_raw(wb, 0, 8, "Rating");
    set_cell_raw(wb, 0, 9, "Notes");

    /* Rows 2..7: VibeOS Subsystem Metrics */
    const char *names[6] = {
        "Kernel Core", "Window WM", "VibeFS RAM",
        "ELF64 VM", "Net TCP/IP", "ArtCraft UI"
    };
    const char *budgets[6] = {"512", "640", "768", "896", "480", "512"};
    const char *actuals[6] = {"448", "580", "620", "710", "510", "390"};
    const char *fps[6]     = {"60",  "60",  "58",  "55",  "52",  "60"};
    const char *mults[6]   = {"1.5", "1.4", "1.3", "1.6", "1.2", "1.5"};
    const char *lats[6]    = {"1.2", "2.5", "1.8", "3.1", "4.0", "2.0"};
    const char *notes[6]   = {"Ring0", "Glass", "FAT32", "x86-64", "RTL8139", "640x360"};

    for (int i = 0; i < 6; ++i) {
        int r = i + 1;
        char rn[4];
        rn[0] = (char)('0' + (r + 1));
        rn[1] = 0;

        set_cell_raw(wb, r, 0, names[i]);
        set_cell_raw(wb, r, 1, budgets[i]);
        set_cell_raw(wb, r, 2, actuals[i]);

        char f[32];
        /* D = Budget - Actual */
        f[0] = 0;
        str_append(f, sizeof(f), "=B"); str_append(f, sizeof(f), rn);
        str_append(f, sizeof(f), "-C"); str_append(f, sizeof(f), rn);
        set_cell_raw(wb, r, 3, f);

        /* E = Actual * 100 / Budget */
        f[0] = 0;
        str_append(f, sizeof(f), "=C"); str_append(f, sizeof(f), rn);
        str_append(f, sizeof(f), "*100/B"); str_append(f, sizeof(f), rn);
        set_cell_raw(wb, r, 4, f);

        set_cell_raw(wb, r, 5, fps[i]);

        /* G = FPS * weight */
        f[0] = 0;
        str_append(f, sizeof(f), "=F"); str_append(f, sizeof(f), rn);
        str_append(f, sizeof(f), "*"); str_append(f, sizeof(f), mults[i]);
        set_cell_raw(wb, r, 6, f);

        set_cell_raw(wb, r, 7, lats[i]);

        /* I = Score / Latency */
        f[0] = 0;
        str_append(f, sizeof(f), "=G"); str_append(f, sizeof(f), rn);
        str_append(f, sizeof(f), "/H"); str_append(f, sizeof(f), rn);
        set_cell_raw(wb, r, 8, f);

        set_cell_raw(wb, r, 9, notes[i]);
    }

    /* Rows 8..12: Summary Formulas (SUM, AVG, MIN, MAX, COUNT) */
    set_cell_raw(wb, 7, 0, "TOTAL");
    set_cell_raw(wb, 8, 0, "AVERAGE");
    set_cell_raw(wb, 9, 0, "MIN");
    set_cell_raw(wb, 10, 0, "MAX");
    set_cell_raw(wb, 11, 0, "COUNT");

    for (int c = 1; c <= 8; ++c) {
        char colch[2] = {(char)('A' + c), 0};
        char f[32];

        if (c == 4) {
            set_cell_raw(wb, 7, c, "=C8*100/B8");
        } else {
            f[0] = 0;
            str_append(f, sizeof(f), "=SUM("); str_append(f, sizeof(f), colch);
            str_append(f, sizeof(f), "2:"); str_append(f, sizeof(f), colch);
            str_append(f, sizeof(f), "7)");
            set_cell_raw(wb, 7, c, f);
        }

        f[0] = 0;
        str_append(f, sizeof(f), "=AVG("); str_append(f, sizeof(f), colch);
        str_append(f, sizeof(f), "2:"); str_append(f, sizeof(f), colch);
        str_append(f, sizeof(f), "7)");
        set_cell_raw(wb, 8, c, f);

        f[0] = 0;
        str_append(f, sizeof(f), "=MIN("); str_append(f, sizeof(f), colch);
        str_append(f, sizeof(f), "2:"); str_append(f, sizeof(f), colch);
        str_append(f, sizeof(f), "7)");
        set_cell_raw(wb, 9, c, f);

        f[0] = 0;
        str_append(f, sizeof(f), "=MAX("); str_append(f, sizeof(f), colch);
        str_append(f, sizeof(f), "2:"); str_append(f, sizeof(f), colch);
        str_append(f, sizeof(f), "7)");
        set_cell_raw(wb, 10, c, f);

        f[0] = 0;
        str_append(f, sizeof(f), "=COUNT("); str_append(f, sizeof(f), colch);
        str_append(f, sizeof(f), "2:"); str_append(f, sizeof(f), colch);
        str_append(f, sizeof(f), "7)");
        set_cell_raw(wb, 11, c, f);
    }

    set_cell_raw(wb, 7, 9, "Sum");
    set_cell_raw(wb, 8, 9, "Mean");
    set_cell_raw(wb, 9, 9, "Low");
    set_cell_raw(wb, 10, 9, "High");
    set_cell_raw(wb, 11, 9, "Items");

    /* Rows 14..18: Quarterly Benchmark Forecast (visible on scroll) */
    set_cell_raw(wb, 13, 0, "Q-Forecast");
    set_cell_raw(wb, 13, 1, "Q1");
    set_cell_raw(wb, 13, 2, "Q2");
    set_cell_raw(wb, 13, 3, "Q3");
    set_cell_raw(wb, 13, 4, "Q4");
    set_cell_raw(wb, 13, 5, "Year");
    set_cell_raw(wb, 13, 6, "Avg/Q");

    set_cell_raw(wb, 14, 0, "CPU Ops");
    set_cell_raw(wb, 14, 1, "120");
    set_cell_raw(wb, 14, 2, "145");
    set_cell_raw(wb, 14, 3, "170");
    set_cell_raw(wb, 14, 4, "210");
    set_cell_raw(wb, 14, 5, "=SUM(B15:E15)");
    set_cell_raw(wb, 14, 6, "=AVG(B15:E15)");

    set_cell_raw(wb, 15, 0, "GPU Blit");
    set_cell_raw(wb, 15, 1, "85");
    set_cell_raw(wb, 15, 2, "110");
    set_cell_raw(wb, 15, 3, "135");
    set_cell_raw(wb, 15, 4, "165");
    set_cell_raw(wb, 15, 5, "=SUM(B16:E16)");
    set_cell_raw(wb, 15, 6, "=AVG(B16:E16)");

    set_cell_raw(wb, 16, 0, "Disk I/O");
    set_cell_raw(wb, 16, 1, "60");
    set_cell_raw(wb, 16, 2, "72");
    set_cell_raw(wb, 16, 3, "88");
    set_cell_raw(wb, 16, 4, "104");
    set_cell_raw(wb, 16, 5, "=SUM(B17:E17)");
    set_cell_raw(wb, 16, 6, "=AVG(B17:E17)");

    set_cell_raw(wb, 17, 0, "Composite");
    set_cell_raw(wb, 17, 1, "=(B15+B16+B17)/3");
    set_cell_raw(wb, 17, 2, "=(C15+C16+C17)/3");
    set_cell_raw(wb, 17, 3, "=(D15+D16+D17)/3");
    set_cell_raw(wb, 17, 4, "=(E15+E16+E17)/3");
    set_cell_raw(wb, 17, 5, "=SUM(B18:E18)");
    set_cell_raw(wb, 17, 6, "=AVG(B18:E18)");

    wb->sel_row = 7; /* C8 (=SUM(C2:C7)) highlighted on launch */
    wb->sel_col = 2;
    wb->row_scroll = 0;
    wb->chart_col = 2; /* Col C: Actual */
    wb->editing = 0;
    wb->edit_buf[0] = 0;
    wb->edit_len = 0;
    recalc_all(wb);
}

/* ---- RFC-4180 CSV Serialization & Parsing ---- */

static unsigned serialize_csv(const Workbook *wb, char *buf, unsigned cap) {
    int max_row = -1;
    int max_col = -1;
    for (int r = 0; r < ROWS; ++r) {
        for (int c = 0; c < COLS; ++c) {
            if (wb->cells[r][c].raw[0] != 0) {
                if (r > max_row) max_row = r;
                if (c > max_col) max_col = c;
            }
        }
    }
    if (max_row < 0) {
        if (cap > 0) buf[0] = 0;
        return 0;
    }

    unsigned pos = 0;
    for (int r = 0; r <= max_row; ++r) {
        for (int c = 0; c <= max_col; ++c) {
            if (c > 0 && pos < cap) buf[pos++] = ',';
            const char *s = wb->cells[r][c].raw;
            bool need_quote = false;
            for (int k = 0; s[k]; ++k) {
                if (s[k] == ',' || s[k] == '"' || s[k] == '\n' || s[k] == '\r') {
                    need_quote = true;
                    break;
                }
            }
            if (need_quote) {
                if (pos < cap) buf[pos++] = '"';
                for (int k = 0; s[k] && pos + 2 < cap; ++k) {
                    if (s[k] == '"') {
                        buf[pos++] = '"';
                        buf[pos++] = '"';
                    } else {
                        buf[pos++] = s[k];
                    }
                }
                if (pos < cap) buf[pos++] = '"';
            } else {
                for (int k = 0; s[k] && pos < cap; ++k) {
                    buf[pos++] = s[k];
                }
            }
        }
        if (pos < cap) buf[pos++] = '\n';
    }
    return pos;
}

static void parse_csv(Workbook *wb, const char *data, unsigned len) {
    clear_workbook(wb);
    unsigned i = 0;
    int r = 0;
    int c = 0;

    while (i < len && r < ROWS) {
        char field[CELL_TEXT_MAX + 1];
        int flen = 0;

        if (data[i] == '"') {
            ++i;
            while (i < len) {
                if (data[i] == '"') {
                    if (i + 1 < len && data[i + 1] == '"') {
                        if (flen < CELL_TEXT_MAX) field[flen++] = '"';
                        i += 2;
                    } else {
                        ++i;
                        break;
                    }
                } else {
                    char ch = data[i++];
                    if (ch >= 32 && ch <= 126 && flen < CELL_TEXT_MAX) {
                        field[flen++] = ch;
                    }
                }
            }
            while (i < len && data[i] != ',' && data[i] != '\n' && data[i] != '\r') {
                ++i;
            }
        } else {
            while (i < len && data[i] != ',' && data[i] != '\n' && data[i] != '\r') {
                char ch = data[i++];
                if (ch >= 32 && ch <= 126 && flen < CELL_TEXT_MAX) {
                    field[flen++] = ch;
                }
            }
        }
        field[flen] = 0;

        if (c < COLS) {
            str_copy_cap(wb->cells[r][c].raw, field, CELL_TEXT_MAX + 1);
        }

        if (i < len && data[i] == ',') {
            ++i;
            ++c;
        } else {
            if (i < len && data[i] == '\r') ++i;
            if (i < len && data[i] == '\n') ++i;
            ++r;
            c = 0;
        }
    }
    recalc_all(wb);
}

/* Build a numbered fallback filename under /home/user when target exists. */
static void make_numbered_csv_path(char *out, int cap, int seq) {
    out[0] = 0;
    str_append(out, cap, "/home/user/sheet-");
    str_append_u64(out, cap, (vu_u64)seq);
    str_append(out, cap, ".csv");
}

static long save_workbook_csv(Workbook *wb, char *io_buf, const char *preferred_path,
                              bool allow_fallback, char *saved_path_out, int saved_cap) {
    unsigned n = serialize_csv(wb, io_buf, CSV_BUF_CAP);
    const char *path = (preferred_path && preferred_path[0]) ? preferred_path : DEFAULT_CSV_PATH;

    long rc = vibe_save_file(path, io_buf, n);
    if (rc >= 0) {
        if (saved_path_out) str_copy_cap(saved_path_out, path, saved_cap);
        return rc;
    }

    if (rc == -VIBE_EEXIST && allow_fallback) {
        char alt[64];
        for (int seq = 2; seq <= 99; ++seq) {
            make_numbered_csv_path(alt, sizeof(alt), seq);
            long rc2 = vibe_save_file(alt, io_buf, n);
            if (rc2 >= 0) {
                if (saved_path_out) str_copy_cap(saved_path_out, alt, saved_cap);
                return rc2;
            }
            if (rc2 != -VIBE_EEXIST) return rc2;
        }
    }
    return rc;
}

static long load_workbook_csv(Workbook *wb, char *io_buf, const char *path) {
    if (!path || !path[0]) return -VIBE_EINVAL;
    long sz = vibe_file_size(path);
    if (sz < 0) return sz;
    unsigned want = (sz > (long)(CSV_BUF_CAP - 1u)) ? (CSV_BUF_CAP - 1u) : (unsigned)sz;
    unsigned off = 0;
    while (off < want) {
        unsigned chunk = want - off;
        if (chunk > VIBE_IO_MAX) chunk = VIBE_IO_MAX;
        long got = vibe_pread_file(path, io_buf + off, chunk, off);
        if (got < 0) return got;
        if (got == 0) break;
        off += (unsigned)got;
    }
    io_buf[off] = 0;
    parse_csv(wb, io_buf, off);
    return (long)off;
}

/* ---- Interactive Editing Helpers ---- */

static void set_status(Workbook *wb, const char *msg) {
    str_copy_cap(wb->status_msg, msg, sizeof(wb->status_msg));
}

static void set_badge(Workbook *wb, const char *msg) {
    str_copy_cap(wb->badge_msg, msg, sizeof(wb->badge_msg));
}

static void ensure_sel_visible(Workbook *wb) {
    wb->sel_row = ag_clamp(wb->sel_row, 0, ROWS - 1);
    wb->sel_col = ag_clamp(wb->sel_col, 0, COLS - 1);
    if (wb->sel_row < wb->row_scroll) wb->row_scroll = wb->sel_row;
    if (wb->sel_row >= wb->row_scroll + VIS_ROWS) {
        wb->row_scroll = wb->sel_row - VIS_ROWS + 1;
    }
    wb->row_scroll = ag_clamp(wb->row_scroll, 0, ROWS - VIS_ROWS);
}

static void begin_edit_existing(Workbook *wb) {
    const Cell &cell = wb->cells[wb->sel_row][wb->sel_col];
    str_copy_cap(wb->edit_buf, cell.raw, sizeof(wb->edit_buf));
    wb->edit_len = (int)vu_strlen(wb->edit_buf);
    wb->editing = 1;
    set_badge(wb, "EDIT");
    char msg[96];
    char addr[8];
    format_cell_addr(wb->sel_row, wb->sel_col, addr, sizeof(addr));
    msg[0] = 0;
    str_append(msg, sizeof(msg), "Editing ");
    str_append(msg, sizeof(msg), addr);
    str_append(msg, sizeof(msg), " - Enter:Commit  Tab:Next  Bksp:Del");
    set_status(wb, msg);
}

static void begin_edit_with_char(Workbook *wb, char ch) {
    wb->edit_buf[0] = ch;
    wb->edit_buf[1] = 0;
    wb->edit_len = 1;
    wb->editing = 1;
    set_badge(wb, "EDIT");
    char msg[96];
    char addr[8];
    format_cell_addr(wb->sel_row, wb->sel_col, addr, sizeof(addr));
    msg[0] = 0;
    str_append(msg, sizeof(msg), "Editing ");
    str_append(msg, sizeof(msg), addr);
    str_append(msg, sizeof(msg), " - Enter:Commit  Tab:Next  Bksp:Del");
    set_status(wb, msg);
}

static void commit_edit(Workbook *wb) {
    if (!wb->editing) return;
    set_cell_raw(wb, wb->sel_row, wb->sel_col, wb->edit_buf);
    wb->editing = 0;
    recalc_all(wb);
    set_badge(wb, "READY");

    char addr[8];
    format_cell_addr(wb->sel_row, wb->sel_col, addr, sizeof(addr));
    char msg[96];
    msg[0] = 0;
    str_append(msg, sizeof(msg), "Updated ");
    str_append(msg, sizeof(msg), addr);
    str_append(msg, sizeof(msg), " = ");
    const Cell &cell = wb->cells[wb->sel_row][wb->sel_col];
    if (cell.kind == CELL_EMPTY) str_append(msg, sizeof(msg), "(empty)");
    else str_append(msg, sizeof(msg), cell.display);
    set_status(wb, msg);
}

static void do_save(Workbook *wb, char *io_buf) {
    if (wb->editing) commit_edit(wb);
    char saved_path[VIBE_PATH_MAX];
    saved_path[0] = 0;
    long rc = save_workbook_csv(wb, io_buf, DEFAULT_CSV_PATH, true,
                                saved_path, sizeof(saved_path));
    if (rc >= 0) {
        str_copy_cap(wb->current_path, saved_path, sizeof(wb->current_path));
        char msg[96];
        msg[0] = 0;
        str_append(msg, sizeof(msg), "Saved ");
        str_append(msg, sizeof(msg), saved_path);
        str_append(msg, sizeof(msg), " (");
        str_append_u64(msg, sizeof(msg), (vu_u64)rc);
        str_append(msg, sizeof(msg), "B)");
        set_status(wb, msg);
        set_badge(wb, "SAVED");
    } else {
        char msg[96];
        msg[0] = 0;
        str_append(msg, sizeof(msg), "Save failed (err ");
        str_append_u64(msg, sizeof(msg), (vu_u64)(-rc));
        str_append(msg, sizeof(msg), ")");
        set_status(wb, msg);
        set_badge(wb, "ERR");
    }
}

static void do_load(Workbook *wb, char *io_buf) {
    if (wb->editing) wb->editing = 0;
    const char *path = wb->current_path[0] ? wb->current_path : DEFAULT_CSV_PATH;
    long rc = load_workbook_csv(wb, io_buf, path);
    if (rc < 0 && vu_strcmp(path, DEFAULT_CSV_PATH) != 0) {
        path = DEFAULT_CSV_PATH;
        rc = load_workbook_csv(wb, io_buf, path);
    }
    if (rc >= 0) {
        wb->sel_row = 0;
        wb->sel_col = 0;
        wb->row_scroll = 0;
        char msg[96];
        msg[0] = 0;
        str_append(msg, sizeof(msg), "Loaded ");
        str_append(msg, sizeof(msg), path);
        str_append(msg, sizeof(msg), " (");
        str_append_u64(msg, sizeof(msg), (vu_u64)rc);
        str_append(msg, sizeof(msg), "B)");
        set_status(wb, msg);
        set_badge(wb, "LOADED");
    } else {
        char msg[96];
        msg[0] = 0;
        str_append(msg, sizeof(msg), "No CSV at ");
        str_append(msg, sizeof(msg), path);
        str_append(msg, sizeof(msg), " (Ctrl+S to save first)");
        set_status(wb, msg);
        set_badge(wb, "NO FILE");
    }
}

/* ---- Grid Geometry Helpers ---- */

static inline int col_x(int col) {
    if (col == 0) return GRID_X + ROW_HDR_W;
    return GRID_X + ROW_HDR_W + COL_A_W + (col - 1) * COL_N_W;
}

static inline int col_w(int col) {
    return (col == 0) ? COL_A_W : COL_N_W;
}

static bool is_summary_label(const char *s) {
    if (!s || !s[0]) return false;
    return str_starts_ci(s, "TOTAL") ||
           str_starts_ci(s, "AVG") ||
           str_starts_ci(s, "AVERAGE") ||
           str_starts_ci(s, "MIN") ||
           str_starts_ci(s, "MAX") ||
           str_starts_ci(s, "COUNT") ||
           str_starts_ci(s, "SUM");
}

/* ---- Rendering: Live Bar Chart & Stats Dock ---- */

struct ChartBar {
    int row;
    vu_i64 val;
    char label[8];
};

static int collect_chart_bars(const Workbook *wb, int col, ChartBar *bars, int max_bars) {
    int n = 0;
    int start_r = (wb->cells[0][col].kind == CELL_NUM) ? 0 : 1;
    for (int r = start_r; r < ROWS && n < max_bars; ++r) {
        const Cell &lbl = wb->cells[r][0];
        const Cell &val = wb->cells[r][col];
        if (lbl.kind == CELL_TEXT && is_summary_label(lbl.raw)) {
            if (n > 0) break;
            continue;
        }
        if (val.kind == CELL_EMPTY && lbl.kind == CELL_EMPTY) {
            if (n > 0) break;
            continue;
        }
        if (val.kind == CELL_NUM) {
            bars[n].row = r;
            bars[n].val = val.value;
            if (lbl.kind == CELL_TEXT && lbl.raw[0]) {
                str_copy_cap(bars[n].label, lbl.raw, sizeof(bars[n].label));
            } else {
                bars[n].label[0] = 'R';
                bars[n].label[1] = 0;
                str_append_u64(bars[n].label, sizeof(bars[n].label), (vu_u64)(r + 1));
            }
            ++n;
        }
    }
    return n;
}

static void draw_chart_panel(Workbook *wb, int clicked, int mx, int my) {
    ag_panel(CHART_X, DOCK_Y, CHART_W, DOCK_H, AG_PANEL, AG_BORDER);

    /* Header title + clickable column tabs B..I */
    char hdr[40];
    hdr[0] = 0;
    str_append(hdr, sizeof(hdr), "CHART COL ");
    str_append_char(hdr, sizeof(hdr), (char)('A' + wb->chart_col));
    const Cell &chdr = wb->cells[0][wb->chart_col];
    if (chdr.kind == CELL_TEXT && chdr.raw[0]) {
        str_append(hdr, sizeof(hdr), " (");
        str_append(hdr, sizeof(hdr), chdr.raw);
        str_append(hdr, sizeof(hdr), ")");
    }
    ag_rect(CHART_X + 1, DOCK_Y + 1, CHART_W - 2, 16, AG_PANEL2);
    ag_rect(CHART_X + 1, DOCK_Y + 17, CHART_W - 2, 1, AG_BORDER);
    ag_rect(CHART_X + 5, DOCK_Y + 4, 3, 10, AG_ACCENT);
    ag_text_clip(CHART_X + 12, DOCK_Y + 6, 224, hdr, AG_TEXT);

    /* Column switcher buttons A..J */
    int tx = CHART_X + CHART_W - COLS * 18 - 4;
    for (int c = 0; c < COLS; ++c) {
        char cl[2] = {(char)('A' + c), 0};
        if (ag_button(tx, DOCK_Y + 2, 16, 14, cl, wb->chart_col == c, AG_ACCENT,
                      clicked, mx, my)) {
            wb->chart_col = c;
        }
        tx += 18;
    }

    /* Plot well */
    int px = CHART_X + 44;
    int py = DOCK_Y + 21;
    int pw = CHART_W - 50;
    int ph = 46;
    ag_panel(px, py, pw, ph, AG_WELL, AG_BORDER);

    ChartBar bars[10];
    int n = collect_chart_bars(wb, wb->chart_col, bars, 10);
    if (n == 0) {
        ag_text(px + 95, py + 19, "No numeric data in column", AG_MUTED);
        return;
    }

    vu_i64 vmax = 0;
    vu_i64 vmin = 0;
    for (int i = 0; i < n; ++i) {
        if (bars[i].val > vmax) vmax = bars[i].val;
        if (bars[i].val < vmin) vmin = bars[i].val;
    }
    if (vmax == vmin) vmax = vmin + 1000LL;

    /* Y-axis scale labels */
    char s_top[16], s_bot[16];
    fp_format_fit(vmax, s_top, sizeof(s_top), 6);
    fp_format_fit(vmin, s_bot, sizeof(s_bot), 6);
    ag_text_clip(CHART_X + 4, py + 1, 38, s_top, AG_MUTED);
    ag_text_clip(CHART_X + 4, py + ph - 8, 38, s_bot, AG_MUTED);

    /* Subtle horizontal gridlines */
    ag_rect(px + 1, py + ph / 2, pw - 2, 1, 0x161f30u);

    /* Zero baseline position */
    vu_i64 span = vmax - vmin;
    if (span <= 0) span = 1000LL;
    int plot_top = py + 3;
    int plot_h = ph - 6;
    int zero_y = plot_top + (int)(((vmax * (vu_i64)plot_h) + span / 2) / span);
    zero_y = ag_clamp(zero_y, plot_top, plot_top + plot_h);
    ag_rect(px + 1, zero_y, pw - 2, 1, AG_BORDER2);

    static const unsigned bar_palette[6] = {
        0x38bdf8u, 0x22c55eu, 0xa855f7u, 0x06b6d4u, 0xf59e0bu, 0x60a5fau
    };

    int slot_w = pw / n;
    int bar_w = ag_clamp(slot_w - 10, 10, 42);
    for (int i = 0; i < n; ++i) {
        int sx = px + i * slot_w;
        int bx = sx + (slot_w - bar_w) / 2;
        vu_i64 v = bars[i].val;
        int target_y = plot_top + (int)((((vmax - v) * (vu_i64)plot_h) + span / 2) / span);
        target_y = ag_clamp(target_y, plot_top, plot_top + plot_h);

        int by = ag_min(target_y, zero_y);
        int bh = ag_abs(zero_y - target_y);
        if (bh < 2 && v != 0) {
            bh = 2;
            if (v > 0 && by + bh > plot_top + plot_h) by = plot_top + plot_h - bh;
        }

        unsigned c_top = (v < 0) ? 0xf87171u : bar_palette[i % 6];
        unsigned c_bot = ag_blend(AG_WELL, c_top, 110);
        if (bh > 0) {
            ag_grad_v(bx, by, bar_w, bh, c_top, c_bot);
            ag_rect(bx, (v < 0) ? (by + bh - 1) : by, bar_w, 1, 0xffffffu);
        }

        if (wb->sel_row == bars[i].row) {
            ag_frame(bx - 1, ag_max(by - 1, py + 1), bar_w + 2,
                     ag_max(bh + 2, 4), 0xffffffu);
        }

        /* Clicking a bar selects that row in the grid */
        if (clicked && ag_hit(mx, my, sx, py, slot_w, ph + 12)) {
            if (wb->editing) commit_edit(wb);
            wb->sel_row = bars[i].row;
            wb->sel_col = wb->chart_col;
            ensure_sel_visible(wb);
        }

        /* Short numeric label on bar if tall enough, plus X label below */
        char vstr[12];
        fp_format_fit(v, vstr, sizeof(vstr), 5);
        int vw = ag_slen(vstr) * 6;
        int vx = bx + (bar_w - vw) / 2;
        if (bh >= 11) {
            ag_text_clip(ag_max(vx, px + 2), by + 2, bar_w + 4, vstr, 0x0b0f17u);
        }

        int lw = ag_min(ag_slen(bars[i].label) * 6, slot_w - 2);
        int lx = sx + (slot_w - lw) / 2;
        unsigned lcol = (wb->sel_row == bars[i].row) ? AG_ACCENT : AG_MUTED;
        ag_text_clip(ag_max(lx, px), py + ph + 3, slot_w - 2, bars[i].label, lcol);
    }
}

static void draw_stats_panel(const Workbook *wb) {
    ag_panel(STATS_X, DOCK_Y, STATS_W, DOCK_H, AG_PANEL, AG_BORDER);
    ag_rect(STATS_X + 1, DOCK_Y + 1, STATS_W - 2, 16, AG_PANEL2);
    ag_rect(STATS_X + 1, DOCK_Y + 17, STATS_W - 2, 1, AG_BORDER);
    ag_rect(STATS_X + 5, DOCK_Y + 4, 3, 10, AG_ACCENT2);

    char hdr[32];
    hdr[0] = 0;
    str_append(hdr, sizeof(hdr), "COL ");
    str_append_char(hdr, sizeof(hdr), (char)('A' + wb->chart_col));
    str_append(hdr, sizeof(hdr), " LIVE STATS");
    ag_text(STATS_X + 12, DOCK_Y + 6, hdr, AG_TEXT);

    /* Compute live stats from the plotted data rows of chart_col */
    ChartBar bars[32];
    int n = collect_chart_bars(wb, wb->chart_col, bars, 32);
    AggAcc acc = {0, 0, 0, 0};
    for (int i = 0; i < n; ++i) {
        agg_push(&acc, bars[i].val);
    }

    char s_sum[16], s_avg[16], s_min[16], s_max[16], s_cnt[12];
    if (acc.count > 0) {
        vu_i64 avg_v = 0;
        fp_div_count(acc.sum, acc.count, &avg_v);
        fp_format_fit(acc.sum, s_sum, sizeof(s_sum), 10);
        fp_format_fit(avg_v, s_avg, sizeof(s_avg), 10);
        fp_format_fit(acc.min_v, s_min, sizeof(s_min), 10);
        fp_format_fit(acc.max_v, s_max, sizeof(s_max), 10);
    } else {
        str_copy_cap(s_sum, "-", sizeof(s_sum));
        str_copy_cap(s_avg, "-", sizeof(s_avg));
        str_copy_cap(s_min, "-", sizeof(s_min));
        str_copy_cap(s_max, "-", sizeof(s_max));
    }
    ag_int_str(s_cnt, acc.count);

    int x0 = STATS_X + 8;
    int x1 = STATS_X + 106;
    int y = DOCK_Y + 23;

    ag_text(x0, y, "SUM:", AG_MUTED);
    ag_text_clip(x0 + 28, y, 66, s_sum, AG_OK);
    ag_text(x1, y, "CNT:", AG_MUTED);
    ag_text_clip(x1 + 28, y, 56, s_cnt, AG_ACCENT);

    y += 13;
    ag_text(x0, y, "AVG:", AG_MUTED);
    ag_text_clip(x0 + 28, y, 66, s_avg, AG_TEXT);
    ag_text(x1, y, "MIN:", AG_MUTED);
    ag_text_clip(x1 + 28, y, 56, s_min, AG_WARN);

    y += 13;
    ag_text(x0, y, "MAX:", AG_MUTED);
    ag_text_clip(x0 + 28, y, 66, s_max, 0x7dd3fcu);

    /* Selected cell inspector line at bottom of stats panel */
    y += 14;
    ag_rect(STATS_X + 6, y - 3, STATS_W - 12, 1, AG_BORDER);
    const Cell &sc = wb->cells[wb->sel_row][wb->sel_col];
    char addr[8];
    format_cell_addr(wb->sel_row, wb->sel_col, addr, sizeof(addr));
    const char *kind_s = "EMPTY";
    unsigned kcol = AG_MUTED;
    if (sc.kind == CELL_ERR) { kind_s = "ERROR"; kcol = AG_DANGER; }
    else if (sc.is_formula) { kind_s = "FORMULA"; kcol = AG_ACCENT2; }
    else if (sc.kind == CELL_NUM) { kind_s = "NUMBER"; kcol = AG_ACCENT; }
    else if (sc.kind == CELL_TEXT) { kind_s = "TEXT"; kcol = AG_TEXT; }

    ag_text(x0, y + 1, addr, AG_ACCENT);
    ag_text(x0 + 24, y + 1, kind_s, kcol);
    if (sc.kind == CELL_NUM || sc.kind == CELL_ERR) {
        ag_text_clip(STATS_X + 102, y + 1, 92, sc.display,
                     sc.kind == CELL_ERR ? AG_DANGER : AG_OK);
    }
}

/* ---- Main Frame Renderer & Immediate-Mode Click Dispatch ---- */

static bool render_and_handle_ui(Workbook *wb, char *io_buf, int clicked, int mx, int my) {
    bool keep_running = true;

    ag_clear(AG_BG);

    /* 1. Studio Top Bar (Y = 0..23) */
    ag_topbar("GridCraft", "Spreadsheet & Formula Studio", wb->badge_msg);

    /* 2. Action Toolbar (Y = 24..46) */
    ag_rect(0, 24, AG_W, 23, AG_PANEL);
    ag_rect(0, 46, AG_W, 1, AG_BORDER);

    if (ag_button(6, 27, 40, 17, "Save", 0, AG_OK, clicked, mx, my)) {
        do_save(wb, io_buf);
    }
    if (ag_button(50, 27, 40, 17, "Load", 0, AG_ACCENT, clicked, mx, my)) {
        do_load(wb, io_buf);
    }
    if (ag_button(94, 27, 44, 17, "Clear", 0, AG_WARN, clicked, mx, my)) {
        if (wb->editing) wb->editing = 0;
        set_cell_raw(wb, wb->sel_row, wb->sel_col, "");
        recalc_all(wb);
        set_badge(wb, "CLEAR");
        set_status(wb, "Cell cleared & workbook recalculated");
    }
    if (ag_button(142, 27, 48, 17, "Recalc", 0, AG_ACCENT2, clicked, mx, my)) {
        if (wb->editing) commit_edit(wb);
        else recalc_all(wb);
        set_badge(wb, "CALC");
        set_status(wb, "Workbook recalculated (all 10x32 cells)");
    }
    if (ag_button(194, 27, 42, 17, "Demo", 0, AG_ACCENT, clicked, mx, my)) {
        load_starter_workbook(wb);
        set_badge(wb, "DEMO");
        set_status(wb, "Loaded VibeOS Budget & Benchmark starter workbook");
    }

    /* Quick formula insert chips */
    if (ag_button(246, 27, 42, 17, "=SUM", 0, AG_ACCENT2, clicked, mx, my)) {
        str_copy_cap(wb->edit_buf, "=SUM(", sizeof(wb->edit_buf));
        wb->edit_len = 5;
        wb->editing = 1;
        set_badge(wb, "EDIT");
        set_status(wb, "Type range e.g. B2:B7) then press Enter");
    }
    if (ag_button(292, 27, 42, 17, "=AVG", 0, AG_ACCENT2, clicked, mx, my)) {
        str_copy_cap(wb->edit_buf, "=AVG(", sizeof(wb->edit_buf));
        wb->edit_len = 5;
        wb->editing = 1;
        set_badge(wb, "EDIT");
        set_status(wb, "Type range e.g. B2:B7) then press Enter");
    }
    if (ag_button(338, 27, 42, 17, "=MIN", 0, AG_ACCENT2, clicked, mx, my)) {
        str_copy_cap(wb->edit_buf, "=MIN(", sizeof(wb->edit_buf));
        wb->edit_len = 5;
        wb->editing = 1;
        set_badge(wb, "EDIT");
        set_status(wb, "Type range e.g. B2:B7) then press Enter");
    }
    if (ag_button(384, 27, 42, 17, "=MAX", 0, AG_ACCENT2, clicked, mx, my)) {
        str_copy_cap(wb->edit_buf, "=MAX(", sizeof(wb->edit_buf));
        wb->edit_len = 5;
        wb->editing = 1;
        set_badge(wb, "EDIT");
        set_status(wb, "Type range e.g. B2:B7) then press Enter");
    }

    /* Row scroll quick buttons + Quit */
    char rrange[16];
    rrange[0] = 'R'; rrange[1] = 0;
    str_append_u64(rrange, sizeof(rrange), (vu_u64)(wb->row_scroll + 1));
    str_append_char(rrange, sizeof(rrange), '-');
    str_append_u64(rrange, sizeof(rrange), (vu_u64)(wb->row_scroll + VIS_ROWS));
    ag_text(448, 32, rrange, AG_MUTED);

    if (ag_button(504, 27, 22, 17, "^", 0, AG_ACCENT, clicked, mx, my)) {
        wb->row_scroll = ag_clamp(wb->row_scroll - 4, 0, ROWS - VIS_ROWS);
    }
    if (ag_button(530, 27, 22, 17, "v", 0, AG_ACCENT, clicked, mx, my)) {
        wb->row_scroll = ag_clamp(wb->row_scroll + 4, 0, ROWS - VIS_ROWS);
    }
    if (ag_button(594, 27, 40, 17, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        keep_running = false;
    }

    /* 3. Formula Bar (Y = 47..70) */
    ag_rect(0, 47, AG_W, 24, AG_PANEL2);
    ag_rect(0, 70, AG_W, 1, AG_BORDER);

    char addr[8];
    format_cell_addr(wb->sel_row, wb->sel_col, addr, sizeof(addr));
    ag_panel(6, 50, 38, 18, AG_WELL, AG_ACCENT);
    int aw = ag_slen(addr) * 6;
    ag_text(6 + (38 - aw) / 2, 56, addr, AG_ACCENT);

    const Cell &sel = wb->cells[wb->sel_row][wb->sel_col];
    bool is_fx = wb->editing ? (wb->edit_buf[0] == '=') : (sel.is_formula != 0);
    ag_panel(48, 50, 22, 18, AG_WELL, is_fx ? AG_ACCENT2 : AG_BORDER);
    ag_text(53, 56, "fx", is_fx ? AG_ACCENT2 : AG_MUTED);

    /* Formula edit well */
    int fx_x = 74, fx_y = 50, fx_w = 424, fx_h = 18;
    ag_panel(fx_x, fx_y, fx_w, fx_h, AG_WELL, wb->editing ? AG_WARN : AG_BORDER2);
    if (clicked && ag_hit(mx, my, fx_x, fx_y, fx_w, fx_h)) {
        if (!wb->editing) begin_edit_existing(wb);
    }

    const char *bar_txt = wb->editing ? wb->edit_buf : sel.raw;
    if (bar_txt[0]) {
        ag_text_clip(fx_x + 5, fx_y + 6, fx_w - 14, bar_txt,
                     wb->editing ? 0xffffffu : AG_TEXT);
    } else if (!wb->editing) {
        ag_text_clip(fx_x + 5, fx_y + 6, fx_w - 14,
                     "Click here or press Enter to edit cell...", AG_MUTED);
    }

    /* Blinking edit caret */
    if (wb->editing) {
        long ms = vibe_clock_ms();
        if (((ms / 380L) & 1L) == 0L) {
            int cx = fx_x + 5 + wb->edit_len * 6;
            if (cx < fx_x + fx_w - 4) {
                ag_rect(cx, fx_y + 3, 2, 12, AG_WARN);
            }
        }
    }

    /* Commit / Edit toggle button + Computed value readout */
    if (ag_button(502, 50, 34, 18, wb->editing ? "OK" : "Edit",
                  wb->editing, wb->editing ? AG_OK : AG_ACCENT, clicked, mx, my)) {
        if (wb->editing) commit_edit(wb);
        else begin_edit_existing(wb);
    }

    ag_panel(540, 50, 94, 18, AG_WELL, AG_BORDER);
    if (sel.kind == CELL_NUM) {
        ag_text_clip(545, 56, 84, sel.display, AG_OK);
    } else if (sel.kind == CELL_ERR) {
        ag_text_clip(545, 56, 84, sel.display, AG_DANGER);
    } else if (sel.kind == CELL_TEXT) {
        ag_text_clip(545, 56, 84, sel.display, AG_MUTED);
    } else {
        ag_text(545, 56, "(empty)", AG_MUTED);
    }

    /* 4. Spreadsheet Grid Viewport (Y = 72..256) */
    int total_grid_w = ROW_HDR_W + COL_A_W + (COLS - 1) * COL_N_W; /* 614 */
    ag_panel(GRID_X, GRID_Y, total_grid_w, COL_HDR_H + GRID_DATA_H, AG_WELL, AG_BORDER);

    /* Top-left corner header cell */
    ag_panel(GRID_X, GRID_Y, ROW_HDR_W, COL_HDR_H, AG_PANEL2, AG_BORDER);
    ag_text(GRID_X + 6, GRID_Y + 5, "#", AG_MUTED);

    /* Column headers A..J */
    for (int c = 0; c < COLS; ++c) {
        int cx = col_x(c);
        int cw = col_w(c);
        bool is_sel_c = (c == wb->sel_col);
        bool is_chart_c = (c == wb->chart_col);
        unsigned bg = is_sel_c ? ag_blend(AG_PANEL2, AG_ACCENT, 70) : AG_PANEL2;
        ag_panel(cx, GRID_Y, cw, COL_HDR_H, bg, AG_BORDER);
        if (is_chart_c) ag_rect(cx + 1, GRID_Y + 1, cw - 2, 2, AG_ACCENT2);
        char cl[2] = {(char)('A' + c), 0};
        ag_text(cx + (cw - 5) / 2, GRID_Y + 5, cl, is_sel_c ? 0xffffffu : AG_TEXT);

        if (clicked && ag_hit(mx, my, cx, GRID_Y, cw, COL_HDR_H)) {
            if (wb->editing) commit_edit(wb);
            wb->sel_col = c;
            wb->chart_col = c;
        }
    }

    /* Visible data rows */
    for (int vr = 0; vr < VIS_ROWS; ++vr) {
        int r = wb->row_scroll + vr;
        int ry = GRID_DATA_Y + vr * ROW_H;
        bool is_sel_r = (r == wb->sel_row);
        bool is_hdr_row = (r == 0 && wb->cells[0][0].kind == CELL_TEXT);
        bool is_sum_row = (wb->cells[r][0].kind == CELL_TEXT &&
                           is_summary_label(wb->cells[r][0].raw));

        /* Row number header */
        unsigned rbg = is_sel_r ? ag_blend(AG_PANEL2, AG_ACCENT, 70) : AG_PANEL2;
        ag_panel(GRID_X, ry, ROW_HDR_W, ROW_H, rbg, AG_BORDER);
        char rnum[8];
        ag_int_str(rnum, r + 1);
        int rw = ag_slen(rnum) * 6;
        ag_text(GRID_X + ROW_HDR_W - rw - 3, ry + 4, rnum,
                is_sel_r ? 0xffffffu : AG_MUTED);

        /* Cells across A..J */
        for (int c = 0; c < COLS; ++c) {
            int cx = col_x(c);
            int cw = col_w(c);
            const Cell &cell = wb->cells[r][c];
            bool selected = (r == wb->sel_row && c == wb->sel_col);

            unsigned bg;
            if (selected) {
                bg = ag_blend(AG_WELL, wb->editing ? AG_WARN : AG_ACCENT, 55);
            } else if (cell.kind == CELL_ERR) {
                bg = 0x261218u;
            } else if (is_hdr_row) {
                bg = 0x172133u;
            } else if (is_sum_row) {
                bg = 0x131d2eu;
            } else {
                bg = (vr & 1) ? 0x0e1420u : 0x0b0f17u;
            }

            ag_rect(cx, ry, cw, ROW_H, bg);
            ag_rect(cx + cw - 1, ry, 1, ROW_H, 0x1b2538u);
            ag_rect(cx, ry + ROW_H - 1, cw, 1, is_sum_row ? 0x273652u : 0x172030u);

            /* Formula indicator dot */
            if (cell.is_formula) {
                ag_rect(cx + 2, ry + 2, 2, 2, AG_ACCENT2);
            }

            /* Cell content */
            int max_chars = (cw - 6) / 6;
            if (cell.kind == CELL_NUM) {
                char num_s[24];
                fp_format_fit(cell.value, num_s, sizeof(num_s), max_chars);
                int tw = ag_slen(num_s) * 6;
                int tx = cx + cw - tw - 3;
                if (tx < cx + 3) tx = cx + 3;
                unsigned fg = 0xd8ecffu;
                if (cell.value < 0) fg = 0xfda4afu;
                else if (is_sum_row) fg = 0x86efacu;
                else if (cell.is_formula) fg = 0x7dd3fcu;
                ag_text_clip(tx, ry + 4, cw - 5, num_s, fg);
            } else if (cell.kind == CELL_ERR) {
                ag_text_clip(cx + 3, ry + 4, cw - 5, cell.display, AG_DANGER);
            } else if (cell.kind == CELL_TEXT) {
                unsigned fg = is_hdr_row ? AG_ACCENT : (is_sum_row ? 0xfde68au : AG_TEXT);
                ag_text_clip(cx + 3, ry + 4, cw - 5, cell.display, fg);
            }

            if (selected) {
                unsigned bcol = wb->editing ? AG_WARN : AG_ACCENT;
                ag_frame(cx, ry, cw, ROW_H, bcol);
                ag_frame(cx + 1, ry + 1, cw - 2, ROW_H - 2, ag_blend(bg, bcol, 160));
            }

            if (clicked && ag_hit(mx, my, cx, ry, cw, ROW_H)) {
                if (selected) {
                    if (!wb->editing) begin_edit_existing(wb);
                } else {
                    if (wb->editing) commit_edit(wb);
                    wb->sel_row = r;
                    wb->sel_col = c;
                    ensure_sel_visible(wb);
                }
            }
        }
    }

    /* Vertical Scrollbar (X = 620..635, Y = 72..256) */
    int sb_y = GRID_Y;
    int sb_h = COL_HDR_H + GRID_DATA_H;
    ag_panel(SCROLL_X, sb_y, SCROLL_W, sb_h, AG_PANEL, AG_BORDER);
    int track_y = sb_y + 16;
    int track_h = sb_h - 32;
    ag_rect(SCROLL_X + 2, track_y, SCROLL_W - 4, track_h, AG_WELL);

    if (ag_button(SCROLL_X, sb_y, SCROLL_W, 16, "^", 0, AG_ACCENT, clicked, mx, my)) {
        wb->row_scroll = ag_clamp(wb->row_scroll - 1, 0, ROWS - VIS_ROWS);
    }
    if (ag_button(SCROLL_X, sb_y + sb_h - 16, SCROLL_W, 16, "v", 0, AG_ACCENT,
                  clicked, mx, my)) {
        wb->row_scroll = ag_clamp(wb->row_scroll + 1, 0, ROWS - VIS_ROWS);
    }

    int thumb_h = ag_max((track_h * VIS_ROWS) / ROWS, 18);
    int max_scroll = ROWS - VIS_ROWS;
    int thumb_y = track_y + ((track_h - thumb_h) * wb->row_scroll) / ag_max(max_scroll, 1);
    ag_panel(SCROLL_X + 2, thumb_y, SCROLL_W - 4, thumb_h,
             ag_blend(AG_PANEL2, AG_ACCENT, 110), AG_ACCENT);

    if (clicked && ag_hit(mx, my, SCROLL_X, track_y, SCROLL_W, track_h)) {
        int rel = ag_clamp(my - track_y - thumb_h / 2, 0, ag_max(track_h - thumb_h, 1));
        wb->row_scroll = ag_clamp((rel * max_scroll) / ag_max(track_h - thumb_h, 1),
                                  0, max_scroll);
    }

    /* 5. Bottom Analytics Dock: Live Bar Chart + Live Column Stats (Y = 259..339) */
    draw_chart_panel(wb, clicked, mx, my);
    draw_stats_panel(wb);

    /* 6. Status Bar (Y = 342..359) */
    char right_s[32];
    right_s[0] = 0;
    str_append(right_s, sizeof(right_s), addr);
    str_append(right_s, sizeof(right_s), " | ");
    str_append(right_s, sizeof(right_s), wb->editing ? "EDIT" : "NAV");
    str_append(right_s, sizeof(right_s), " | 10x32");
    ag_statusbar(wb->status_msg, right_s);

    return keep_running;
}

/* ---- Keyboard Input Dispatch ---- */

static bool handle_key(Workbook *wb, char *io_buf, int k) {
    if (k < 0 || k == 27) return false; /* Esc or canvas stopped */

    /* Ctrl+S (ASCII 19) saves CSV in any mode */
    if (k == 19) {
        do_save(wb, io_buf);
        return true;
    }

    if (wb->editing) {
        if (k == '\n' || k == '\r') {
            commit_edit(wb);
            return true;
        }
        if (k == '\t') {
            commit_edit(wb);
            wb->sel_col += 1;
            if (wb->sel_col >= COLS) {
                wb->sel_col = 0;
                if (wb->sel_row + 1 < ROWS) wb->sel_row += 1;
            }
            ensure_sel_visible(wb);
            return true;
        }
        if (k == '\b' || k == 127) {
            if (wb->edit_len > 0) {
                wb->edit_buf[--wb->edit_len] = 0;
            }
            return true;
        }
        if (k >= 32 && k <= 126) {
            if (wb->edit_len < CELL_TEXT_MAX) {
                wb->edit_buf[wb->edit_len++] = (char)k;
                wb->edit_buf[wb->edit_len] = 0;
            }
            return true;
        }
        return true;
    }

    /* Navigate Mode */
    if (k == 'w' || k == 'W') {
        if (wb->sel_row > 0) wb->sel_row -= 1;
        ensure_sel_visible(wb);
        return true;
    }
    if (k == 's' || k == 'S') {
        if (wb->sel_row + 1 < ROWS) wb->sel_row += 1;
        ensure_sel_visible(wb);
        return true;
    }
    if (k == 'a' || k == 'A') {
        if (wb->sel_col > 0) wb->sel_col -= 1;
        ensure_sel_visible(wb);
        return true;
    }
    if (k == 'd' || k == 'D') {
        if (wb->sel_col + 1 < COLS) wb->sel_col += 1;
        ensure_sel_visible(wb);
        return true;
    }
    if (k == 'o' || k == 'O') {
        do_load(wb, io_buf);
        return true;
    }
    if (k == '\t') {
        wb->sel_col += 1;
        if (wb->sel_col >= COLS) {
            wb->sel_col = 0;
            if (wb->sel_row + 1 < ROWS) wb->sel_row += 1;
        }
        ensure_sel_visible(wb);
        return true;
    }
    if (k == '\n' || k == '\r') {
        begin_edit_existing(wb);
        return true;
    }
    if (k == '\b' || k == 127) {
        set_cell_raw(wb, wb->sel_row, wb->sel_col, "");
        recalc_all(wb);
        set_badge(wb, "CLEAR");
        set_status(wb, "Cleared selected cell");
        return true;
    }
    if (k >= 32 && k <= 126) {
        begin_edit_with_char(wb, (char)k);
        return true;
    }
    return true;
}

/* ---- CLI Help & Self-Test ---- */

static void print_usage() {
    vibe_print(
        "GridCraft - Native VibeOS Spreadsheet & Formula Studio (640x360)\n"
        "Usage: gridcraft [OPTIONS] [FILE.csv]\n"
        "\n"
        "Options:\n"
        "  --help, -h     Show this usage information\n"
        "  --self-test    Evaluate starter formulas, save /home/user/gridcraft-test.csv\n"
        "\n"
        "Formulas: + - * / ( ), cell refs A1..J32, =SUM, =AVG, =MIN, =MAX, =COUNT\n"
        "Controls: Click cell | WASD/Tab nav | Enter edit/commit | Ctrl+S save | O load | Esc quit\n"
    );
}

static bool expect_num(const Workbook *wb, int r, int c, vu_i64 expected, const char *label) {
    const Cell &cell = wb->cells[r][c];
    if (cell.kind != CELL_NUM || cell.value != expected) {
        vibe_print("gridcraft: FAIL ");
        vibe_print(label);
        vibe_print(" got ");
        if (cell.kind == CELL_NUM) vu_print_i64(cell.value);
        else vibe_print(cell.display[0] ? cell.display : "(empty)");
        vibe_print(" expected ");
        vu_print_i64(expected);
        vibe_print("\n");
        return false;
    }
    return true;
}

static bool expect_err(const Workbook *wb, int r, int c, CellErr expected, const char *label) {
    const Cell &cell = wb->cells[r][c];
    if (cell.kind != CELL_ERR || cell.err != expected) {
        vibe_print("gridcraft: FAIL ");
        vibe_print(label);
        vibe_print(" expected error ");
        vibe_print(err_string(expected));
        vibe_print("\n");
        return false;
    }
    return true;
}

static int run_self_test() {
    Workbook *wb = static_cast<Workbook *>(vibe_alloc((unsigned)sizeof(Workbook)));
    char *io_buf = static_cast<char *>(vibe_alloc(CSV_BUF_CAP));
    if (!wb || !io_buf) {
        vibe_print("gridcraft: out of memory\n");
        return 1;
    }

    load_starter_workbook(wb);

    bool ok = true;
    /* Verify arithmetic (+, -, *, /, parentheses) */
    ok = ok && expect_num(wb, 1, 3, 64000LL, "D2 =B2-C2");
    ok = ok && expect_num(wb, 5, 3, -30000LL, "D6 =B6-C6");
    ok = ok && expect_num(wb, 1, 4, 87500LL, "E2 =C2*100/B2");
    ok = ok && expect_num(wb, 1, 6, 90000LL, "G2 =F2*1.5");
    ok = ok && expect_num(wb, 1, 8, 75000LL, "I2 =G2/H2");
    ok = ok && expect_num(wb, 17, 1, 88333LL, "B18 =(B15+B16+B17)/3");

    /* Verify =SUM, =AVG, =MIN, =MAX, =COUNT */
    ok = ok && expect_num(wb, 7, 1, 3808000LL, "B8 =SUM(B2:B7)");
    ok = ok && expect_num(wb, 7, 2, 3258000LL, "C8 =SUM(C2:C7)");
    ok = ok && expect_num(wb, 7, 3, 550000LL, "D8 =SUM(D2:D7)");
    ok = ok && expect_num(wb, 7, 6, 489800LL, "G8 =SUM(G2:G7)");
    ok = ok && expect_num(wb, 8, 1, 634667LL, "B9 =AVG(B2:B7)");
    ok = ok && expect_num(wb, 8, 2, 543000LL, "C9 =AVG(C2:C7)");
    ok = ok && expect_num(wb, 8, 5, 57500LL, "F9 =AVG(F2:F7)");
    ok = ok && expect_num(wb, 9, 1, 480000LL, "B10 =MIN(B2:B7)");
    ok = ok && expect_num(wb, 9, 3, -30000LL, "D10 =MIN(D2:D7)");
    ok = ok && expect_num(wb, 10, 1, 896000LL, "B11 =MAX(B2:B7)");
    ok = ok && expect_num(wb, 10, 3, 186000LL, "D11 =MAX(D2:D7)");
    ok = ok && expect_num(wb, 11, 1, 6000LL, "B12 =COUNT(B2:B7)");
    if (!ok) return 1;

    /* Verify cycle detection & divide-by-zero handling */
    set_cell_raw(wb, 29, 0, "=A30+1");
    set_cell_raw(wb, 29, 1, "=C30+2");
    set_cell_raw(wb, 29, 2, "=B30*3");
    set_cell_raw(wb, 29, 3, "=10/0");
    recalc_all(wb);
    ok = ok && expect_err(wb, 29, 0, ERR_CYCLE, "A30 self-cycle");
    ok = ok && expect_err(wb, 29, 1, ERR_CYCLE, "B30 mutual-cycle");
    ok = ok && expect_err(wb, 29, 2, ERR_CYCLE, "C30 mutual-cycle");
    ok = ok && expect_err(wb, 29, 3, ERR_DIV0, "D30 div0");
    set_cell_raw(wb, 29, 0, "");
    set_cell_raw(wb, 29, 1, "");
    set_cell_raw(wb, 29, 2, "");
    set_cell_raw(wb, 29, 3, "");
    recalc_all(wb);
    if (!ok) return 1;

    /* Verify CSV serialization & reload round-trip */
    unsigned csv_len = serialize_csv(wb, io_buf, CSV_BUF_CAP);
    if (csv_len == 0) {
        vibe_print("gridcraft: FAIL empty csv\n");
        return 1;
    }
    parse_csv(wb, io_buf, csv_len);
    ok = ok && expect_num(wb, 7, 1, 3808000LL, "CSV roundtrip B8");
    ok = ok && expect_num(wb, 8, 2, 543000LL, "CSV roundtrip C9");
    ok = ok && expect_num(wb, 9, 3, -30000LL, "CSV roundtrip D10");
    ok = ok && expect_num(wb, 10, 1, 896000LL, "CSV roundtrip B11");
    ok = ok && expect_num(wb, 11, 1, 6000LL, "CSV roundtrip B12");
    if (!ok) return 1;

    /* Save starter workbook CSV to /home/user/gridcraft-test.csv */
    long rc = vibe_save_file(SELFTEST_CSV_PATH, io_buf, csv_len);
    if (rc < 0) {
        if (rc == -VIBE_EEXIST && vibe_file_size(SELFTEST_CSV_PATH) > 0) {
            /* File already created by a prior self-test run */
        } else {
            vibe_print("gridcraft: FAIL save ");
            vibe_print(SELFTEST_CSV_PATH);
            vibe_print("\n");
            return 1;
        }
    }

    vibe_print("gridcraft: OK\n");
    return 0;
}

} /* namespace */

extern "C" int main(int argc, char **argv) {
    const char *load_path = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("gridcraft: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_usage();
            return 1;
        }
        load_path = argv[i];
    }

    Workbook *wb = static_cast<Workbook *>(vibe_alloc((unsigned)sizeof(Workbook)));
    char *io_buf = static_cast<char *>(vibe_alloc(CSV_BUF_CAP));
    if (!wb || !io_buf) {
        vibe_print("gridcraft: out of memory\n");
        return 1;
    }

    str_copy_cap(wb->current_path, DEFAULT_CSV_PATH, sizeof(wb->current_path));
    load_starter_workbook(wb);
    set_badge(wb, "READY");
    set_status(wb, "Click cell or WASD/Tab | Enter:Edit | Ctrl+S:Save | O:Load | Esc:Quit");

    if (load_path) {
        str_copy_cap(wb->current_path, load_path, sizeof(wb->current_path));
        long rc = load_workbook_csv(wb, io_buf, load_path);
        if (rc >= 0) {
            wb->sel_row = 0;
            wb->sel_col = 0;
            wb->row_scroll = 0;
            char msg[96];
            msg[0] = 0;
            str_append(msg, sizeof(msg), "Loaded ");
            str_append(msg, sizeof(msg), load_path);
            set_status(wb, msg);
            set_badge(wb, "LOADED");
        } else {
            load_starter_workbook(wb);
            char msg[96];
            msg[0] = 0;
            str_append(msg, sizeof(msg), "Could not read ");
            str_append(msg, sizeof(msg), load_path);
            str_append(msg, sizeof(msg), " (loaded starter)");
            set_status(wb, msg);
            set_badge(wb, "DEMO");
        }
    }

    if (ag_init() < 0) {
        vibe_print("gridcraft: unable to open 640x360 canvas\n");
        return 1;
    }

    bool running = true;
    while (running) {
        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) {
                running = false;
                break;
            }
            if (k == 0) break;
            if (!handle_key(wb, io_buf, (int)k)) {
                running = false;
                break;
            }
        }
        if (!running) break;

        /* Check pointer click event */
        long clk = vibe_click();
        if (clk < 0) break;
        int clicked = 0, mx = 0, my = 0;
        if (clk > 0) {
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            clicked = 1;
        }

        if (!render_and_handle_ui(wb, io_buf, clicked, mx, my)) {
            break;
        }

        /* Re-render immediately after a click so updated state paints with zero lag */
        if (clicked) {
            if (!render_and_handle_ui(wb, io_buf, 0, mx, my)) {
                break;
            }
        }

        if (ag_present() < 0) break;
        vibe_sleep(16);
    }

    return 0;
}
