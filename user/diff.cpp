/* Freestanding C++23 x86-64 line-by-line file diff utility for VibeOS (/bin/diff).
 *
 * Uses 64-bit FNV-1a line hashing with exact byte verification, common prefix/suffix
 * trimming, linear-space divide-and-conquer Myers diff (Myers 1986, Section 4b) with
 * an effort cap and windowed line-by-line resync fallback for huge divergent files.
 */
#include "vibe_util.h"

namespace {

constexpr unsigned long MAX_FILE_BYTES = 16ul * 1024ul * 1024ul;
constexpr int MYERS_MAX_D = 8192;
constexpr unsigned long MYERS_STEP_BUDGET = 16000000ul;
constexpr int FALLBACK_WINDOW = 48;
constexpr int FALLBACK_SKIP = 8;
constexpr unsigned int MAX_CONTEXT_LINES = 1000000u;

struct OutBuf {
    static constexpr unsigned int CAP = 4096u;
    char buf[CAP];
    unsigned int len;

    void flush() {
        unsigned int off = 0;
        while (off < len) {
            unsigned int chunk = len - off;
            if (chunk > VIBE_IO_MAX) chunk = VIBE_IO_MAX;
            long wrote = vibe_write(1u, buf + off, chunk);
            if (wrote <= 0) break;
            off += (unsigned int)wrote;
        }
        len = 0;
    }

    void putc(char c) {
        if (len >= CAP) flush();
        buf[len++] = c;
    }

    void write(const char *s, unsigned long n) {
        unsigned long off = 0;
        while (off < n) {
            unsigned long avail = CAP - len;
            if (avail == 0) {
                flush();
                avail = CAP;
            }
            unsigned long take = n - off;
            if (take > avail) take = avail;
            for (unsigned long k = 0; k < take; ++k) {
                buf[len + k] = s[off + k];
            }
            len += (unsigned int)take;
            off += take;
        }
    }

    void puts(const char *s) {
        write(s, vu_strlen(s));
    }

