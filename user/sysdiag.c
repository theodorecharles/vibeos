/* VibeOS x86-64 ELF64 system inspector & diagnostic report generator. */
#include "vibe_util.h"

typedef double v2df __attribute__((vector_size(16)));

enum {
    SEC_SYS     = 1u << 0,
    SEC_FILES   = 1u << 1,
    SEC_APPS    = 1u << 2,
    SEC_WINDOWS = 1u << 3,
    SEC_EVENTS  = 1u << 4,
    SEC_HEALTH  = 1u << 5,
    SEC_ALL     = SEC_SYS | SEC_FILES | SEC_APPS | SEC_WINDOWS | SEC_EVENTS | SEC_HEALTH
};

struct ProcSpec {
    unsigned bit;
    const char *key;
    const char *path;
    const char *title;
};

static const struct ProcSpec PROC_SPECS[5] = {
    { SEC_SYS,     "sys",     "/proc/sysinfo", "System Info" },
    { SEC_FILES,   "files",   "/proc/files",   "VibeFS Files" },
    { SEC_APPS,    "apps",    "/proc/apps",    "Applications" },
    { SEC_WINDOWS, "windows", "/proc/windows", "Desktop Windows" },
    { SEC_EVENTS,  "events",  "/proc/events",  "System Events" }
};

struct ProcResult {
    int requested;
    int ok;
    long err;
    char *data;
    unsigned long size;
    unsigned lines;
    vu_u32 crc;
};

struct HealthResults {
    int ran;
    int stack_ok;
    vu_u64 init_rsp;
    vu_u64 local_addr;

    int alloc_ok;
    vu_u64 alloc_p1;
    vu_u64 alloc_p2;

    int sse2_ok;
    int sse2_math_ok;

    int crc_ok;
    vu_u32 crc_vec;
    vu_u32 crc_ramp;

    int clock_ok;
    vu_u32 clock_start;
    vu_u32 clock_end;
    vu_u32 clock_delta;
    unsigned clock_samples;

    unsigned passed;
    unsigned total;
};

/* Bounded report builder sized to VIBE_IO_MAX (64 KiB) for single-call save & write. */
struct Report {
    char *buf;
    unsigned cap;
    unsigned len;
    int truncated;
};

static void rep_init(struct Report *r, char *buf, unsigned cap) {
    r->buf = buf;
    r->cap = cap;
    r->len = 0;
    r->truncated = 0;
}

static void rep_putc(struct Report *r, char c) {
    unsigned limit = (r->cap > 40u) ? (r->cap - 40u) : r->cap;
    if (r->len < limit) {
        r->buf[r->len++] = c;
    } else if (!r->truncated) {
        static const char msg[] = "\n... [report truncated at 64 KiB]\n";
        r->truncated = 1;
        for (unsigned i = 0; msg[i] && r->len < r->cap; ++i) {
            r->buf[r->len++] = msg[i];
        }
    }
}

static void rep_puts(struct Report *r, const char *s) {
    while (*s) rep_putc(r, *s++);
}

static void rep_repeat(struct Report *r, char c, unsigned n) {
    while (n--) rep_putc(r, c);
}

static void rep_puts_left(struct Report *r, const char *s, unsigned width) {
    unsigned n = (unsigned)vu_strlen(s);
    rep_puts(r, s);
    if (n < width) rep_repeat(r, ' ', width - n);
}

static void rep_u64(struct Report *r, vu_u64 v) {
    char tmp[24];
    unsigned n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v);
    while (n--) rep_putc(r, tmp[n]);
}

static void rep_hex(struct Report *r, vu_u64 v, unsigned width) {
    static const char hex[] = "0123456789abcdef";
    char tmp[16];
    unsigned n = 0;
    do {
        tmp[n++] = hex[v & 15u];
        v >>= 4;
    } while (v && n < 16u);
    while (n < width && n < 16u) tmp[n++] = '0';
    while (n--) rep_putc(r, tmp[n]);
}

