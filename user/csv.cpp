/* Freestanding C++23 CSV table formatter, statistics analyzer & query tool
 * for VibeOS (/bin/csv). RFC-4180 aware, zero host libc/STL dependencies. */
#include "vibe_util.h"

namespace {

static constexpr unsigned OUT_BUF_CAP = 4096u;
static constexpr vu_u32 MAX_FILTERS = 16u;

struct OutBuf {
    char buf[OUT_BUF_CAP];
    unsigned pos;
    unsigned fd;

    void init(unsigned target_fd) {
        pos = 0;
        fd = target_fd;
    }

    void flush() {
        if (pos > 0) {
            vibe_write(fd, buf, pos);
            pos = 0;
        }
    }

    void putc(char c) {
        if (pos >= OUT_BUF_CAP) flush();
        buf[pos++] = c;
    }

    void write(const char *s, unsigned long n) {
        unsigned long off = 0;
        while (off < n) {
            if (pos >= OUT_BUF_CAP) flush();
            unsigned space = OUT_BUF_CAP - pos;
            unsigned chunk = (n - off > space) ? space : (unsigned)(n - off);
            vu_memcpy(buf + pos, s + off, chunk);
            pos += chunk;
            off += chunk;
        }
    }

    void puts(const char *s) {
        write(s, vu_strlen(s));
    }

    void repeat(char c, vu_u32 count) {
        while (count > 0) {
            if (pos >= OUT_BUF_CAP) flush();
            unsigned space = OUT_BUF_CAP - pos;
            unsigned chunk = (count > space) ? space : count;
            vu_memset(buf + pos, (unsigned char)c, chunk);
            pos += chunk;
            count -= chunk;
        }
    }

