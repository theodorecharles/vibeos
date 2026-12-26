/* Native x86-64 VibeOS local search across VibeFS (/proc/files) and AppFS (/proc/apps). */
#include "vibe_util.h"

enum {
    OUT_CAP      = 8192u,
    IO_CHUNK     = 32768u,
    LINE_CAP     = 4096u,
    QUERY_CAP    = 512u,
    SNIPPET_MAX  = 96u,
    PROC_MAX     = 4u * 1024u * 1024u
};

static char out_buf[OUT_CAP];
static unsigned out_pos;

static char io_buf[IO_CHUNK];
static char line_buf[LINE_CAP];
static char query_buf[QUERY_CAP];
static char query_low[QUERY_CAP];
static unsigned long query_len;

static void out_flush(void) {
    if (out_pos > 0) {
        vibe_write(1, out_buf, out_pos);
        out_pos = 0;
    }
}

static void out_write(const char *s, unsigned long n) {
    unsigned long off = 0;
    while (off < n) {
        unsigned space = OUT_CAP - out_pos;
        if (space == 0) {
            out_flush();
            space = OUT_CAP;
        }
        unsigned chunk = (n - off > (unsigned long)space) ? space : (unsigned)(n - off);
        vu_memcpy(out_buf + out_pos, s + off, chunk);
        out_pos += chunk;
        off += chunk;
    }
}

static void out_str(const char *s) {
    out_write(s, vu_strlen(s));
}

static void out_char(char c) {
    if (out_pos == OUT_CAP) out_flush();
    out_buf[out_pos++] = c;
}

static void out_uint(unsigned long v) {
    char tmp[24];
    unsigned n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ul));
        v /= 10ul;
    } while (v);
    while (n > 0) out_char(tmp[--n]);
}

static void print_usage(void) {
    out_str("usage: run search64 [-n] [-f] [-c] [-a] QUERY\n");
    out_str("  -n  case-sensitive match (default: case-insensitive)\n");
    out_str("  -f  search VibeFS filenames only\n");
    out_str("  -c  search VibeFS text file contents only\n");
    out_str("  -a  search AppFS paths only\n");
    out_flush();
}

static long find_substr(const char *hay, unsigned long hay_len, int case_sensitive) {
    if (query_len == 0 || query_len > hay_len) return -1;
    unsigned long limit = hay_len - query_len;
    if (case_sensitive) {
        char first = query_buf[0];
        for (unsigned long i = 0; i <= limit; ++i) {
            if (hay[i] != first) continue;
            unsigned long j = 1;
            while (j < query_len && hay[i + j] == query_buf[j]) ++j;
            if (j == query_len) return (long)i;
        }
    } else {
        char first = query_low[0];
        for (unsigned long i = 0; i <= limit; ++i) {
            if (vu_tolower(hay[i]) != first) continue;
            unsigned long j = 1;
            while (j < query_len && vu_tolower(hay[i + j]) == query_low[j]) ++j;
            if (j == query_len) return (long)i;
        }
    }
    return -1;
}

static int is_binary_byte(vu_u8 b) {
    return b < 9u || (b > 13u && b < 32u) || b == 127u;
}

static int is_binary_header(const vu_u8 *p, unsigned n) {
    if (n >= 4u && p[0] == 0x7fu && p[1] == 'E' && p[2] == 'L' && p[3] == 'F') return 1;
    if (n >= 8u && p[0] == 0x89u && p[1] == 'P' && p[2] == 'N' && p[3] == 'G' &&
        p[4] == 13u && p[5] == 10u && p[6] == 26u && p[7] == 10u) return 1;
    if (n >= 3u && p[0] == 0xffu && p[1] == 0xd8u && p[2] == 0xffu) return 1;
    if (n >= 12u && p[0] == 'R' && p[1] == 'I' && p[2] == 'F' && p[3] == 'F' &&
        p[8] == 'W' && p[9] == 'A' && p[10] == 'V' && p[11] == 'E') return 1;
    if (n >= 4u && p[0] == 'M' && p[1] == 'T' && p[2] == 'h' && p[3] == 'd') return 1;
    if (n >= 4u && (p[0] == 'I' || p[0] == 'P') && p[1] == 'W' && p[2] == 'A' && p[3] == 'D') return 1;
    unsigned check = (n > 4096u) ? 4096u : n;
    for (unsigned i = 0; i < check; ++i) {
        if (is_binary_byte(p[i])) return 1;
    }
    return 0;
}