    void put_uint(unsigned long v) {
        char tmp[24];
        unsigned int n = 0;
        do {
            tmp[n++] = (char)('0' + (v % 10ul));
            v /= 10ul;
        } while (v != 0ul);
        while (n > 0) {
            putc(tmp[--n]);
        }
    }
};

OutBuf g_out;

struct Line {
    const char *data;
    vu_u64 hash;
    vu_u32 len;
    vu_u32 flags; // bit 0: has trailing '\n'
};

struct FileLines {
    const char *raw = nullptr;
    unsigned long size = 0;
    Line *lines = nullptr;
    int count = 0;
};

const char *vibe_err_str(long err) {
    switch (-err) {
    case VIBE_ENOENT:       return "no such file";
    case VIBE_EISDIR:       return "is a directory";
    case VIBE_EACCES:       return "permission denied";
    case VIBE_ENAMETOOLONG: return "path too long";
    case VIBE_ENOMEM:       return "out of memory";
    case VIBE_EIO:          return "I/O error";
    case VIBE_EINVAL:       return "invalid argument";
    default:                return "cannot read file";
    }
}

void print_usage() {
    g_out.puts("usage: run diff [-u] [-i] [-q] [-U N] FILE1 FILE2\n");
    g_out.puts("  -u       unified diff output (default)\n");
    g_out.puts("  -U N     unified diff with N lines of context (default 3)\n");
    g_out.puts("  -i       ignore ASCII case differences\n");
    g_out.puts("  -q       brief report (only whether files differ or are identical)\n");
}

void print_file_error(const char *path, const char *msg) {
    g_out.puts("diff: ");
    g_out.puts(path);
    g_out.puts(": ");
    g_out.puts(msg);
    g_out.putc('\n');
}

bool parse_uint(const char *s, unsigned int &out) {
    if (!s || !*s) return false;
    unsigned long val = 0;
    while (*s) {
        if (*s < '0' || *s > '9') return false;
        val = val * 10ul + (unsigned long)(*s - '0');
        if (val > MAX_CONTEXT_LINES) val = MAX_CONTEXT_LINES;
        ++s;
    }
    out = (unsigned int)val;
    return true;
}

bool read_file(const char *path, FileLines &out) {
    long sz = vibe_file_size(path);
    if (sz < 0) {
        print_file_error(path, vibe_err_str(sz));
        return false;
    }
    if ((unsigned long)sz > MAX_FILE_BYTES) {
        print_file_error(path, "file too large");
        return false;
    }
    unsigned long got = 0;
    char *buf = vu_read_all(path, &got);
    if (!buf) {
        print_file_error(path, "cannot read file");
        return false;
    }
    out.raw = buf;
    out.size = got;
    out.lines = nullptr;
    out.count = 0;
    return true;
}

bool files_identical_fast(const FileLines &a, const FileLines &b, bool ignore_case) {
    if (a.size != b.size) return false;
    if (!ignore_case) {
        return vu_memcmp(a.raw, b.raw, a.size) == 0;
    }
    for (unsigned long i = 0; i < a.size; ++i) {
        if (vu_tolower(a.raw[i]) != vu_tolower(b.raw[i])) return false;
    }
    return true;
}

vu_u64 hash_line(const char *data, vu_u32 len, bool has_nl, bool ignore_case) {
    vu_u64 h = 14695981039346656037ull;
    constexpr vu_u64 prime = 1099511628211ull;
    if (!ignore_case) {
        for (vu_u32 i = 0; i < len; ++i) {
            h ^= (vu_u8)data[i];
            h *= prime;
        }
    } else {
        for (vu_u32 i = 0; i < len; ++i) {
            h ^= (vu_u8)vu_tolower(data[i]);
            h *= prime;
        }
    }
    h ^= (vu_u64)(has_nl ? 0xffu : 0x00u);
    h *= prime;
    return h;
}

bool split_lines(FileLines &f, bool ignore_case) {
    if (f.size == 0) {
        f.lines = nullptr;
        f.count = 0;
        return true;
    }

    unsigned long count = 0;
    unsigned long pos = 0;
    while (pos < f.size) {
        ++count;
        while (pos < f.size && f.raw[pos] != '\n') ++pos;
        if (pos < f.size && f.raw[pos] == '\n') ++pos;
    }

    if (count > 0x10000000ul / sizeof(Line)) {
        return false;
    }
    Line *arr = (Line *)vibe_alloc((unsigned int)(count * sizeof(Line)));
    if (!arr) return false;

    unsigned long idx = 0;
    pos = 0;
    while (pos < f.size) {
        unsigned long start = pos;
        while (pos < f.size && f.raw[pos] != '\n') ++pos;
        vu_u32 len = (vu_u32)(pos - start);
        bool has_nl = false;
        if (pos < f.size && f.raw[pos] == '\n') {
            has_nl = true;
            ++pos;
        }
        arr[idx].data = f.raw + start;
        arr[idx].len = len;
        arr[idx].flags = has_nl ? 1u : 0u;
        arr[idx].hash = hash_line(f.raw + start, len, has_nl, ignore_case);
        ++idx;
    }

    f.lines = arr;
    f.count = (int)count;
    return true;
}

bool lines_equal(const Line &a, const Line &b, bool ignore_case) {
    if (a.hash != b.hash) return false;
    if (a.len != b.len) return false;
    if (a.flags != b.flags) return false;
    if (!ignore_case) {
        for (vu_u32 i = 0; i < a.len; ++i) {
            if (a.data[i] != b.data[i]) return false;
        }
        return true;
    }
    for (vu_u32 i = 0; i < a.len; ++i) {
        if (vu_tolower(a.data[i]) != vu_tolower(b.data[i])) return false;
    }
    return true;
}

struct DiffCtx {
    const Line *a;
    const Line *b;
    vu_u8 *del_a;
    vu_u8 *ins_b;
    int *vf;
    int *vb;
    int v_cap_d;
    unsigned long steps;
    bool ignore_case;

    bool eq(int ia, int ib) const {
        return lines_equal(a[ia], b[ib], ignore_case);
    }

