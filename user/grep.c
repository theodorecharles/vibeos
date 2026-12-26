/* VibeOS grep: freestanding x86-64 ELF64 pattern & basic-regex search tool.
 * Streams VibeFS and AppFS files in 64 KiB chunks via vibe_pread_file, with
 * a linear-time Thompson NFA for basic regexes and a fast literal matcher. */
#include "vibe_util.h"

enum {
    RE_MAX_ATOMS   = 4096u,
    RE_WORDS       = (RE_MAX_ATOMS + 1u + 63u) / 64u,
    RE_MAX_CLASSES = 512u,
    LINE_INIT_CAP  = 65536u,
    LINE_MAX_CAP   = 16u * 1024u * 1024u,
    OUT_BUF_CAP    = 4096u
};

enum {
    ATOM_LIT   = 0,
    ATOM_ANY   = 1,
    ATOM_CLASS = 2
};

struct ReAtom {
    vu_u8 kind;
    vu_u8 star;
    vu_u8 ch;
    vu_u8 pad;
    vu_u16 cls_idx;
};

struct Options {
    int icase;   /* -i */
    int linenum; /* -n */
    int count;   /* -c */
    int invert;  /* -v */
    int fixed;   /* -F */
};

struct Pattern {
    int is_literal;
    int icase;
    int anchor_start;
    int anchor_end;
    int has_star;
    const vu_u8 *lit;
    unsigned long lit_len;
    vu_u8 first_lo;
    vu_u8 first_hi;
    unsigned natoms;
};

static char io_buf[VIBE_IO_MAX];
static char line_static[LINE_INIT_CAP];
static char *line_buf = line_static;
static unsigned long line_cap = sizeof(line_static);
static unsigned long line_len = 0;

static char out_buf[OUT_BUF_CAP];
static unsigned out_len = 0;

static struct ReAtom re_atoms[RE_MAX_ATOMS];
static vu_u8 re_classes[RE_MAX_CLASSES][32];
static unsigned re_nclasses = 0;
static vu_u8 lit_buf[RE_MAX_ATOMS];

/* ---------------- Buffered stdout & stderr helpers ---------------- */

static void out_flush(void) {
    if (out_len > 0) {
        vibe_write(1, out_buf, out_len);
        out_len = 0;
    }
}

static void out_bytes(const char *s, unsigned long n) {
    if (n == 0) return;
    if (n <= (unsigned long)(OUT_BUF_CAP - out_len)) {
        vu_memcpy(out_buf + out_len, s, n);
        out_len += (unsigned)n;
        return;
    }
    out_flush();
    if (n < OUT_BUF_CAP) {
        vu_memcpy(out_buf, s, n);
        out_len = (unsigned)n;
        return;
    }
    unsigned long off = 0;
    while (off < n) {
        unsigned chunk = (n - off > VIBE_IO_MAX) ? VIBE_IO_MAX : (unsigned)(n - off);
        vibe_write(1, s + off, chunk);
        off += chunk;
    }
}

static void out_char(char c) {
    if (out_len >= OUT_BUF_CAP) out_flush();
    out_buf[out_len++] = c;
}

static void out_str(const char *s) {
    out_bytes(s, vu_strlen(s));
}

static void out_u64(vu_u64 v) {
    char tmp[24];
    unsigned n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v);
    while (n > 0) out_char(tmp[--n]);
}

static void err_bytes(const char *s, unsigned long n) {
    out_flush();
    unsigned long off = 0;
    while (off < n) {
        unsigned chunk = (n - off > VIBE_IO_MAX) ? VIBE_IO_MAX : (unsigned)(n - off);
        vibe_write(2, s + off, chunk);
        off += chunk;
    }
}

static void err_str(const char *s) {
    err_bytes(s, vu_strlen(s));
}

static void err_char(char c) {
    out_flush();
    vibe_write(2, &c, 1);
}

static const char *errno_msg(long err) {
    switch (-err) {
    case VIBE_ENOENT:       return "no such file";
    case VIBE_EISDIR:       return "is a directory";
    case VIBE_EACCES:       return "permission denied";
    case VIBE_ENAMETOOLONG: return "path too long";
    case VIBE_ENOMEM:       return "out of memory";
    case VIBE_EIO:          return "I/O error";
    case VIBE_EINVAL:       return "invalid argument";
    default:                return "cannot read";
    }
}