static void emit_text_match(const char *path, unsigned long line_no,
                            const char *line, unsigned long len, unsigned long match_pos) {
    unsigned long start = 0;
    while (start < len && (line[start] == ' ' || line[start] == '\t')) ++start;
    while (len > start && (line[len - 1] == ' ' || line[len - 1] == '\t' || line[len - 1] == '\r'))
        --len;

    const char *text = line + start;
    unsigned long tlen = len - start;
    unsigned long mpos = (match_pos > start) ? (match_pos - start) : 0;

    unsigned long win_start = 0;
    unsigned long win_end = tlen;
    if (tlen > SNIPPET_MAX) {
        if (mpos > 24ul) win_start = mpos - 24ul;
        if (win_start + SNIPPET_MAX > tlen) win_start = tlen - SNIPPET_MAX;
        win_end = win_start + SNIPPET_MAX;
    }

    out_str("[TEXT] ");
    out_str(path);
    out_char(':');
    out_uint(line_no);
    out_str(": ");
    if (win_start > 0) out_str("...");
    for (unsigned long i = win_start; i < win_end; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c == '\t' || c == '\r' || c < 32u || c == 127u) out_char(' ');
        else out_char((char)c);
    }
    if (win_end < tlen) out_str("...");
    out_char('\n');
}

static unsigned long search_file_contents(const char *path, unsigned long expected_size,
                                          int case_sensitive) {
    unsigned long matches = 0;
    unsigned offset = 0;
    unsigned long line_no = 1;
    unsigned long line_len = 0;
    int line_matched = 0;
    int first_chunk = 1;

    for (;;) {
        long got = vibe_pread_file(path, io_buf, IO_CHUNK, offset);
        if (got <= 0) break;

        unsigned n = (unsigned)got;
        if (first_chunk) {
            first_chunk = 0;
            if (is_binary_header((const vu_u8 *)io_buf, n)) return 0;
        }

        for (unsigned i = 0; i < n; ++i) {
            vu_u8 b = (vu_u8)io_buf[i];
            if (is_binary_byte(b)) return matches;

            if (b == '\n') {
                if (!line_matched) {
                    while (line_len > 0 && line_buf[line_len - 1] == '\r') --line_len;
                    long pos = find_substr(line_buf, line_len, case_sensitive);
                    if (pos >= 0) {
                        emit_text_match(path, line_no, line_buf, line_len, (unsigned long)pos);
                        ++matches;
                    }
                }
                line_len = 0;
                line_matched = 0;
                ++line_no;
            } else {
                line_buf[line_len++] = (char)b;
                if (line_len == LINE_CAP) {
                    if (!line_matched) {
                        long pos = find_substr(line_buf, line_len, case_sensitive);
                        if (pos >= 0) {
                            emit_text_match(path, line_no, line_buf, line_len, (unsigned long)pos);
                            ++matches;
                            line_matched = 1;
                            line_len = 0;
                        } else {
                            unsigned long keep = (query_len > 1ul) ? (query_len - 1ul) : 0ul;
                            if (keep > LINE_CAP / 2u) keep = LINE_CAP / 2u;
                            if (keep > 0) {
                                vu_memcpy(line_buf, line_buf + (line_len - keep), keep);
                            }
                            line_len = keep;
                        }
                    } else {
                        line_len = 0;
                    }
                }
            }
        }

        offset += n;
        if (expected_size > 0 && (unsigned long)offset >= expected_size) break;
    }

    if (line_len > 0 && !line_matched) {
        while (line_len > 0 && line_buf[line_len - 1] == '\r') --line_len;
        long pos = find_substr(line_buf, line_len, case_sensitive);
        if (pos >= 0) {
            emit_text_match(path, line_no, line_buf, line_len, (unsigned long)pos);
            ++matches;
        }
    }

    return matches;
}