static const char *err_name(long rc) {
    switch (-rc) {
    case VIBE_ENOENT:       return "ENOENT (not found)";
    case VIBE_EIO:          return "EIO (I/O error)";
    case VIBE_EBADF:        return "EBADF (bad fd)";
    case VIBE_ENOMEM:       return "ENOMEM (out of memory)";
    case VIBE_EACCES:       return "EACCES (must be under /home/user)";
    case VIBE_EFAULT:       return "EFAULT (bad address)";
    case VIBE_EEXIST:       return "EEXIST (file already exists)";
    case VIBE_EISDIR:       return "EISDIR (is a directory)";
    case VIBE_EINVAL:       return "EINVAL (invalid argument)";
    case VIBE_ENOSPC:       return "ENOSPC (no space left)";
    case VIBE_ENAMETOOLONG: return "ENAMETOOLONG";
    case VIBE_ENOSYS:       return "ENOSYS (unsupported)";
    default:                return "ERROR";
    }
}

/* =========================================================================
 * ELF64 Userland Health Checks
 * ========================================================================= */

static int check_stack_alignment(char **argv, vu_u64 *init_rsp_out, vu_u64 *local_addr_out) {
    if (!argv) {
        *init_rsp_out = 0;
        *local_addr_out = 0;
        return 0;
    }
    /* _start enters with 16-byte aligned RSP, passes argc=(%rsp), argv=8(%rsp). */
    vu_u64 init_rsp = (vu_u64)(unsigned long)argv - 8ull;
    vu_u64 src_vec[2] __attribute__((aligned(16)));
    vu_u64 dst_vec[2] __attribute__((aligned(16)));
    src_vec[0] = 0x1122334455667788ull;
    src_vec[1] = 0x99aabbccddeeff00ull;
    dst_vec[0] = 0;
    dst_vec[1] = 0;

    vu_u64 src_addr = (vu_u64)(unsigned long)src_vec;
    vu_u64 dst_addr = (vu_u64)(unsigned long)dst_vec;
    __asm__ volatile ("" : "+r"(src_addr), "+r"(dst_addr));
    *init_rsp_out = init_rsp;
    *local_addr_out = src_addr;

    if ((init_rsp & 15ull) != 0 || (src_addr & 15ull) != 0 || (dst_addr & 15ull) != 0)
        return 0;

    /* Execute aligned 128-bit SSE2 stack load/store (faults if misaligned). */
    __asm__ volatile (
        "movdqa (%0), %%xmm0\n\t"
        "movdqa %%xmm0, (%1)\n\t"
        :
        : "r"(src_vec), "r"(dst_vec)
        : "xmm0", "memory"
    );

    return dst_vec[0] == 0x1122334455667788ull &&
           dst_vec[1] == 0x99aabbccddeeff00ull;
}

static int check_vibe_alloc_4k(vu_u64 *p1_out, vu_u64 *p2_out) {
    const unsigned sz1 = 137u;
    const unsigned sz2 = 8192u;
    vu_u8 *p1 = (vu_u8 *)vibe_alloc(sz1);
    vu_u8 *p2 = (vu_u8 *)vibe_alloc(sz2);
    *p1_out = (vu_u64)(unsigned long)p1;
    *p2_out = (vu_u64)(unsigned long)p2;
    if (!p1 || !p2) return 0;

    unsigned long a1 = (unsigned long)p1;
    unsigned long a2 = (unsigned long)p2;
    if ((a1 & 4095ul) != 0 || (a2 & 4095ul) != 0) return 0;
    if (!(a2 >= a1 + 4096ul || a1 >= a2 + 8192ul)) return 0;

    for (unsigned i = 0; i < sz1; ++i) {
        if (p1[i] != 0) return 0;
    }
    for (unsigned i = 0; i < sz2; ++i) {
        if (p2[i] != 0) return 0;
    }

    p1[0] = 0x5au;
    p1[sz1 - 1u] = 0xa5u;
    p2[0] = 0x11u;
    p2[4095] = 0x22u;
    p2[4096] = 0x33u;
    p2[8191] = 0x44u;
    __asm__ volatile ("" : : "r"(p1), "r"(p2) : "memory");

    return p1[0] == 0x5au && p1[sz1 - 1u] == 0xa5u &&
           p2[0] == 0x11u && p2[4095] == 0x22u &&
           p2[4096] == 0x33u && p2[8191] == 0x44u;
}

