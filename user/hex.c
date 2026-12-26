/* VibeOS binary hex/ASCII inspector & printable strings extractor (/bin/hex).
 * Streams files via vibe_pread_file so multi-MiB AppFS binaries work with
 * bounded memory. */
#include "vibe_util.h"

#define HEX_DEFAULT_LEN 4096u
#define STR_DEFAULT_MIN 4u
#define STR_HOLD_STATIC 4096u
#define OUT_BUF_CAP     4096u

static vu_u8 io_buf[VIBE_IO_MAX];
static char out_buf[OUT_BUF_CAP];
static unsigned out_pos;
static char str_hold_static[STR_HOLD_STATIC];

static const char hex_digits[] = "0123456789abcdef";

static void out_flush(void) {
    if (out_pos) {
        vibe_write(1, out_buf, out_pos);
        out_pos = 0;
    }
}

static void out_char(char c) {
    if (out_pos == OUT_BUF_CAP) out_flush();
    out_buf[out_pos++] = c;
}

static void out_bytes(const char *s, unsigned n) {
    unsigned off = 0;
    while (off < n) {
        if (out_pos == OUT_BUF_CAP) out_flush();
        unsigned space = OUT_BUF_CAP - out_pos;
        unsigned chunk = n - off;
        if (chunk > space) chunk = space;
        vu_memcpy(out_buf + out_pos, s + off, chunk);
        out_pos += chunk;
        off += chunk;
    }
}

static void out_str(const char *s) {
    out_bytes(s, (unsigned)vu_strlen(s));
}

static void out_hex32(vu_u32 v) {
    char buf[8];
    for (int i = 7; i >= 0; --i) {
        buf[i] = hex_digits[v & 15u];
        v >>= 4;
    }
    out_bytes(buf, 8);
}

static void out_hex_prefixed(vu_u64 v) {
    char buf[18];
    int n = 0;
    buf[n++] = '0';
    buf[n++] = 'x';
    char rev[16];
    int r = 0;
    do {
        rev[r++] = hex_digits[v & 15u];
        v >>= 4;
    } while (v && r < 16);
    while (r > 0) buf[n++] = rev[--r];
    out_bytes(buf, (unsigned)n);
}

static void out_u64(vu_u64 v) {
    char buf[20];
    int n = 0;
    do {
        buf[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v && n < 20);
    for (int i = 0, j = n - 1; i < j; ++i, --j) {
        char tmp = buf[i];
        buf[i] = buf[j];
        buf[j] = tmp;
    }
    out_bytes(buf, (unsigned)n);
}

static void fd_write_all(unsigned fd, const char *s, unsigned n) {
    unsigned off = 0;
    while (off < n) {
        unsigned chunk = n - off;
        if (chunk > VIBE_IO_MAX) chunk = VIBE_IO_MAX;
        vibe_write(fd, s + off, chunk);
        off += chunk;
    }
}

static void err_str(const char *s) {
    out_flush();
    fd_write_all(2, s, (unsigned)vu_strlen(s));
}

static const char *err_text(long rc) {
    switch (-rc) {
    case VIBE_ENOENT:       return "no such file";
    case VIBE_EISDIR:       return "is a directory";
    case VIBE_EACCES:       return "permission denied";
    case VIBE_EIO:          return "I/O error";
    case VIBE_ENAMETOOLONG: return "path too long";
    case VIBE_EINVAL:       return "invalid argument";
    case VIBE_ENOMEM:       return "out of memory";
    case VIBE_ENOSPC:       return "no space left";
    default:                return "cannot read";
    }
}

static void print_usage(unsigned fd) {
    static const char usage[] =
        "usage: run hex [-s OFFSET] [-n LENGTH] [-v] FILE\n"
        "       run hex -S [MINLEN] [-s OFFSET] [-n LENGTH] FILE\n"
        "options:\n"
        "  -s OFFSET    start at byte offset (decimal, 0x hex, 0b bin, or K/M suffix)\n"
        "  -n LENGTH    inspect at most LENGTH bytes (hex default: 4096)\n"
        "  -S [MINLEN]  extract printable ASCII strings (default min length: 4)\n"
        "  -v           show all lines without collapsing repeated 16-byte rows\n"
        "  -h           show this help\n";
    out_flush();
    fd_write_all(fd, usage, (unsigned)(sizeof(usage) - 1u));
}

static int is_printable_ascii(vu_u8 b) {
    return b >= 0x20u && b <= 0x7eu;
}

static int parse_u64_size(const char *s, vu_u64 *out) {
    if (!s || !*s) return 0;
    if (*s == '+') ++s;
    if (!*s) return 0;

    vu_u64 base = 10u;
    int allow_suffix = 1;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        base = 16u;
        allow_suffix = 0;
        s += 2;
    } else if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        base = 2u;
        allow_suffix = 0;
        s += 2;
    }
    if (!*s) return 0;

    vu_u64 val = 0;
    int digits = 0;
    while (*s) {
        int d = -1;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = 10 + (*s - 'a');
        else if (*s >= 'A' && *s <= 'F') d = 10 + (*s - 'A');
        if (d < 0 || (vu_u64)d >= base) break;
        if (val > (~(vu_u64)0u - (vu_u64)d) / base) return 0;
        val = val * base + (vu_u64)d;
        ++digits;
        ++s;
    }
    if (!digits) return 0;

    if (*s) {
        if (!allow_suffix || s[1] != '\0') return 0;
        vu_u64 mult = 1u;
        char u = vu_toupper(*s);
        if (u == 'K') mult = 1024u;
        else if (u == 'M') mult = 1024u * 1024u;
        else if (u == 'G') mult = 1024u * 1024u * 1024u;
        else return 0;
        if (val > (~(vu_u64)0u) / mult) return 0;
        val *= mult;
    }

    *out = val;
    return 1;
}