    // Windowed line-by-line resync fallback: guaranteed O((a1-a0) + (b1-b0)),
    // requires zero additional heap memory, and produces clean resynced edits.
    void fallback_sync(int a0, int a1, int b0, int b1) {
        int i = a0;
        int j = b0;
        while (i < a1 && j < b1) {
            if (eq(i, j)) {
                ++i;
                ++j;
                continue;
            }

            int rem_a = a1 - i;
            int rem_b = b1 - j;
            int max_dist = FALLBACK_WINDOW;
            if (max_dist > rem_a + rem_b - 2) max_dist = rem_a + rem_b - 2;

            int sync_di = -1;
            int sync_dj = -1;
            int single_di = -1;
            int single_dj = -1;

            for (int dist = 1; dist <= max_dist && sync_di < 0; ++dist) {
                int di_min = dist - (rem_b - 1);
                if (di_min < 0) di_min = 0;
                int di_max = dist;
                if (di_max > rem_a - 1) di_max = rem_a - 1;

                for (int di = di_min; di <= di_max; ++di) {
                    int dj = dist - di;
                    if (!eq(i + di, j + dj)) continue;
                    bool strong = (i + di + 1 >= a1) || (j + dj + 1 >= b1) ||
                                  eq(i + di + 1, j + dj + 1);
                    if (strong) {
                        sync_di = di;
                        sync_dj = dj;
                        break;
                    }
                    if (single_di < 0) {
                        single_di = di;
                        single_dj = dj;
                    }
                }
            }

            if (sync_di < 0 && single_di >= 0) {
                sync_di = single_di;
                sync_dj = single_dj;
            }

            if (sync_di >= 0) {
                for (int k = 0; k < sync_di; ++k) del_a[i + k] = 1u;
                for (int k = 0; k < sync_dj; ++k) ins_b[j + k] = 1u;
                i += sync_di;
                j += sync_dj;
            } else {
                int sa = (rem_a < FALLBACK_SKIP) ? rem_a : FALLBACK_SKIP;
                int sb = (rem_b < FALLBACK_SKIP) ? rem_b : FALLBACK_SKIP;
                for (int k = 0; k < sa; ++k) del_a[i + k] = 1u;
                for (int k = 0; k < sb; ++k) ins_b[j + k] = 1u;
                i += sa;
                j += sb;
            }
        }
        while (i < a1) del_a[i++] = 1u;
        while (j < b1) ins_b[j++] = 1u;
    }