static void print_file_error(const char *path, long err) {
    err_str("grep: ");
    err_str(path);
    err_str(": ");
    err_str(errno_msg(err));
    err_str("\n");
}

static void print_usage(void) {
    err_str("usage: run grep [-i] [-n] [-c] [-v] [-F] PATTERN FILE [FILE ...]\n");
}

/* ---------------- Pattern & Basic-Regex Compiler ---------------- */

static void cls_set(vu_u8 map[32], vu_u8 c, int icase) {
    map[c >> 3] |= (vu_u8)(1u << (c & 7u));
    if (icase) {
        vu_u8 lo = (vu_u8)vu_tolower((char)c);
        vu_u8 hi = (vu_u8)vu_toupper((char)c);
        map[lo >> 3] |= (vu_u8)(1u << (lo & 7u));
        map[hi >> 3] |= (vu_u8)(1u << (hi & 7u));
    }
}

static void setup_literal_first(struct Pattern *p) {
    if (p->lit_len == 0) {
        p->first_lo = 0;
        p->first_hi = 0;
        return;
    }
    if (p->icase) {
        p->first_lo = (vu_u8)vu_tolower((char)p->lit[0]);
        p->first_hi = (vu_u8)vu_toupper((char)p->lit[0]);
    } else {
        p->first_lo = p->lit[0];
        p->first_hi = p->lit[0];
    }
}

/* Returns 1 on success, 0 on syntax/resource error (message already printed). */
static int compile_pattern(struct Pattern *p, const char *raw, int fixed, int icase) {
    p->is_literal = 0;
    p->icase = icase;
    p->anchor_start = 0;
    p->anchor_end = 0;
    p->has_star = 0;
    p->lit = (const vu_u8 *)0;
    p->lit_len = 0;
    p->first_lo = 0;
    p->first_hi = 0;
    p->natoms = 0;
    re_nclasses = 0;

    unsigned long raw_len = vu_strlen(raw);

    if (fixed) {
        p->is_literal = 1;
        p->lit_len = raw_len;
        if (!icase) {
            p->lit = (const vu_u8 *)raw;
        } else if (raw_len <= RE_MAX_ATOMS) {
            for (unsigned long i = 0; i < raw_len; ++i) {
                lit_buf[i] = (vu_u8)vu_tolower(raw[i]);
            }
            p->lit = lit_buf;
        } else {
            vu_u8 *buf = (vu_u8 *)vibe_alloc((unsigned)raw_len);
            if (!buf) {
                err_str("grep: out of memory compiling pattern\n");
                return 0;
            }
            for (unsigned long i = 0; i < raw_len; ++i) {
                buf[i] = (vu_u8)vu_tolower(raw[i]);
            }
            p->lit = buf;
        }
        setup_literal_first(p);
        return 1;
    }

    unsigned long i = 0;
    if (i < raw_len && raw[i] == '^') {
        p->anchor_start = 1;
        ++i;
    }

    while (i < raw_len) {
        char c = raw[i];

        if (c == '$' && i + 1u == raw_len) {
            p->anchor_end = 1;
            ++i;
            break;
        }

        if (c == '*') {
            if (p->natoms > 0) {
                re_atoms[p->natoms - 1u].star = 1;
                p->has_star = 1;
                ++i;
                continue;
            }
            /* Leading '*' (or immediately after '^') matches literal '*'. */
        }

        if (p->natoms >= RE_MAX_ATOMS) {
            err_str("grep: pattern too long\n");
            return 0;
        }

        struct ReAtom *a = &re_atoms[p->natoms];
        a->kind = ATOM_LIT;
        a->star = 0;
        a->ch = 0;
        a->pad = 0;
        a->cls_idx = 0;

        if (c == '\\') {
            if (i + 1u >= raw_len) {
                err_str("grep: trailing backslash in pattern\n");
                return 0;
            }
            ++i;
            vu_u8 litc = (vu_u8)raw[i];
            a->kind = ATOM_LIT;
            a->ch = icase ? (vu_u8)vu_tolower((char)litc) : litc;
            ++p->natoms;
            ++i;
            continue;
        }

        if (c == '.') {
            a->kind = ATOM_ANY;
            ++p->natoms;
            ++i;
            continue;
        }

        if (c == '[') {
            unsigned long j = i + 1u;
            int neg = 0;
            if (j < raw_len && raw[j] == '^') {
                neg = 1;
                ++j;
            }
            unsigned long cls_start = j;
            int first = 1;
            int closed = 0;
            while (j < raw_len) {
                if (!first && raw[j] == ']') {
                    closed = 1;
                    break;
                }
                first = 0;
                ++j;
            }
            if (closed) {
                if (re_nclasses >= RE_MAX_CLASSES) {
                    err_str("grep: too many character classes in pattern\n");
                    return 0;
                }
                vu_u16 cidx = (vu_u16)re_nclasses++;
                vu_u8 *map = re_classes[cidx];
                vu_memset(map, 0, 32);

                unsigned long k = cls_start;
                while (k < j) {
                    if (k + 2u < j && raw[k + 1u] == '-') {
                        unsigned lo = (vu_u8)raw[k];
                        unsigned hi = (vu_u8)raw[k + 2u];
                        if (lo <= hi) {
                            for (unsigned ch = lo; ch <= hi; ++ch) {
                                cls_set(map, (vu_u8)ch, icase);
                            }
                        }
                        k += 3u;
                    } else {
                        cls_set(map, (vu_u8)raw[k], icase);
                        ++k;
                    }
                }
                if (neg) {
                    for (unsigned b = 0; b < 32u; ++b) {
                        map[b] = (vu_u8)~map[b];
                    }
                }
                a->kind = ATOM_CLASS;
                a->cls_idx = cidx;
                ++p->natoms;
                i = j + 1u;
                continue;
            }
            /* Unclosed '[' falls through as literal '['. */
        }

        a->kind = ATOM_LIT;
        a->ch = icase ? (vu_u8)vu_tolower(c) : (vu_u8)c;
        ++p->natoms;
        ++i;
    }

    /* Fast path when compiled regex consists purely of non-star literals. */
    if (!p->has_star) {
        int pure_lit = 1;
        for (unsigned k = 0; k < p->natoms; ++k) {
            if (re_atoms[k].kind != ATOM_LIT) {
                pure_lit = 0;
                break;
            }
        }
        if (pure_lit) {
            for (unsigned k = 0; k < p->natoms; ++k) {
                lit_buf[k] = re_atoms[k].ch;
            }
            p->is_literal = 1;
            p->lit = lit_buf;
            p->lit_len = p->natoms;
            setup_literal_first(p);
        }
    }

    return 1;
}