static char *read_proc_file(const char *path, unsigned long *len_out) {
    long sz = vibe_file_size(path);
    if (sz < 0) return (char *)0;

    if (sz > 0) {
        if ((unsigned long)sz > PROC_MAX) return (char *)0;
        char *buf = (char *)vibe_alloc((unsigned)sz + 1u);
        if (!buf) return (char *)0;
        unsigned off = 0;
        while (off < (unsigned)sz) {
            unsigned want = (unsigned)sz - off;
            if (want > VIBE_IO_MAX) want = VIBE_IO_MAX;
            long got = vibe_pread_file(path, buf + off, want, off);
            if (got < 0) return (char *)0;
            if (got == 0) break;
            off += (unsigned)got;
        }
        buf[off] = 0;
        if (len_out) *len_out = off;
        return buf;
    }

    /* Handle streaming virtual /proc entries that report 0 for VIBE_FILE_SIZE. */
    unsigned cap = VIBE_IO_MAX;
    char *buf = (char *)vibe_alloc(cap + 1u);
    if (!buf) return (char *)0;
    unsigned off = 0;
    for (;;) {
        if (off == cap) {
            if (cap >= PROC_MAX) break;
            unsigned ncap = cap * 2u;
            if (ncap > PROC_MAX) ncap = PROC_MAX;
            char *nbuf = (char *)vibe_alloc(ncap + 1u);
            if (!nbuf) break;
            vu_memcpy(nbuf, buf, off);
            buf = nbuf;
            cap = ncap;
        }
        unsigned want = cap - off;
        if (want > VIBE_IO_MAX) want = VIBE_IO_MAX;
        long got = vibe_pread_file(path, buf + off, want, off);
        if (got <= 0) break;
        off += (unsigned)got;
    }
    buf[off] = 0;
    if (len_out) *len_out = off;
    return buf;
}

static const char *skip_ws(const char *p, const char *end) {
    while (p < end && (*p == ' ' || *p == '\t')) ++p;
    return p;
}

static int parse_u64_field(const char **pp, const char *end, unsigned long *out) {
    const char *p = *pp;
    if (p >= end || *p < '0' || *p > '9') return 0;
    unsigned long v = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        v = v * 10ul + (unsigned long)(*p - '0');
        ++p;
    }
    *pp = p;
    *out = v;
    return 1;
}

static int starts_with(const char *s, unsigned long slen, const char *prefix) {
    unsigned long plen = vu_strlen(prefix);
    if (slen < plen) return 0;
    return vu_memcmp(s, prefix, plen) == 0;
}

static int search_vibefs(int want_files, int want_contents, int case_sensitive,
                         unsigned long *file_matches, unsigned long *text_matches) {
    unsigned long len = 0;
    char *listing = read_proc_file("/proc/files", &len);
    if (!listing) {
        out_str("search64: cannot read /proc/files\n");
        return 0;
    }

    const char *p = listing;
    const char *end = listing + len;
    char path[VIBE_PATH_MAX];

    while (p < end) {
        const char *le = p;
        while (le < end && *le != '\n') ++le;
        const char *next = (le < end) ? (le + 1) : end;
        while (le > p && le[-1] == '\r') --le;

        const char *cur = skip_ws(p, le);
        p = next;
        if (cur >= le) continue;

        char kind = *cur++;
        if (kind != 'F' && kind != 'f' && kind != 'D' && kind != 'd') continue;
        if (cur >= le || (*cur != ' ' && *cur != '\t')) continue;

        cur = skip_ws(cur, le);
        unsigned long fsize = 0;
        if (!parse_u64_field(&cur, le, &fsize)) continue;
        if (cur >= le || (*cur != ' ' && *cur != '\t')) continue;

        cur = skip_ws(cur, le);
        unsigned long plen = (unsigned long)(le - cur);
        if (plen == 0) continue;

        if (kind != 'F' && kind != 'f') continue;

        if (want_files) {
            if (find_substr(cur, plen, case_sensitive) >= 0) {
                out_str("[FILE] ");
                out_write(cur, plen);
                out_char('\n');
                ++(*file_matches);
            }
        }

        if (want_contents && fsize > 0 && plen < VIBE_PATH_MAX &&
            !starts_with(cur, plen, "/proc/")) {
            vu_memcpy(path, cur, plen);
            path[plen] = 0;
            *text_matches += search_file_contents(path, fsize, case_sensitive);
        }
    }

    return 1;
}

