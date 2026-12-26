/* VibeDB -- Interactive Relational Database & SQL Query Studio (640x360)
 * Native x86-64 ELF64 freestanding C99 graphical application for VibeOS.
 *
 * Features:
 *   - 2 preloaded multi-column datasets switchable via tabs:
 *       1) VibeOS Apps Registry (Name, Category, SizeKB, Rating, Year)
 *       2) City Telemetry       (City, Region, PopK, TempC, Score)
 *     plus Custom CSV/VDB tab loading argv[1] or /home/user/sheet.csv
 *   - Real SQL-like Query Engine:
 *       SELECT <* | col1, col2, ...>
 *       [FROM <table_name>]
 *       [WHERE <col> <op> <val> [AND|OR <col> <op> <val> ...]]
 *       [ORDER BY <col> [ASC|DESC]]
 *       [LIMIT <N>]
 *     with operators: =, ==, !=, <>, >, <, >=, <=, LIKE, CONTAINS
 *   - Editable SQL Query Bar + 6 table-aware one-click Preset Query buttons
 *   - 5 Live Aggregate Cards: COUNT, SUM, AVG, MIN, MAX on active numeric column
 *   - Live Split Results View:
 *       Left:  Scrollable color-coded relational grid with clickable column sort
 *       Right: Live horizontal Bar Chart with AVG reference line & click-to-select
 *   - Full CRUD & Persistence: Add Row (+) modal, Delete Row (-), Load CSV/VDB,
 *     Export filtered CSV (/home/user/query.csv), Export VDB (/home/user/vibedb.vdb),
 *     Export studio BMP (/home/user/vibedb.bmp)
 *   - CLI modes: --help, --self-test (real WHERE + ORDER BY DESC + SUM/AVG tests,
 *     CSV/VDB roundtrip, saves /home/user/vibedb-test.csv & /home/user/vibedb-test.bmp)
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * 1. Constants, Layout Geometry & Data Structures
 * ========================================================================= */

#define MAX_TABLES       3
#define MAX_COLS         8
#define MAX_ROWS         128
#define MAX_COL_NAME     16
#define MAX_CELL_TEXT    28
#define MAX_TABLE_NAME   16
#define SQL_MAX          112
#define MAX_PREDS        4
#define PRESET_COUNT     6
#define IO_BUF_CAP       65536u
#define FP_SCALE         1000LL
#define FP_MAX_WHOLE     9000000000000LL

/* Layout coordinates (640x360) */
#define TAB_Y            27
#define TAB_H            17

#define SQL_Y            49
#define SQL_H            19
#define SQL_BOX_X        40
#define SQL_BOX_W        510

#define PRESET_Y         71
#define PRESET_H         17

#define AGG_Y            91
#define AGG_H            30

#define SPLIT_Y          124
#define SPLIT_H          216

#define GRID_X           6
#define GRID_W           394
#define GRID_HDR_Y       141
#define GRID_HDR_H       17
#define GRID_DATA_Y      158
#define GRID_ROW_H       16
#define GRID_VIS_ROWS    11
#define GRID_ROWNO_W     20
#define GRID_SB_W        14
#define GRID_SB_X        (GRID_X + GRID_W - GRID_SB_W)

#define CHART_X          404
#define CHART_W          230
#define CHART_WELL_X     408
#define CHART_WELL_Y     144
#define CHART_WELL_W     222
#define CHART_WELL_H     177
#define CHART_MAX_BARS   10
#define CHART_BAR_STEP   17

#define MODAL_X          108
#define MODAL_Y          46
#define MODAL_W          424
#define MODAL_H          266

enum ColType {
    COL_TEXT = 0,
    COL_NUM  = 1
};

enum WhereOp {
    OP_EQ       = 0,
    OP_NE       = 1,
    OP_GT       = 2,
    OP_LT       = 3,
    OP_GE       = 4,
    OP_LE       = 5,
    OP_CONTAINS = 6
};

enum FocusMode {
    FOCUS_NONE  = 0,
    FOCUS_SQL   = 1,
    FOCUS_MODAL = 2
};

typedef struct {
    char text[MAX_CELL_TEXT];
    vu_i64 num;
    vu_u8 is_num;
} Cell;

typedef struct {
    char name[MAX_TABLE_NAME];
    char title[32];
    int ncols;
    int nrows;
    char col_names[MAX_COLS][MAX_COL_NAME];
    vu_u8 col_types[MAX_COLS];
    Cell rows[MAX_ROWS][MAX_COLS];
    int loaded;
} Table;

typedef struct {
    int col;
    int op;
    int comb_or; /* 0 = AND with previous, 1 = OR with previous */
    char val_str[MAX_CELL_TEXT];
    vu_i64 val_num;
    int val_is_num;
} WherePred;

typedef struct {
    int ok;
    char err_msg[80];
    int target_table; /* -1 = active tab, 0..2 = explicit FROM */
    int proj_count;
    int proj_cols[MAX_COLS];
    int pred_count;
    WherePred preds[MAX_PREDS];
    int has_order;
    int order_col;
    int order_desc;
    int has_limit;
    int limit_n;
    /* Execution results */
    int res_count;
    int res_rows[MAX_ROWS];
    /* Aggregates on active numeric column */
    int agg_col;
    int agg_count;
    vu_i64 agg_sum;
    vu_i64 agg_avg;
    vu_i64 agg_min;
    vu_i64 agg_max;
} QueryResult;

typedef struct {
    const char *label;
    const char *sql;
} PresetDef;

typedef struct {
    Table tables[MAX_TABLES];
    int active_tab;
    int active_metric[MAX_TABLES];
    char sql_buf[SQL_MAX];
    int sql_len;
    QueryResult qr;
    int sel_res_row;
    int row_scroll;
    int focus;
    /* Add Row modal state */
    char modal_fields[MAX_COLS][MAX_CELL_TEXT];
    int modal_lens[MAX_COLS];
    int modal_active_field;
    char modal_err[64];
    /* Dynamic CSV presets */
    char csv_preset_sql[PRESET_COUNT][SQL_MAX];
    /* Paths & status */
    char custom_path[VIBE_PATH_MAX];
    char status[96];
    char badge[20];
    int quit;
} AppState;

/* =========================================================================
 * 2. String, Fixed-Point & Formatting Helpers (Zero libc)
 * ========================================================================= */

static int ch_is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int ch_is_digit(char c) {
    return c >= '0' && c <= '9';
}