/* ---------------- Matchers (Literal + Thompson NFA) ---------------- */

static int match_bytes(const vu_u8 *pat, unsigned long plen,
                       const char *s, int icase) {
    if (!icase) {
        for (unsigned long i = 0; i < plen; ++i) {
            if ((vu_u8)s[i] != pat[i]) return 0;
        }
        return 1;
    }
    for (unsigned long i = 0; i < plen; ++i) {
        if ((vu_u8)vu_tolower(s[i]) != pat[i]) return 0;
    }
    return 1;
}

static int literal_match(const struct Pattern *p, const char *line, unsigned long len) {
    unsigned long plen = p->lit_len;
    if (plen == 0) {
        if (p->anchor_start && p->anchor_end) return len == 0;
        return 1;
    }
    if (plen > len) return 0;
    if (p->anchor_start && p->anchor_end) {
        return len == plen && match_bytes(p->lit, plen, line, p->icase);
    }
    if (p->anchor_start) {
        return match_bytes(p->lit, plen, line, p->icase);
    }
    if (p->anchor_end) {
        return match_bytes(p->lit, plen, line + (len - plen), p->icase);
    }

    unsigned long limit = len - plen;
    vu_u8 lo = p->first_lo;
    vu_u8 hi = p->first_hi;
    if (lo == hi) {
        for (unsigned long i = 0; i <= limit; ++i) {
            if ((vu_u8)line[i] == lo &&
                (plen == 1u || match_bytes(p->lit + 1u, plen - 1u, line + i + 1u, p->icase))) {
                return 1;
            }
        }
    } else {
        for (unsigned long i = 0; i <= limit; ++i) {
            vu_u8 c = (vu_u8)line[i];
            if ((c == lo || c == hi) &&
                (plen == 1u || match_bytes(p->lit + 1u, plen - 1u, line + i + 1u, p->icase))) {
                return 1;
            }
        }
    }
    return 0;
}

static inline void bs_set(vu_u64 *bs, unsigned idx) {
    bs[idx >> 6] |= (1ull << (idx & 63u));
}

static inline int bs_has(const vu_u64 *bs, unsigned idx) {
    return (bs[idx >> 6] & (1ull << (idx & 63u))) != 0;
}