static int sse2_preserve_call(long sysno, long arg) {
    vu_u64 in_xmm[6];
    vu_u64 out_xmm[6];
    in_xmm[0] = 0x0123456789abcdefull;
    in_xmm[1] = 0xfedcba9876543210ull;
    in_xmm[2] = 0x1122334455667788ull;
    in_xmm[3] = 0x8877665544332211ull;
    in_xmm[4] = 0xa5a55a5af0f00f0full;
    in_xmm[5] = 0xdeadbeefcafebabeull;
    for (unsigned i = 0; i < 6u; ++i) out_xmm[i] = 0;

    long rc = sysno;
    __asm__ volatile (
        "movdqu   (%1), %%xmm6\n\t"
        "movdqu 16(%1), %%xmm14\n\t"
        "movdqu 32(%1), %%xmm15\n\t"
        "int $0x80\n\t"
        "movdqu %%xmm6,    (%2)\n\t"
        "movdqu %%xmm14, 16(%2)\n\t"
        "movdqu %%xmm15, 32(%2)\n\t"
        : "+a"(rc)
        : "r"(in_xmm), "r"(out_xmm), "D"(arg)
        : "xmm6", "xmm14", "xmm15", "cc", "memory"
    );
    if (rc < 0) return 0;
    for (unsigned i = 0; i < 6u; ++i) {
        if (out_xmm[i] != in_xmm[i]) return 0;
    }
    return 1;
}

static int check_sse2_integrity(int *math_ok_out) {
    int c1 = sse2_preserve_call(VIBE_CLOCK_MS, 0);
    int c2 = sse2_preserve_call(VIBE_SLEEP, 0);

    volatile double a0 = 1.5, a1 = -2.25;
    volatile double b0 = 4.0, b1 = 8.0;
    volatile double c0 = 0.5, d1 = 1.0;
    v2df va = { a0, a1 };
    v2df vb = { b0, b1 };
    v2df vc = { c0, d1 };
    v2df vr = va * vb + vc;
    union {
        v2df v;
        double d[2];
    } u;
    u.v = vr;
    int math_ok = (u.d[0] == 6.5 && u.d[1] == -17.0);
    *math_ok_out = math_ok;
    return c1 && c2 && math_ok;
}

static int check_crc32_self(vu_u32 *vec_out, vu_u32 *ramp_out) {
    static const char std_vec[] = "123456789";
    vu_u32 c_empty = vu_crc32_update(0u, std_vec, 0u);
    vu_u32 c_full = vu_crc32_update(0u, std_vec, 9u);
    vu_u32 c_part = vu_crc32_update(0u, std_vec, 4u);
    c_part = vu_crc32_update(c_part, std_vec + 4, 5u);

    vu_u8 ramp[256];
    for (unsigned i = 0; i < 256u; ++i) ramp[i] = (vu_u8)i;
    vu_u32 c_ramp = vu_crc32_update(0u, ramp, 256u);

    *vec_out = c_full;
    *ramp_out = c_ramp;
    return c_empty == 0x00000000u &&
           c_full == 0xcbf43926u &&
           c_part == 0xcbf43926u &&
           c_ramp == 0x29058c73u;
}

static int check_clock_monotonic(vu_u32 *start_out, vu_u32 *end_out,
                                 vu_u32 *delta_out, unsigned *samples_out) {
    *start_out = 0;
    *end_out = 0;
    *delta_out = 0;
    *samples_out = 0;
    long r0 = vibe_clock_ms();
    if (r0 < 0) return 0;
    vu_u32 t0 = (vu_u32)r0;
    vu_u32 prev = t0;
    int mono = 1;
    unsigned count = 0;

    for (unsigned i = 0; i < 64u; ++i) {
        long r = vibe_clock_ms();
        if (r < 0) { mono = 0; break; }
        vu_u32 cur = (vu_u32)r;
        if ((vu_u32)(cur - prev) >= 0x80000000u) mono = 0;
        prev = cur;
        ++count;
    }

    long slp = vibe_sleep(10u);
    if (slp != 0) mono = 0;

    for (unsigned i = 0; i < 64u; ++i) {
        long r = vibe_clock_ms();
        if (r < 0) { mono = 0; break; }
        vu_u32 cur = (vu_u32)r;
        if ((vu_u32)(cur - prev) >= 0x80000000u) mono = 0;
        prev = cur;
        ++count;
    }

    vu_u32 delta = prev - t0;
    *start_out = t0;
    *end_out = prev;
    *delta_out = delta;
    *samples_out = count;
    return mono && delta >= 10u && delta < 5000u;
}