struct HexState {
    vu_u8 prev[16];
    int prev_valid;
    int in_star;
    int verbose;
};

static void emit_hex_row(struct HexState *st, vu_u32 row_off,
                         const vu_u8 *row, unsigned row_len) {
    if (!st->verbose && row_len == 16u && st->prev_valid &&
        vu_memcmp(st->prev, row, 16u) == 0) {
        if (!st->in_star) {
            out_bytes("*\n", 2u);
            st->in_star = 1;
        }
        return;
    }

    st->in_star = 0;
    if (row_len == 16u) {
        vu_memcpy(st->prev, row, 16u);
        st->prev_valid = 1;
    } else {
        st->prev_valid = 0;
    }

    char line[80];
    unsigned p = 0;
    vu_u32 off_tmp = row_off;
    for (int i = 7; i >= 0; --i) {
        line[i] = hex_digits[off_tmp & 15u];
        off_tmp >>= 4;
    }
    p = 8u;
    line[p++] = ' ';
    line[p++] = ' ';

    for (unsigned j = 0; j < 16u; ++j) {
        if (j == 8u) line[p++] = ' ';
        if (j < row_len) {
            line[p++] = hex_digits[row[j] >> 4];
            line[p++] = hex_digits[row[j] & 15u];
            line[p++] = ' ';
        } else {
            line[p++] = ' ';
            line[p++] = ' ';
            line[p++] = ' ';
        }
    }

    line[p++] = ' ';
    line[p++] = '|';
    for (unsigned j = 0; j < row_len; ++j) {
        vu_u8 b = row[j];
        line[p++] = is_printable_ascii(b) ? (char)b : '.';
    }
    line[p++] = '|';
    line[p++] = '\n';

    out_bytes(line, p);
}