static int search_appfs(int case_sensitive, unsigned long *app_matches) {
    unsigned long len = 0;
    char *listing = read_proc_file("/proc/apps", &len);
    if (!listing) {
        out_str("search64: cannot read /proc/apps\n");
        return 0;
    }

    const char *p = listing;
    const char *end = listing + len;

    while (p < end) {
        const char *le = p;
        while (le < end && *le != '\n') ++le;
        const char *next = (le < end) ? (le + 1) : end;
        while (le > p && le[-1] == '\r') --le;

        const char *cur = skip_ws(p, le);
        p = next;
        if (cur >= le) continue;

        unsigned long asize = 0;
        if (!parse_u64_field(&cur, le, &asize)) continue;
        if (cur >= le || (*cur != ' ' && *cur != '\t')) continue;

        cur = skip_ws(cur, le);
        unsigned long plen = (unsigned long)(le - cur);
        if (plen == 0) continue;

        if (find_substr(cur, plen, case_sensitive) >= 0) {
            out_str("[APPFS] ");
            out_write(cur, plen);
            out_char('\n');
            ++(*app_matches);
        }
    }

    return 1;
}

int main(int argc, char **argv) {
    int case_sensitive = 0;
    int opt_files = 0;
    int opt_contents = 0;
    int opt_apps = 0;

    int i = 1;
    for (; i < argc; ++i) {
        const char *arg = argv[i];
        if (arg[0] != '-' || arg[1] == '\0') break;
        if (arg[1] == '-' && arg[2] == '\0') {
            ++i;
            break;
        }
        if (vu_strcmp(arg, "--help") == 0) {
            print_usage();
            return 0;
        }
        for (unsigned long k = 1; arg[k]; ++k) {
            char c = arg[k];
            if (c == 'n') case_sensitive = 1;
            else if (c == 'f') opt_files = 1;
            else if (c == 'c') opt_contents = 1;
            else if (c == 'a') opt_apps = 1;
            else if (c == 'h') {
                print_usage();
                return 0;
            } else {
                out_str("search64: unknown option: -");
                out_char(c);
                out_char('\n');
                print_usage();
                return 2;
            }
        }
    }

    if (i >= argc) {
        print_usage();
        return 2;
    }

    query_len = 0;
    for (; i < argc; ++i) {
        const char *part = argv[i];
        unsigned long plen = vu_strlen(part);
        if (query_len > 0) {
            if (query_len + 1ul >= QUERY_CAP) {
                out_str("search64: query too long\n");
                out_flush();
                return 2;
            }
            query_buf[query_len++] = ' ';
        }
        if (query_len + plen >= QUERY_CAP) {
            out_str("search64: query too long\n");
            out_flush();
            return 2;
        }
        vu_memcpy(query_buf + query_len, part, plen);
        query_len += plen;
    }
    query_buf[query_len] = 0;

    if (query_len == 0) {
        print_usage();
        return 2;
    }

    for (unsigned long k = 0; k < query_len; ++k) {
        query_low[k] = vu_tolower(query_buf[k]);
    }
    query_low[query_len] = 0;

    int any_scope = opt_files || opt_contents || opt_apps;
    int want_files = any_scope ? opt_files : 1;
    int want_contents = any_scope ? opt_contents : 1;
    int want_apps = any_scope ? opt_apps : 1;

    unsigned long file_matches = 0;
    unsigned long text_matches = 0;
    unsigned long app_matches = 0;
    int had_error = 0;

    if (want_files || want_contents) {
        if (!search_vibefs(want_files, want_contents, case_sensitive,
                           &file_matches, &text_matches)) {
            had_error = 1;
        }
    }

    if (want_apps) {
        if (!search_appfs(case_sensitive, &app_matches)) {
            had_error = 1;
        }
    }

    unsigned long total = file_matches + text_matches + app_matches;
    out_str("Total matches: ");
    out_uint(total);
    if (total > 0) {
        out_str(" (");
        int first = 1;
        if (want_files) {
            out_str("files: ");
            out_uint(file_matches);
            first = 0;
        }
        if (want_contents) {
            if (!first) out_str(", ");
            out_str("text: ");
            out_uint(text_matches);
            first = 0;
        }
        if (want_apps) {
            if (!first) out_str(", ");
            out_str("apps: ");
            out_uint(app_matches);
        }
        out_char(')');
    }
    out_char('\n');
    out_flush();

    return had_error ? 1 : 0;
}
