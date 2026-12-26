// Native x86-64 VibeOS text formatter, line numberer, and word-frequency analyzer.
#include "vibe_util.h"

namespace {

constexpr unsigned OUT_BUF_CAP = 8192u;
constexpr unsigned DEFAULT_WIDTH = 72u;
constexpr unsigned MIN_WIDTH = 1u;
constexpr unsigned MAX_WIDTH = 4096u;
constexpr unsigned DEFAULT_TOP_K = 15u;
constexpr unsigned MAX_TOP_K = 100000u;
constexpr unsigned MAX_WORD_LEN = 128u;
constexpr unsigned INIT_TABLE_CAP = 1024u;
constexpr unsigned INIT_ARENA_CAP = 32768u;
constexpr unsigned MAX_ARENA_CAP = 16u * 1024u * 1024u;
constexpr unsigned MAX_TABLE_CAP = 1u << 20;

static char stdout_buf[OUT_BUF_CAP];

static unsigned digits_u64(unsigned long v) {
    unsigned d = 1u;
    while (v >= 10ul) {
        v /= 10ul;
        ++d;
    }
    return d;
}

class Writer {
public:
    void init(const char *save_path) {
        path_ = save_path;
        buf_pos_ = 0u;
        save_buf_ = nullptr;
        save_len_ = 0u;
        save_cap_ = 0u;
        overflow_ = false;
        oom_ = false;
    }

    void write(const char *s, unsigned long n) {
        if (!n) return;
        if (path_) {
            append_save(s, n);
            return;
        }
        unsigned long off = 0ul;
        while (off < n) {
            unsigned space = OUT_BUF_CAP - buf_pos_;
            if (space == 0u) {
                flush_stdout();
                space = OUT_BUF_CAP;
            }
            unsigned chunk = (n - off > (unsigned long)space) ? space : (unsigned)(n - off);
            vu_memcpy(stdout_buf + buf_pos_, s + off, chunk);
            buf_pos_ += chunk;
            off += chunk;
        }
    }

    void str(const char *s) {
        write(s, vu_strlen(s));
    }

    void ch(char c) {
        write(&c, 1ul);
    }

    void repeat(char c, unsigned long n) {
        char block[64];
        unsigned fill = (n > sizeof(block)) ? (unsigned)sizeof(block) : (unsigned)n;
        if (fill > 0u) vu_memset(block, c, fill);
        while (n > 0ul) {
            unsigned chunk = (n > sizeof(block)) ? (unsigned)sizeof(block) : (unsigned)n;
            write(block, chunk);
            n -= chunk;
        }
    }

    void uint_val(unsigned long v) {
        char tmp[24];
        unsigned n = 0u;
        do {
            tmp[n++] = (char)('0' + (v % 10ul));
            v /= 10ul;
        } while (v);
        char rev[24];
        for (unsigned i = 0u; i < n; ++i) rev[i] = tmp[n - 1u - i];
        write(rev, n);
    }

    void uint_right(unsigned long v, unsigned width) {
        unsigned d = digits_u64(v);
        if (d < width) repeat(' ', width - d);
        uint_val(v);
    }

    bool finish() {
        if (!path_) {
            flush_stdout();
            return true;
        }
        if (oom_) {
            vibe_print("fmt: out of memory while buffering output\n");
            return false;
        }
        if (overflow_) {
            vibe_print("fmt: output exceeds maximum save size (65536 bytes)\n");
            return false;
        }
        const char empty = 0;
        const void *src = save_buf_ ? (const void *)save_buf_ : (const void *)&empty;
        long res = vibe_save_file(path_, src, save_len_);
        if (res < 0) {
            vibe_print("fmt: cannot save ");
            vibe_print(path_);
            if (res == -VIBE_EEXIST) vibe_print(": file already exists\n");
            else if (res == -VIBE_EACCES) vibe_print(": path must be under /home/user\n");
            else if (res == -VIBE_ENOSPC) vibe_print(": filesystem full\n");
            else if (res == -VIBE_ENAMETOOLONG) vibe_print(": path too long\n");
            else if (res == -VIBE_EINVAL) vibe_print(": invalid path or size\n");
            else vibe_print(": write error\n");
            return false;
        }
        vibe_print("fmt: saved ");
        vibe_print_uint(save_len_);
        vibe_print(" bytes to ");
        vibe_print(path_);
        vibe_print("\n");
        return true;
    }

private:
    void flush_stdout() {
        if (buf_pos_ > 0u) {
            vibe_write(1u, stdout_buf, buf_pos_);
            buf_pos_ = 0u;
        }
    }