    void print_u64(vu_u64 v) {
        char tmp[24];
        unsigned n = 0;
        do {
            tmp[n++] = (char)('0' + (v % 10ull));
            v /= 10ull;
        } while (v != 0ull);
        while (n > 0) putc(tmp[--n]);
    }
};

static OutBuf g_out;

static void err_puts(const char *s) {
    unsigned long n = vu_strlen(s);
    unsigned long off = 0;
    while (off < n) {
        unsigned chunk = (n - off > VIBE_IO_MAX) ? VIBE_IO_MAX : (unsigned)(n - off);
        vibe_write(2, s + off, chunk);
        off += chunk;
    }
}

template <typename T>
static T *alloc_array(vu_u32 count) {
    if (count == 0) return nullptr;
    unsigned long bytes = (unsigned long)count * sizeof(T);
    if (bytes > 0xfffffffful) return nullptr;
    return static_cast<T *>(vibe_alloc(static_cast<unsigned>(bytes)));
}

static bool is_ws(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

static bool eq_exact(const char *a, vu_u32 alen, const char *b, vu_u32 blen) {
    if (alen != blen) return false;
    for (vu_u32 i = 0; i < alen; ++i) {
        if (a[i] != b[i]) return false;
    }
    return true;
}

static bool eq_ci(const char *a, vu_u32 alen, const char *b, vu_u32 blen) {
    if (alen != blen) return false;
    for (vu_u32 i = 0; i < alen; ++i) {
        if (vu_tolower(a[i]) != vu_tolower(b[i])) return false;
    }
    return true;
}

static bool contains_ci(const char *hay, vu_u32 hlen, const char *needle, vu_u32 nlen) {
    if (nlen == 0) return true;
    if (nlen > hlen) return false;
    vu_u32 limit = hlen - nlen;
    for (vu_u32 i = 0; i <= limit; ++i) {
        bool match = true;
        for (vu_u32 j = 0; j < nlen; ++j) {
            if (vu_tolower(hay[i + j]) != vu_tolower(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

static bool parse_pos_u32(const char *s, vu_u32 len, vu_u32 &out) {
    if (len == 0) return false;
    vu_u64 val = 0;
    for (vu_u32 i = 0; i < len; ++i) {
        if (!is_digit(s[i])) return false;
        val = val * 10ull + (vu_u64)(s[i] - '0');
        if (val > 0xffffffffull) return false;
    }
    if (val == 0) return false;
    out = (vu_u32)val;
    return true;
}

static void trim_span(const char *s, vu_u32 len, const char *&out_s, vu_u32 &out_len) {
    vu_u32 b = 0;
    while (b < len && is_ws(s[b])) ++b;
    vu_u32 e = len;
    while (e > b && is_ws(s[e - 1])) --e;
    out_s = s + b;
    out_len = e - b;
}

/* Display sanitization for aligned ASCII table output.
 * Collapses CRLF/LF/CR/TAB to single spaces and control bytes to '?'. */
static vu_u32 cell_display_width(const char *s, vu_u32 len) {
    vu_u32 w = 0;
    for (vu_u32 i = 0; i < len; ++i) {
        if (s[i] == '\r' && i + 1 < len && s[i + 1] == '\n') continue;
        ++w;
    }
    return w;
}

static void write_cell_sanitized(OutBuf &out, const char *s, vu_u32 len) {
    for (vu_u32 i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)s[i];
        if (c == '\r') {
            if (i + 1 < len && s[i + 1] == '\n') continue;
            out.putc(' ');
        } else if (c == '\n' || c == '\t') {
            out.putc(' ');
        } else if (c < 0x20u || c == 0x7Fu) {
            out.putc('?');
        } else {
            out.putc((char)c);
        }
    }
}

/* Freestanding IEEE-754 double helpers (SSE2 only, no libm/libgcc). */
static bool is_finite_double(double x) {
    vu_u64 bits = __builtin_bit_cast(vu_u64, x);
    return (bits & 0x7FF0000000000000ull) != 0x7FF0000000000000ull;
}

static bool is_nan_double(double x) {
    vu_u64 bits = __builtin_bit_cast(vu_u64, x);
    return ((bits & 0x7FF0000000000000ull) == 0x7FF0000000000000ull) &&
           ((bits & 0x000FFFFFFFFFFFFFull) != 0ull);
}

static double pow10_pos(unsigned e) {
    double result = 1.0;
    double base = 10.0;
    while (e > 0u) {
        if (e & 1u) result *= base;
        e >>= 1u;
        if (e > 0u) base *= base;
    }
    return result;
}

static bool parse_double(const char *raw, vu_u32 raw_len, double &out) {
    const char *s = nullptr;
    vu_u32 len = 0;
    trim_span(raw, raw_len, s, len);
    if (len == 0) return false;

    vu_u32 i = 0;
    bool neg = false;
    if (s[i] == '-') {
        neg = true;
        ++i;
    } else if (s[i] == '+') {
        ++i;
    }
    if (i >= len) return false;

    vu_u64 mant = 0;
    int exp10 = 0;
    bool has_digits = false;

    while (i < len && is_digit(s[i])) {
        has_digits = true;
        unsigned d = (unsigned)(s[i] - '0');
        if (mant <= 900000000000000000ull) {
            mant = mant * 10ull + d;
        } else if (exp10 < 10000) {
            ++exp10;
        }
        ++i;
    }

    if (i < len && s[i] == '.') {
        ++i;
        while (i < len && is_digit(s[i])) {
            has_digits = true;
            unsigned d = (unsigned)(s[i] - '0');
            if (mant <= 900000000000000000ull) {
                mant = mant * 10ull + d;
                if (exp10 > -10000) --exp10;
            }
            ++i;
        }
    }

    if (!has_digits) return false;

    if (i < len && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        bool exp_neg = false;
        if (i < len && (s[i] == '-' || s[i] == '+')) {
            exp_neg = (s[i] == '-');
            ++i;
        }
        if (i >= len || !is_digit(s[i])) return false;
        int e_val = 0;
        while (i < len && is_digit(s[i])) {
            if (e_val < 10000) e_val = e_val * 10 + (s[i] - '0');
            ++i;
        }
        exp10 += exp_neg ? -e_val : e_val;
    }

    if (i != len) return false;

    if (mant == 0ull) {
        out = 0.0;
        return true;
    }

    if (exp10 > 310) return false;
    if (exp10 < -350) {
        out = 0.0;
        return true;
    }

    double v = (double)(vu_i64)mant;
    if (exp10 > 0) {
        v *= pow10_pos((unsigned)exp10);
    } else if (exp10 < 0) {
        int rem = -exp10;
        while (rem > 0) {
            unsigned step = (rem > 300) ? 300u : (unsigned)rem;
            v /= pow10_pos(step);
            rem -= (int)step;
        }
    }

    if (!is_finite_double(v)) return false;
    if (neg && v != 0.0) v = -v;
    out = v;
    return true;
}

static vu_u32 fmt_u64_buf(vu_u64 v, char *dst, vu_u32 cap) {
    char tmp[24];
    vu_u32 n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ull));
        v /= 10ull;
    } while (v != 0ull);
    vu_u32 out = 0;
    while (n > 0 && out + 1 < cap) dst[out++] = tmp[--n];
    if (cap > 0) dst[out] = '\0';
    return out;
}

static vu_u32 fmt_str_buf(const char *s, char *dst, vu_u32 cap) {
    vu_u32 n = 0;
    while (s[n] && n + 1 < cap) {
        dst[n] = s[n];
        ++n;
    }
    if (cap > 0) dst[n] = '\0';
    return n;
}

static vu_u32 fmt_double_buf(double v, char *dst, vu_u32 cap) {
    if (cap < 8) return 0;
    if (is_nan_double(v)) return fmt_str_buf("nan", dst, cap);
    if (!is_finite_double(v)) return fmt_str_buf(v < 0.0 ? "-inf" : "inf", dst, cap);

    if (v == 0.0) return fmt_str_buf("0", dst, cap);

    bool neg = v < 0.0;
    double a = neg ? -v : v;
    vu_u32 p = 0;

    if (a >= 1e-4 && a < 1e11) {
        vu_i64 scaled = (vu_i64)(a * 10000.0 + 0.5);
        if (scaled == 0) return fmt_str_buf("0", dst, cap);
        if (neg && p + 1 < cap) dst[p++] = '-';
        vu_u64 int_part = (vu_u64)scaled / 10000ull;
        vu_u32 frac_part = (vu_u32)((vu_u64)scaled % 10000ull);
        p += fmt_u64_buf(int_part, dst + p, cap - p);
        if (frac_part != 0u && p + 6 < cap) {
            dst[p++] = '.';
            char f[4];
            f[0] = (char)('0' + (frac_part / 1000u) % 10u);
            f[1] = (char)('0' + (frac_part / 100u) % 10u);
            f[2] = (char)('0' + (frac_part / 10u) % 10u);
            f[3] = (char)('0' + frac_part % 10u);
            vu_u32 flen = 4;
            while (flen > 0 && f[flen - 1] == '0') --flen;
            for (vu_u32 k = 0; k < flen; ++k) dst[p++] = f[k];
        }
        dst[p] = '\0';
        return p;
    }

    /* Scientific notation for very large or very small magnitudes. */
    int exp10 = 0;
    while (a >= 1e16 && exp10 < 350) { a /= 1e16; exp10 += 16; }
    while (a >= 10.0 && exp10 < 350) { a /= 10.0; exp10 += 1; }
    while (a < 1e-16 && exp10 > -350) { a *= 1e16; exp10 -= 16; }
    while (a < 1.0 && exp10 > -350) { a *= 10.0; exp10 -= 1; }

    vu_u32 scaled = (vu_u32)(a * 10000.0 + 0.5);
    if (scaled >= 100000u) {
        scaled = (scaled + 5u) / 10u;
        ++exp10;
    }

    if (neg && p + 1 < cap) dst[p++] = '-';
    if (p + 1 < cap) dst[p++] = (char)('0' + (scaled / 10000u) % 10u);
    vu_u32 frac_part = scaled % 10000u;
    if (frac_part != 0u && p + 6 < cap) {
        dst[p++] = '.';
        char f[4];
        f[0] = (char)('0' + (frac_part / 1000u) % 10u);
        f[1] = (char)('0' + (frac_part / 100u) % 10u);
        f[2] = (char)('0' + (frac_part / 10u) % 10u);
        f[3] = (char)('0' + frac_part % 10u);
        vu_u32 flen = 4;
        while (flen > 0 && f[flen - 1] == '0') --flen;
        for (vu_u32 k = 0; k < flen; ++k) dst[p++] = f[k];
    }
    if (p + 2 < cap) {
        dst[p++] = 'e';
        dst[p++] = (exp10 < 0) ? '-' : '+';
    }
    unsigned abs_e = (unsigned)(exp10 < 0 ? -exp10 : exp10);
    if (abs_e < 10u && p + 1 < cap) dst[p++] = '0';
    p += fmt_u64_buf(abs_e, dst + p, cap - p);
    dst[p] = '\0';
    return p;
}

/* CSV table structures backed by vibe_alloc. */
struct Cell {
    const char *data;
    vu_u32 len;
};

struct Row {
    vu_u32 start;
    vu_u32 count;
};

struct CsvTable {
    Row *rows;
    Cell *cells;
    char *text;
    vu_u32 num_rows;
    vu_u32 total_cells;
    vu_u32 text_bytes;
    vu_u32 max_cols;
};

static Cell get_cell(const CsvTable &tbl, vu_u32 row, vu_u32 col) {
    if (row >= tbl.num_rows || col >= tbl.rows[row].count) {
        Cell empty;
        empty.data = "";
        empty.len = 0;
        return empty;
    }
    return tbl.cells[tbl.rows[row].start + col];
}

/* Two-pass RFC-4180 parser: Pass 1 counts exact dimensions, Pass 2 populates
 * vibe_alloc'd buffers using the identical state machine. */
template <bool Store>
static void parse_csv_pass(const char *src, unsigned long size, char delim, CsvTable &tbl) {
    unsigned long pos = 0;
    if (size >= 3 &&
        (vu_u8)src[0] == 0xEFu &&
        (vu_u8)src[1] == 0xBBu &&
        (vu_u8)src[2] == 0xBFu) {
        pos = 3;
    }

    vu_u32 row_idx = 0;
    vu_u32 cell_idx = 0;
    vu_u32 text_off = 0;
    vu_u32 max_cols = 0;

    while (pos < size) {
        vu_u32 row_start_cell = cell_idx;
        vu_u32 col_count = 0;

        for (;;) {
            vu_u32 field_start_text = text_off;

            unsigned long peek = pos;
            while (peek < size && (src[peek] == ' ' || src[peek] == '\t') && src[peek] != delim) {
                ++peek;
            }

            if (peek < size && src[peek] == '"') {
                pos = peek + 1;
                while (pos < size) {
                    char c = src[pos];
                    if (c == '"') {
                        if (pos + 1 < size && src[pos + 1] == '"') {
                            if constexpr (Store) tbl.text[text_off] = '"';
                            ++text_off;
                            pos += 2;
                        } else {
                            ++pos;
                            break;
                        }
                    } else {
                        if constexpr (Store) tbl.text[text_off] = c;
                        ++text_off;
                        ++pos;
                    }
                }
                unsigned long after = pos;
                while (after < size && (src[after] == ' ' || src[after] == '\t') && src[after] != delim) {
                    ++after;
                }
                if (after >= size || src[after] == delim || src[after] == '\r' || src[after] == '\n') {
                    pos = after;
                } else {
                    while (pos < size && src[pos] != delim && src[pos] != '\r' && src[pos] != '\n') {
                        if constexpr (Store) tbl.text[text_off] = src[pos];
                        ++text_off;
                        ++pos;
                    }
                }
            } else {
                while (pos < size && src[pos] != delim && src[pos] != '\r' && src[pos] != '\n') {
                    if constexpr (Store) tbl.text[text_off] = src[pos];
                    ++text_off;
                    ++pos;
                }
            }

            vu_u32 field_len = text_off - field_start_text;
            if constexpr (Store) {
                tbl.text[text_off] = '\0';
                tbl.cells[cell_idx].data = tbl.text + field_start_text;
                tbl.cells[cell_idx].len = field_len;
            }
            ++text_off;
            ++cell_idx;
            ++col_count;

            if (pos < size && src[pos] == delim) {
                ++pos;
                continue;
            }
            if (pos < size && src[pos] == '\r') {
                ++pos;
                if (pos < size && src[pos] == '\n') ++pos;
            } else if (pos < size && src[pos] == '\n') {
                ++pos;
            }
            break;
        }

        if constexpr (Store) {
            tbl.rows[row_idx].start = row_start_cell;
            tbl.rows[row_idx].count = col_count;
        }
        if (col_count > max_cols) max_cols = col_count;
        ++row_idx;
    }

    if constexpr (!Store) {
        tbl.num_rows = row_idx;
        tbl.total_cells = cell_idx;
        tbl.text_bytes = text_off;
        tbl.max_cols = max_cols;
    }
}

static bool parse_csv(const char *src, unsigned long size, char delim, CsvTable &tbl) {
    tbl.rows = nullptr;
    tbl.cells = nullptr;
    tbl.text = nullptr;
    tbl.num_rows = 0;
    tbl.total_cells = 0;
    tbl.text_bytes = 0;
    tbl.max_cols = 0;

    parse_csv_pass<false>(src, size, delim, tbl);
    if (tbl.num_rows == 0) return true;

    tbl.rows = alloc_array<Row>(tbl.num_rows);
    tbl.cells = alloc_array<Cell>(tbl.total_cells);
    tbl.text = alloc_array<char>(tbl.text_bytes);
    if (!tbl.rows || !tbl.cells || !tbl.text) return false;

    parse_csv_pass<true>(src, size, delim, tbl);
    return true;
}

/* Resolve a column by exact header name, case-insensitive header name,
 * trimmed case-insensitive header name, or 1-based column index. */
static bool resolve_column(const CsvTable &tbl, const char *spec, vu_u32 spec_len, vu_u32 &col_out) {
    if (spec_len == 0 || tbl.num_rows == 0 || tbl.max_cols == 0) return false;

    vu_u32 hdr_cols = tbl.rows[0].count;
    for (vu_u32 c = 0; c < hdr_cols; ++c) {
        Cell h = get_cell(tbl, 0, c);
        if (eq_exact(h.data, h.len, spec, spec_len)) {
            col_out = c;
            return true;
        }
    }
    for (vu_u32 c = 0; c < hdr_cols; ++c) {
        Cell h = get_cell(tbl, 0, c);
        if (eq_ci(h.data, h.len, spec, spec_len)) {
            col_out = c;
            return true;
        }
    }
    const char *ts = nullptr;
    vu_u32 tslen = 0;
    trim_span(spec, spec_len, ts, tslen);
    for (vu_u32 c = 0; c < hdr_cols; ++c) {
        Cell h = get_cell(tbl, 0, c);
        const char *th = nullptr;
        vu_u32 thlen = 0;
        trim_span(h.data, h.len, th, thlen);
        if (tslen > 0 && eq_ci(th, thlen, ts, tslen)) {
            col_out = c;
            return true;
        }
    }

    vu_u32 idx1 = 0;
    if (parse_pos_u32(spec, spec_len, idx1) && idx1 <= tbl.max_cols) {
        col_out = idx1 - 1u;
        return true;
    }
    return false;
}

static bool print_table(OutBuf &out, const CsvTable &tbl,
                        const vu_u32 *vis_rows, vu_u32 vis_count, bool filtered) {
    if (tbl.max_cols == 0 || vis_count == 0) return true;

    vu_u32 *widths = alloc_array<vu_u32>(tbl.max_cols);
    vu_u8 *right_align = alloc_array<vu_u8>(tbl.max_cols);
    if (!widths || !right_align) {
        err_puts("csv: out of memory\n");
        return false;
    }

    for (vu_u32 c = 0; c < tbl.max_cols; ++c) {
        widths[c] = 1u;
        right_align[c] = 0u;
    }

    for (vu_u32 i = 0; i < vis_count; ++i) {
        vu_u32 r = vis_rows[i];
        for (vu_u32 c = 0; c < tbl.max_cols; ++c) {
            Cell cell = get_cell(tbl, r, c);
            vu_u32 w = cell_display_width(cell.data, cell.len);
            if (w > widths[c]) widths[c] = w;
        }
    }

    /* Right-align columns whose non-empty data cells are all numeric. */
    if (vis_count > 1) {
        for (vu_u32 c = 0; c < tbl.max_cols; ++c) {
            bool any_non_empty = false;
            bool all_numeric = true;
            for (vu_u32 i = 1; i < vis_count; ++i) {
                Cell cell = get_cell(tbl, vis_rows[i], c);
                const char *ts = nullptr;
                vu_u32 tlen = 0;
                trim_span(cell.data, cell.len, ts, tlen);
                if (tlen == 0) continue;
                any_non_empty = true;
                double dummy = 0.0;
                if (!parse_double(ts, tlen, dummy)) {
                    all_numeric = false;
                    break;
                }
            }
            if (any_non_empty && all_numeric) right_align[c] = 1u;
        }
    }

    auto emit_row = [&](vu_u32 row_idx) {
        for (vu_u32 c = 0; c < tbl.max_cols; ++c) {
            if (c > 0) out.puts(" | ");
            Cell cell = get_cell(tbl, row_idx, c);
            vu_u32 w = cell_display_width(cell.data, cell.len);
            vu_u32 pad = (widths[c] > w) ? (widths[c] - w) : 0u;
            bool last = (c + 1 == tbl.max_cols);
            if (right_align[c]) {
                out.repeat(' ', pad);
                write_cell_sanitized(out, cell.data, cell.len);
            } else {
                write_cell_sanitized(out, cell.data, cell.len);
                if (!last) out.repeat(' ', pad);
            }
        }
        out.putc('\n');
    };

    /* Header row + separator line */
    emit_row(vis_rows[0]);
    for (vu_u32 c = 0; c < tbl.max_cols; ++c) {
        if (c > 0) out.puts("-+-");
        out.repeat('-', widths[c]);
    }
    out.putc('\n');

    /* Data rows */
    for (vu_u32 i = 1; i < vis_count; ++i) {
        emit_row(vis_rows[i]);
    }

    if (filtered && vis_count == 1) {
        out.puts("(0 matching rows)\n");
    }
    return true;
}

static void print_column(OutBuf &out, const CsvTable &tbl,
                         const vu_u32 *vis_rows, vu_u32 vis_count, vu_u32 col) {
    for (vu_u32 i = 0; i < vis_count; ++i) {
        Cell cell = get_cell(tbl, vis_rows[i], col);
        out.write(cell.data, cell.len);
        out.putc('\n');
    }
}

struct ColStats {
    vu_u32 count;
    vu_u32 num_count;
    double sum;
    double comp; /* Kahan compensation */
    double min_v;
    double max_v;
};

struct StatRowFmt {
    const char *name;
    vu_u32 name_len;
    char col_idx[16];
    char count[24];
    char num_count[24];
    char sum[32];
    char avg[32];
    char min_v[32];
    char max_v[32];
    vu_u32 col_idx_len;
    vu_u32 count_len;
    vu_u32 num_count_len;
    vu_u32 sum_len;
    vu_u32 avg_len;
    vu_u32 min_len;
    vu_u32 max_len;
};

static bool print_stats(OutBuf &out, const CsvTable &tbl,
                        const vu_u32 *vis_rows, vu_u32 vis_count,
                        bool has_col, vu_u32 only_col, bool filtered) {
    if (tbl.max_cols == 0) return true;

    vu_u32 start_col = has_col ? only_col : 0u;
    vu_u32 end_col = has_col ? (only_col + 1u) : tbl.max_cols;
    vu_u32 n_cols = end_col - start_col;

    ColStats *stats = alloc_array<ColStats>(n_cols);
    StatRowFmt *rows = alloc_array<StatRowFmt>(n_cols);
    vu_u32 *widths = alloc_array<vu_u32>(8u);
    if (!stats || !rows || !widths) {
        err_puts("csv: out of memory\n");
        return false;
    }

    for (vu_u32 k = 0; k < n_cols; ++k) {
        stats[k].count = 0;
        stats[k].num_count = 0;
        stats[k].sum = 0.0;
        stats[k].comp = 0.0;
        stats[k].min_v = 0.0;
        stats[k].max_v = 0.0;
    }

    for (vu_u32 i = 1; i < vis_count; ++i) {
        vu_u32 r = vis_rows[i];
        for (vu_u32 k = 0; k < n_cols; ++k) {
            vu_u32 c = start_col + k;
            Cell cell = get_cell(tbl, r, c);
            const char *ts = nullptr;
            vu_u32 tlen = 0;
            trim_span(cell.data, cell.len, ts, tlen);
            if (tlen == 0) continue;

            ++stats[k].count;
            double val = 0.0;
            if (parse_double(ts, tlen, val)) {
                if (stats[k].num_count == 0) {
                    stats[k].sum = val;
                    stats[k].comp = 0.0;
                    stats[k].min_v = val;
                    stats[k].max_v = val;
                } else {
                    if (is_finite_double(stats[k].sum)) {
                        double y = val - stats[k].comp;
                        double t = stats[k].sum + y;
                        if (is_finite_double(t)) {
                            stats[k].comp = (t - stats[k].sum) - y;
                        } else {
                            stats[k].comp = 0.0;
                        }
                        stats[k].sum = t;
                    } else {
                        stats[k].sum += val;
                    }
                    if (val < stats[k].min_v) stats[k].min_v = val;
                    if (val > stats[k].max_v) stats[k].max_v = val;
                }
                ++stats[k].num_count;
            }
        }
    }

    static const char *const headers[8] = {
        "Col", "Name", "Count", "Numeric", "Sum", "Avg", "Min", "Max"
    };
    static const vu_u8 align_r[8] = { 1, 0, 1, 1, 1, 1, 1, 1 };

    for (vu_u32 h = 0; h < 8u; ++h) {
        widths[h] = (vu_u32)vu_strlen(headers[h]);
    }

    for (vu_u32 k = 0; k < n_cols; ++k) {
        vu_u32 c = start_col + k;
        Cell hdr = get_cell(tbl, 0, c);
        StatRowFmt &sr = rows[k];
        if (hdr.len > 0) {
            sr.name = hdr.data;
            sr.name_len = hdr.len;
        } else {
            sr.name = "(unnamed)";
            sr.name_len = 9u;
        }

        sr.col_idx_len = fmt_u64_buf((vu_u64)c + 1ull, sr.col_idx, sizeof(sr.col_idx));
        sr.count_len = fmt_u64_buf(stats[k].count, sr.count, sizeof(sr.count));
        sr.num_count_len = fmt_u64_buf(stats[k].num_count, sr.num_count, sizeof(sr.num_count));

        if (stats[k].num_count > 0) {
            double avg = stats[k].sum / (double)stats[k].num_count;
            sr.sum_len = fmt_double_buf(stats[k].sum, sr.sum, sizeof(sr.sum));
            sr.avg_len = fmt_double_buf(avg, sr.avg, sizeof(sr.avg));
            sr.min_len = fmt_double_buf(stats[k].min_v, sr.min_v, sizeof(sr.min_v));
            sr.max_len = fmt_double_buf(stats[k].max_v, sr.max_v, sizeof(sr.max_v));
        } else {
            sr.sum_len = fmt_str_buf("-", sr.sum, sizeof(sr.sum));
            sr.avg_len = fmt_str_buf("-", sr.avg, sizeof(sr.avg));
            sr.min_len = fmt_str_buf("-", sr.min_v, sizeof(sr.min_v));
            sr.max_len = fmt_str_buf("-", sr.max_v, sizeof(sr.max_v));
        }

        vu_u32 nw = cell_display_width(sr.name, sr.name_len);
        if (sr.col_idx_len > widths[0]) widths[0] = sr.col_idx_len;
        if (nw > widths[1]) widths[1] = nw;
        if (sr.count_len > widths[2]) widths[2] = sr.count_len;
        if (sr.num_count_len > widths[3]) widths[3] = sr.num_count_len;
        if (sr.sum_len > widths[4]) widths[4] = sr.sum_len;
        if (sr.avg_len > widths[5]) widths[5] = sr.avg_len;
        if (sr.min_len > widths[6]) widths[6] = sr.min_len;
        if (sr.max_len > widths[7]) widths[7] = sr.max_len;
    }

    auto emit_field = [&](vu_u32 col, const char *s, vu_u32 len, bool sanitize) {
        if (col > 0) out.puts(" | ");
        vu_u32 w = sanitize ? cell_display_width(s, len) : len;
        vu_u32 pad = (widths[col] > w) ? (widths[col] - w) : 0u;
        if (align_r[col]) {
            out.repeat(' ', pad);
            if (sanitize) write_cell_sanitized(out, s, len);
            else out.write(s, len);
        } else {
            if (sanitize) write_cell_sanitized(out, s, len);
            else out.write(s, len);
            if (col < 7u) out.repeat(' ', pad);
        }
    };

    for (vu_u32 h = 0; h < 8u; ++h) {
        emit_field(h, headers[h], (vu_u32)vu_strlen(headers[h]), false);
    }
    out.putc('\n');
    for (vu_u32 h = 0; h < 8u; ++h) {
        if (h > 0) out.puts("-+-");
        out.repeat('-', widths[h]);
    }
    out.putc('\n');

    for (vu_u32 k = 0; k < n_cols; ++k) {
        const StatRowFmt &sr = rows[k];
        emit_field(0, sr.col_idx, sr.col_idx_len, false);
        emit_field(1, sr.name, sr.name_len, true);
        emit_field(2, sr.count, sr.count_len, false);
        emit_field(3, sr.num_count, sr.num_count_len, false);
        emit_field(4, sr.sum, sr.sum_len, false);
        emit_field(5, sr.avg, sr.avg_len, false);
        emit_field(6, sr.min_v, sr.min_len, false);
        emit_field(7, sr.max_v, sr.max_len, false);
        out.putc('\n');
    }

    vu_u32 total_data = (tbl.num_rows > 0) ? (tbl.num_rows - 1u) : 0u;
    vu_u32 shown_data = (vis_count > 0) ? (vis_count - 1u) : 0u;
    out.puts("Rows: ");
    out.print_u64(shown_data);
    if (filtered) {
        out.puts(" matched / ");
        out.print_u64(total_data);
        out.puts(" total");
    }
    out.puts(" | Columns: ");
    out.print_u64(tbl.max_cols);
    out.putc('\n');
    return true;
}

struct FilterSpec {
    const char *col_str;
    vu_u32 col_len;
    const char *val_str;
    vu_u32 val_len;
    vu_u32 col_idx;
};

static void print_usage(unsigned fd) {
    static const char usage[] =
        "usage: run csv [OPTIONS] FILE\n"
        "  run csv FILE              pretty-print aligned ASCII table\n"
        "  run csv -s FILE           per-column summary statistics\n"
        "  run csv -c COL FILE       print column (1-based index or header name)\n"
        "  run csv -f COL=VAL FILE   filter rows (case-insensitive substring)\n"
        "  -d CHAR                   field delimiter (default ',', supports \\t)\n"
        "  -h                        show this help\n";
    vibe_write(fd, usage, sizeof(usage) - 1u);
}

static bool parse_filter_arg(const char *arg, FilterSpec &out) {
    unsigned long eq = 0;
    while (arg[eq] && arg[eq] != '=') ++eq;
    if (!arg[eq] || eq == 0) return false;
    out.col_str = arg;
    out.col_len = (vu_u32)eq;
    out.val_str = arg + eq + 1;
    out.val_len = (vu_u32)vu_strlen(out.val_str);
    out.col_idx = 0;
    return true;
}

} /* namespace */

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage(2);
        return 2;
    }