static int run_hex_dump(const char *path, vu_u64 file_size,
                        vu_u64 start_off, vu_u64 req_len,
                        int has_len, int verbose) {
    vu_u64 avail = file_size - start_off;
    vu_u64 to_read = avail;
    int truncated = 0;

    if (has_len) {
        if (req_len < to_read) to_read = req_len;
    } else if (to_read > HEX_DEFAULT_LEN) {
        to_read = HEX_DEFAULT_LEN;
        truncated = 1;
    }

    struct HexState st;
    st.prev_valid = 0;
    st.in_star = 0;
    st.verbose = verbose;

    vu_u8 row[16];
    unsigned row_len = 0;
    vu_u32 row_off = (vu_u32)start_off;
    vu_u32 cur_off = (vu_u32)start_off;
    vu_u64 remaining = to_read;
    vu_u64 dumped = 0;

    while (remaining > 0) {
        unsigned want = remaining > (vu_u64)sizeof(io_buf)
                        ? (unsigned)sizeof(io_buf)
                        : (unsigned)remaining;
        long got = vibe_pread_file(path, io_buf, want, cur_off);
        if (got < 0) {
            err_str("hex: ");
            err_str(path);
            err_str(": ");
            err_str(err_text(got));
            err_str("\n");
            return 1;
        }
        if (got == 0) break;

        unsigned pos = 0;
        unsigned n = (unsigned)got;
        while (pos < n) {
            if (row_len == 0) row_off = cur_off + pos;
            unsigned take = 16u - row_len;
            if (take > n - pos) take = n - pos;
            vu_memcpy(row + row_len, io_buf + pos, take);
            row_len += take;
            pos += take;
            if (row_len == 16u) {
                emit_hex_row(&st, row_off, row, 16u);
                row_len = 0;
            }
        }

        cur_off += n;
        dumped += n;
        remaining -= n;
    }

    if (row_len > 0) emit_hex_row(&st, row_off, row, row_len);

    if (dumped > 0) {
        out_hex32((vu_u32)(start_off + dumped));
        out_char('\n');
    }

    if (truncated && start_off + dumped < file_size) {
        vu_u64 next_off = start_off + dumped;
        vu_u64 left = file_size - next_off;
        vu_u64 suggest_len = left < HEX_DEFAULT_LEN ? left : HEX_DEFAULT_LEN;

        out_str("-- truncated after ");
        out_u64(dumped);
        out_str(" bytes (");
        out_u64(left);
        out_str(" of ");
        out_u64(file_size);
        out_str(" remaining)\n-- use -s/-n for more, e.g.: run hex -s ");
        out_hex_prefixed(next_off);
        out_str(" -n ");
        out_u64(suggest_len);
        out_char(' ');
        out_str(path);
        out_char('\n');
    }

    out_flush();
    return 0;
}