static void run_health_checks(char **argv, struct HealthResults *h) {
    h->ran = 1;
    h->total = 5u;
    h->passed = 0;

    h->stack_ok = check_stack_alignment(argv, &h->init_rsp, &h->local_addr);
    if (h->stack_ok) ++h->passed;

    h->alloc_ok = check_vibe_alloc_4k(&h->alloc_p1, &h->alloc_p2);
    if (h->alloc_ok) ++h->passed;

    h->sse2_ok = check_sse2_integrity(&h->sse2_math_ok);
    if (h->sse2_ok) ++h->passed;

    h->crc_ok = check_crc32_self(&h->crc_vec, &h->crc_ramp);
    if (h->crc_ok) ++h->passed;

    h->clock_ok = check_clock_monotonic(&h->clock_start, &h->clock_end,
                                        &h->clock_delta, &h->clock_samples);
    if (h->clock_ok) ++h->passed;
}

/* =========================================================================
 * Virtual /proc/ File Reader
 * ========================================================================= */

static unsigned count_nonempty_lines(const char *s, unsigned long len) {
    unsigned lines = 0;
    int has_content = 0;
    for (unsigned long i = 0; i < len; ++i) {
        if (s[i] == '\n') {
            if (has_content) ++lines;
            has_content = 0;
        } else if (s[i] != '\r') {
            has_content = 1;
        }
    }
    if (has_content) ++lines;
    return lines;
}

static void read_proc_source(const struct ProcSpec *spec, struct ProcResult *out) {
    out->requested = 1;
    out->ok = 0;
    out->err = 0;
    out->data = (char *)0;
    out->size = 0;
    out->lines = 0;
    out->crc = 0;

    unsigned long sz = 0;
    char *buf = vu_read_all(spec->path, &sz);
    if (!buf) {
        long fsz = vibe_file_size(spec->path);
        if (fsz < 0) {
            out->err = fsz;
            return;
        }
        /* Retry once in case a live /proc/ file's generated length shifted mid-read. */
        buf = vu_read_all(spec->path, &sz);
        if (!buf) {
            char *tmp = (char *)vibe_alloc(VIBE_IO_MAX + 1u);
            if (!tmp) {
                out->err = -VIBE_ENOMEM;
                return;
            }
            long got = vibe_pread_file(spec->path, tmp, VIBE_IO_MAX, 0u);
            if (got < 0) {
                out->err = got;
                return;
            }
            tmp[got] = 0;
            buf = tmp;
            sz = (unsigned long)got;
        }
    }

    out->ok = 1;
    out->data = buf;
    out->size = sz;
    out->lines = count_nonempty_lines(buf, sz);
    out->crc = vu_crc32_update(0u, buf, sz);
}

static void append_indented_body(struct Report *r, const char *data, unsigned long size) {
    if (size == 0) {
        rep_puts(r, "  (empty)\n");
        return;
    }
    int at_bol = 1;
    for (unsigned long i = 0; i < size; ++i) {
        char c = data[i];
        if (c == '\r') continue;
        if (at_bol) {
            rep_puts(r, "  ");
            at_bol = 0;
        }
        rep_putc(r, c);
        if (c == '\n') at_bol = 1;
    }
    if (!at_bol) rep_putc(r, '\n');
}

/* =========================================================================
 * CLI Parsing & Report Formatting
 * ========================================================================= */