    bool mode_stats = false;
    const char *col_spec = nullptr;
    const char *file_path = nullptr;
    char delim = ',';
    FilterSpec filters[MAX_FILTERS];
    vu_u32 num_filters = 0;
    bool end_opts = false;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!end_opts && arg[0] == '-' && arg[1] != '\0') {
            if (vu_strcmp(arg, "--") == 0) {
                end_opts = true;
                continue;
            }
            if (vu_strcmp(arg, "-h") == 0 || vu_strcmp(arg, "--help") == 0) {
                print_usage(1);
                return 0;
            }
            if (vu_strcmp(arg, "-s") == 0) {
                mode_stats = true;
                continue;
            }
            if (arg[1] == 'c') {
                const char *val = (arg[2] != '\0') ? (arg + 2) : nullptr;
                if (!val) {
                    if (i + 1 >= argc) {
                        err_puts("csv: -c requires a column argument\n");
                        print_usage(2);
                        return 2;
                    }
                    val = argv[++i];
                }
                col_spec = val;
                continue;
            }
            if (arg[1] == 'f') {
                const char *val = (arg[2] != '\0') ? (arg + 2) : nullptr;
                if (!val) {
                    if (i + 1 >= argc) {
                        err_puts("csv: -f requires COL=VAL\n");
                        print_usage(2);
                        return 2;
                    }
                    val = argv[++i];
                }
                if (num_filters >= MAX_FILTERS) {
                    err_puts("csv: too many -f filters\n");
                    return 2;
                }
                if (!parse_filter_arg(val, filters[num_filters])) {
                    err_puts("csv: invalid filter (expected COL=VAL): ");
                    err_puts(val);
                    err_puts("\n");
                    return 2;
                }
                ++num_filters;
                continue;
            }
            if (arg[1] == 'd') {
                const char *val = (arg[2] != '\0') ? (arg + 2) : nullptr;
                if (!val) {
                    if (i + 1 >= argc) {
                        err_puts("csv: -d requires a delimiter character\n");
                        print_usage(2);
                        return 2;
                    }
                    val = argv[++i];
                }
                if (val[0] == '\\' && val[1] == 't' && val[2] == '\0') {
                    delim = '\t';
                } else if (val[0] != '\0' && val[1] == '\0' &&
                           val[0] != '"' && val[0] != '\r' && val[0] != '\n') {
                    delim = val[0];
                } else {
                    err_puts("csv: invalid delimiter: ");
                    err_puts(val);
                    err_puts("\n");
                    return 2;
                }
                continue;
            }
            err_puts("csv: unknown option: ");
            err_puts(arg);
            err_puts("\n");
            print_usage(2);
            return 2;
        }

        if (file_path != nullptr) {
            err_puts("csv: unexpected extra argument: ");
            err_puts(arg);
            err_puts("\n");
            print_usage(2);
            return 2;
        }
        file_path = arg;
    }

    if (!file_path) {
        err_puts("csv: missing FILE argument\n");
        print_usage(2);
        return 2;
    }

    long fsize = vibe_file_size(file_path);
    if (fsize < 0) {
        err_puts("csv: cannot read ");
        err_puts(file_path);
        if (fsize == -VIBE_ENOENT) err_puts(": not found\n");
        else if (fsize == -VIBE_EISDIR) err_puts(": is a directory\n");
        else if (fsize == -VIBE_EACCES) err_puts(": permission denied\n");
        else err_puts("\n");
        return 1;
    }
    if (fsize > 16 * 1024 * 1024) {
        err_puts("csv: file too large (max 16 MiB): ");
        err_puts(file_path);
        err_puts("\n");
        return 1;
    }

    unsigned long raw_len = 0;
    char *raw = vu_read_all(file_path, &raw_len);
    if (!raw) {
        err_puts("csv: failed to read ");
        err_puts(file_path);
        err_puts("\n");
        return 1;
    }

    CsvTable tbl;
    if (!parse_csv(raw, raw_len, delim, tbl)) {
        err_puts("csv: out of memory\n");
        return 1;
    }

    g_out.init(1);

    if (tbl.num_rows == 0) {
        if (col_spec || num_filters > 0) {
            err_puts("csv: empty file, column not found\n");
            return 1;
        }
        g_out.puts("(empty csv)\n");
        g_out.flush();
        return 0;
    }

    vu_u32 target_col = 0;
    if (col_spec) {
        if (!resolve_column(tbl, col_spec, (vu_u32)vu_strlen(col_spec), target_col)) {
            err_puts("csv: column not found: ");
            err_puts(col_spec);
            err_puts("\n");
            return 1;
        }
    }

    for (vu_u32 f = 0; f < num_filters; ++f) {
        if (!resolve_column(tbl, filters[f].col_str, filters[f].col_len, filters[f].col_idx)) {
            err_puts("csv: filter column not found: ");
            vibe_write(2, filters[f].col_str, filters[f].col_len);
            err_puts("\n");
            return 1;
        }
    }

    vu_u32 *vis_rows = alloc_array<vu_u32>(tbl.num_rows);
    if (!vis_rows) {
        err_puts("csv: out of memory\n");
        return 1;
    }

    vu_u32 vis_count = 0;
    vis_rows[vis_count++] = 0; /* always include header row */
    for (vu_u32 r = 1; r < tbl.num_rows; ++r) {
        bool keep = true;
        for (vu_u32 f = 0; f < num_filters; ++f) {
            Cell c = get_cell(tbl, r, filters[f].col_idx);
            if (!contains_ci(c.data, c.len, filters[f].val_str, filters[f].val_len)) {
                keep = false;
                break;
            }
        }
        if (keep) vis_rows[vis_count++] = r;
    }

    bool ok = true;
    if (mode_stats) {
        ok = print_stats(g_out, tbl, vis_rows, vis_count, col_spec != nullptr, target_col, num_filters > 0);
    } else if (col_spec) {
        print_column(g_out, tbl, vis_rows, vis_count, target_col);
    } else {
        ok = print_table(g_out, tbl, vis_rows, vis_count, num_filters > 0);
    }

    g_out.flush();
    return ok ? 0 : 1;
}