static void nfa_closure(const struct Pattern *p, vu_u64 *bs, unsigned nwords) {
    if (!p->has_star) return;
    unsigned m = p->natoms;
    for (unsigned w = 0; w < nwords; ++w) {
        if (!bs[w]) continue;
        unsigned base = w << 6;
        unsigned end = base + 64u;
        if (end > m) end = m;
        for (unsigned i = base; i < end; ++i) {
            if ((bs[w] & (1ull << (i & 63u))) && re_atoms[i].star) {
                bs_set(bs, i + 1u);
            }
        }
    }
}

static int nfa_match(const struct Pattern *p, const char *line, unsigned long len) {
    unsigned m = p->natoms;
    if (m > RE_MAX_ATOMS) return 0;
    unsigned nwords = (m + 64u) / 64u;
    vu_u64 cur[RE_WORDS];
    vu_u64 nxt[RE_WORDS];

    for (unsigned w = 0; w < nwords; ++w) cur[w] = 0;
    bs_set(cur, 0);
    nfa_closure(p, cur, nwords);

    if (!p->anchor_end && bs_has(cur, m)) return 1;

    for (unsigned long pos = 0; pos < len; ++pos) {
        vu_u8 ch = (vu_u8)line[pos];
        vu_u8 ch_fold = p->icase ? (vu_u8)vu_tolower((char)ch) : ch;

        for (unsigned w = 0; w < nwords; ++w) nxt[w] = 0;

        for (unsigned w = 0; w < nwords; ++w) {
            vu_u64 rem = cur[w];
            if (!rem) continue;
            unsigned i = w << 6;
            unsigned end = i + 64u;
            if (end > m) end = m;
            while (rem && i < end) {
                if (rem & 1ull) {
                    const struct ReAtom *a = &re_atoms[i];
                    int hit;
                    if (a->kind == ATOM_ANY) {
                        hit = 1;
                    } else if (a->kind == ATOM_LIT) {
                        hit = (ch_fold == a->ch);
                    } else {
                        const vu_u8 *map = re_classes[a->cls_idx];
                        hit = (map[ch >> 3] & (1u << (ch & 7u))) != 0;
                    }
                    if (hit) {
                        bs_set(nxt, a->star ? i : i + 1u);
                    }
                }
                rem >>= 1;
                ++i;
            }
        }

        if (!p->anchor_start) bs_set(nxt, 0);
        nfa_closure(p, nxt, nwords);

        if (!p->anchor_end && bs_has(nxt, m)) return 1;

        int any = 0;
        for (unsigned w = 0; w < nwords; ++w) {
            cur[w] = nxt[w];
            if (cur[w]) any = 1;
        }
        if (!any) return 0;
    }

    return bs_has(cur, m);
}

static int pat_match(const struct Pattern *p, const char *line, unsigned long len) {
    if (p->is_literal) return literal_match(p, line, len);
    return nfa_match(p, line, len);
}

/* ---------------- Chunked File Streaming ---------------- */

static int line_append(const char *src, unsigned long n) {
    if (n == 0) return 1;
    if (n > LINE_MAX_CAP || line_len > LINE_MAX_CAP - n) return 0;
    unsigned long need = line_len + n;
    if (need > line_cap) {
        unsigned long new_cap = line_cap;
        while (new_cap < need) {
            if (new_cap >= LINE_MAX_CAP / 2u) {
                new_cap = LINE_MAX_CAP;
                break;
            }
            new_cap *= 2u;
        }
        char *nb = (char *)vibe_alloc((unsigned)new_cap);
        if (!nb) return 0;
        if (line_len > 0) vu_memcpy(nb, line_buf, line_len);
        line_buf = nb;
        line_cap = new_cap;
    }
    vu_memcpy(line_buf + line_len, src, n);
    line_len += n;
    return 1;
}

static void process_line(const char *path, int show_file, unsigned long lineno,
                         const char *line, unsigned long len,
                         unsigned long *file_matches,
                         const struct Options *opts, const struct Pattern *pat) {
    int matched = pat_match(pat, line, len);
    if (opts->invert) matched = !matched;
    if (!matched) return;

    ++(*file_matches);
    if (!opts->count) {
        if (show_file) {
            out_str(path);
            out_char(':');
        }
        if (opts->linenum) {
            out_u64(lineno);
            out_char(':');
        }
        out_bytes(line, len);
        out_char('\n');
    }
}