static unsigned parse_section_token(const char *s, unsigned len) {
    char tok[16];
    if (len == 0 || len >= sizeof(tok)) return 0;
    for (unsigned i = 0; i < len; ++i) tok[i] = vu_tolower(s[i]);
    tok[len] = 0;

    if (vu_strcmp(tok, "sys") == 0 || vu_strcmp(tok, "sysinfo") == 0) return SEC_SYS;
    if (vu_strcmp(tok, "files") == 0) return SEC_FILES;
    if (vu_strcmp(tok, "apps") == 0) return SEC_APPS;
    if (vu_strcmp(tok, "windows") == 0) return SEC_WINDOWS;
    if (vu_strcmp(tok, "events") == 0) return SEC_EVENTS;
    if (vu_strcmp(tok, "health") == 0 || vu_strcmp(tok, "checks") == 0) return SEC_HEALTH;
    if (vu_strcmp(tok, "all") == 0) return SEC_ALL;
    return 0;
}

static unsigned parse_section_list(const char *arg) {
    unsigned mask = 0;
    const char *p = arg;
    if (!p || !*p) return 0;
    while (*p) {
        const char *start = p;
        while (*p && *p != ',') ++p;
        unsigned bit = parse_section_token(start, (unsigned)(p - start));
        if (!bit) return 0;
        mask |= bit;
        if (*p == ',') {
            ++p;
            if (!*p) return 0;
        }
    }
    return mask;
}

static void print_usage(void) {
    vibe_print("usage: run sysdiag [OPTIONS]\n");
    vibe_print("  Native x86-64 system inspector & diagnostic report generator.\n");
    vibe_print("  Options:\n");
    vibe_print("    --section NAME   Select section(s): sys|files|apps|windows|events|health|all\n");
    vibe_print("                     (comma-separated or repeated; default: all)\n");
    vibe_print("    -o PATH          Save full diagnostic report to a new file under /home/user\n");
    vibe_print("    -h, --help       Show this help message\n");
}

static void append_selected_names(struct Report *r, unsigned mask) {
    if (mask == SEC_ALL) {
        rep_puts(r, "all");
        return;
    }
    int first = 1;
    if (mask & SEC_HEALTH) {
        rep_puts(r, "health");
        first = 0;
    }
    for (unsigned i = 0; i < 5u; ++i) {
        if (mask & PROC_SPECS[i].bit) {
            if (!first) rep_putc(r, ',');
            rep_puts(r, PROC_SPECS[i].key);
            first = 0;
        }
    }
}