    // Linear-space bidirectional Myers divide-and-conquer (Myers 1986, Section 4b).
    // Uses tail-recursion on the larger subproblem so stack depth is O(log(N + M)).
    void solve(int a0, int a1, int b0, int b1) {
        for (;;) {
            // Trim common prefix and suffix
            while (a0 < a1 && b0 < b1 && eq(a0, b0)) {
                ++a0;
                ++b0;
            }
            while (a0 < a1 && b0 < b1 && eq(a1 - 1, b1 - 1)) {
                --a1;
                --b1;
            }

            int n = a1 - a0;
            int m = b1 - b0;
            if (n == 0) {
                for (int j = b0; j < b1; ++j) ins_b[j] = 1u;
                return;
            }
            if (m == 0) {
                for (int i = a0; i < a1; ++i) del_a[i] = 1u;
                return;
            }

            int delta = n - m;
            int abs_delta = (delta < 0) ? -delta : delta;
            if (!vf || !vb || steps >= MYERS_STEP_BUDGET || abs_delta > 2 * v_cap_d) {
                fallback_sync(a0, a1, b0, b1);
                return;
            }

            bool odd = (delta & 1) != 0;
            int max_d = (n + m + 1) / 2;
            int d_cap = (max_d < v_cap_d) ? max_d : v_cap_d;
            int off = d_cap + 1;

            vf[off + 1] = 0;
            vb[off - 1] = n;

            bool found = false;
            int la0 = 0, la1 = 0, lb0 = 0, lb1 = 0;
            int ra0 = 0, ra1 = 0, rb0 = 0, rb1 = 0;

            for (int d = 0; d <= d_cap; ++d) {
                // Forward search
                for (int k = -d; k <= d; k += 2) {
                    ++steps;
                    int x_down = -1;
                    if (k < d || d == 0) {
                        int cand = vf[off + k + 1];
                        if (cand != -1 && (cand - k) <= m) {
                            x_down = cand;
                        }
                    }
                    int x_right = -1;
                    if (k > -d) {
                        int cand = vf[off + k - 1];
                        if (cand != -1 && (cand + 1) <= n) {
                            x_right = cand + 1;
                        }
                    }
                    if (x_down == -1 && x_right == -1) {
                        vf[off + k] = -1;
                        continue;
                    }

                    int x_prev, y_prev, x_start, y_start;
                    bool is_del;
                    if (x_right > x_down) {
                        x_prev = x_right - 1;
                        y_prev = x_prev - (k - 1);
                        x_start = x_right;
                        y_start = x_start - k;
                        is_del = true;
                    } else {
                        x_prev = x_down;
                        y_prev = x_prev - (k + 1);
                        x_start = x_down;
                        y_start = x_start - k;
                        is_del = false;
                    }

                    int x = x_start;
                    int y = y_start;
                    while (x < n && y < m && eq(a0 + x, b0 + y)) {
                        ++x;
                        ++y;
                    }
                    vf[off + k] = x;

                    if (odd) {
                        int c = k - delta;
                        if (c >= -(d - 1) && c <= (d - 1)) {
                            int xb = vb[off + c];
                            if (xb <= n && x >= xb) {
                                if (d == 0) return;
                                if (is_del) del_a[a0 + x_prev] = 1u;
                                else ins_b[b0 + y_prev] = 1u;
                                la0 = a0;      la1 = a0 + x_prev;
                                lb0 = b0;      lb1 = b0 + y_prev;
                                ra0 = a0 + x;  ra1 = a1;
                                rb0 = b0 + y;  rb1 = b1;
                                found = true;
                                break;
                            }
                        }
                    }
                }
                if (found) break;

                // Reverse search
                for (int c = -d; c <= d; c += 2) {
                    ++steps;
                    int k = c + delta;
                    int x_up = n + 1;
                    if (c > -d || d == 0) {
                        int cand = vb[off + c - 1];
                        if (cand <= n && (cand - k) >= 0) {
                            x_up = cand;
                        }
                    }
                    int x_left = n + 1;
                    if (c < d) {
                        int cand = vb[off + c + 1];
                        if (cand <= n && (cand - 1) >= 0) {
                            x_left = cand - 1;
                        }
                    }
                    if (x_up > n && x_left > n) {
                        vb[off + c] = n + 1;
                        continue;
                    }

                    int x_prev, y_prev, x_start, y_start;
                    bool is_del;
                    if (x_up <= x_left) {
                        x_prev = x_up;
                        y_prev = x_prev - (k - 1);
                        x_start = x_up;
                        y_start = x_start - k;
                        is_del = false;
                    } else {
                        x_prev = x_left + 1;
                        y_prev = x_prev - (k + 1);
                        x_start = x_left;
                        y_start = x_start - k;
                        is_del = true;
                    }

                    int x = x_start;
                    int y = y_start;
                    while (x > 0 && y > 0 && eq(a0 + x - 1, b0 + y - 1)) {
                        --x;
                        --y;
                    }
                    vb[off + c] = x;

                    if (!odd) {
                        if (k >= -d && k <= d) {
                            int xf = vf[off + k];
                            if (xf >= 0 && xf >= x) {
                                if (d == 0) return;
                                if (is_del) del_a[a0 + x_start] = 1u;
                                else ins_b[b0 + y_start] = 1u;
                                la0 = a0;          la1 = a0 + x;
                                lb0 = b0;          lb1 = b0 + y;
                                ra0 = a0 + x_prev; ra1 = a1;
                                rb0 = b0 + y_prev; rb1 = b1;
                                found = true;
                                break;
                            }
                        }
                    }
                }
                if (found) break;

                if (steps >= MYERS_STEP_BUDGET) break;
            }

            if (!found) {
                fallback_sync(a0, a1, b0, b1);
                return;
            }

            int lsize = (la1 - la0) + (lb1 - lb0);
            int rsize = (ra1 - ra0) + (rb1 - rb0);
            if (lsize < rsize) {
                solve(la0, la1, lb0, lb1);
                a0 = ra0; a1 = ra1; b0 = rb0; b1 = rb1;
            } else {
                solve(ra0, ra1, rb0, rb1);
                a0 = la0; a1 = la1; b0 = lb0; b1 = lb1;
            }
        }
    }
};

void emit_line(char prefix, const Line &line) {
    g_out.putc(prefix);
    g_out.write(line.data, line.len);
    if ((line.flags & 1u) != 0u) {
        g_out.putc('\n');
    } else {
        g_out.puts("\n\\ No newline at end of file\n");
    }
}

void emit_hunk(const Line *a, const Line *b,
               const vu_u8 *del_a, const vu_u8 *ins_b,
               int ha0, int ha1, int hb0, int hb1) {
    int len_a = ha1 - ha0;
    int len_b = hb1 - hb0;
    int start_a = (len_a == 0) ? ha0 : (ha0 + 1);
    int start_b = (len_b == 0) ? hb0 : (hb0 + 1);

    g_out.puts("@@ -");
    g_out.put_uint((unsigned long)start_a);
    g_out.putc(',');
    g_out.put_uint((unsigned long)len_a);
    g_out.puts(" +");
    g_out.put_uint((unsigned long)start_b);
    g_out.putc(',');
    g_out.put_uint((unsigned long)len_b);
    g_out.puts(" @@\n");

    int i = ha0;
    int j = hb0;
    while (i < ha1 || j < hb1) {
        if (i < ha1 && j < hb1 && !del_a[i] && !ins_b[j]) {
            emit_line(' ', a[i]);
            ++i;
            ++j;
        } else {
            int progressed = 0;
            while (i < ha1 && del_a[i]) {
                emit_line('-', a[i]);
                ++i;
                progressed = 1;
            }
            while (j < hb1 && ins_b[j]) {
                emit_line('+', b[j]);
                ++j;
                progressed = 1;
            }
            if (!progressed) break;
        }
    }
}

void emit_unified_diff(const char *path1, const char *path2,
                       const FileLines &fa, const FileLines &fb,
                       const vu_u8 *del_a, const vu_u8 *ins_b,
                       unsigned int ctx) {
    g_out.puts("--- ");
    g_out.puts(path1);
    g_out.putc('\n');
    g_out.puts("+++ ");
    g_out.puts(path2);
    g_out.putc('\n');

    int nA = fa.count;
    int nB = fb.count;
    int i = 0;
    int j = 0;

    while (i < nA || j < nB) {
        while (i < nA && j < nB && !del_a[i] && !ins_b[j]) {
            ++i;
            ++j;
        }
        if (i >= nA && j >= nB) break;

        int first_a0 = i;
        int first_b0 = j;

        while (i < nA && del_a[i]) ++i;
        while (j < nB && ins_b[j]) ++j;

        int last_a1 = i;
        int last_b1 = j;

        for (;;) {
            int si = last_a1;
            int sj = last_b1;
            while (si < nA && sj < nB && !del_a[si] && !ins_b[sj]) {
                ++si;
                ++sj;
            }
            if (si >= nA && sj >= nB) break;
            unsigned int gap = (unsigned int)(si - last_a1);
            if (gap > 2u * ctx) break;
            i = si;
            j = sj;
            while (i < nA && del_a[i]) ++i;
            while (j < nB && ins_b[j]) ++j;
            last_a1 = i;
            last_b1 = j;
        }

        int lead = (int)ctx;
        if (first_a0 < lead) lead = first_a0;
        if (first_b0 < lead) lead = first_b0;

        int rem_a = nA - last_a1;
        int rem_b = nB - last_b1;
        int rem = (rem_a < rem_b) ? rem_a : rem_b;
        int trail = (rem < (int)ctx) ? rem : (int)ctx;

        int ha0 = first_a0 - lead;
        int hb0 = first_b0 - lead;
        int ha1 = last_a1 + trail;
        int hb1 = last_b1 + trail;

        emit_hunk(fa.lines, fb.lines, del_a, ins_b, ha0, ha1, hb0, hb1);

        i = last_a1;
        j = last_b1;
    }
}

} // namespace