/* Returns 0 on success (writes match count to *matches_out), -1 on error. */
static int grep_file(const char *path, int show_file,
                     const struct Options *opts, const struct Pattern *pat,
                     unsigned long *matches_out) {
    long sz = vibe_file_size(path);
    if (sz < 0) {
        print_file_error(path, sz);
        return -1;
    }

    unsigned long file_size = (unsigned long)sz;
    unsigned long off = 0;
    unsigned long lineno = 0;
    unsigned long file_matches = 0;
    line_len = 0;

    while (off < file_size) {
        unsigned want = (file_size - off > VIBE_IO_MAX)
                            ? VIBE_IO_MAX
                            : (unsigned)(file_size - off);
        long got = vibe_pread_file(path, io_buf, want, (unsigned)off);
        if (got <= 0) {
            print_file_error(path, got < 0 ? got : -VIBE_EIO);
            line_len = 0;
            return -1;
        }
        unsigned long n = (unsigned long)got;
        off += n;

        unsigned long pos = 0;
        while (pos < n) {
            unsigned long nl = pos;
            while (nl < n && io_buf[nl] != '\n') ++nl;

            if (nl < n) {
                unsigned long seg_len = nl - pos;
                ++lineno;
                if (line_len == 0) {
                    process_line(path, show_file, lineno, io_buf + pos, seg_len,
                                 &file_matches, opts, pat);
                } else {
                    if (seg_len > 0 && !line_append(io_buf + pos, seg_len)) {
                        print_file_error(path, -VIBE_ENOMEM);
                        line_len = 0;
                        return -1;
                    }
                    process_line(path, show_file, lineno, line_buf, line_len,
                                 &file_matches, opts, pat);
                    line_len = 0;
                }
                pos = nl + 1u;
            } else {
                unsigned long seg_len = n - pos;
                if (off == file_size && line_len == 0) {
                    ++lineno;
                    process_line(path, show_file, lineno, io_buf + pos, seg_len,
                                 &file_matches, opts, pat);
                } else {
                    if (!line_append(io_buf + pos, seg_len)) {
                        print_file_error(path, -VIBE_ENOMEM);
                        line_len = 0;
                        return -1;
                    }
                }
                pos = n;
            }
        }
    }

    if (line_len > 0) {
        ++lineno;
        process_line(path, show_file, lineno, line_buf, line_len,
                     &file_matches, opts, pat);
        line_len = 0;
    }

    if (opts->count) {
        if (show_file) {
            out_str(path);
            out_char(':');
        }
        out_u64(file_matches);
        out_char('\n');
    }

    *matches_out = file_matches;
    return 0;
}

/* ---------------- Entry Point ---------------- */

int main(int argc, char **argv) {
    struct Options opts;
    opts.icase = 0;
    opts.linenum = 0;
    opts.count = 0;
    opts.invert = 0;
    opts.fixed = 0;

    int argi = 1;
    while (argi < argc && argv[argi][0] == '-' && argv[argi][1] != '\0') {
        if (argv[argi][1] == '-' && argv[argi][2] == '\0') {
            ++argi;
            break;
        }
        for (const char *p = argv[argi] + 1; *p; ++p) {
            switch (*p) {
            case 'i': opts.icase = 1; break;
            case 'n': opts.linenum = 1; break;
            case 'c': opts.count = 1; break;
            case 'v': opts.invert = 1; break;
            case 'F': opts.fixed = 1; break;
            default:
                err_str("grep: unknown option -");
                err_char(*p);
                err_str("\n");
                print_usage();
                return 2;
            }
        }
        ++argi;
    }

    if (argc - argi < 2) {
        print_usage();
        return 2;
    }

    const char *pattern_str = argv[argi++];
    struct Pattern pat;
    if (!compile_pattern(&pat, pattern_str, opts.fixed, opts.icase)) {
        return 2;
    }

    int nfiles = argc - argi;
    int show_file = (nfiles > 1);
    int had_error = 0;
    unsigned long total_matches = 0;

    for (int i = argi; i < argc; ++i) {
        unsigned long fm = 0;
        if (grep_file(argv[i], show_file, &opts, &pat, &fm) < 0) {
            had_error = 1;
        } else {
            total_matches += fm;
        }
    }

    out_flush();

    if (had_error) return 2;
    return total_matches > 0 ? 0 : 1;
}