static int ch_is_ident(char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
           (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
}

static void s_copy(char *dst, int cap, const char *src) {
    if (cap <= 0) return;
    int i = 0;
    while (src && src[i] && i < cap - 1) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = 0;
}

static void s_cat(char *dst, int cap, const char *src) {
    if (cap <= 0 || !src) return;
    int n = 0;
    while (n < cap - 1 && dst[n]) ++n;
    int i = 0;
    while (src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void s_cat_ch(char *dst, int cap, char c) {
    if (cap <= 1) return;
    int n = 0;
    while (n < cap - 1 && dst[n]) ++n;
    if (n < cap - 1) {
        dst[n++] = c;
        dst[n] = 0;
    }
}

static void s_cat_i64(char *dst, int cap, vu_i64 v) {
    char tmp[24];
    int n = 0;
    vu_u64 u;
    if (v < 0) {
        s_cat_ch(dst, cap, '-');
        u = (vu_u64)(-(v + 1LL)) + 1ULL;
    } else {
        u = (vu_u64)v;
    }
    do {
        tmp[n++] = (char)('0' + (u % 10ULL));
        u /= 10ULL;
    } while (u != 0ULL && n < 24);
    while (n > 0) s_cat_ch(dst, cap, tmp[--n]);
}

static int s_contains_ci(const char *hay, const char *needle) {
    if (!needle || !needle[0]) return 1;
    if (!hay) return 0;
    for (int i = 0; hay[i]; ++i) {
        int j = 0;
        while (needle[j] && hay[i + j] &&
               vu_tolower(hay[i + j]) == vu_tolower(needle[j])) {
            ++j;
        }
        if (!needle[j]) return 1;
    }
    return 0;
}

static void set_status(AppState *st, const char *msg) {
    s_copy(st->status, (int)sizeof(st->status), msg);
}

static void set_badge(AppState *st, const char *msg) {
    s_copy(st->badge, (int)sizeof(st->badge), msg);
}

/* Parse decimal string into fixed-point x1000 */
static int fp_parse(const char *s, vu_i64 *out) {
    if (!s) return 0;
    while (*s && ch_is_space(*s)) ++s;
    if (!*s) return 0;

    int neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    else if (*s == '+') { ++s; }

    vu_i64 whole = 0;
    int saw_digit = 0;
    while (ch_is_digit(*s)) {
        saw_digit = 1;
        if (whole > FP_MAX_WHOLE / 10LL) return 0;
        whole = whole * 10LL + (vu_i64)(*s - '0');
        ++s;
    }

    vu_i64 frac = 0;
    int frac_digits = 0;
    int round_up = 0;
    if (*s == '.') {
        ++s;
        while (ch_is_digit(*s)) {
            saw_digit = 1;
            if (frac_digits < 3) {
                frac = frac * 10LL + (vu_i64)(*s - '0');
                ++frac_digits;
            } else if (frac_digits == 3) {
                if (*s >= '5') round_up = 1;
                ++frac_digits;
            }
            ++s;
        }
    }

    while (*s && ch_is_space(*s)) ++s;
    if (*s != 0 || !saw_digit) return 0;

    while (frac_digits < 3) {
        frac *= 10LL;
        ++frac_digits;
    }
    if (round_up) {
        frac += 1LL;
        if (frac >= FP_SCALE) {
            frac -= FP_SCALE;
            whole += 1LL;
        }
    }

    vu_i64 res = whole * FP_SCALE + frac;
    *out = neg ? -res : res;
    return 1;
}

static vu_i64 fp_div_int_round(vu_i64 sum, int count) {
    if (count <= 0) return 0;
    if (sum >= 0) return (sum + (vu_i64)(count / 2)) / (vu_i64)count;
    return -(((-sum) + (vu_i64)(count / 2)) / (vu_i64)count);
}

/* Format fixed-point x1000 cleanly with up to max_dec (0..3) decimals */
static void fp_format(vu_i64 v, char *out, int cap, int max_dec) {
    if (cap <= 0) return;
    out[0] = 0;
    if (max_dec < 0) max_dec = 0;
    if (max_dec > 3) max_dec = 3;

    int neg = 0;
    vu_u64 av;
    if (v < 0) {
        neg = 1;
        av = (vu_u64)(-(v + 1LL)) + 1ULL;
    } else {
        av = (vu_u64)v;
    }

    /* Round to requested decimal precision */
    if (max_dec == 0) av = ((av + 500ULL) / 1000ULL) * 1000ULL;
    else if (max_dec == 1) av = ((av + 50ULL) / 100ULL) * 100ULL;
    else if (max_dec == 2) av = ((av + 5ULL) / 10ULL) * 10ULL;

    vu_u64 whole = av / 1000ULL;
    unsigned frac = (unsigned)(av % 1000ULL);
    if (neg && (whole > 0ULL || frac > 0u)) s_cat_ch(out, cap, '-');
    s_cat_i64(out, cap, (vu_i64)whole);

    if (frac > 0u && max_dec > 0) {
        char fbuf[4];
        fbuf[0] = (char)('0' + (frac / 100u) % 10u);
        fbuf[1] = (char)('0' + (frac / 10u) % 10u);
        fbuf[2] = (char)('0' + frac % 10u);
        fbuf[3] = 0;
        int end = max_dec;
        while (end > 0 && fbuf[end - 1] == '0') --end;
        if (end > 0) {
            s_cat_ch(out, cap, '.');
            for (int i = 0; i < end; ++i) s_cat_ch(out, cap, fbuf[i]);
        }
    }
}

/* Compact label for tight chart/card spaces */
static void fp_format_compact(vu_i64 v, char *out, int cap) {
    vu_i64 av = v < 0 ? -v : v;
    if (av >= 1000000000LL) {
        /* >= 1,000,000 -> show in M */
        fp_format(v / 1000000LL, out, cap, 1);
        s_cat_ch(out, cap, 'M');
    } else if (av >= 100000000LL) {
        /* >= 100,000 -> show in k */
        fp_format(v / 1000LL, out, cap, 0);
        s_cat_ch(out, cap, 'k');
    } else if (av >= 1000000LL) {
        fp_format(v, out, cap, 0);
    } else if (av >= 100000LL) {
        fp_format(v, out, cap, 1);
    } else {
        fp_format(v, out, cap, 2);
    }
}

/* =========================================================================
 * 3. Table Management & Preloaded Relational Datasets
 * ========================================================================= */

static void cell_set(Cell *c, const char *raw) {
    s_copy(c->text, MAX_CELL_TEXT, raw ? raw : "");
    vu_i64 num = 0;
    if (fp_parse(c->text, &num)) {
        c->num = num;
        c->is_num = 1;
    } else {
        c->num = 0;
        c->is_num = 0;
    }
}

static void table_clear(Table *t, const char *name, const char *title) {
    vu_memset(t, 0, sizeof(*t));
    s_copy(t->name, MAX_TABLE_NAME, name);
    s_copy(t->title, (int)sizeof(t->title), title);
}

static int table_find_col(const Table *t, const char *name) {
    if (!t || !name || !name[0]) return -1;
    for (int i = 0; i < t->ncols; ++i) {
        if (vu_stricmp(t->col_names[i], name) == 0) return i;
    }
    return -1;
}

static int table_first_num_col(const Table *t) {
    for (int i = 0; i < t->ncols; ++i) {
        if (t->col_types[i] == COL_NUM) return i;
    }
    return -1;
}

static int table_next_num_col(const Table *t, int cur, int dir) {
    if (!t || t->ncols <= 0) return -1;
    for (int step = 1; step <= t->ncols; ++step) {
        int idx = (cur + dir * step) % t->ncols;
        if (idx < 0) idx += t->ncols;
        if (t->col_types[idx] == COL_NUM) return idx;
    }
    return -1;
}

static void table_infer_types(Table *t) {
    for (int c = 0; c < t->ncols; ++c) {
        int saw_val = 0;
        int all_num = 1;
        for (int r = 0; r < t->nrows; ++r) {
            if (t->rows[r][c].text[0]) {
                saw_val = 1;
                if (!t->rows[r][c].is_num) {
                    all_num = 0;
                    break;
                }
            }
        }
        t->col_types[c] = (vu_u8)((saw_val && all_num) ? COL_NUM : COL_TEXT);
    }
}

static int table_add_row5(Table *t, const char *c0, const char *c1,
                          const char *c2, const char *c3, const char *c4) {
    if (t->nrows >= MAX_ROWS) return -1;
    int r = t->nrows++;
    cell_set(&t->rows[r][0], c0);
    cell_set(&t->rows[r][1], c1);
    cell_set(&t->rows[r][2], c2);
    cell_set(&t->rows[r][3], c3);
    cell_set(&t->rows[r][4], c4);
    return r;
}

static int table_delete_row(Table *t, int row_idx) {
    if (!t || row_idx < 0 || row_idx >= t->nrows) return 0;
    for (int r = row_idx; r + 1 < t->nrows; ++r) {
        vu_memcpy(t->rows[r], t->rows[r + 1], sizeof(t->rows[0]));
    }
    t->nrows--;
    return 1;
}

static void load_apps_table(Table *t) {
    table_clear(t, "apps", "VibeOS Apps Registry");
    t->ncols = 5;
    s_copy(t->col_names[0], MAX_COL_NAME, "Name");
    s_copy(t->col_names[1], MAX_COL_NAME, "Category");
    s_copy(t->col_names[2], MAX_COL_NAME, "SizeKB");
    s_copy(t->col_names[3], MAX_COL_NAME, "Rating");
    s_copy(t->col_names[4], MAX_COL_NAME, "Year");
    t->col_types[0] = COL_TEXT;
    t->col_types[1] = COL_TEXT;
    t->col_types[2] = COL_NUM;
    t->col_types[3] = COL_NUM;
    t->col_types[4] = COL_NUM;

    table_add_row5(t, "ArtCraft",   "Creative", "142", "9.6", "2025");
    table_add_row5(t, "GridCraft",  "Studio",   "118", "9.4", "2026");
    table_add_row5(t, "VibeDB",     "Studio",   "96",  "9.8", "2026");
    table_add_row5(t, "WordCraft",  "Studio",   "134", "9.1", "2025");
    table_add_row5(t, "CADCraft",   "Creative", "164", "9.5", "2026");
    table_add_row5(t, "FilmCraft",  "Creative", "188", "9.3", "2025");
    table_add_row5(t, "SoundCraft", "Audio",    "108", "9.0", "2025");
    table_add_row5(t, "VibeMixer",  "Audio",    "84",  "9.2", "2026");
    table_add_row5(t, "VibePlot",   "Science",  "152", "9.7", "2026");
    table_add_row5(t, "VibeChem",   "Science",  "126", "8.9", "2025");
    table_add_row5(t, "HexStudio",  "Dev",      "112", "9.4", "2026");
    table_add_row5(t, "VibeCC",     "Dev",      "78",  "9.1", "2025");
    table_add_row5(t, "VibeChess",  "Game",     "148", "9.5", "2026");
    table_add_row5(t, "SysDiag",    "System",   "64",  "8.8", "2024");
    t->loaded = 1;
}

static void load_cities_table(Table *t) {
    table_clear(t, "cities", "City Telemetry");
    t->ncols = 5;
    s_copy(t->col_names[0], MAX_COL_NAME, "City");
    s_copy(t->col_names[1], MAX_COL_NAME, "Region");
    s_copy(t->col_names[2], MAX_COL_NAME, "PopK");
    s_copy(t->col_names[3], MAX_COL_NAME, "TempC");
    s_copy(t->col_names[4], MAX_COL_NAME, "Score");
    t->col_types[0] = COL_TEXT;
    t->col_types[1] = COL_TEXT;
    t->col_types[2] = COL_NUM;
    t->col_types[3] = COL_NUM;
    t->col_types[4] = COL_NUM;

    table_add_row5(t, "Tokyo",     "Asia",     "13960", "16.4", "94");
    table_add_row5(t, "Seoul",     "Asia",     "9776",  "12.8", "91");
    table_add_row5(t, "Singapore", "Asia",     "5686",  "27.9", "95");
    table_add_row5(t, "Zurich",    "Europe",   "434",   "9.8",  "96");
    table_add_row5(t, "Vienna",    "Europe",   "1931",  "11.2", "93");
    table_add_row5(t, "Reykjavik", "Europe",   "139",   "4.6",  "89");
    table_add_row5(t, "Lisbon",    "Europe",   "545",   "17.5", "88");
    table_add_row5(t, "NewYork",   "Americas", "8336",  "13.1", "87");
    table_add_row5(t, "Toronto",   "Americas", "2930",  "8.9",  "90");
    table_add_row5(t, "Austin",    "Americas", "979",   "20.8", "86");
    table_add_row5(t, "Santiago",  "Americas", "6257",  "15.2", "82");
    table_add_row5(t, "Sydney",    "Oceania",  "5312",  "18.6", "92");
    table_add_row5(t, "Auckland",  "Oceania",  "1657",  "15.4", "90");
    table_add_row5(t, "CapeTown",  "Africa",   "4618",  "17.1", "84");
    t->loaded = 1;
}

static void init_empty_csv_table(Table *t) {
    table_clear(t, "csv", "Custom CSV Table");
    t->ncols = 4;
    s_copy(t->col_names[0], MAX_COL_NAME, "Item");
    s_copy(t->col_names[1], MAX_COL_NAME, "Group");
    s_copy(t->col_names[2], MAX_COL_NAME, "Value");
    s_copy(t->col_names[3], MAX_COL_NAME, "Score");
    t->col_types[0] = COL_TEXT;
    t->col_types[1] = COL_TEXT;
    t->col_types[2] = COL_NUM;
    t->col_types[3] = COL_NUM;
    t->loaded = 0;
}

/* =========================================================================
 * 4. CSV & #VDB1 File Persistence (Load & Export)
 * ========================================================================= */

/* Parse a single CSV line into out_fields[max_fields], returning count */
static int parse_csv_line(const char *line, int len,
                          char out_fields[][MAX_CELL_TEXT], int max_fields) {
    int f = 0;
    int i = 0;
    while (f < max_fields) {
        int out_len = 0;
        out_fields[f][0] = 0;

        /* Skip leading spaces before possible quote */
        while (i < len && (line[i] == ' ' || line[i] == '\t')) ++i;

        if (i < len && line[i] == '"') {
            ++i;
            while (i < len) {
                if (line[i] == '"') {
                    if (i + 1 < len && line[i + 1] == '"') {
                        if (out_len < MAX_CELL_TEXT - 1)
                            out_fields[f][out_len++] = '"';
                        i += 2;
                    } else {
                        ++i;
                        break;
                    }
                } else {
                    if (out_len < MAX_CELL_TEXT - 1)
                        out_fields[f][out_len++] = line[i];
                    ++i;
                }
            }
            while (i < len && line[i] != ',') ++i;
        } else {
            while (i < len && line[i] != ',') {
                if (out_len < MAX_CELL_TEXT - 1)
                    out_fields[f][out_len++] = line[i];
                ++i;
            }
            while (out_len > 0 &&
                   (out_fields[f][out_len - 1] == ' ' ||
                    out_fields[f][out_len - 1] == '\t')) {
                --out_len;
            }
        }
        out_fields[f][out_len] = 0;
        ++f;

        if (i < len && line[i] == ',') {
            ++i;
        } else {
            break;
        }
    }
    return f;
}

/* Sanitize a CSV header column name so it works smoothly in SQL */
static void sanitize_col_name(char *dst, int cap, const char *src, int col_idx) {
    int out = 0;
    if (src) {
        for (int i = 0; src[i] && out < cap - 1; ++i) {
            char c = src[i];
            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '_') {
                dst[out++] = c;
            } else if (c == ' ' || c == '-') {
                if (out > 0 && dst[out - 1] != '_') dst[out++] = '_';
            }
        }
    }
    while (out > 0 && dst[out - 1] == '_') --out;
    dst[out] = 0;
    if (out == 0) {
        s_copy(dst, cap, "Col");
        s_cat_i64(dst, cap, (vu_i64)(col_idx + 1));
    }
}

/* Read next line from buf[*pos..len), stripping \r\n */
static int next_line(const char *buf, unsigned len, unsigned *pos,
                     const char **line_out, int *line_len) {
    if (*pos >= len) return 0;
    unsigned start = *pos;
    unsigned p = start;
    while (p < len && buf[p] != '\n') ++p;
    unsigned end = p;
    if (end > start && buf[end - 1] == '\r') --end;
    if (p < len && buf[p] == '\n') ++p;
    *pos = p;
    *line_out = buf + start;
    *line_len = (int)(end - start);
    return 1;
}

static int parse_vdb_buffer(Table *t, const char *buf, unsigned len) {
    unsigned pos = 0;
    const char *line = (const char *)0;
    int llen = 0;

    if (!next_line(buf, len, &pos, &line, &llen)) return 0;
    if (llen < 5 || vu_strncmp(line, "#VDB1", 5) != 0) return 0;

    table_clear(t, "csv", "Loaded VDB Table");
    int in_data = 0;
    char fields[MAX_COLS][MAX_CELL_TEXT];

    while (next_line(buf, len, &pos, &line, &llen)) {
        if (llen == 0) continue;
        if (!in_data) {
            if (llen > 6 && vu_strncmp(line, "TABLE ", 6) == 0) {
                char nm[MAX_TABLE_NAME];
                int n = llen - 6;
                if (n >= MAX_TABLE_NAME) n = MAX_TABLE_NAME - 1;
                vu_memcpy(nm, line + 6, (unsigned long)n);
                nm[n] = 0;
                if (nm[0]) {
                    s_copy(t->name, MAX_TABLE_NAME, nm);
                    s_copy(t->title, (int)sizeof(t->title), "VDB: ");
                    s_cat(t->title, (int)sizeof(t->title), nm);
                }
            } else if (llen > 7 && vu_strncmp(line, "SCHEMA ", 7) == 0) {
                int fc = parse_csv_line(line + 7, llen - 7, fields, MAX_COLS);
                t->ncols = fc;
                for (int c = 0; c < fc; ++c) {
                    char *colon = (char *)0;
                    for (int k = 0; fields[c][k]; ++k) {
                        if (fields[c][k] == ':') { colon = &fields[c][k]; break; }
                    }
                    if (colon) {
                        *colon = 0;
                        sanitize_col_name(t->col_names[c], MAX_COL_NAME, fields[c], c);
                        t->col_types[c] = (vu_stricmp(colon + 1, "NUM") == 0)
                                              ? COL_NUM : COL_TEXT;
                    } else {
                        sanitize_col_name(t->col_names[c], MAX_COL_NAME, fields[c], c);
                        t->col_types[c] = COL_TEXT;
                    }
                }
            } else if (llen >= 4 && vu_strncmp(line, "DATA", 4) == 0) {
                in_data = 1;
            }
        } else {
            if (t->nrows >= MAX_ROWS) break;
            int fc = parse_csv_line(line, llen, fields, MAX_COLS);
            if (t->ncols == 0) {
                t->ncols = fc;
                for (int c = 0; c < fc; ++c)
                    sanitize_col_name(t->col_names[c], MAX_COL_NAME, "", c);
            }
            int r = t->nrows++;
            for (int c = 0; c < t->ncols; ++c) {
                cell_set(&t->rows[r][c], (c < fc) ? fields[c] : "");
            }
        }
    }

    if (t->ncols <= 0) return 0;
    t->loaded = 1;
    return 1;
}

static int parse_csv_buffer(Table *t, const char *buf, unsigned len, const char *source_name) {
    /* Auto-detect #VDB1 header */
    if (len >= 5u && vu_strncmp(buf, "#VDB1", 5) == 0) {
        return parse_vdb_buffer(t, buf, len);
    }

    table_clear(t, "csv", source_name ? source_name : "Loaded CSV");
    unsigned pos = 0;
    const char *line = (const char *)0;
    int llen = 0;
    char fields[MAX_COLS][MAX_CELL_TEXT];
    int got_header = 0;

    while (next_line(buf, len, &pos, &line, &llen)) {
        /* Skip completely blank lines */
        int non_ws = 0;
        for (int i = 0; i < llen; ++i) {
            if (!ch_is_space(line[i])) { non_ws = 1; break; }
        }
        if (!non_ws) continue;

        int fc = parse_csv_line(line, llen, fields, MAX_COLS);
        if (fc <= 0) continue;

        if (!got_header) {
            t->ncols = fc;
            for (int c = 0; c < fc; ++c) {
                sanitize_col_name(t->col_names[c], MAX_COL_NAME, fields[c], c);
            }
            got_header = 1;
        } else {
            if (t->nrows >= MAX_ROWS) break;
            int r = t->nrows++;
            for (int c = 0; c < t->ncols; ++c) {
                cell_set(&t->rows[r][c], (c < fc) ? fields[c] : "");
            }
        }
    }

    if (!got_header || t->ncols <= 0) return 0;
    table_infer_types(t);
    t->loaded = 1;
    return 1;
}

static long load_table_from_file(Table *t, char *io_buf, const char *path) {
    long n = vibe_read_file(path, io_buf, IO_BUF_CAP - 1u);
    if (n < 0) return n;
    io_buf[n] = 0;

    /* Extract short display basename */
    const char *base = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/' && p[1]) base = p + 1;
    }
    if (!parse_csv_buffer(t, io_buf, (unsigned)n, base)) {
        return -VIBE_EINVAL;
    }
    return n;
}

static void csv_append_field(char *dst, unsigned cap, unsigned *pos, const char *val) {
    int needs_quote = 0;
    for (const char *p = val; *p; ++p) {
        if (*p == ',' || *p == '"' || *p == '\n' || *p == '\r') {
            needs_quote = 1;
            break;
        }
    }
    if (needs_quote && *pos + 1u < cap) dst[(*pos)++] = '"';
    for (const char *p = val; *p; ++p) {
        if (*p == '"') {
            if (*pos + 2u < cap) { dst[(*pos)++] = '"'; dst[(*pos)++] = '"'; }
        } else {
            if (*pos + 1u < cap) dst[(*pos)++] = *p;
        }
    }
    if (needs_quote && *pos + 1u < cap) dst[(*pos)++] = '"';
}

/* Serialize current filtered/sorted/projected QueryResult to RFC4180 CSV */
static unsigned serialize_query_csv(const Table *t, const QueryResult *qr,
                                    char *out, unsigned cap) {
    unsigned pos = 0;
    int pcols = (qr->ok && qr->proj_count > 0) ? qr->proj_count : t->ncols;

    for (int i = 0; i < pcols; ++i) {
        int col = (qr->ok && qr->proj_count > 0) ? qr->proj_cols[i] : i;
        if (i > 0 && pos + 1u < cap) out[pos++] = ',';
        csv_append_field(out, cap, &pos, t->col_names[col]);
    }
    if (pos + 1u < cap) out[pos++] = '\n';

    int rc = qr->ok ? qr->res_count : t->nrows;
    for (int ri = 0; ri < rc; ++ri) {
        int r = qr->ok ? qr->res_rows[ri] : ri;
        if (r < 0 || r >= t->nrows) continue;
        for (int i = 0; i < pcols; ++i) {
            int col = (qr->ok && qr->proj_count > 0) ? qr->proj_cols[i] : i;
            if (i > 0 && pos + 1u < cap) out[pos++] = ',';
            csv_append_field(out, cap, &pos, t->rows[r][col].text);
        }
        if (pos + 1u < cap) out[pos++] = '\n';
    }
    if (pos < cap) out[pos] = 0;
    return pos;
}

/* Serialize full table with schema to #VDB1 format */
static unsigned serialize_table_vdb(const Table *t, char *out, unsigned cap) {
    unsigned pos = 0;
    const char *hdr = "#VDB1\nTABLE ";
    for (const char *p = hdr; *p && pos + 1u < cap; ++p) out[pos++] = *p;
    for (const char *p = t->name; *p && pos + 1u < cap; ++p) out[pos++] = *p;
    if (pos + 1u < cap) out[pos++] = '\n';

    const char *sch = "SCHEMA ";
    for (const char *p = sch; *p && pos + 1u < cap; ++p) out[pos++] = *p;
    for (int c = 0; c < t->ncols; ++c) {
        if (c > 0 && pos + 1u < cap) out[pos++] = ',';
        for (const char *p = t->col_names[c]; *p && pos + 1u < cap; ++p)
            out[pos++] = *p;
        if (pos + 1u < cap) out[pos++] = ':';
        const char *ty = (t->col_types[c] == COL_NUM) ? "NUM" : "TEXT";
        for (const char *p = ty; *p && pos + 1u < cap; ++p) out[pos++] = *p;
    }
    const char *dat = "\nDATA\n";
    for (const char *p = dat; *p && pos + 1u < cap; ++p) out[pos++] = *p;

    for (int r = 0; r < t->nrows; ++r) {
        for (int c = 0; c < t->ncols; ++c) {
            if (c > 0 && pos + 1u < cap) out[pos++] = ',';
            csv_append_field(out, cap, &pos, t->rows[r][c].text);
        }
        if (pos + 1u < cap) out[pos++] = '\n';
    }
    if (pos < cap) out[pos] = 0;
    return pos;
}

/* Save buffer under /home/user/<stem>.<ext>, auto-suffixing -2..-99 on EEXIST */
static long save_unique_file(const char *stem, const char *ext,
                             const void *data, unsigned len,
                             char *saved_path, int path_cap) {
    char path[VIBE_PATH_MAX];
    for (int idx = 1; idx <= 99; ++idx) {
        path[0] = 0;
        s_cat(path, (int)sizeof(path), stem);
        if (idx > 1) {
            s_cat_ch(path, (int)sizeof(path), '-');
            s_cat_i64(path, (int)sizeof(path), (vu_i64)idx);
        }
        s_cat(path, (int)sizeof(path), ext);
        long rc = vibe_save_file(path, data, len);
        if (rc >= 0) {
            if (saved_path) s_copy(saved_path, path_cap, path);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long save_unique_bmp(const char *stem, char *saved_path, int path_cap) {
    char path[VIBE_PATH_MAX];
    for (int idx = 1; idx <= 99; ++idx) {
        path[0] = 0;
        s_cat(path, (int)sizeof(path), stem);
        if (idx > 1) {
            s_cat_ch(path, (int)sizeof(path), '-');
            s_cat_i64(path, (int)sizeof(path), (vu_i64)idx);
        }
        s_cat(path, (int)sizeof(path), ".bmp");
        long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            if (saved_path) s_copy(saved_path, path_cap, path);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* =========================================================================
 * 5. SQL-Like Query Tokenizer, Parser, Executor & Live Aggregates
 * ========================================================================= */

enum TokKind {
    TOK_EOF = 0,
    TOK_WORD,
    TOK_STR,
    TOK_STAR,
    TOK_COMMA,
    TOK_OP,
    TOK_SEMI
};

typedef struct {
    int kind;
    char text[32];
} Token;

typedef struct {
    const char *src;
    int pos;
    Token cur;
} Lexer;

static void lex_next(Lexer *lx) {
    const char *s = lx->src;
    while (s[lx->pos] && ch_is_space(s[lx->pos])) lx->pos++;

    char c = s[lx->pos];
    lx->cur.text[0] = 0;
    if (!c) {
        lx->cur.kind = TOK_EOF;
        return;
    }
    if (c == '*') {
        lx->cur.kind = TOK_STAR;
        s_copy(lx->cur.text, 32, "*");
        lx->pos++;
        return;
    }
    if (c == ',') {
        lx->cur.kind = TOK_COMMA;
        s_copy(lx->cur.text, 32, ",");
        lx->pos++;
        return;
    }
    if (c == ';') {
        lx->cur.kind = TOK_SEMI;
        s_copy(lx->cur.text, 32, ";");
        lx->pos++;
        return;
    }
    /* Comparison operators: =, ==, !=, <>, >=, <=, >, < */
    if (c == '=' || c == '!' || c == '<' || c == '>') {
        lx->cur.kind = TOK_OP;
        int n = 0;
        lx->cur.text[n++] = c;
        lx->pos++;
        char c2 = s[lx->pos];
        if ((c == '=' && c2 == '=') ||
            (c == '!' && c2 == '=') ||
            (c == '<' && (c2 == '=' || c2 == '>')) ||
            (c == '>' && c2 == '=')) {
            lx->cur.text[n++] = c2;
            lx->pos++;
        }
        lx->cur.text[n] = 0;
        return;
    }
    /* Quoted string literal */
    if (c == '\'' || c == '"') {
        char q = c;
        lx->pos++;
        lx->cur.kind = TOK_STR;
        int n = 0;
        while (s[lx->pos] && s[lx->pos] != q) {
            if (n < 31) lx->cur.text[n++] = s[lx->pos];
            lx->pos++;
        }
        if (s[lx->pos] == q) lx->pos++;
        lx->cur.text[n] = 0;
        return;
    }
    /* Identifier / number / keyword (allow leading + or - for signed numbers) */
    lx->cur.kind = TOK_WORD;
    int n = 0;
    if ((c == '-' || c == '+') && ch_is_digit(s[lx->pos + 1])) {
        lx->cur.text[n++] = c;
        lx->pos++;
    }
    while (s[lx->pos] && (ch_is_ident(s[lx->pos]) || s[lx->pos] == '%')) {
        if (n < 31) lx->cur.text[n++] = s[lx->pos];
        lx->pos++;
    }
    if (n == 0) {
        lx->cur.text[n++] = s[lx->pos++];
    }
    lx->cur.text[n] = 0;
}

static int lex_is_kw(const Lexer *lx, const char *kw) {
    return lx->cur.kind == TOK_WORD && vu_stricmp(lx->cur.text, kw) == 0;
}

static void qr_fail(QueryResult *qr, const char *msg, const char *detail) {
    qr->ok = 0;
    qr->res_count = 0;
    qr->err_msg[0] = 0;
    s_cat(qr->err_msg, (int)sizeof(qr->err_msg), "SQL ERR: ");
    s_cat(qr->err_msg, (int)sizeof(qr->err_msg), msg);
    if (detail && detail[0]) {
        s_cat(qr->err_msg, (int)sizeof(qr->err_msg), " '");
        s_cat(qr->err_msg, (int)sizeof(qr->err_msg), detail);
        s_cat(qr->err_msg, (int)sizeof(qr->err_msg), "'");
    }
}

static int parse_where_op(const Lexer *lx, int *op_out) {
    if (lx->cur.kind == TOK_OP) {
        if (vu_strcmp(lx->cur.text, "=") == 0 || vu_strcmp(lx->cur.text, "==") == 0) {
            *op_out = OP_EQ; return 1;
        }
        if (vu_strcmp(lx->cur.text, "!=") == 0 || vu_strcmp(lx->cur.text, "<>") == 0) {
            *op_out = OP_NE; return 1;
        }
        if (vu_strcmp(lx->cur.text, ">") == 0) { *op_out = OP_GT; return 1; }
        if (vu_strcmp(lx->cur.text, "<") == 0) { *op_out = OP_LT; return 1; }
        if (vu_strcmp(lx->cur.text, ">=") == 0) { *op_out = OP_GE; return 1; }
        if (vu_strcmp(lx->cur.text, "<=") == 0) { *op_out = OP_LE; return 1; }
    } else if (lx->cur.kind == TOK_WORD) {
        if (vu_stricmp(lx->cur.text, "LIKE") == 0 ||
            vu_stricmp(lx->cur.text, "CONTAINS") == 0) {
            *op_out = OP_CONTAINS;
            return 1;
        }
    }
    return 0;
}

static int eval_pred(const Table *t, int row, const WherePred *p) {
    const Cell *cell = &t->rows[row][p->col];

    if (p->op == OP_CONTAINS) {
        /* Strip leading/trailing SQL LIKE '%' wildcards */
        char pat[MAX_CELL_TEXT];
        int s = 0;
        while (p->val_str[s] == '%') ++s;
        int e = (int)vu_strlen(p->val_str);
        while (e > s && p->val_str[e - 1] == '%') --e;
        int n = 0;
        for (int i = s; i < e && n < MAX_CELL_TEXT - 1; ++i) pat[n++] = p->val_str[i];
        pat[n] = 0;
        return s_contains_ci(cell->text, pat);
    }

    if (t->col_types[p->col] == COL_NUM && cell->is_num && p->val_is_num) {
        vu_i64 a = cell->num;
        vu_i64 b = p->val_num;
        switch (p->op) {
        case OP_EQ: return a == b;
        case OP_NE: return a != b;
        case OP_GT: return a > b;
        case OP_LT: return a < b;
        case OP_GE: return a >= b;
        case OP_LE: return a <= b;
        default:    return 0;
        }
    }

    int cmp = vu_stricmp(cell->text, p->val_str);
    switch (p->op) {
    case OP_EQ: return cmp == 0;
    case OP_NE: return cmp != 0;
    case OP_GT: return cmp > 0;
    case OP_LT: return cmp < 0;
    case OP_GE: return cmp >= 0;
    case OP_LE: return cmp <= 0;
    default:    return 0;
    }
}

static int compare_rows(const Table *t, int row_a, int row_b, int col, int desc) {
    const Cell *ca = &t->rows[row_a][col];
    const Cell *cb = &t->rows[row_b][col];
    int cmp = 0;
    if (t->col_types[col] == COL_NUM && ca->is_num && cb->is_num) {
        if (ca->num < cb->num) cmp = -1;
        else if (ca->num > cb->num) cmp = 1;
        else cmp = 0;
    } else {
        cmp = vu_stricmp(ca->text, cb->text);
    }
    return desc ? -cmp : cmp;
}

static void compute_aggregates(const Table *t, QueryResult *qr, int metric_col) {
    if (metric_col < 0 || metric_col >= t->ncols || t->col_types[metric_col] != COL_NUM) {
        metric_col = table_first_num_col(t);
    }
    qr->agg_col = metric_col;
    qr->agg_count = 0;
    qr->agg_sum = 0;
    qr->agg_avg = 0;
    qr->agg_min = 0;
    qr->agg_max = 0;

    if (!qr->ok || metric_col < 0) return;

    int cnt = 0;
    vu_i64 sum = 0;
    vu_i64 mn = 0;
    vu_i64 mx = 0;

    for (int i = 0; i < qr->res_count; ++i) {
        int r = qr->res_rows[i];
        const Cell *c = &t->rows[r][metric_col];
        if (!c->is_num) continue;
        if (cnt == 0) {
            mn = c->num;
            mx = c->num;
        } else {
            if (c->num < mn) mn = c->num;
            if (c->num > mx) mx = c->num;
        }
        sum += c->num;
        cnt++;
    }

    qr->agg_count = cnt;
    qr->agg_sum = sum;
    qr->agg_min = mn;
    qr->agg_max = mx;
    qr->agg_avg = (cnt > 0) ? fp_div_int_round(sum, cnt) : 0;
}

/* Parse and execute SQL query on AppState (supports FROM table switching!) */
static int execute_sql(AppState *st, const char *sql) {
    QueryResult qr;
    vu_memset(&qr, 0, sizeof(qr));
    qr.ok = 1;
    qr.target_table = -1;

    Lexer lx;
    lx.src = sql ? sql : "";
    lx.pos = 0;
    lex_next(&lx);

    /* Empty query defaults to SELECT * */
    if (lx.cur.kind == TOK_EOF || lx.cur.kind == TOK_SEMI) {
        Table *t = &st->tables[st->active_tab];
        qr.proj_count = t->ncols;
        for (int i = 0; i < t->ncols; ++i) qr.proj_cols[i] = i;
        qr.res_count = t->nrows;
        for (int r = 0; r < t->nrows; ++r) qr.res_rows[r] = r;
        compute_aggregates(t, &qr, st->active_metric[st->active_tab]);
        vu_memcpy(&st->qr, &qr, sizeof(qr));
        return 1;
    }

    /* Record raw SELECT column names so FROM <table> can resolve them accurately */
    int select_star = 1;
    int raw_proj_n = 0;
    char raw_proj[MAX_COLS][MAX_COL_NAME];

    if (lex_is_kw(&lx, "SELECT")) {
        lex_next(&lx);
        if (lx.cur.kind == TOK_STAR) {
            select_star = 1;
            lex_next(&lx);
        } else if (lx.cur.kind == TOK_WORD) {
            select_star = 0;
            for (;;) {
                if (lx.cur.kind != TOK_WORD) {
                    qr_fail(&qr, "Expected column name", lx.cur.text);
                    vu_memcpy(&st->qr, &qr, sizeof(qr));
                    return 0;
                }
                if (raw_proj_n < MAX_COLS) {
                    s_copy(raw_proj[raw_proj_n++], MAX_COL_NAME, lx.cur.text);
                }
                lex_next(&lx);
                if (lx.cur.kind == TOK_COMMA) {
                    lex_next(&lx);
                } else {
                    break;
                }
            }
        } else {
            qr_fail(&qr, "Expected * or column list after SELECT", lx.cur.text);
            vu_memcpy(&st->qr, &qr, sizeof(qr));
            return 0;
        }
    }

    /* Optional FROM <table_name> */
    int tbl_idx = st->active_tab;
    if (lex_is_kw(&lx, "FROM")) {
        lex_next(&lx);
        if (lx.cur.kind != TOK_WORD) {
            qr_fail(&qr, "Expected table name after FROM", lx.cur.text);
            vu_memcpy(&st->qr, &qr, sizeof(qr));
            return 0;
        }
        int found = -1;
        for (int i = 0; i < MAX_TABLES; ++i) {
            if (vu_stricmp(st->tables[i].name, lx.cur.text) == 0) {
                found = i;
                break;
            }
        }
        if (found < 0) {
            qr_fail(&qr, "Unknown table", lx.cur.text);
            vu_memcpy(&st->qr, &qr, sizeof(qr));
            return 0;
        }
        tbl_idx = found;
        qr.target_table = found;
        lex_next(&lx);
    }

    Table *t = &st->tables[tbl_idx];

    /* Resolve projected columns against target table */
    if (select_star) {
        qr.proj_count = t->ncols;
        for (int i = 0; i < t->ncols; ++i) qr.proj_cols[i] = i;
    } else {
        qr.proj_count = 0;
        for (int i = 0; i < raw_proj_n; ++i) {
            int c = table_find_col(t, raw_proj[i]);
            if (c < 0) {
                qr_fail(&qr, "Unknown column", raw_proj[i]);
                vu_memcpy(&st->qr, &qr, sizeof(qr));
                return 0;
            }
            qr.proj_cols[qr.proj_count++] = c;
        }
    }

    /* Optional WHERE clause (up to MAX_PREDS chained by AND / OR) */
    if (lex_is_kw(&lx, "WHERE")) {
        lex_next(&lx);
        int comb_or = 0;
        for (;;) {
            if (qr.pred_count >= MAX_PREDS) {
                qr_fail(&qr, "Too many WHERE predicates (max 4)", "");
                vu_memcpy(&st->qr, &qr, sizeof(qr));
                return 0;
            }
            if (lx.cur.kind != TOK_WORD) {
                qr_fail(&qr, "Expected column in WHERE", lx.cur.text);
                vu_memcpy(&st->qr, &qr, sizeof(qr));
                return 0;
            }
            int col = table_find_col(t, lx.cur.text);
            if (col < 0) {
                qr_fail(&qr, "Unknown WHERE column", lx.cur.text);
                vu_memcpy(&st->qr, &qr, sizeof(qr));
                return 0;
            }
            lex_next(&lx);

            int op = OP_EQ;
            if (!parse_where_op(&lx, &op)) {
                qr_fail(&qr, "Expected operator (= != > < >= <= LIKE)", lx.cur.text);
                vu_memcpy(&st->qr, &qr, sizeof(qr));
                return 0;
            }
            lex_next(&lx);

            if (lx.cur.kind != TOK_WORD && lx.cur.kind != TOK_STR) {
                qr_fail(&qr, "Expected value after operator", lx.cur.text);
                vu_memcpy(&st->qr, &qr, sizeof(qr));
                return 0;
            }
            WherePred *wp = &qr.preds[qr.pred_count++];
            wp->col = col;
            wp->op = op;
            wp->comb_or = comb_or;
            s_copy(wp->val_str, MAX_CELL_TEXT, lx.cur.text);
            wp->val_is_num = fp_parse(wp->val_str, &wp->val_num);
            lex_next(&lx);

            if (lex_is_kw(&lx, "AND")) {
                comb_or = 0;
                lex_next(&lx);
            } else if (lex_is_kw(&lx, "OR")) {
                comb_or = 1;
                lex_next(&lx);
            } else {
                break;
            }
        }
    }

    /* Optional ORDER BY <col> [ASC | DESC] */
    if (lex_is_kw(&lx, "ORDER")) {
        lex_next(&lx);
        if (!lex_is_kw(&lx, "BY")) {
            qr_fail(&qr, "Expected BY after ORDER", lx.cur.text);
            vu_memcpy(&st->qr, &qr, sizeof(qr));
            return 0;
        }
        lex_next(&lx);
        if (lx.cur.kind != TOK_WORD) {
            qr_fail(&qr, "Expected column after ORDER BY", lx.cur.text);
            vu_memcpy(&st->qr, &qr, sizeof(qr));
            return 0;
        }
        int ocol = table_find_col(t, lx.cur.text);
        if (ocol < 0) {
            qr_fail(&qr, "Unknown ORDER BY column", lx.cur.text);
            vu_memcpy(&st->qr, &qr, sizeof(qr));
            return 0;
        }
        qr.has_order = 1;
        qr.order_col = ocol;
        qr.order_desc = 0;
        lex_next(&lx);
        if (lex_is_kw(&lx, "DESC")) {
            qr.order_desc = 1;
            lex_next(&lx);
        } else if (lex_is_kw(&lx, "ASC")) {
            qr.order_desc = 0;
            lex_next(&lx);
        }
    }

    /* Optional LIMIT <N> */
    if (lex_is_kw(&lx, "LIMIT")) {
        lex_next(&lx);
        vu_i64 lim = 0;
        if (lx.cur.kind != TOK_WORD || !vu_parse_i64(lx.cur.text, &lim) || lim < 0) {
            qr_fail(&qr, "Expected non-negative integer after LIMIT", lx.cur.text);
            vu_memcpy(&st->qr, &qr, sizeof(qr));
            return 0;
        }
        qr.has_limit = 1;
        qr.limit_n = (lim > MAX_ROWS) ? MAX_ROWS : (int)lim;
        lex_next(&lx);
    }

    /* Allow optional trailing semicolon */
    if (lx.cur.kind == TOK_SEMI) lex_next(&lx);

    if (lx.cur.kind != TOK_EOF) {
        qr_fail(&qr, "Unexpected token", lx.cur.text);
        vu_memcpy(&st->qr, &qr, sizeof(qr));
        return 0;
    }

    /* Switch active tab if explicit FROM targeted another table */
    if (qr.target_table >= 0) {
        st->active_tab = qr.target_table;
    }

    /* 1. Filter rows with WHERE predicates (AND binds tighter than OR) */
    qr.res_count = 0;
    for (int r = 0; r < t->nrows; ++r) {
        int match = 1;
        if (qr.pred_count > 0) {
            int or_accum = 0;
            int and_accum = eval_pred(t, r, &qr.preds[0]);
            for (int p = 1; p < qr.pred_count; ++p) {
                int pv = eval_pred(t, r, &qr.preds[p]);
                if (qr.preds[p].comb_or) {
                    or_accum = or_accum || and_accum;
                    and_accum = pv;
                } else {
                    and_accum = and_accum && pv;
                }
            }
            match = or_accum || and_accum;
        }
        if (match && qr.res_count < MAX_ROWS) {
            qr.res_rows[qr.res_count++] = r;
        }
    }

    /* 2. Stable insertion sort for ORDER BY */
    if (qr.has_order && qr.res_count > 1) {
        for (int i = 1; i < qr.res_count; ++i) {
            int key_row = qr.res_rows[i];
            int j = i - 1;
            while (j >= 0 &&
                   compare_rows(t, qr.res_rows[j], key_row,
                                qr.order_col, qr.order_desc) > 0) {
                qr.res_rows[j + 1] = qr.res_rows[j];
                --j;
            }
            qr.res_rows[j + 1] = key_row;
        }
    }

    /* 3. Apply LIMIT */
    if (qr.has_limit && qr.res_count > qr.limit_n) {
        qr.res_count = qr.limit_n;
    }

    /* 4. Smartly focus numeric metric column if ORDER BY targets a numeric col */
    if (qr.has_order && t->col_types[qr.order_col] == COL_NUM) {
        st->active_metric[st->active_tab] = qr.order_col;
    } else if (st->active_metric[st->active_tab] < 0 ||
               st->active_metric[st->active_tab] >= t->ncols ||
               t->col_types[st->active_metric[st->active_tab]] != COL_NUM) {
        st->active_metric[st->active_tab] = table_first_num_col(t);
    }

    compute_aggregates(t, &qr, st->active_metric[st->active_tab]);
    vu_memcpy(&st->qr, &qr, sizeof(qr));

    /* Clamp selection & scroll */
    if (st->qr.res_count == 0) {
        st->sel_res_row = -1;
        st->row_scroll = 0;
    } else {
        if (st->sel_res_row < 0) st->sel_res_row = 0;
        if (st->sel_res_row >= st->qr.res_count) st->sel_res_row = st->qr.res_count - 1;
        int max_sc = ag_max(st->qr.res_count - GRID_VIS_ROWS, 0);
        st->row_scroll = ag_clamp(st->row_scroll, 0, max_sc);
    }
    return 1;
}

static void run_query_and_report(AppState *st) {
    if (execute_sql(st, st->sql_buf)) {
        const Table *t = &st->tables[st->active_tab];
        char msg[96];
        msg[0] = 0;
        s_cat(msg, (int)sizeof(msg), "Query OK: ");
        s_cat_i64(msg, (int)sizeof(msg), (vu_i64)st->qr.res_count);
        s_cat(msg, (int)sizeof(msg), "/");
        s_cat_i64(msg, (int)sizeof(msg), (vu_i64)t->nrows);
        s_cat(msg, (int)sizeof(msg), " rows from ");
        s_cat(msg, (int)sizeof(msg), t->name);
        if (st->qr.has_order) {
            s_cat(msg, (int)sizeof(msg), " | ORDER BY ");
            s_cat(msg, (int)sizeof(msg), t->col_names[st->qr.order_col]);
            s_cat(msg, (int)sizeof(msg), st->qr.order_desc ? " DESC" : " ASC");
        }
        set_status(st, msg);

        char bd[20];
        bd[0] = 0;
        s_cat_i64(bd, (int)sizeof(bd), (vu_i64)st->qr.res_count);
        s_cat(bd, (int)sizeof(bd), " ROWS");
        set_badge(st, bd);
    } else {
        set_status(st, st->qr.err_msg);
        set_badge(st, "SQL ERR");
    }
}

/* =========================================================================
 * 6. Table-Aware Preset Queries & Column Header Sort Helper
 * ========================================================================= */

static const PresetDef APPS_PRESETS[PRESET_COUNT] = {
    { "1:All",      "SELECT *" },
    { "2:TopRate",  "SELECT * WHERE Rating >= 9.4 ORDER BY Rating DESC" },
    { "3:Compact",  "SELECT Name, Category, SizeKB WHERE SizeKB < 120 ORDER BY SizeKB ASC" },
    { "4:Studio",   "SELECT * WHERE Category = Studio ORDER BY Rating DESC" },
    { "5:2026 Top", "SELECT Name, SizeKB, Rating WHERE Year = 2026 ORDER BY Rating DESC LIMIT 5" },
    { "6:Largest",  "SELECT Name, Category, SizeKB ORDER BY SizeKB DESC LIMIT 6" }
};

static const PresetDef CITIES_PRESETS[PRESET_COUNT] = {
    { "1:All",      "SELECT *" },
    { "2:TopScore", "SELECT * WHERE Score >= 90 ORDER BY Score DESC" },
    { "3:Megacity", "SELECT City, Region, PopK, Score WHERE PopK > 3000 ORDER BY PopK DESC" },
    { "4:Warm",     "SELECT City, TempC, Score WHERE TempC > 15 ORDER BY TempC DESC" },
    { "5:Europe",   "SELECT * WHERE Region = Europe ORDER BY Score DESC" },
    { "6:Top5 Pop", "SELECT City, PopK, TempC ORDER BY PopK DESC LIMIT 5" }
};

static const char *const CSV_PRESET_LABELS[PRESET_COUNT] = {
    "1:All", "2:Top 8", "3:Low 8", "4:High", "5:NonZero", "6:First 5"
};

static void rebuild_csv_presets(AppState *st) {
    const Table *t = &st->tables[2];
    int ncol = table_first_num_col(t);
    const char *cname = (ncol >= 0) ? t->col_names[ncol]
                                    : (t->ncols > 0 ? t->col_names[0] : "Col1");

    s_copy(st->csv_preset_sql[0], SQL_MAX, "SELECT *");

    st->csv_preset_sql[1][0] = 0;
    s_cat(st->csv_preset_sql[1], SQL_MAX, "SELECT * ORDER BY ");
    s_cat(st->csv_preset_sql[1], SQL_MAX, cname);
    s_cat(st->csv_preset_sql[1], SQL_MAX, " DESC LIMIT 8");

    st->csv_preset_sql[2][0] = 0;
    s_cat(st->csv_preset_sql[2], SQL_MAX, "SELECT * ORDER BY ");
    s_cat(st->csv_preset_sql[2], SQL_MAX, cname);
    s_cat(st->csv_preset_sql[2], SQL_MAX, " ASC LIMIT 8");

    /* Compute table average on ncol for Above-Average preset */
    vu_i64 avg = 0;
    if (ncol >= 0 && t->nrows > 0) {
        vu_i64 sum = 0;
        int cnt = 0;
        for (int r = 0; r < t->nrows; ++r) {
            if (t->rows[r][ncol].is_num) {
                sum += t->rows[r][ncol].num;
                cnt++;
            }
        }
        if (cnt > 0) avg = fp_div_int_round(sum, cnt);
    }
    char avgs[20];
    fp_format(avg, avgs, (int)sizeof(avgs), 1);

    st->csv_preset_sql[3][0] = 0;
    s_cat(st->csv_preset_sql[3], SQL_MAX, "SELECT * WHERE ");
    s_cat(st->csv_preset_sql[3], SQL_MAX, cname);
    s_cat(st->csv_preset_sql[3], SQL_MAX, " > ");
    s_cat(st->csv_preset_sql[3], SQL_MAX, avgs);
    s_cat(st->csv_preset_sql[3], SQL_MAX, " ORDER BY ");
    s_cat(st->csv_preset_sql[3], SQL_MAX, cname);
    s_cat(st->csv_preset_sql[3], SQL_MAX, " DESC");

    st->csv_preset_sql[4][0] = 0;
    s_cat(st->csv_preset_sql[4], SQL_MAX, "SELECT * WHERE ");
    s_cat(st->csv_preset_sql[4], SQL_MAX, cname);
    s_cat(st->csv_preset_sql[4], SQL_MAX, " != 0");

    s_copy(st->csv_preset_sql[5], SQL_MAX, "SELECT * LIMIT 5");
}

static const char *get_preset_label(int tab, int idx) {
    if (tab == 0) return APPS_PRESETS[idx].label;
    if (tab == 1) return CITIES_PRESETS[idx].label;
    return CSV_PRESET_LABELS[idx];
}

static const char *get_preset_sql(const AppState *st, int tab, int idx) {
    if (tab == 0) return APPS_PRESETS[idx].sql;
    if (tab == 1) return CITIES_PRESETS[idx].sql;
    return st->csv_preset_sql[idx];
}

static void apply_preset(AppState *st, int idx) {
    if (idx < 0 || idx >= PRESET_COUNT) return;
    s_copy(st->sql_buf, SQL_MAX, get_preset_sql(st, st->active_tab, idx));
    st->sql_len = (int)vu_strlen(st->sql_buf);
    st->row_scroll = 0;
    st->sel_res_row = 0;
    st->focus = FOCUS_NONE;
    run_query_and_report(st);
}

/* Rebuild SQL string with updated ORDER BY on clicked column */
static void toggle_sort_column(AppState *st, int col) {
    const Table *t = &st->tables[st->active_tab];
    if (col < 0 || col >= t->ncols) return;

    int new_desc = (t->col_types[col] == COL_NUM) ? 1 : 0;
    if (st->qr.ok && st->qr.has_order && st->qr.order_col == col) {
        new_desc = !st->qr.order_desc;
    }

    if (t->col_types[col] == COL_NUM) {
        st->active_metric[st->active_tab] = col;
    }

    /* Rebuild clean SQL preserving SELECT, WHERE, and LIMIT */
    char ns[SQL_MAX];
    ns[0] = 0;
    s_cat(ns, SQL_MAX, "SELECT ");
    if (!st->qr.ok || st->qr.proj_count == t->ncols) {
        int identity = 1;
        if (st->qr.ok) {
            for (int i = 0; i < t->ncols; ++i) {
                if (st->qr.proj_cols[i] != i) { identity = 0; break; }
            }
        }
        if (identity) {
            s_cat(ns, SQL_MAX, "*");
        } else {
            for (int i = 0; i < st->qr.proj_count; ++i) {
                if (i > 0) s_cat(ns, SQL_MAX, ", ");
                s_cat(ns, SQL_MAX, t->col_names[st->qr.proj_cols[i]]);
            }
        }
    } else {
        for (int i = 0; i < st->qr.proj_count; ++i) {
            if (i > 0) s_cat(ns, SQL_MAX, ", ");
            s_cat(ns, SQL_MAX, t->col_names[st->qr.proj_cols[i]]);
        }
    }

    if (st->qr.ok && st->qr.pred_count > 0) {
        static const char *const op_str[7] = {
            "=", "!=", ">", "<", ">=", "<=", "LIKE"
        };
        s_cat(ns, SQL_MAX, " WHERE ");
        for (int p = 0; p < st->qr.pred_count; ++p) {
            const WherePred *wp = &st->qr.preds[p];
            if (p > 0) s_cat(ns, SQL_MAX, wp->comb_or ? " OR " : " AND ");
            s_cat(ns, SQL_MAX, t->col_names[wp->col]);
            s_cat(ns, SQL_MAX, " ");
            s_cat(ns, SQL_MAX, op_str[wp->op]);
            s_cat(ns, SQL_MAX, " ");
            int need_q = (wp->val_str[0] == 0);
            for (const char *p = wp->val_str; *p; ++p) {
                if (ch_is_space(*p)) { need_q = 1; break; }
            }
            if (need_q) s_cat_ch(ns, SQL_MAX, '\'');
            s_cat(ns, SQL_MAX, wp->val_str);
            if (need_q) s_cat_ch(ns, SQL_MAX, '\'');
        }
    }

    s_cat(ns, SQL_MAX, " ORDER BY ");
    s_cat(ns, SQL_MAX, t->col_names[col]);
    s_cat(ns, SQL_MAX, new_desc ? " DESC" : " ASC");

    if (st->qr.ok && st->qr.has_limit) {
        s_cat(ns, SQL_MAX, " LIMIT ");
        s_cat_i64(ns, SQL_MAX, (vu_i64)st->qr.limit_n);
    }

    s_copy(st->sql_buf, SQL_MAX, ns);
    st->sql_len = (int)vu_strlen(st->sql_buf);
    st->row_scroll = 0;
    run_query_and_report(st);
}

/* =========================================================================
 * 7. Interactive Actions (Switch Tab, Add Row Modal, Load/Export)
 * ========================================================================= */

static void switch_tab(AppState *st, int tab, char *io_buf) {
    if (tab < 0 || tab >= MAX_TABLES) return;
    st->active_tab = tab;
    st->row_scroll = 0;
    st->sel_res_row = 0;
    st->focus = FOCUS_NONE;

    /* Lazy-load custom CSV when opening Tab 2 if not yet loaded */
    if (tab == 2 && !st->tables[2].loaded && io_buf) {
        long rc = load_table_from_file(&st->tables[2], io_buf, st->custom_path);
        if (rc >= 0) {
            st->active_metric[2] = table_first_num_col(&st->tables[2]);
            rebuild_csv_presets(st);
        }
    }

    s_copy(st->sql_buf, SQL_MAX, "SELECT *");
    st->sql_len = 8;
    run_query_and_report(st);

    if (tab == 2 && !st->tables[2].loaded) {
        char msg[96];
        msg[0] = 0;
        s_cat(msg, (int)sizeof(msg), "No ");
        s_cat(msg, (int)sizeof(msg), st->custom_path);
        s_cat(msg, (int)sizeof(msg), " found (press + to add rows or Load CSV)");
        set_status(st, msg);
    }
}

static void open_add_row_modal(AppState *st) {
    const Table *t = &st->tables[st->active_tab];
    if (t->nrows >= MAX_ROWS) {
        set_status(st, "Table full (128 rows max)");
        set_badge(st, "FULL");
        return;
    }
    vu_memset(st->modal_fields, 0, sizeof(st->modal_fields));
    vu_memset(st->modal_lens, 0, sizeof(st->modal_lens));
    st->modal_active_field = 0;
    st->modal_err[0] = 0;
    st->focus = FOCUS_MODAL;
    set_status(st, "Add Row: Type fields | Tab:Next | Enter:Insert | Cancel:Close");
}

static void fill_modal_sample(AppState *st) {
    const Table *t = &st->tables[st->active_tab];
    int seq = t->nrows + 1;
    if (st->active_tab == 0) {
        char nm[MAX_CELL_TEXT];
        nm[0] = 0;
        s_cat(nm, MAX_CELL_TEXT, "VibeApp");
        s_cat_i64(nm, MAX_CELL_TEXT, (vu_i64)seq);
        s_copy(st->modal_fields[0], MAX_CELL_TEXT, nm);
        s_copy(st->modal_fields[1], MAX_CELL_TEXT, "Studio");
        char sz[16];
        sz[0] = 0;
        s_cat_i64(sz, 16, (vu_i64)(90 + (seq * 7) % 85));
        s_copy(st->modal_fields[2], MAX_CELL_TEXT, sz);
        s_copy(st->modal_fields[3], MAX_CELL_TEXT, "9.5");
        s_copy(st->modal_fields[4], MAX_CELL_TEXT, "2026");
    } else if (st->active_tab == 1) {
        char nm[MAX_CELL_TEXT];
        nm[0] = 0;
        s_cat(nm, MAX_CELL_TEXT, "Osaka");
        if (seq > 15) s_cat_i64(nm, MAX_CELL_TEXT, (vu_i64)(seq - 14));
        s_copy(st->modal_fields[0], MAX_CELL_TEXT, nm);
        s_copy(st->modal_fields[1], MAX_CELL_TEXT, "Asia");
        s_copy(st->modal_fields[2], MAX_CELL_TEXT, "2752");
        s_copy(st->modal_fields[3], MAX_CELL_TEXT, "16.9");
        s_copy(st->modal_fields[4], MAX_CELL_TEXT, "92");
    } else {
        for (int c = 0; c < t->ncols; ++c) {
            if (t->col_types[c] == COL_NUM) {
                char v[16];
                v[0] = 0;
                s_cat_i64(v, 16, (vu_i64)(seq * 10 + c * 5));
                s_copy(st->modal_fields[c], MAX_CELL_TEXT, v);
            } else {
                char v[MAX_CELL_TEXT];
                v[0] = 0;
                s_cat(v, MAX_CELL_TEXT, t->col_names[c]);
                s_cat_i64(v, MAX_CELL_TEXT, (vu_i64)seq);
                s_copy(st->modal_fields[c], MAX_CELL_TEXT, v);
            }
        }
    }
    for (int c = 0; c < t->ncols; ++c) {
        st->modal_lens[c] = (int)vu_strlen(st->modal_fields[c]);
    }
    st->modal_err[0] = 0;
}

static int commit_add_row(AppState *st) {
    Table *t = &st->tables[st->active_tab];
    if (t->nrows >= MAX_ROWS) {
        s_copy(st->modal_err, (int)sizeof(st->modal_err), "Table is full (max 128 rows)");
        return 0;
    }
    /* Validate: first column non-empty and numeric columns valid */
    if (!st->modal_fields[0][0]) {
        s_copy(st->modal_err, (int)sizeof(st->modal_err), "First column cannot be empty");
        st->modal_active_field = 0;
        return 0;
    }
    for (int c = 0; c < t->ncols; ++c) {
        if (t->col_types[c] == COL_NUM) {
            vu_i64 tmp = 0;
            if (!fp_parse(st->modal_fields[c], &tmp)) {
                st->modal_err[0] = 0;
                s_cat(st->modal_err, (int)sizeof(st->modal_err), "Numeric value required for ");
                s_cat(st->modal_err, (int)sizeof(st->modal_err), t->col_names[c]);
                st->modal_active_field = c;
                return 0;
            }
        }
    }

    int r = t->nrows++;
    for (int c = 0; c < t->ncols; ++c) {
        cell_set(&t->rows[r][c], st->modal_fields[c]);
    }
    t->loaded = 1;
    if (st->active_tab == 2) rebuild_csv_presets(st);

    st->focus = FOCUS_NONE;
    run_query_and_report(st);

    /* Jump to inserted row if present in current query results */
    for (int i = 0; i < st->qr.res_count; ++i) {
        if (st->qr.res_rows[i] == r) {
            st->sel_res_row = i;
            if (i >= st->row_scroll + GRID_VIS_ROWS)
                st->row_scroll = i - GRID_VIS_ROWS + 1;
            else if (i < st->row_scroll)
                st->row_scroll = i;
            break;
        }
    }

    char msg[96];
    msg[0] = 0;
    s_cat(msg, (int)sizeof(msg), "Inserted row #");
    s_cat_i64(msg, (int)sizeof(msg), (vu_i64)(r + 1));
    s_cat(msg, (int)sizeof(msg), " (");
    s_cat(msg, (int)sizeof(msg), t->rows[r][0].text);
    s_cat(msg, (int)sizeof(msg), ") into ");
    s_cat(msg, (int)sizeof(msg), t->name);
    set_status(st, msg);
    set_badge(st, "ADDED");
    return 1;
}

static void action_load_csv(AppState *st, char *io_buf) {
    long rc = load_table_from_file(&st->tables[2], io_buf, st->custom_path);
    if (rc >= 0) {
        st->active_tab = 2;
        st->active_metric[2] = table_first_num_col(&st->tables[2]);
        rebuild_csv_presets(st);
        s_copy(st->sql_buf, SQL_MAX, "SELECT *");
        st->sql_len = 8;
        st->row_scroll = 0;
        st->sel_res_row = 0;
        execute_sql(st, st->sql_buf);

        char msg[96];
        msg[0] = 0;
        s_cat(msg, (int)sizeof(msg), "Loaded ");
        s_cat_i64(msg, (int)sizeof(msg), (vu_i64)st->tables[2].nrows);
        s_cat(msg, (int)sizeof(msg), " rows from ");
        s_cat(msg, (int)sizeof(msg), st->custom_path);
        set_status(st, msg);
        set_badge(st, "LOADED");
    } else {
        char msg[96];
        msg[0] = 0;
        s_cat(msg, (int)sizeof(msg), "Cannot read ");
        s_cat(msg, (int)sizeof(msg), st->custom_path);
        s_cat(msg, (int)sizeof(msg), " (err ");
        s_cat_i64(msg, (int)sizeof(msg), (vu_i64)(-rc));
        s_cat(msg, (int)sizeof(msg), ")");
        set_status(st, msg);
        set_badge(st, "NO FILE");
    }
}

static void action_export_csv(AppState *st, char *io_buf) {
    const Table *t = &st->tables[st->active_tab];
    unsigned len = serialize_query_csv(t, &st->qr, io_buf, IO_BUF_CAP);
    char saved[VIBE_PATH_MAX];
    long rc = save_unique_file("/home/user/query", ".csv", io_buf, len,
                               saved, (int)sizeof(saved));
    if (rc >= 0) {
        char msg[96];
        msg[0] = 0;
        s_cat(msg, (int)sizeof(msg), "Exported ");
        s_cat_i64(msg, (int)sizeof(msg), (vu_i64)st->qr.res_count);
        s_cat(msg, (int)sizeof(msg), " rows -> ");
        s_cat(msg, (int)sizeof(msg), saved);
        set_status(st, msg);
        set_badge(st, "CSV OK");
    } else {
        set_status(st, "CSV export failed (check /home/user space)");
        set_badge(st, "ERR");
    }
}

static void action_export_vdb(AppState *st, char *io_buf) {
    const Table *t = &st->tables[st->active_tab];
    unsigned len = serialize_table_vdb(t, io_buf, IO_BUF_CAP);
    char saved[VIBE_PATH_MAX];
    long rc = save_unique_file("/home/user/vibedb", ".vdb", io_buf, len,
                               saved, (int)sizeof(saved));
    if (rc >= 0) {
        char msg[96];
        msg[0] = 0;
        s_cat(msg, (int)sizeof(msg), "Saved VDB table (");
        s_cat_i64(msg, (int)sizeof(msg), (vu_i64)t->nrows);
        s_cat(msg, (int)sizeof(msg), " rows) -> ");
        s_cat(msg, (int)sizeof(msg), saved);
        set_status(st, msg);
        set_badge(st, "VDB OK");
    } else {
        set_status(st, "VDB save failed (check /home/user space)");
        set_badge(st, "ERR");
    }
}

static void action_cycle_metric(AppState *st, int dir) {
    const Table *t = &st->tables[st->active_tab];
    int next = table_next_num_col(t, st->active_metric[st->active_tab], dir);
    if (next >= 0) {
        st->active_metric[st->active_tab] = next;
        compute_aggregates(t, &st->qr, next);
        char msg[96];
        msg[0] = 0;
        s_cat(msg, (int)sizeof(msg), "Active metric & chart column: ");
        s_cat(msg, (int)sizeof(msg), t->col_names[next]);
        set_status(st, msg);
    }
}

/* =========================================================================
 * 8. Visual Helpers & Studio Rendering (640x360)
 * ========================================================================= */

static unsigned category_color(const char *s) {
    static const unsigned pal[6] = {
        0x38bdf8u, /* sky */
        0xa855f7u, /* purple */
        0x22c55eu, /* emerald */
        0xf59e0bu, /* amber */
        0xf43f9eu, /* rose */
        0x2dd4bfu  /* teal */
    };
    unsigned h = 5381u;
    for (const char *p = s; p && *p; ++p) {
        h = ((h << 5) + h) ^ (unsigned char)vu_tolower(*p);
    }
    return pal[h % 6u];
}

static void compute_col_widths(const Table *t, const QueryResult *qr,
                               int total_w, int *widths_out) {
    int pcols = (qr->ok && qr->proj_count > 0) ? qr->proj_count : t->ncols;
    if (pcols <= 0) return;

    int weights[MAX_COLS];
    int sum_w = 0;
    for (int i = 0; i < pcols; ++i) {
        int col = (qr->ok && qr->proj_count > 0) ? qr->proj_cols[i] : i;
        if (col == 0) weights[i] = 14;
        else if (t->col_types[col] == COL_TEXT) weights[i] = 11;
        else weights[i] = 9;
        sum_w += weights[i];
    }

    int used = 0;
    for (int i = 0; i < pcols; ++i) {
        if (i == pcols - 1) {
            widths_out[i] = total_w - used;
        } else {
            widths_out[i] = (total_w * weights[i]) / sum_w;
            if (widths_out[i] < 32) widths_out[i] = 32;
            used += widths_out[i];
        }
    }
}

static void draw_agg_card(int x, int y, int w, int h,
                          const char *label, const char *col_tag,
                          const char *value, unsigned accent) {
    ag_panel(x, y, w, h, AG_PANEL, AG_BORDER);
    ag_rect(x + 1, y + 1, w - 2, 2, accent);
    ag_text(x + 6, y + 6, label, AG_MUTED);
    if (col_tag && col_tag[0]) {
        int tw = ag_slen(col_tag) * 6;
        int tx = x + w - tw - 5;
        if (tx < x + 42) tx = x + 42;
        ag_text_clip(tx, y + 6, x + w - tx - 4, col_tag,
                     ag_blend(AG_MUTED, accent, 150));
    }
    ag_text_clip(x + 6, y + 17, w - 12, value, AG_TEXT);
}

static void draw_grid_pane(AppState *st, int clicked, int mx, int my) {
    Table *t = &st->tables[st->active_tab];
    QueryResult *qr = &st->qr;
    int active_col = st->active_metric[st->active_tab];

    ag_panel(GRID_X, SPLIT_Y, GRID_W, SPLIT_H, AG_PANEL, AG_BORDER);

    /* Sub-header bar */
    ag_rect(GRID_X + 1, SPLIT_Y + 1, GRID_W - 2, 16, AG_PANEL2);
    ag_rect(GRID_X + 1, SPLIT_Y + 17, GRID_W - 2, 1, AG_BORDER);
    ag_rect(GRID_X + 5, SPLIT_Y + 4, 3, 10, AG_ACCENT);

    char hdr[64];
    hdr[0] = 0;
    s_cat(hdr, (int)sizeof(hdr), t->title);
    s_cat(hdr, (int)sizeof(hdr), " (");
    s_cat_i64(hdr, (int)sizeof(hdr), (vu_i64)(qr->ok ? qr->res_count : 0));
    s_cat(hdr, (int)sizeof(hdr), "/");
    s_cat_i64(hdr, (int)sizeof(hdr), (vu_i64)t->nrows);
    s_cat(hdr, (int)sizeof(hdr), ")");
    ag_text_clip(GRID_X + 12, SPLIT_Y + 6, 316, hdr, AG_TEXT);

    /* Delete Selected Row button */
    if (qr->ok && st->sel_res_row >= 0 && st->sel_res_row < qr->res_count) {
        if (ag_button(GRID_X + GRID_W - 56, SPLIT_Y + 2, 52, 14, "- Del",
                      0, AG_DANGER, clicked, mx, my)) {
            int real_r = qr->res_rows[st->sel_res_row];
            if (table_delete_row(t, real_r)) {
                if (st->active_tab == 2) rebuild_csv_presets(st);
                run_query_and_report(st);
                set_status(st, "Deleted selected row from table");
                set_badge(st, "DEL ROW");
            }
        }
    }

    int pcols = (qr->ok && qr->proj_count > 0) ? qr->proj_count : t->ncols;
    int data_w = GRID_W - GRID_ROWNO_W - GRID_SB_W - 2;
    int col_w[MAX_COLS];
    compute_col_widths(t, qr, data_w, col_w);

    /* Column header bar */
    int hx = GRID_X + 1;
    ag_panel(hx, GRID_HDR_Y, GRID_ROWNO_W, GRID_HDR_H, 0x151c2bu, AG_BORDER);
    ag_text(hx + 7, GRID_HDR_Y + 5, "#", AG_MUTED);
    hx += GRID_ROWNO_W;

    for (int i = 0; i < pcols; ++i) {
        int col = (qr->ok && qr->proj_count > 0) ? qr->proj_cols[i] : i;
        int cw = col_w[i];
        int is_sort = (qr->ok && qr->has_order && qr->order_col == col);
        int is_metric = (col == active_col);

        unsigned hbg = is_sort ? ag_blend(AG_PANEL2, AG_ACCENT, 55) : 0x151c2bu;
        ag_panel(hx, GRID_HDR_Y, cw, GRID_HDR_H, hbg, AG_BORDER);
        if (is_metric) {
            ag_rect(hx + 1, GRID_HDR_Y + GRID_HDR_H - 2, cw - 2, 2, AG_ACCENT);
        }

        char clbl[MAX_COL_NAME + 4];
        s_copy(clbl, (int)sizeof(clbl), t->col_names[col]);
        if (is_sort) {
            s_cat(clbl, (int)sizeof(clbl), qr->order_desc ? " v" : " ^");
        }
        unsigned fg = is_sort ? 0xffffffu
                              : (t->col_types[col] == COL_NUM ? 0x93c5fdu : AG_TEXT);
        ag_text_clip(hx + 4, GRID_HDR_Y + 5, cw - 6, clbl, fg);

        if (clicked && ag_hit(mx, my, hx, GRID_HDR_Y, cw, GRID_HDR_H)) {
            toggle_sort_column(st, col);
        }
        hx += cw;
    }

    /* Data rows viewport */
    int data_h = GRID_VIS_ROWS * GRID_ROW_H;
    ag_rect(GRID_X + 1, GRID_DATA_Y, GRID_W - GRID_SB_W - 2, data_h, AG_WELL);

    if (!qr->ok) {
        ag_panel(GRID_X + 16, GRID_DATA_Y + 48, GRID_W - GRID_SB_W - 34, 48,
                 ag_blend(AG_WELL, AG_DANGER, 35), AG_DANGER);
        ag_text(GRID_X + 26, GRID_DATA_Y + 58, "SQL SYNTAX / QUERY ERROR", AG_DANGER);
        ag_text_clip(GRID_X + 26, GRID_DATA_Y + 74, GRID_W - GRID_SB_W - 54,
                     qr->err_msg, AG_TEXT);
    } else if (qr->res_count == 0) {
        ag_text(GRID_X + 90, GRID_DATA_Y + 74, "0 matching rows (try Reset or + Row)",
                AG_MUTED);
    } else {
        for (int vr = 0; vr < GRID_VIS_ROWS; ++vr) {
            int ri = st->row_scroll + vr;
            if (ri >= qr->res_count) break;
            int real_r = qr->res_rows[ri];
            int ry = GRID_DATA_Y + vr * GRID_ROW_H;
            int selected = (ri == st->sel_res_row);

            unsigned rbg = selected ? ag_blend(AG_PANEL2, AG_ACCENT, 70)
                                    : ((vr & 1) ? 0x101624u : AG_WELL);
            ag_rect(GRID_X + 1, ry, GRID_W - GRID_SB_W - 2, GRID_ROW_H, rbg);
            ag_rect(GRID_X + 1, ry + GRID_ROW_H - 1, GRID_W - GRID_SB_W - 2, 1,
                    0x172032u);
            if (selected) {
                ag_rect(GRID_X + 1, ry, 3, GRID_ROW_H - 1, AG_ACCENT);
            }

            /* Row number */
            char rno[8];
            ag_int_str(rno, (long)(ri + 1));
            ag_text_clip(GRID_X + 5, ry + 4, GRID_ROWNO_W - 5, rno,
                         selected ? AG_ACCENT : AG_MUTED);

            int cx = GRID_X + 1 + GRID_ROWNO_W;
            for (int i = 0; i < pcols; ++i) {
                int col = qr->proj_cols[i];
                int cw = col_w[i];
                const Cell *cell = &t->rows[real_r][col];

                /* Subtle vertical divider */
                ag_rect(cx, ry, 1, GRID_ROW_H - 1, 0x182235u);

                if (t->col_types[col] == COL_NUM && cell->is_num) {
                    /* Numeric cell: right-aligned and tinted */
                    unsigned nfg = AG_TEXT;
                    if (cell->num < 0) nfg = 0xf87171u;
                    else if (col == active_col) nfg = 0x7dd3fcu;
                    else if (col == qr->order_col && qr->has_order) nfg = AG_OK;

                    int tw = ag_slen(cell->text) * 6;
                    int tx = cx + cw - tw - 5;
                    if (tx < cx + 3) tx = cx + 3;
                    ag_text_clip(tx, ry + 4, cw - 6, cell->text, nfg);
                } else if (col == 1 && cell->text[0]) {
                    /* Color-coded pill for Category / Region column */
                    unsigned cc = category_color(cell->text);
                    int pw = ag_min(ag_slen(cell->text) * 6 + 10, cw - 6);
                    if (pw > 10) {
                        ag_rect(cx + 3, ry + 2, pw, GRID_ROW_H - 5,
                                ag_blend(rbg, cc, 48));
                        ag_rect(cx + 3, ry + 2, 2, GRID_ROW_H - 5, cc);
                        ag_text_clip(cx + 8, ry + 4, pw - 6, cell->text,
                                     ag_blend(cc, 0xffffffu, 70));
                    }
                } else {
                    unsigned tfg = (col == 0) ? (selected ? 0xffffffu : AG_TEXT)
                                              : 0xcbd5e1u;
                    ag_text_clip(cx + 4, ry + 4, cw - 6, cell->text, tfg);
                }
                cx += cw;
            }

            if (clicked &&
                ag_hit(mx, my, GRID_X + 1, ry, GRID_W - GRID_SB_W - 2, GRID_ROW_H)) {
                st->sel_res_row = ri;
                st->focus = FOCUS_NONE;
            }
        }
    }

    /* Vertical Scrollbar */
    int sb_y = GRID_HDR_Y;
    int sb_h = GRID_HDR_H + data_h;
    ag_panel(GRID_SB_X, sb_y, GRID_SB_W, sb_h, AG_PANEL, AG_BORDER);
    int track_y = sb_y + 15;
    int track_h = sb_h - 30;
    ag_rect(GRID_SB_X + 2, track_y, GRID_SB_W - 4, track_h, AG_WELL);

    int max_sc = ag_max((qr->ok ? qr->res_count : 0) - GRID_VIS_ROWS, 0);
    if (ag_button(GRID_SB_X, sb_y, GRID_SB_W, 15, "^", 0, AG_ACCENT,
                  clicked, mx, my)) {
        st->row_scroll = ag_clamp(st->row_scroll - 1, 0, max_sc);
    }
    if (ag_button(GRID_SB_X, sb_y + sb_h - 15, GRID_SB_W, 15, "v", 0, AG_ACCENT,
                  clicked, mx, my)) {
        st->row_scroll = ag_clamp(st->row_scroll + 1, 0, max_sc);
    }

    int total_r = ag_max(qr->ok ? qr->res_count : 1, 1);
    int thumb_h = (max_sc == 0) ? track_h
                                : ag_max((track_h * GRID_VIS_ROWS) / total_r, 18);
    int thumb_y = (max_sc == 0)
                      ? track_y
                      : track_y + ((track_h - thumb_h) * st->row_scroll) / max_sc;
    ag_panel(GRID_SB_X + 2, thumb_y, GRID_SB_W - 4, thumb_h,
             ag_blend(AG_PANEL2, AG_ACCENT, 110), AG_ACCENT);

    if (clicked && max_sc > 0 &&
        ag_hit(mx, my, GRID_SB_X, track_y, GRID_SB_W, track_h)) {
        int rel = ag_clamp(my - track_y - thumb_h / 2, 0, ag_max(track_h - thumb_h, 1));
        st->row_scroll = ag_clamp((rel * max_sc) / ag_max(track_h - thumb_h, 1),
                                  0, max_sc);
    }
}

static void draw_chart_pane(AppState *st, int clicked, int mx, int my) {
    const Table *t = &st->tables[st->active_tab];
    const QueryResult *qr = &st->qr;
    int mcol = qr->agg_col;

    ag_panel(CHART_X, SPLIT_Y, CHART_W, SPLIT_H, AG_PANEL, AG_BORDER);

    /* Sub-header bar */
    ag_rect(CHART_X + 1, SPLIT_Y + 1, CHART_W - 2, 16, AG_PANEL2);
    ag_rect(CHART_X + 1, SPLIT_Y + 17, CHART_W - 2, 1, AG_BORDER);
    ag_rect(CHART_X + 5, SPLIT_Y + 4, 3, 10, AG_ACCENT2);

    char chdr[40];
    chdr[0] = 0;
    s_cat(chdr, (int)sizeof(chdr), "CHART: ");
    s_cat(chdr, (int)sizeof(chdr), (mcol >= 0) ? t->col_names[mcol] : "None");
    ag_text_clip(CHART_X + 12, SPLIT_Y + 6, 170, chdr, AG_TEXT);

    if (ag_button(CHART_X + CHART_W - 38, SPLIT_Y + 2, 16, 14, "<",
                  0, AG_ACCENT2, clicked, mx, my)) {
        action_cycle_metric(st, -1);
    }
    if (ag_button(CHART_X + CHART_W - 20, SPLIT_Y + 2, 16, 14, ">",
                  0, AG_ACCENT2, clicked, mx, my)) {
        action_cycle_metric(st, 1);
    }

    /* Plot well */
    ag_panel(CHART_WELL_X, CHART_WELL_Y, CHART_WELL_W, CHART_WELL_H,
             AG_WELL, AG_BORDER);

    if (!qr->ok || mcol < 0 || qr->res_count == 0 || qr->agg_count == 0) {
        ag_text(CHART_WELL_X + 34, CHART_WELL_Y + 82, "No numeric rows to chart",
                AG_MUTED);
        return;
    }

    int start_ri = st->row_scroll;
    int bars = qr->res_count - start_ri;
    if (bars > CHART_MAX_BARS) bars = CHART_MAX_BARS;
    if (bars <= 0) return;

    /* Determine chart scale across all matching rows for stable comparison */
    vu_i64 vmin = qr->agg_min < 0 ? qr->agg_min : 0;
    vu_i64 vmax = qr->agg_max > 0 ? qr->agg_max : 0;
    if (vmax == vmin) vmax = vmin + FP_SCALE;
    vu_i64 span = vmax - vmin;
    if (span <= 0) span = FP_SCALE;

    int lbl_x = CHART_WELL_X + 4;
    int lbl_w = 56;
    int track_x = CHART_WELL_X + 63;
    int track_w = 112;
    int val_x = CHART_WELL_X + 178;
    int val_w = 40;

    /* Vertical gridlines at 25%, 50%, 75% */
    for (int g = 1; g <= 3; ++g) {
        int gx = track_x + (track_w * g) / 4;
        ag_rect(gx, CHART_WELL_Y + 2, 1, CHART_WELL_H - 4, 0x161f30u);
    }

    /* Zero baseline X (downscale span if huge to prevent 64-bit overflow) */
    vu_i64 scale_div = (span > 1000000000000LL) ? 1000LL : 1LL;
    vu_i64 s_span = span / scale_div;
    if (s_span <= 0) s_span = 1;

    int zero_x = track_x + (int)(((((-vmin) / scale_div) * (vu_i64)track_w) + s_span / 2) / s_span);
    zero_x = ag_clamp(zero_x, track_x, track_x + track_w);
    ag_rect(zero_x, CHART_WELL_Y + 2, 1, CHART_WELL_H - 4, AG_BORDER2);

    /* Dashed AVG vertical reference line */
    int avg_x = track_x + (int)(((((qr->agg_avg - vmin) / scale_div) * (vu_i64)track_w) + s_span / 2) / s_span);
    avg_x = ag_clamp(avg_x, track_x, track_x + track_w);
    for (int dy = 3; dy < CHART_WELL_H - 4; dy += 4) {
        ag_rect(avg_x, CHART_WELL_Y + dy, 1, 2, AG_WARN);
    }

    static const unsigned bar_pal[6] = {
        0x38bdf8u, 0x22c55eu, 0xa855f7u, 0x06b6d4u, 0xf59e0bu, 0x60a5fau
    };

    for (int i = 0; i < bars; ++i) {
        int ri = start_ri + i;
        int real_r = qr->res_rows[ri];
        int by = CHART_WELL_Y + 4 + i * CHART_BAR_STEP;
        int selected = (ri == st->sel_res_row);
        const Cell *vc = &t->rows[real_r][mcol];

        if (selected) {
            ag_rect(CHART_WELL_X + 1, by - 1, CHART_WELL_W - 2, 15,
                    ag_blend(AG_WELL, AG_ACCENT, 45));
        }

        /* Left row label (col 0) */
        ag_text_clip(lbl_x, by + 3, lbl_w, t->rows[real_r][0].text,
                     selected ? 0xffffffu : AG_MUTED);

        /* Bar track well */
        ag_rect(track_x, by + 2, track_w, 9, 0x111726u);

        if (vc->is_num) {
            vu_i64 v = vc->num;
            int vx = track_x + (int)(((((v - vmin) / scale_div) * (vu_i64)track_w) + s_span / 2) / s_span);
            vx = ag_clamp(vx, track_x, track_x + track_w);
            int bx0 = ag_min(zero_x, vx);
            int bw = ag_abs(vx - zero_x);
            if (bw < 2 && v != 0) bw = 2;

            unsigned col_bar;
            if (v < 0) {
                col_bar = 0xf87171u;
            } else if (t->ncols > 1 && t->col_types[1] == COL_TEXT &&
                       t->rows[real_r][1].text[0]) {
                col_bar = category_color(t->rows[real_r][1].text);
            } else {
                col_bar = bar_pal[i % 6];
            }

            if (bw > 0) {
                ag_grad_h(bx0, by + 2, bw, 9,
                          ag_blend(AG_WELL, col_bar, 130), col_bar);
                ag_rect((v < 0) ? bx0 : (bx0 + bw - 1), by + 2, 1, 9, 0xffffffu);
            }
            if (selected) {
                ag_frame(track_x - 1, by + 1, track_w + 2, 11, AG_ACCENT);
            }

            char vbuf[16];
            fp_format_compact(v, vbuf, (int)sizeof(vbuf));
            ag_text_clip(val_x, by + 3, val_w, vbuf,
                         selected ? AG_ACCENT : AG_TEXT);
        }

        if (clicked &&
            ag_hit(mx, my, CHART_WELL_X + 1, by - 1, CHART_WELL_W - 2, 15)) {
            st->sel_res_row = ri;
            st->focus = FOCUS_NONE;
        }
    }

    /* Footer scale & AVG legend */
    char s_min[16], s_avg[16], s_max[16];
    fp_format_compact(vmin, s_min, (int)sizeof(s_min));
    fp_format_compact(qr->agg_avg, s_avg, (int)sizeof(s_avg));
    fp_format_compact(vmax, s_max, (int)sizeof(s_max));

    int fy = SPLIT_Y + SPLIT_H - 12;
    ag_text_clip(CHART_WELL_X + 2, fy, 54, s_min, AG_MUTED);

    char avg_lbl[24];
    avg_lbl[0] = 0;
    s_cat(avg_lbl, (int)sizeof(avg_lbl), "AVG:");
    s_cat(avg_lbl, (int)sizeof(avg_lbl), s_avg);
    ag_text_clip(CHART_WELL_X + 64, fy, 84, avg_lbl, AG_WARN);

    char max_lbl[24];
    max_lbl[0] = 0;
    s_cat(max_lbl, (int)sizeof(max_lbl), "MAX:");
    s_cat(max_lbl, (int)sizeof(max_lbl), s_max);
    int mw = ag_slen(max_lbl) * 6;
    ag_text_clip(CHART_WELL_X + CHART_WELL_W - ag_min(mw, 72), fy, 72,
                 max_lbl, AG_ACCENT);
}

static void draw_add_row_modal(AppState *st, int clicked, int mx, int my) {
    const Table *t = &st->tables[st->active_tab];
    int nfields = ag_min(t->ncols, MAX_COLS);
    int row_step = (nfields > 6) ? 21 : 25;
    int box_h = (nfields > 6) ? 17 : 19;

    /* Dim studio background */
    ag_rect_a(0, 0, AG_W, AG_H, 0x000000u, 150);

    /* Modal panel */
    ag_panel(MODAL_X, MODAL_Y, MODAL_W, MODAL_H, AG_PANEL, AG_ACCENT);
    ag_rect(MODAL_X + 1, MODAL_Y + 1, MODAL_W - 2, 22, AG_PANEL2);
    ag_rect(MODAL_X + 1, MODAL_Y + 23, MODAL_W - 2, 1, AG_BORDER);
    ag_rect(MODAL_X + 6, MODAL_Y + 5, 4, 13, AG_OK);

    char title[48];
    title[0] = 0;
    s_cat(title, (int)sizeof(title), "ADD ROW TO ");
    s_cat(title, (int)sizeof(title), t->title);
    ag_text_clip(MODAL_X + 15, MODAL_Y + 9, MODAL_W - 50, title, AG_TEXT);

    if (ag_button(MODAL_X + MODAL_W - 24, MODAL_Y + 4, 18, 15, "X",
                  0, AG_DANGER, clicked, mx, my)) {
        st->focus = FOCUS_NONE;
        set_status(st, "Add Row cancelled");
        return;
    }

    int fy = MODAL_Y + 30;
    for (int i = 0; i < nfields; ++i) {
        int active = (i == st->modal_active_field);
        int text_off = (box_h - 7) / 2;
        ag_text_clip(MODAL_X + 14, fy + text_off, 92, t->col_names[i],
                     active ? AG_ACCENT : AG_TEXT);
        ag_text(MODAL_X + 108, fy + text_off,
                (t->col_types[i] == COL_NUM) ? "[NUM]" : "[TXT]",
                (t->col_types[i] == COL_NUM) ? 0x7dd3fcu : AG_MUTED);

        int bx = MODAL_X + 146;
        int bw = MODAL_W - 160;
        ag_panel(bx, fy, bw, box_h, AG_WELL, active ? AG_ACCENT : AG_BORDER);
        ag_text_clip(bx + 5, fy + text_off, bw - 14, st->modal_fields[i], AG_TEXT);
        if (active) {
            int cx = bx + 5 + ag_min(st->modal_lens[i] * 6, bw - 14);
            ag_rect(cx, fy + 3, 2, box_h - 6, AG_ACCENT);
        }

        if (clicked && ag_hit(mx, my, MODAL_X + 10, fy, MODAL_W - 20, row_step)) {
            st->modal_active_field = i;
        }
        fy += row_step;
    }

    if (st->modal_err[0]) {
        ag_text_clip(MODAL_X + 14, MODAL_Y + MODAL_H - 54, MODAL_W - 28,
                     st->modal_err, AG_DANGER);
    } else {
        ag_text_clip(MODAL_X + 14, MODAL_Y + MODAL_H - 54, MODAL_W - 28,
                     "Tab: Next field | Enter: Insert | Sample: Auto-fill",
                     AG_MUTED);
    }

    int btn_y = MODAL_Y + MODAL_H - 34;
    if (ag_button(MODAL_X + 14, btn_y, 96, 22, "Sample Fill",
                  0, AG_ACCENT2, clicked, mx, my)) {
        fill_modal_sample(st);
    }
    if (ag_button(MODAL_X + MODAL_W - 196, btn_y, 84, 22, "Cancel",
                  0, AG_BORDER2, clicked, mx, my)) {
        st->focus = FOCUS_NONE;
        set_status(st, "Add Row cancelled");
        return;
    }
    if (ag_button(MODAL_X + MODAL_W - 104, btn_y, 90, 22, "Insert Row",
                  1, AG_OK, clicked, mx, my)) {
        commit_add_row(st);
    }
}

static void render_studio(AppState *st, char *io_buf, int clicked, int mx, int my,
                          int *want_bmp_export) {
    int ui_click = (st->focus == FOCUS_MODAL) ? 0 : clicked;

    ag_clear(AG_BG);

    /* 1. Top Bar (Y = 0..23) */
    ag_topbar("VibeDB", "Relational SQL & Chart Studio", st->badge);

    /* 2. Dataset Tabs & Action Toolbar (Y = 24..46) */
    ag_rect(0, 24, AG_W, 23, AG_PANEL);
    ag_rect(0, 46, AG_W, 1, AG_BORDER);

    char tlbl[3][20];
    tlbl[0][0] = 0; s_cat(tlbl[0], 20, "Apps(");
    s_cat_i64(tlbl[0], 20, (vu_i64)st->tables[0].nrows); s_cat(tlbl[0], 20, ")");

    tlbl[1][0] = 0; s_cat(tlbl[1], 20, "Cities(");
    s_cat_i64(tlbl[1], 20, (vu_i64)st->tables[1].nrows); s_cat(tlbl[1], 20, ")");

    tlbl[2][0] = 0; s_cat(tlbl[2], 20, "CSV(");
    s_cat_i64(tlbl[2], 20, (vu_i64)st->tables[2].nrows); s_cat(tlbl[2], 20, ")");

    if (ag_button(6, TAB_Y, 72, TAB_H, tlbl[0], st->active_tab == 0, AG_ACCENT,
                  ui_click, mx, my)) {
        switch_tab(st, 0, io_buf);
    }
    if (ag_button(81, TAB_Y, 82, TAB_H, tlbl[1], st->active_tab == 1, AG_ACCENT2,
                  ui_click, mx, my)) {
        switch_tab(st, 1, io_buf);
    }
    if (ag_button(166, TAB_Y, 68, TAB_H, tlbl[2], st->active_tab == 2, AG_OK,
                  ui_click, mx, my)) {
        switch_tab(st, 2, io_buf);
    }

    ag_rect(239, 27, 1, 17, AG_BORDER2);

    if (ag_button(245, TAB_Y, 54, TAB_H, "+ Row", 0, AG_OK, ui_click, mx, my)) {
        open_add_row_modal(st);
    }
    if (ag_button(303, TAB_Y, 62, TAB_H, "Load CSV", 0, AG_ACCENT, ui_click, mx, my)) {
        action_load_csv(st, io_buf);
    }
    if (ag_button(369, TAB_Y, 62, TAB_H, "Exp CSV", 0, AG_OK, ui_click, mx, my)) {
        action_export_csv(st, io_buf);
    }
    if (ag_button(435, TAB_Y, 62, TAB_H, "Exp BMP", 0, AG_WARN, ui_click, mx, my)) {
        if (want_bmp_export) *want_bmp_export = 1;
    }

    const Table *t = &st->tables[st->active_tab];
    int mcol = st->qr.agg_col;
    char mlbl[20];
    mlbl[0] = 0;
    s_cat(mlbl, 20, "Col:");
    s_cat(mlbl, 20, (mcol >= 0) ? t->col_names[mcol] : "-");
    if (ag_button(501, TAB_Y, 85, TAB_H, mlbl, 0, AG_ACCENT2, ui_click, mx, my)) {
        action_cycle_metric(st, 1);
    }
    if (ag_button(590, TAB_Y, 44, TAB_H, "Quit", 0, AG_DANGER, ui_click, mx, my)) {
        st->quit = 1;
    }

    /* 3. Interactive SQL Query Bar (Y = 49..67) */
    ag_panel(6, SQL_Y, 32, SQL_H, AG_PANEL2, AG_BORDER);
    ag_text(10, SQL_Y + 6, "SQL>", AG_ACCENT);

    unsigned sql_bd = !st->qr.ok ? AG_DANGER
                                 : (st->focus == FOCUS_SQL ? AG_ACCENT : AG_BORDER);
    ag_panel(SQL_BOX_X, SQL_Y, SQL_BOX_W, SQL_H, AG_WELL, sql_bd);
    if (st->focus == FOCUS_SQL) {
        ag_rect(SQL_BOX_X + 1, SQL_Y + 1, 2, SQL_H - 2, AG_ACCENT);
    }

    /* Horizontal scroll for long SQL queries */
    int max_vis_chars = (SQL_BOX_W - 14) / 6;
    int start_ch = 0;
    if (st->sql_len > max_vis_chars) start_ch = st->sql_len - max_vis_chars;
    ag_text_clip(SQL_BOX_X + 6, SQL_Y + 6, SQL_BOX_W - 12,
                 st->sql_buf + start_ch, AG_TEXT);
    if (st->focus == FOCUS_SQL) {
        int vis_len = st->sql_len - start_ch;
        int cur_x = SQL_BOX_X + 6 + vis_len * 6;
        if (cur_x < SQL_BOX_X + SQL_BOX_W - 4) {
            ag_rect(cur_x, SQL_Y + 4, 2, 11, AG_ACCENT);
        }
    }

    if (ui_click && ag_hit(mx, my, SQL_BOX_X, SQL_Y, SQL_BOX_W, SQL_H)) {
        st->focus = FOCUS_SQL;
        set_status(st, "Editing SQL: Enter:Run | Ctrl+U:Clear | Tab:Blur | Esc:Quit");
    }

    if (ag_button(554, SQL_Y, 38, SQL_H, "Run", st->focus == FOCUS_SQL, AG_OK,
                  ui_click, mx, my)) {
        st->focus = FOCUS_NONE;
        st->row_scroll = 0;
        run_query_and_report(st);
    }
    if (ag_button(596, SQL_Y, 38, SQL_H, "Reset", 0, AG_WARN,
                  ui_click, mx, my)) {
        s_copy(st->sql_buf, SQL_MAX, "SELECT *");
        st->sql_len = 8;
        st->focus = FOCUS_NONE;
        st->row_scroll = 0;
        st->sel_res_row = 0;
        run_query_and_report(st);
    }

    /* 4. 6 One-Click Preset Query Buttons (Y = 71..87) */
    for (int i = 0; i < PRESET_COUNT; ++i) {
        int px = 6 + i * 105;
        const char *psql = get_preset_sql(st, st->active_tab, i);
        int is_act = (vu_stricmp(st->sql_buf, psql) == 0);
        if (ag_button(px, PRESET_Y, 101, PRESET_H,
                      get_preset_label(st->active_tab, i),
                      is_act, AG_ACCENT, ui_click, mx, my)) {
            apply_preset(st, i);
        }
    }

    /* 5. Live Aggregate Cards (Y = 91..120) */
    t = &st->tables[st->active_tab];
    mcol = st->qr.agg_col;
    const char *mname = (mcol >= 0) ? t->col_names[mcol] : "-";

    char v_cnt[20], v_sum[20], v_avg[20], v_min[20], v_max[20];
    v_cnt[0] = 0;
    s_cat_i64(v_cnt, 20, (vu_i64)(st->qr.ok ? st->qr.res_count : 0));
    s_cat(v_cnt, 20, " / ");
    s_cat_i64(v_cnt, 20, (vu_i64)t->nrows);

    if (st->qr.ok && st->qr.agg_count > 0) {
        fp_format(st->qr.agg_sum, v_sum, 20, 2);
        fp_format(st->qr.agg_avg, v_avg, 20, 2);
        fp_format(st->qr.agg_min, v_min, 20, 2);
        fp_format(st->qr.agg_max, v_max, 20, 2);
    } else {
        s_copy(v_sum, 20, "-");
        s_copy(v_avg, 20, "-");
        s_copy(v_min, 20, "-");
        s_copy(v_max, 20, "-");
    }

    draw_agg_card(6,   AGG_Y, 122, AGG_H, "COUNT", t->name, v_cnt, AG_ACCENT);
    draw_agg_card(132, AGG_Y, 122, AGG_H, "SUM",   mname,   v_sum, AG_OK);
    draw_agg_card(258, AGG_Y, 122, AGG_H, "AVG",   mname,   v_avg, AG_ACCENT2);
    draw_agg_card(384, AGG_Y, 122, AGG_H, "MIN",   mname,   v_min, AG_WARN);
    draw_agg_card(510, AGG_Y, 122, AGG_H, "MAX",   mname,   v_max, 0x06b6d4u);

    if (ui_click && ag_hit(mx, my, 132, AGG_Y, 500, AGG_H)) {
        action_cycle_metric(st, 1);
    }

    /* 6. Split Results View (Y = 124..339) */
    draw_grid_pane(st, ui_click, mx, my);
    draw_chart_pane(st, ui_click, mx, my);

    /* 7. Bottom Status Bar (Y = 342..359) */
    const char *hints = (st->focus == FOCUS_SQL)
                            ? "SQL EDIT | Enter:Run | Ctrl+U:Clr | Esc:Quit"
                            : "F:SQL 1-6:Preset +:Row S:CSV B:BMP Esc:Quit";
    ag_statusbar(st->status, hints);

    /* 8. Add Row Modal Overlay (if active) */
    if (st->focus == FOCUS_MODAL) {
        draw_add_row_modal(st, clicked, mx, my);
    }
}

/* =========================================================================
 * 9. Keyboard Event Handling
 * ========================================================================= */

static int handle_key(AppState *st, char *io_buf, int k, int *want_bmp_export) {
    if (k < 0 || k == 27) {
        st->quit = 1;
        return 0;
    }

    /* Ctrl+S saves CSV from any mode */
    if (k == 19) {
        action_export_csv(st, io_buf);
        return 1;
    }

    /* Add Row modal keyboard input */
    if (st->focus == FOCUS_MODAL) {
        const Table *t = &st->tables[st->active_tab];
        int nfields = ag_min(t->ncols, MAX_COLS);
        int f = st->modal_active_field;
        if (k == '\t') {
            st->modal_active_field = (f + 1) % ag_max(nfields, 1);
            return 1;
        }
        if (k == '\n' || k == '\r') {
            if (f + 1 < nfields) {
                st->modal_active_field = f + 1;
            } else {
                commit_add_row(st);
            }
            return 1;
        }
        if (k == '\b' || k == 127) {
            if (st->modal_lens[f] > 0) {
                st->modal_fields[f][--st->modal_lens[f]] = 0;
            }
            return 1;
        }
        if (k >= 32 && k <= 126) {
            if (st->modal_lens[f] < MAX_CELL_TEXT - 1) {
                st->modal_fields[f][st->modal_lens[f]++] = (char)k;
                st->modal_fields[f][st->modal_lens[f]] = 0;
            }
            return 1;
        }
        return 1;
    }

    /* SQL Query Bar editing input */
    if (st->focus == FOCUS_SQL) {
        if (k == '\n' || k == '\r') {
            st->row_scroll = 0;
            run_query_and_report(st);
            if (st->qr.ok) st->focus = FOCUS_NONE;
            return 1;
        }
        if (k == '\t') {
            st->focus = FOCUS_NONE;
            set_status(st, "SQL bar blurred (press F or click SQL bar to edit)");
            return 1;
        }
        if (k == 21) { /* Ctrl+U: clear query */
            st->sql_buf[0] = 0;
            st->sql_len = 0;
            return 1;
        }
        if (k == '\b' || k == 127) {
            if (st->sql_len > 0) {
                st->sql_buf[--st->sql_len] = 0;
            }
            return 1;
        }
        if (k >= 32 && k <= 126) {
            if (st->sql_len < SQL_MAX - 1) {
                st->sql_buf[st->sql_len++] = (char)k;
                st->sql_buf[st->sql_len] = 0;
            }
            return 1;
        }
        return 1;
    }

    /* Browse / Studio Command Mode */
    if (k == 'q' || k == 'Q') {
        st->quit = 1;
        return 0;
    }
    if (k == '/' || k == 'f' || k == 'F' || k == '\n' || k == '\r') {
        st->focus = FOCUS_SQL;
        set_status(st, "Editing SQL: Enter:Run | Ctrl+U:Clear | Tab:Blur | Esc:Quit");
        return 1;
    }
    if (k == '\t') {
        switch_tab(st, (st->active_tab + 1) % MAX_TABLES, io_buf);
        return 1;
    }
    if (k >= '1' && k <= '6') {
        apply_preset(st, k - '1');
        return 1;
    }
    if (k == '+' || k == '=' || k == 'a' || k == 'A') {
        open_add_row_modal(st);
        return 1;
    }
    if (k == 's' || k == 'S') {
        action_export_csv(st, io_buf);
        return 1;
    }
    if (k == 'v' || k == 'V') {
        action_export_vdb(st, io_buf);
        return 1;
    }
    if (k == 'b' || k == 'B') {
        if (want_bmp_export) *want_bmp_export = 1;
        return 1;
    }
    if (k == 'o' || k == 'O') {
        action_load_csv(st, io_buf);
        return 1;
    }
    if (k == 'm' || k == 'M') {
        action_cycle_metric(st, 1);
        return 1;
    }
    if (k == 'r' || k == 'R') {
        s_copy(st->sql_buf, SQL_MAX, "SELECT *");
        st->sql_len = 8;
        st->row_scroll = 0;
        st->sel_res_row = 0;
        run_query_and_report(st);
        return 1;
    }
    if (k == 'j' || k == 'J') {
        if (st->qr.ok && st->qr.res_count > 0) {
            if (st->sel_res_row + 1 < st->qr.res_count) st->sel_res_row++;
            if (st->sel_res_row >= st->row_scroll + GRID_VIS_ROWS)
                st->row_scroll = st->sel_res_row - GRID_VIS_ROWS + 1;
        }
        return 1;
    }
    if (k == 'k' || k == 'K') {
        if (st->qr.ok && st->qr.res_count > 0) {
            if (st->sel_res_row > 0) st->sel_res_row--;
            if (st->sel_res_row < st->row_scroll)
                st->row_scroll = st->sel_res_row;
        }
        return 1;
    }
    return 1;
}

/* =========================================================================
 * 10. CLI Help, Comprehensive Self-Test & Main Entry Point
 * ========================================================================= */

static void print_usage(void) {
    vibe_print(
        "VibeDB - Relational Database & SQL Query Studio (640x360)\n"
        "Usage: vibedb [OPTIONS] [FILE.csv | FILE.vdb]\n"
        "\n"
        "Options:\n"
        "  --help, -h     Show this help text\n"
        "  --self-test    Run SQL filter/sort/aggregate & CSV/VDB/BMP verification\n"
        "\n"
        "SQL Syntax:\n"
        "  SELECT <* | col1, col2, ...> [FROM apps|cities|csv]\n"
        "         [WHERE <col> =|!=|>|<|>=|<=|LIKE <val> [AND|OR ...]]\n"
        "         [ORDER BY <col> [ASC|DESC]] [LIMIT N]\n"
        "\n"
        "Controls:\n"
        "  Click / Tab    Switch tables, sort columns, run presets, select rows/bars\n"
        "  1-6            Run preset SQL queries 1..6\n"
        "  F / / / Enter  Edit SQL query bar (Enter runs, Ctrl+U clears)\n"
        "  + / A          Add Row modal\n"
        "  J / K          Navigate result rows    M  Cycle metric/chart column\n"
        "  S / Ctrl+S     Export filtered query CSV (/home/user/query.csv)\n"
        "  V              Export table VDB (/home/user/vibedb.vdb)\n"
        "  B              Export studio BMP (/home/user/vibedb.bmp)\n"
        "  O              Load CSV/VDB (/home/user/sheet.csv or argv[1])\n"
        "  Q / Esc        Quit cleanly\n"
    );
}

static int alloc_offscreen_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(IO_BUF_CAP);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

static void init_app_state(AppState *st, const char *custom_path) {
    vu_memset(st, 0, sizeof(*st));
    load_apps_table(&st->tables[0]);
    load_cities_table(&st->tables[1]);
    init_empty_csv_table(&st->tables[2]);

    st->active_tab = 0;
    st->active_metric[0] = 2; /* SizeKB */
    st->active_metric[1] = 4; /* Score */
    st->active_metric[2] = 2; /* Value */
    rebuild_csv_presets(st);

    s_copy(st->custom_path, VIBE_PATH_MAX,
           (custom_path && custom_path[0]) ? custom_path : "/home/user/sheet.csv");
    s_copy(st->sql_buf, SQL_MAX, "SELECT *");
    st->sql_len = 8;
    st->sel_res_row = 0;
    run_query_and_report(st);
}

static int st_fail(const char *msg) {
    vibe_print("vibedb: FAIL (");
    vibe_print(msg);
    vibe_print(")\n");
    return 1;
}

static unsigned fb_region_hash(int x0, int y0, int w, int h) {
    unsigned hv = 2166136261u;
    for (int y = y0; y < y0 + h; y += 3) {
        for (int x = x0; x < x0 + w; x += 3) {
            hv ^= ag_getpx(x, y);
            hv *= 16777619u;
        }
    }
    return hv;
}

static int run_self_test(void) {
    if (alloc_offscreen_buffers() < 0) return st_fail("offscreen alloc");

    AppState *st = (AppState *)vibe_alloc((unsigned)sizeof(AppState));
    char *io_buf = (char *)vibe_alloc(IO_BUF_CAP);
    if (!st || !io_buf) return st_fail("state alloc");

    init_app_state(st, "/home/user/sheet.csv");

    /* 1. Test WHERE >= + ORDER BY DESC + SUM/AVG/MIN/MAX on Apps Registry */
    s_copy(st->sql_buf, SQL_MAX, "SELECT * WHERE Rating >= 9.5 ORDER BY Rating DESC");
    if (!execute_sql(st, st->sql_buf)) return st_fail("apps WHERE/ORDER query");
    if (st->qr.res_count != 5) return st_fail("apps count != 5");
    if (vu_strcmp(st->tables[0].rows[st->qr.res_rows[0]][0].text, "VibeDB") != 0 ||
        vu_strcmp(st->tables[0].rows[st->qr.res_rows[1]][0].text, "VibePlot") != 0 ||
        vu_strcmp(st->tables[0].rows[st->qr.res_rows[2]][0].text, "ArtCraft") != 0) {
        return st_fail("apps DESC sort order");
    }
    if (st->qr.agg_col != 3 || st->qr.agg_sum != 48100LL ||
        st->qr.agg_avg != 9620LL || st->qr.agg_min != 9500LL ||
        st->qr.agg_max != 9800LL) {
        return st_fail("apps Rating aggregates");
    }

    /* Switch active metric to SizeKB on same filtered result and verify SUM/AVG */
    compute_aggregates(&st->tables[0], &st->qr, 2);
    if (st->qr.agg_sum != 702000LL || st->qr.agg_avg != 140400LL ||
        st->qr.agg_min != 96000LL || st->qr.agg_max != 164000LL) {
        return st_fail("apps SizeKB aggregates");
    }

    /* 2. Test SELECT projection + WHERE = + ORDER BY DESC + LIMIT */
    s_copy(st->sql_buf, SQL_MAX,
           "SELECT Name, SizeKB, Rating WHERE Category = Studio ORDER BY SizeKB DESC LIMIT 2");
    if (!execute_sql(st, st->sql_buf)) return st_fail("studio projection query");
    if (st->qr.proj_count != 3 || st->qr.res_count != 2) {
        return st_fail("studio projection/limit count");
    }
    if (vu_strcmp(st->tables[0].rows[st->qr.res_rows[0]][0].text, "WordCraft") != 0 ||
        vu_strcmp(st->tables[0].rows[st->qr.res_rows[1]][0].text, "GridCraft") != 0) {
        return st_fail("studio SizeKB DESC order");
    }
    if (st->qr.agg_sum != 252000LL || st->qr.agg_avg != 126000LL) {
        return st_fail("studio SizeKB SUM/AVG");
    }

    /* 3. Test compound WHERE < AND != */
    s_copy(st->sql_buf, SQL_MAX,
           "SELECT * WHERE SizeKB < 100 AND Category != System");
    if (!execute_sql(st, st->sql_buf) || st->qr.res_count != 3) {
        return st_fail("compound AND/!= query");
    }
    compute_aggregates(&st->tables[0], &st->qr, 2);
    if (st->qr.agg_sum != 258000LL || st->qr.agg_avg != 86000LL) {
        return st_fail("compound SizeKB SUM/AVG");
    }

    /* 4. Test FROM cities + WHERE Region = Europe + ORDER BY Score DESC */
    s_copy(st->sql_buf, SQL_MAX,
           "SELECT City, Region, PopK, Score FROM cities WHERE Region = Europe ORDER BY Score DESC");
    if (!execute_sql(st, st->sql_buf)) return st_fail("cities FROM query");
    if (st->active_tab != 1 || st->qr.res_count != 4) {
        return st_fail("cities Europe count");
    }
    if (vu_strcmp(st->tables[1].rows[st->qr.res_rows[0]][0].text, "Zurich") != 0 ||
        vu_strcmp(st->tables[1].rows[st->qr.res_rows[3]][0].text, "Lisbon") != 0) {
        return st_fail("cities Europe sort order");
    }
    if (st->qr.agg_sum != 366000LL || st->qr.agg_avg != 91500LL ||
        st->qr.agg_min != 88000LL || st->qr.agg_max != 96000LL) {
        return st_fail("cities Score aggregates");
    }

    /* 5. Test syntax error rejection */
    if (execute_sql(st, "SELECT * WHERE NoSuchCol > 10")) {
        return st_fail("invalid column should fail");
    }

    /* 6. Test CSV & VDB serialization + reload round-trip */
    st->active_tab = 0;
    s_copy(st->sql_buf, SQL_MAX, "SELECT * WHERE Rating >= 9.4 ORDER BY Rating DESC");
    st->sql_len = (int)vu_strlen(st->sql_buf);
    if (!execute_sql(st, st->sql_buf)) return st_fail("apps >=9.4 query");
    if (st->qr.res_count != 7) return st_fail("apps >=9.4 count != 7");

    unsigned csv_len = serialize_query_csv(&st->tables[0], &st->qr, io_buf, IO_BUF_CAP);
    if (csv_len < 40u) return st_fail("serialize csv empty");

    if (!parse_csv_buffer(&st->tables[2], io_buf, csv_len, "roundtrip.csv")) {
        return st_fail("parse csv roundtrip");
    }
    if (st->tables[2].nrows != 7 || st->tables[2].ncols != 5 ||
        st->tables[2].col_types[2] != COL_NUM || st->tables[2].col_types[3] != COL_NUM) {
        return st_fail("csv roundtrip schema/rows");
    }

    unsigned vdb_len = serialize_table_vdb(&st->tables[1], io_buf, IO_BUF_CAP);
    if (vdb_len < 40u || vu_strncmp(io_buf, "#VDB1", 5) != 0) {
        return st_fail("serialize vdb");
    }
    if (!parse_csv_buffer(&st->tables[2], io_buf, vdb_len, "cities.vdb") ||
        st->tables[2].nrows != 14 || st->tables[2].ncols != 5) {
        return st_fail("vdb roundtrip");
    }

    /* 6b. Test live row insert + delete on loaded table */
    st->active_tab = 2;
    open_add_row_modal(st);
    fill_modal_sample(st);
    if (!commit_add_row(st) || st->tables[2].nrows != 15) {
        return st_fail("add row insert");
    }
    if (!table_delete_row(&st->tables[2], 14) || st->tables[2].nrows != 14) {
        return st_fail("delete row");
    }
    st->active_tab = 0;
    s_copy(st->sql_buf, SQL_MAX, "SELECT * WHERE Rating >= 9.4 ORDER BY Rating DESC");
    st->sql_len = (int)vu_strlen(st->sql_buf);
    if (!execute_sql(st, st->sql_buf) || st->qr.res_count != 7) {
        return st_fail("apps re-query after crud");
    }

    /* 7. Save filtered query CSV to /home/user/vibedb-test.csv */
    const char *csv_path = "/home/user/vibedb-test.csv";
    csv_len = serialize_query_csv(&st->tables[0], &st->qr, io_buf, IO_BUF_CAP);
    long crc = vibe_save_file(csv_path, io_buf, csv_len);
    if (crc == -VIBE_EEXIST) {
        long rlen = vibe_read_file(csv_path, io_buf, IO_BUF_CAP - 1u);
        if (rlen < 20 || vu_strncmp(io_buf, "Name,Category,", 14) != 0) {
            return st_fail("existing test csv invalid");
        }
    } else if (crc < 0) {
        return st_fail("save vibedb-test.csv");
    }

    /* 8. Render full 640x360 studio frame offscreen & export /home/user/vibedb-test.bmp */
    st->active_tab = 0;
    st->sel_res_row = 0;
    st->row_scroll = 0;
    set_badge(st, "7 ROWS");
    set_status(st, "Self-Test: SELECT * WHERE Rating >= 9.4 ORDER BY Rating DESC");
    render_studio(st, io_buf, 0, 0, 0, (int *)0);

    unsigned h_grid = fb_region_hash(GRID_X + 4, GRID_DATA_Y + 4, 340, 140);
    unsigned h_chart = fb_region_hash(CHART_WELL_X + 4, CHART_WELL_Y + 4, 210, 140);
    if (h_grid == 0u || h_chart == 0u || h_grid == h_chart) {
        return st_fail("offscreen render check");
    }

    const char *bmp_path = "/home/user/vibedb-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc == -VIBE_EEXIST) {
        long rd = vibe_read_file(bmp_path, ag_io_scratch, IO_BUF_CAP);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != 160u ||
            ag_rd32(ag_io_scratch + 22) != 90u ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            return st_fail("existing test bmp invalid");
        }
    } else if (brc < 54) {
        return st_fail("save vibedb-test.bmp");
    }

    vibe_print("vibedb: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    const char *load_path = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibedb: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_usage();
            return 1;
        }
        load_path = argv[i];
    }

    AppState *st = (AppState *)vibe_alloc((unsigned)sizeof(AppState));
    char *io_buf = (char *)vibe_alloc(IO_BUF_CAP);
    if (!st || !io_buf) {
        vibe_print("vibedb: out of memory\n");
        return 1;
    }

    init_app_state(st, load_path);

    /* If argv[1] provided, load it and switch to CSV tab; else probe /home/user/sheet.csv */
    if (load_path) {
        action_load_csv(st, io_buf);
    } else if (vibe_file_size(st->custom_path) > 0) {
        if (load_table_from_file(&st->tables[2], io_buf, st->custom_path) >= 0) {
            st->active_metric[2] = table_first_num_col(&st->tables[2]);
            rebuild_csv_presets(st);
        }
    }

    if (ag_init() < 0) {
        vibe_print("vibedb: failed to open 640x360 canvas\n");
        return 1;
    }

    int dirty = 1;
    while (!st->quit) {
        int want_bmp = 0;

        /* Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { st->quit = 1; break; }
            if (k == 0) break;
            if (!handle_key(st, io_buf, (int)k, &want_bmp)) break;
            dirty = 1;
        }
        if (st->quit) break;

        /* Drain mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { st->quit = 1; break; }
            if (clk == 0) break;
            long mx = vibe_mouse_x();
            long my = vibe_mouse_y();
            if (mx < 0 || my < 0) { st->quit = 1; break; }
            render_studio(st, io_buf, 1, (int)mx, (int)my, &want_bmp);
            dirty = 1;
            if (st->quit) break;
        }
        if (st->quit) break;

        if (want_bmp) {
            render_studio(st, io_buf, 0, 0, 0, (int *)0);
            char saved[VIBE_PATH_MAX];
            long brc = save_unique_bmp("/home/user/vibedb", saved, (int)sizeof(saved));
            if (brc >= 0) {
                char msg[96];
                msg[0] = 0;
                s_cat(msg, (int)sizeof(msg), "Saved BMP -> ");
                s_cat(msg, (int)sizeof(msg), saved);
                set_status(st, msg);
                set_badge(st, "BMP OK");
            } else {
                set_status(st, "BMP export failed (check /home/user space)");
                set_badge(st, "ERR");
            }
            dirty = 1;
        }

        if (dirty) {
            render_studio(st, io_buf, 0, 0, 0, (int *)0);
            if (ag_present() < 0) break;
            dirty = 0;
        } else {
            if (vibe_sleep(16) < 0) break;
        }
    }

    return 0;
}