int main(int argc, char **argv) {
    unsigned sec_mask = 0;
    const char *out_path = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (vu_strcmp(arg, "-h") == 0 || vu_strcmp(arg, "--help") == 0) {
            print_usage();
            return 0;
        } else if (vu_strcmp(arg, "-o") == 0 || vu_strcmp(arg, "--output") == 0) {
            if (i + 1 >= argc) {
                vibe_print("sysdiag: missing path after ");
                vibe_print(arg);
                vibe_print("\n");
                print_usage();
                return 2;
            }
            out_path = argv[++i];
        } else if (vu_strncmp(arg, "--output=", 9u) == 0) {
            out_path = arg + 9;
            if (!*out_path) {
                vibe_print("sysdiag: empty output path\n");
                return 2;
            }
        } else if (vu_strcmp(arg, "--section") == 0 || vu_strcmp(arg, "-s") == 0) {
            if (i + 1 >= argc) {
                vibe_print("sysdiag: missing section name after ");
                vibe_print(arg);
                vibe_print("\n");
                print_usage();
                return 2;
            }
            unsigned bits = parse_section_list(argv[++i]);
            if (!bits) {
                vibe_print("sysdiag: invalid section: ");
                vibe_print(argv[i]);
                vibe_print("\n");
                print_usage();
                return 2;
            }
            sec_mask |= bits;
        } else if (vu_strncmp(arg, "--section=", 10u) == 0) {
            unsigned bits = parse_section_list(arg + 10);
            if (!bits) {
                vibe_print("sysdiag: invalid section: ");
                vibe_print(arg + 10);
                vibe_print("\n");
                print_usage();
                return 2;
            }
            sec_mask |= bits;
        } else {
            vibe_print("sysdiag: unknown argument: ");
            vibe_print(arg);
            vibe_print("\n");
            print_usage();
            return 2;
        }
    }

    if (sec_mask == 0) sec_mask = SEC_ALL;

    char *rep_mem = (char *)vibe_alloc(VIBE_IO_MAX);
    if (!rep_mem) {
        vibe_print("sysdiag: failed to allocate report buffer\n");
        return 1;
    }

    struct Report rep;
    rep_init(&rep, rep_mem, VIBE_IO_MAX);

    long uptime = vibe_clock_ms();

    struct HealthResults health;
    vu_memset(&health, 0, sizeof(health));
    if (sec_mask & SEC_HEALTH) {
        run_health_checks(argv, &health);
    }

    struct ProcResult procs[5];
    unsigned proc_req = 0;
    unsigned proc_ok = 0;
    for (unsigned i = 0; i < 5u; ++i) {
        procs[i].requested = 0;
        procs[i].ok = 0;
        procs[i].err = 0;
        procs[i].data = (char *)0;
        procs[i].size = 0;
        procs[i].lines = 0;
        procs[i].crc = 0;
        if (sec_mask & PROC_SPECS[i].bit) {
            ++proc_req;
            read_proc_source(&PROC_SPECS[i], &procs[i]);
            if (procs[i].ok) ++proc_ok;
        }
    }

    /* Header */
    rep_repeat(&rep, '=', 74u);
    rep_putc(&rep, '\n');
    rep_puts(&rep, "VibeOS x86-64 System Diagnostic Report (sysdiag)\n");
    rep_puts(&rep, "Uptime: ");
    rep_u64(&rep, uptime >= 0 ? (vu_u64)uptime : 0ull);
    rep_puts(&rep, " ms | ABI: ELF64 Ring-3 | Sections: ");
    append_selected_names(&rep, sec_mask);
    rep_putc(&rep, '\n');
    rep_repeat(&rep, '=', 74u);
    rep_puts(&rep, "\n\n");

    /* Structured summary table */
    rep_puts(&rep, "[Summary]\n");
    rep_puts_left(&rep, "Source / Check", 24u);
    rep_puts_left(&rep, "Status", 10u);
    rep_puts(&rep, "Details\n");
    rep_repeat(&rep, '-', 74u);
    rep_putc(&rep, '\n');

    if (health.ran) {
        rep_puts_left(&rep, "check: stack_align", 24u);
        rep_puts_left(&rep, health.stack_ok ? "PASS" : "FAIL", 10u);
        rep_puts(&rep, "rsp0=0x");
        rep_hex(&rep, health.init_rsp, 8u);
        rep_puts(&rep, " local=0x");
        rep_hex(&rep, health.local_addr, 8u);
        rep_puts(&rep, " (16B/movdqa)\n");

        rep_puts_left(&rep, "check: alloc_4k", 24u);
        rep_puts_left(&rep, health.alloc_ok ? "PASS" : "FAIL", 10u);
        rep_puts(&rep, "p1=0x");
        rep_hex(&rep, health.alloc_p1, 8u);
        rep_puts(&rep, " p2=0x");
        rep_hex(&rep, health.alloc_p2, 8u);
        rep_puts(&rep, " (4K/zero/RW)\n");

        rep_puts_left(&rep, "check: sse2_regs", 24u);
        rep_puts_left(&rep, health.sse2_ok ? "PASS" : "FAIL", 10u);
        rep_puts(&rep, "xmm6,14,15 128b int80 + v2df=");
        rep_puts(&rep, health.sse2_math_ok ? "ok\n" : "FAIL\n");

        rep_puts_left(&rep, "check: crc32_self", 24u);
        rep_puts_left(&rep, health.crc_ok ? "PASS" : "FAIL", 10u);
        rep_puts(&rep, "ieee=0x");
        rep_hex(&rep, health.crc_vec, 8u);
        rep_puts(&rep, " ramp=0x");
        rep_hex(&rep, health.crc_ramp, 8u);
        rep_putc(&rep, '\n');

        rep_puts_left(&rep, "check: clock_mono", 24u);
        rep_puts_left(&rep, health.clock_ok ? "PASS" : "FAIL", 10u);
        rep_u64(&rep, health.clock_samples);
        rep_puts(&rep, " ticks +10ms sleep (dt=");
        rep_u64(&rep, health.clock_delta);
        rep_puts(&rep, " ms)\n");
    }

    for (unsigned i = 0; i < 5u; ++i) {
        if (!procs[i].requested) continue;
        rep_puts_left(&rep, PROC_SPECS[i].path, 24u);
        if (procs[i].ok) {
            rep_puts_left(&rep, "OK", 10u);
            rep_u64(&rep, procs[i].size);
            rep_puts(&rep, " B, ");
            rep_u64(&rep, procs[i].lines);
            rep_puts(&rep, " lines, crc=0x");
            rep_hex(&rep, procs[i].crc, 8u);
            rep_putc(&rep, '\n');
        } else {
            rep_puts_left(&rep, "UNAVAIL", 10u);
            rep_puts(&rep, err_name(procs[i].err));
            rep_putc(&rep, '\n');
        }
    }

    rep_repeat(&rep, '-', 74u);
    rep_putc(&rep, '\n');

    /* Detailed /proc/ sections */
    for (unsigned i = 0; i < 5u; ++i) {
        if (!procs[i].requested) continue;
        rep_puts(&rep, "\n[");
        rep_puts(&rep, PROC_SPECS[i].title);
        rep_puts(&rep, " (");
        rep_puts(&rep, PROC_SPECS[i].path);
        rep_puts(&rep, ")");
        if (procs[i].ok) {
            rep_puts(&rep, " - ");
            rep_u64(&rep, procs[i].size);
            rep_puts(&rep, " bytes, ");
            rep_u64(&rep, procs[i].lines);
            rep_puts(&rep, " lines]\n");
            append_indented_body(&rep, procs[i].data, procs[i].size);
        } else {
            rep_puts(&rep, " - UNAVAILABLE]\n  ");
            rep_puts(&rep, err_name(procs[i].err));
            rep_putc(&rep, '\n');
        }
    }

    /* Footer verdict */
    int health_pass = (!health.ran || health.passed == health.total);
    int proc_pass = (proc_ok == proc_req);
    int all_ok = health_pass && proc_pass;

    rep_putc(&rep, '\n');
    rep_repeat(&rep, '=', 74u);
    rep_putc(&rep, '\n');
    if (health.ran) {
        rep_puts(&rep, "ELF64 Health: ");
        rep_u64(&rep, health.passed);
        rep_putc(&rep, '/');
        rep_u64(&rep, health.total);
        rep_puts(&rep, health_pass ? " PASS" : " FAIL");
        if (proc_req) rep_puts(&rep, " | ");
    }
    if (proc_req) {
        rep_puts(&rep, "/proc sources: ");
        rep_u64(&rep, proc_ok);
        rep_putc(&rep, '/');
        rep_u64(&rep, proc_req);
        rep_puts(&rep, proc_pass ? " OK" : " INCOMPLETE");
    }
    rep_putc(&rep, '\n');
    rep_puts(&rep, all_ok ? "SYSDIAG PASS\n" : "SYSDIAG FAIL\n");

    /* Emit full report to terminal in one chunked stream. */
    vu_print_n(rep.buf, rep.len);

    int exit_code = all_ok ? 0 : 1;

    /* Optional report export via vibe_save_file */
    if (out_path) {
        long saved = vibe_save_file(out_path, rep.buf, rep.len);
        if (saved < 0) {
            vibe_print("sysdiag: failed to save ");
            vibe_print(out_path);
            vibe_print(": ");
            vibe_print(err_name(saved));
            vibe_print("\n");
            exit_code = 1;
        } else {
            vibe_print("Saved report to ");
            vibe_print(out_path);
            vibe_print(" (");
            vibe_print_uint((unsigned long)saved);
            vibe_print(" bytes)\n");
        }
    }

    return exit_code;
}