int main(int argc, char **argv) {
    bool ignore_case = false;
    bool brief = false;
    unsigned int context_lines = 3u;
    const char *paths[2] = { nullptr, nullptr };
    int path_count = 0;
    bool end_opts = false;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!end_opts && arg[0] == '-' && arg[1] != '\0') {
            if (vu_strcmp(arg, "--") == 0) {
                end_opts = true;
                continue;
            }
            if (vu_strcmp(arg, "--help") == 0) {
                print_usage();
                g_out.flush();
                return 0;
            }
            for (unsigned long k = 1; arg[k]; ++k) {
                char opt = arg[k];
                if (opt == 'u') {
                    // Unified diff is the default mode.
                } else if (opt == 'i') {
                    ignore_case = true;
                } else if (opt == 'q') {
                    brief = true;
                } else if (opt == 'h') {
                    print_usage();
                    g_out.flush();
                    return 0;
                } else if (opt == 'U') {
                    const char *num = nullptr;
                    if (arg[k + 1] != '\0') {
                        num = arg + k + 1;
                    } else if (i + 1 < argc) {
                        num = argv[++i];
                    }
                    if (!num || !parse_uint(num, context_lines)) {
                        g_out.puts("diff: invalid context count for -U\n");
                        print_usage();
                        g_out.flush();
                        return 2;
                    }
                    break;
                } else {
                    g_out.puts("diff: unknown option -");
                    g_out.putc(opt);
                    g_out.putc('\n');
                    print_usage();
                    g_out.flush();
                    return 2;
                }
            }
        } else {
            if (path_count < 2) {
                paths[path_count++] = arg;
            } else {
                g_out.puts("diff: extra operand ");
                g_out.puts(arg);
                g_out.putc('\n');
                print_usage();
                g_out.flush();
                return 2;
            }
        }
    }

    if (path_count != 2) {
        print_usage();
        g_out.flush();
        return 2;
    }

    FileLines fa, fb;
    bool ok1 = read_file(paths[0], fa);
    bool ok2 = read_file(paths[1], fb);
    if (!ok1 || !ok2) {
        g_out.flush();
        return 2;
    }

    if (files_identical_fast(fa, fb, ignore_case)) {
        if (brief) {
            g_out.puts("Files ");
            g_out.puts(paths[0]);
            g_out.puts(" and ");
            g_out.puts(paths[1]);
            g_out.puts(" are identical\n");
            g_out.flush();
        }
        return 0;
    }

    if (brief) {
        g_out.puts("Files ");
        g_out.puts(paths[0]);
        g_out.puts(" and ");
        g_out.puts(paths[1]);
        g_out.puts(" differ\n");
        g_out.flush();
        return 1;
    }

    if (!split_lines(fa, ignore_case) || !split_lines(fb, ignore_case)) {
        g_out.puts("diff: out of memory\n");
        g_out.flush();
        return 2;
    }

    vu_u8 *del_a = nullptr;
    vu_u8 *ins_b = nullptr;
    if (fa.count > 0) {
        del_a = (vu_u8 *)vibe_alloc((unsigned int)fa.count);
        if (!del_a) {
            g_out.puts("diff: out of memory\n");
            g_out.flush();
            return 2;
        }
    }
    if (fb.count > 0) {
        ins_b = (vu_u8 *)vibe_alloc((unsigned int)fb.count);
        if (!ins_b) {
            g_out.puts("diff: out of memory\n");
            g_out.flush();
            return 2;
        }
    }

    int top_max_d = (fa.count + fb.count + 1) / 2;
    int v_cap_d = (top_max_d < MYERS_MAX_D) ? top_max_d : MYERS_MAX_D;
    int *vf = nullptr;
    int *vb = nullptr;
    if (v_cap_d > 0) {
        unsigned int v_elems = (unsigned int)(2 * v_cap_d + 5);
        unsigned int v_bytes = v_elems * (unsigned int)sizeof(int);
        vf = (int *)vibe_alloc(v_bytes);
        vb = (int *)vibe_alloc(v_bytes);
        if (!vf || !vb) {
            // Safe fallback if Myers scratch allocation fails
            vf = nullptr;
            vb = nullptr;
        }
    }

    DiffCtx ctx;
    ctx.a = fa.lines;
    ctx.b = fb.lines;
    ctx.del_a = del_a;
    ctx.ins_b = ins_b;
    ctx.vf = vf;
    ctx.vb = vb;
    ctx.v_cap_d = v_cap_d;
    ctx.steps = 0;
    ctx.ignore_case = ignore_case;

    ctx.solve(0, fa.count, 0, fb.count);

    emit_unified_diff(paths[0], paths[1], fa, fb, del_a, ins_b, context_lines);
    g_out.flush();
    return 1;
}