static int run_strings(const char *path, vu_u64 file_size,
                       vu_u64 start_off, vu_u64 req_len,
                       int has_len, vu_u32 min_len) {
    char *hold = str_hold_static;
    if (min_len > STR_HOLD_STATIC) {
        hold = (char *)vibe_alloc(min_len);
        if (!hold) {
            err_str("hex: out of memory for minimum string length\n");
            return 1;
        }
    }

    vu_u64 remaining = file_size - start_off;
    if (has_len && req_len < remaining) remaining = req_len;

    vu_u32 cur_off = (vu_u32)start_off;
    int active = 0; /* 0 = idle, 1 = buffering < min_len, 2 = streaming */
    vu_u32 run_start = 0;
    vu_u32 hold_len = 0;

    while (remaining > 0) {
        unsigned want = remaining > (vu_u64)sizeof(io_buf)
                        ? (unsigned)sizeof(io_buf)
                        : (unsigned)remaining;
        long got = vibe_pread_file(path, io_buf, want, cur_off);
        if (got < 0) {
            err_str("hex: ");
            err_str(path);
            err_str(": ");
            err_str(err_text(got));
            err_str("\n");
            return 1;
        }
        if (got == 0) break;

        unsigned n = (unsigned)got;
        for (unsigned i = 0; i < n; ++i) {
            vu_u8 b = io_buf[i];
            if (is_printable_ascii(b)) {
                if (active == 0) {
                    run_start = cur_off + i;
                    hold_len = 0;
                    if (min_len == 1u) {
                        out_hex32(run_start);
                        out_bytes("  ", 2u);
                        out_char((char)b);
                        active = 2;
                    } else {
                        hold[hold_len++] = (char)b;
                        active = 1;
                    }
                } else if (active == 1) {
                    hold[hold_len++] = (char)b;
                    if (hold_len == min_len) {
                        out_hex32(run_start);
                        out_bytes("  ", 2u);
                        out_bytes(hold, hold_len);
                        hold_len = 0;
                        active = 2;
                    }
                } else {
                    out_char((char)b);
                }
            } else {
                if (active == 2) out_char('\n');
                active = 0;
                hold_len = 0;
            }
        }

        cur_off += n;
        remaining -= n;
    }

    if (active == 2) out_char('\n');
    out_flush();
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage(2);
        return 2;
    }

    const char *path = (const char *)0;
    vu_u64 offset = 0;
    vu_u64 length = 0;
    vu_u32 min_len = STR_DEFAULT_MIN;
    int has_offset = 0;
    int has_len = 0;
    int strings_mode = 0;
    int verbose = 0;
    int end_opts = 0;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!end_opts && arg[0] == '-' && arg[1] != '\0') {
            if (vu_strcmp(arg, "--") == 0) {
                end_opts = 1;
                continue;
            }
            if (vu_strcmp(arg, "-h") == 0 || vu_strcmp(arg, "--help") == 0) {
                print_usage(1);
                return 0;
            }
            if (vu_strcmp(arg, "-v") == 0) {
                verbose = 1;
                continue;
            }
            if (arg[1] == 's') {
                const char *val = arg[2] ? arg + 2 : (const char *)0;
                if (!val) {
                    if (i + 1 >= argc) {
                        err_str("hex: option -s requires an offset\n");
                        return 2;
                    }
                    val = argv[++i];
                }
                if (!parse_u64_size(val, &offset)) {
                    err_str("hex: invalid offset: ");
                    err_str(val);
                    err_str("\n");
                    return 2;
                }
                has_offset = 1;
                continue;
            }
            if (arg[1] == 'n') {
                const char *val = arg[2] ? arg + 2 : (const char *)0;
                if (!val) {
                    if (i + 1 >= argc) {
                        err_str("hex: option -n requires a length\n");
                        return 2;
                    }
                    val = argv[++i];
                }
                if (!parse_u64_size(val, &length)) {
                    err_str("hex: invalid length: ");
                    err_str(val);
                    err_str("\n");
                    return 2;
                }
                has_len = 1;
                continue;
            }
            if (arg[1] == 'S') {
                strings_mode = 1;
                if (arg[2] != '\0') {
                    vu_u64 parsed = 0;
                    if (!parse_u64_size(arg + 2, &parsed) ||
                        parsed < 1u || parsed > 0x00100000u) {
                        err_str("hex: invalid minimum length: ");
                        err_str(arg + 2);
                        err_str("\n");
                        return 2;
                    }
                    min_len = (vu_u32)parsed;
                } else if (i + 1 < argc && (path != (const char *)0 || i + 2 < argc)) {
                    vu_u64 parsed = 0;
                    if (parse_u64_size(argv[i + 1], &parsed)) {
                        if (parsed < 1u || parsed > 0x00100000u) {
                            err_str("hex: invalid minimum length: ");
                            err_str(argv[i + 1]);
                            err_str("\n");
                            return 2;
                        }
                        min_len = (vu_u32)parsed;
                        ++i;
                    }
                }
                continue;
            }

            err_str("hex: unknown option: ");
            err_str(arg);
            err_str("\n");
            print_usage(2);
            return 2;
        }

        if (path != (const char *)0) {
            err_str("hex: unexpected argument: ");
            err_str(arg);
            err_str("\n");
            print_usage(2);
            return 2;
        }
        path = arg;
    }

    if (!path) {
        err_str("hex: missing FILE operand\n");
        print_usage(2);
        return 2;
    }

    long sz = vibe_file_size(path);
    if (sz < 0) {
        err_str("hex: ");
        err_str(path);
        err_str(": ");
        err_str(err_text(sz));
        err_str("\n");
        return 1;
    }

    vu_u64 file_size = (vu_u64)sz;
    if (offset >= file_size) {
        if (has_offset && offset > 0) {
            out_str("-- offset ");
            out_hex_prefixed(offset);
            out_str(" is at or past end of file (");
            out_u64(file_size);
            out_str(" bytes)\n");
            out_flush();
        }
        return 0;
    }

    if (strings_mode) {
        return run_strings(path, file_size, offset, length, has_len, min_len);
    }
    return run_hex_dump(path, file_size, offset, length, has_len, verbose);
}