    void append_save(const char *s, unsigned long n) {
        if (overflow_ || oom_) return;
        if (n > (unsigned long)VIBE_IO_MAX || save_len_ > VIBE_IO_MAX - (unsigned)n) {
            overflow_ = true;
            return;
        }
        unsigned need = save_len_ + (unsigned)n;
        if (need > save_cap_) {
            unsigned ncap = (save_cap_ == 0u) ? 8192u : save_cap_;
            while (ncap < need) {
                ncap *= 2u;
                if (ncap > VIBE_IO_MAX) {
                    ncap = VIBE_IO_MAX;
                    break;
                }
            }
            char *nbuf = (char *)vibe_alloc(ncap);
            if (!nbuf) {
                oom_ = true;
                return;
            }
            if (save_buf_ && save_len_ > 0u) vu_memcpy(nbuf, save_buf_, save_len_);
            save_buf_ = nbuf;
            save_cap_ = ncap;
        }
        vu_memcpy(save_buf_ + save_len_, s, n);
        save_len_ += (unsigned)n;
    }

    const char *path_;
    unsigned buf_pos_;
    char *save_buf_;
    unsigned save_len_;
    unsigned save_cap_;
    bool overflow_;
    bool oom_;
};

static void print_usage() {
    vibe_print("usage:\n");
    vibe_print("  run fmt [-w WIDTH] [-o /home/user/OUT] FILE\n");
    vibe_print("  run fmt -n [-o /home/user/OUT] FILE\n");
    vibe_print("  run fmt -f [-k TOP] [-o /home/user/OUT] FILE\n");
    vibe_print("options:\n");
    vibe_print("  -w WIDTH  wrap paragraphs to WIDTH columns (default 72)\n");
    vibe_print("  -n        number lines with right-aligned width\n");
    vibe_print("  -f        case-insensitive word frequency and ASCII bar chart\n");
    vibe_print("  -k TOP    show top TOP words with -f (default 15)\n");
    vibe_print("  -o PATH   save output to a new file under /home/user\n");
}

static bool is_hspace(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

static void run_wrap(const char *data, unsigned long size, unsigned width, Writer &out) {
    unsigned long col = 0ul;
    bool in_para = false;
    unsigned long i = 0ul;

    while (i < size) {
        unsigned long ls = i;
        while (i < size && data[i] != '\n') ++i;
        unsigned long le = i;
        if (i < size && data[i] == '\n') ++i;

        unsigned long p = ls;
        while (p < le && is_hspace(data[p])) ++p;

        if (p == le) {
            // Blank line: terminate current paragraph and preserve break.
            if (in_para) {
                out.ch('\n');
                in_para = false;
                col = 0ul;
            }
            out.ch('\n');
            continue;
        }

        while (p < le) {
            while (p < le && is_hspace(data[p])) ++p;
            if (p >= le) break;
            unsigned long ws = p;
            while (p < le && !is_hspace(data[p])) ++p;
            unsigned long wlen = p - ws;

            if (col == 0ul) {
                out.write(data + ws, wlen);
                col = wlen;
                in_para = true;
            } else if (col + 1ul + wlen <= (unsigned long)width) {
                out.ch(' ');
                out.write(data + ws, wlen);
                col += 1ul + wlen;
            } else {
                out.ch('\n');
                out.write(data + ws, wlen);
                col = wlen;
            }
        }
    }

    if (in_para) out.ch('\n');
}

static void run_number(const char *data, unsigned long size, Writer &out) {
    unsigned long total_lines = 0ul;
    for (unsigned long i = 0ul; i < size;) {
        ++total_lines;
        while (i < size && data[i] != '\n') ++i;
        if (i < size && data[i] == '\n') ++i;
    }
    if (total_lines == 0ul) return;

    unsigned num_w = digits_u64(total_lines);
    if (num_w < 4u) num_w = 4u;

    unsigned long line_no = 0ul;
    for (unsigned long i = 0ul; i < size;) {
        ++line_no;
        unsigned long ls = i;
        while (i < size && data[i] != '\n') ++i;
        unsigned long le = i;
        if (i < size && data[i] == '\n') ++i;
        while (le > ls && data[le - 1ul] == '\r') --le;

        out.uint_right(line_no, num_w);
        out.str("  ");
        out.write(data + ls, le - ls);
        out.ch('\n');
    }
}

struct WordSlot {
    vu_u64 hash;
    vu_u32 off;
    vu_u32 len;
    vu_u32 count;
    vu_u32 used;
};

class WordTable {
public:
    bool init() {
        cap_ = INIT_TABLE_CAP;
        unique_ = 0u;
        total_ = 0ul;
        arena_cap_ = INIT_ARENA_CAP;
        arena_len_ = 0u;

        slots_ = (WordSlot *)vibe_alloc(cap_ * (unsigned)sizeof(WordSlot));
        if (!slots_) return false;
        arena_ = (char *)vibe_alloc(arena_cap_);
        if (!arena_) return false;
        return true;
    }

    bool add(const char *word, unsigned len) {
        if ((unsigned long)(unique_ + 1u) * 10ul >= (unsigned long)cap_ * 7ul) {
            if (!grow_table()) return false;
        }
        vu_u64 h = fnv1a(word, len);
        vu_u32 mask = cap_ - 1u;
        vu_u32 idx = (vu_u32)h & mask;

        for (;;) {
            WordSlot &s = slots_[idx];
            if (!s.used) {
                if (!ensure_arena(len + 1u)) return false;
                vu_u32 off = arena_len_;
                vu_memcpy(arena_ + off, word, len);
                arena_[off + len] = 0;
                arena_len_ += len + 1u;

                s.hash = h;
                s.off = off;
                s.len = len;
                s.count = 1u;
                s.used = 1u;
                ++unique_;
                ++total_;
                return true;
            }
            if (s.hash == h && s.len == len &&
                vu_memcmp(arena_ + s.off, word, len) == 0) {
                ++s.count;
                ++total_;
                return true;
            }
            idx = (idx + 1u) & mask;
        }
    }

    vu_u32 cap() const { return cap_; }
    vu_u32 unique() const { return unique_; }
    unsigned long total() const { return total_; }
    const WordSlot &slot(vu_u32 idx) const { return slots_[idx]; }
    const char *word_ptr(const WordSlot &s) const { return arena_ + s.off; }

private:
    static vu_u64 fnv1a(const char *s, unsigned len) {
        vu_u64 h = 14695981039346656037ull;
        for (unsigned i = 0u; i < len; ++i) {
            h ^= (vu_u8)s[i];
            h *= 1099511628211ull;
        }
        return h;
    }

    bool grow_table() {
        if (cap_ >= MAX_TABLE_CAP) return false;
        vu_u32 ncap = cap_ * 2u;
        WordSlot *nslots = (WordSlot *)vibe_alloc(ncap * (unsigned)sizeof(WordSlot));
        if (!nslots) return false;

        vu_u32 nmask = ncap - 1u;
        for (vu_u32 i = 0u; i < cap_; ++i) {
            if (!slots_[i].used) continue;
            vu_u32 idx = (vu_u32)slots_[i].hash & nmask;
            while (nslots[idx].used) idx = (idx + 1u) & nmask;
            nslots[idx].hash = slots_[i].hash;
            nslots[idx].off = slots_[i].off;
            nslots[idx].len = slots_[i].len;
            nslots[idx].count = slots_[i].count;
            nslots[idx].used = 1u;
        }
        slots_ = nslots;
        cap_ = ncap;
        return true;
    }

    bool ensure_arena(unsigned need) {
        if (need <= arena_cap_ - arena_len_) return true;
        if (need > MAX_ARENA_CAP || arena_len_ > MAX_ARENA_CAP - need) return false;
        unsigned target = arena_len_ + need;
        unsigned ncap = arena_cap_;
        while (ncap < target) {
            if (ncap >= MAX_ARENA_CAP / 2u) {
                ncap = MAX_ARENA_CAP;
                break;
            }
            ncap *= 2u;
        }
        char *narena = (char *)vibe_alloc(ncap);
        if (!narena) return false;
        if (arena_len_ > 0u) vu_memcpy(narena, arena_, arena_len_);
        arena_ = narena;
        arena_cap_ = ncap;
        return true;
    }

    WordSlot *slots_;
    vu_u32 cap_;
    vu_u32 unique_;
    unsigned long total_;
    char *arena_;
    unsigned arena_cap_;
    unsigned arena_len_;
};

static bool is_alnum(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

static bool is_word_char(char c) {
    return is_alnum(c) || c == '\'';
}

// Returns true if slot a should appear AFTER slot b in descending frequency order.
static bool is_worse(const WordTable &tbl, vu_u32 a_idx, vu_u32 b_idx) {
    const WordSlot &a = tbl.slot(a_idx);
    const WordSlot &b = tbl.slot(b_idx);
    if (a.count != b.count) return a.count < b.count;
    unsigned min_len = (a.len < b.len) ? a.len : b.len;
    int cmp = vu_memcmp(tbl.word_ptr(a), tbl.word_ptr(b), min_len);
    if (cmp != 0) return cmp > 0;
    return a.len > b.len;
}

static void sift_down(const WordTable &tbl, vu_u32 *order, vu_u32 root, vu_u32 limit) {
    for (;;) {
        vu_u32 left = root * 2u + 1u;
        if (left >= limit) break;
        vu_u32 worst = root;
        if (is_worse(tbl, order[left], order[worst])) worst = left;
        vu_u32 right = left + 1u;
        if (right < limit && is_worse(tbl, order[right], order[worst])) worst = right;
        if (worst == root) break;
        vu_u32 tmp = order[root];
        order[root] = order[worst];
        order[worst] = tmp;
        root = worst;
    }
}

static void heapsort_words(const WordTable &tbl, vu_u32 *order, vu_u32 n) {
    if (n < 2u) return;
    for (vu_u32 i = n / 2u; i > 0u; --i) {
        sift_down(tbl, order, i - 1u, n);
    }
    for (vu_u32 end = n - 1u; end > 0u; --end) {
        vu_u32 tmp = order[0];
        order[0] = order[end];
        order[end] = tmp;
        sift_down(tbl, order, 0u, end);
    }
}

static bool run_freq(const char *data, unsigned long size, unsigned top_k, Writer &out) {
    WordTable tbl;
    if (!tbl.init()) {
        vibe_print("fmt: out of memory\n");
        return false;
    }

    char wbuf[MAX_WORD_LEN];
    unsigned long i = 0ul;
    while (i < size) {
        while (i < size && !is_word_char(data[i])) ++i;
        if (i >= size) break;

        unsigned long start = i;
        while (i < size && is_word_char(data[i])) ++i;
        unsigned long end = i;

        while (start < end && data[start] == '\'') ++start;
        while (end > start && data[end - 1ul] == '\'') --end;
        if (start >= end) continue;

        bool has_alnum = false;
        unsigned wlen = 0u;
        for (unsigned long k = start; k < end; ++k) {
            char c = data[k];
            if (is_alnum(c)) has_alnum = true;
            if (wlen < MAX_WORD_LEN) wbuf[wlen++] = vu_tolower(c);
        }
        if (!has_alnum || wlen == 0u) continue;

        if (!tbl.add(wbuf, wlen)) {
            vibe_print("fmt: out of memory\n");
            return false;
        }
    }

    vu_u32 unique = tbl.unique();
    if (unique == 0u) {
        out.str("Words: 0 total, 0 unique\n");
        return true;
    }

    vu_u32 *order = (vu_u32 *)vibe_alloc(unique * (unsigned)sizeof(vu_u32));
    if (!order) {
        vibe_print("fmt: out of memory\n");
        return false;
    }
    vu_u32 pos = 0u;
    for (vu_u32 s = 0u; s < tbl.cap(); ++s) {
        if (tbl.slot(s).used) order[pos++] = s;
    }

    heapsort_words(tbl, order, unique);

    vu_u32 show = (top_k < unique) ? top_k : unique;
    vu_u32 max_count = tbl.slot(order[0]).count;
    unsigned rank_w = digits_u64(show);
    if (rank_w < 2u) rank_w = 2u;
    unsigned cnt_w = digits_u64(max_count);
    if (cnt_w < 4u) cnt_w = 4u;

    unsigned word_w = 8u;
    for (vu_u32 r = 0u; r < show; ++r) {
        unsigned l = tbl.slot(order[r]).len;
        if (l > word_w) word_w = l;
    }
    if (word_w > 28u) word_w = 28u;

    unsigned prefix_cols = rank_w + 2u + word_w + 2u + cnt_w + 2u;
    unsigned bar_max = (prefix_cols < 68u) ? (78u - prefix_cols) : 10u;
    if (bar_max > 32u) bar_max = 32u;

    out.str("Words: ");
    out.uint_val(tbl.total());
    out.str(" total, ");
    out.uint_val(unique);
    out.str(" unique (showing top ");
    out.uint_val(show);
    out.str(")\n");

    for (vu_u32 r = 0u; r < show; ++r) {
        const WordSlot &s = tbl.slot(order[r]);
        out.uint_right((unsigned long)(r + 1u), rank_w);
        out.str(". ");
        out.write(tbl.word_ptr(s), s.len);
        if (s.len < word_w) out.repeat(' ', word_w - s.len);
        out.str("  ");
        out.uint_right(s.count, cnt_w);
        out.str("  ");

        unsigned long bar = ((unsigned long)s.count * (unsigned long)bar_max +
                             (unsigned long)(max_count / 2u)) / (unsigned long)max_count;
        if (bar == 0ul && s.count > 0u) bar = 1ul;
        if (bar > (unsigned long)bar_max) bar = (unsigned long)bar_max;
        out.repeat('#', bar);
        out.ch('\n');
    }

    return true;
}

static bool parse_positive_opt(const char *val, unsigned min_v, unsigned max_v,
                               unsigned *out_v) {
    vu_i64 parsed = 0;
    if (!vu_parse_i64(val, &parsed)) return false;
    if (parsed < (vu_i64)min_v || parsed > (vu_i64)max_v) return false;
    *out_v = (unsigned)parsed;
    return true;
}

} // namespace

int main(int argc, char **argv) {
    bool opt_w = false;
    bool opt_n = false;
    bool opt_f = false;
    bool opt_k = false;
    unsigned width = DEFAULT_WIDTH;
    unsigned top_k = DEFAULT_TOP_K;
    const char *out_path = nullptr;
    const char *in_path = nullptr;
    bool end_opts = false;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!end_opts && arg[0] == '-' && arg[1] != '\0') {
            if (arg[1] == '-' && arg[2] == '\0') {
                end_opts = true;
                continue;
            }
            if (vu_strcmp(arg, "--help") == 0 || vu_strcmp(arg, "-h") == 0) {
                print_usage();
                return 0;
            }
            if (arg[1] == 'w') {
                const char *val = (arg[2] != '\0') ? (arg + 2) : nullptr;
                if (!val) {
                    if (i + 1 >= argc) {
                        vibe_print("fmt: -w requires a width value\n");
                        print_usage();
                        return 2;
                    }
                    val = argv[++i];
                }
                if (!parse_positive_opt(val, MIN_WIDTH, MAX_WIDTH, &width)) {
                    vibe_print("fmt: invalid width (expected 1..4096)\n");
                    return 2;
                }
                opt_w = true;
                continue;
            }
            if (arg[1] == 'k') {
                const char *val = (arg[2] != '\0') ? (arg + 2) : nullptr;
                if (!val) {
                    if (i + 1 >= argc) {
                        vibe_print("fmt: -k requires a count\n");
                        print_usage();
                        return 2;
                    }
                    val = argv[++i];
                }
                if (!parse_positive_opt(val, 1u, MAX_TOP_K, &top_k)) {
                    vibe_print("fmt: invalid top count (expected 1..100000)\n");
                    return 2;
                }
                opt_k = true;
                continue;
            }
            if (arg[1] == 'o') {
                const char *val = (arg[2] != '\0') ? (arg + 2) : nullptr;
                if (!val) {
                    if (i + 1 >= argc) {
                        vibe_print("fmt: -o requires an output path\n");
                        print_usage();
                        return 2;
                    }
                    val = argv[++i];
                }
                unsigned long plen = vu_strlen(val);
                if (plen == 0ul || plen >= VIBE_PATH_MAX) {
                    vibe_print("fmt: invalid output path\n");
                    return 2;
                }
                out_path = val;
                continue;
            }
            if (arg[1] == 'n' && arg[2] == '\0') {
                opt_n = true;
                continue;
            }
            if (arg[1] == 'f' && arg[2] == '\0') {
                opt_f = true;
                continue;
            }
            vibe_print("fmt: unknown option: ");
            vibe_print(arg);
            vibe_print("\n");
            print_usage();
            return 2;
        }

        if (in_path) {
            vibe_print("fmt: unexpected extra argument: ");
            vibe_print(arg);
            vibe_print("\n");
            print_usage();
            return 2;
        }
        in_path = arg;
    }

    if (!in_path) {
        print_usage();
        return 2;
    }
    if (opt_n && opt_f) {
        vibe_print("fmt: cannot combine -n and -f\n");
        return 2;
    }
    if (opt_w && (opt_n || opt_f)) {
        vibe_print("fmt: -w cannot be combined with -n or -f\n");
        return 2;
    }
    if (opt_k && !opt_f) {
        vibe_print("fmt: -k requires -f\n");
        return 2;
    }

    unsigned long size = 0ul;
    char *data = vu_read_all(in_path, &size);
    if (!data) {
        vibe_print("fmt: cannot read ");
        vibe_print(in_path);
        vibe_print("\n");
        return 1;
    }

    Writer out;
    out.init(out_path);

    bool ok = true;
    if (opt_n) {
        run_number(data, size, out);
    } else if (opt_f) {
        ok = run_freq(data, size, top_k, out);
    } else {
        run_wrap(data, size, width, out);
    }

    if (!ok) return 1;
    return out.finish() ? 0 : 1;
}
