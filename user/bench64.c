/* VibeOS x86-64 ELF64 CPU, SSE2, memory bandwidth, and syscall benchmark suite. */
#include "vibe_util.h"

typedef double v2df __attribute__((vector_size(16)));

struct OutBuf {
    char *buf;
    unsigned cap;
    unsigned len;
};

static char out_storage[8192];

static void ob_init(struct OutBuf *o, char *buf, unsigned cap) {
    o->buf = buf;
    o->cap = cap;
    o->len = 0;
}

static void ob_putc(struct OutBuf *o, char c) {
    if (o->len < o->cap) o->buf[o->len++] = c;
}

static void ob_puts(struct OutBuf *o, const char *s) {
    while (*s) ob_putc(o, *s++);
}

static void ob_repeat(struct OutBuf *o, char c, unsigned count) {
    while (count--) ob_putc(o, c);
}

static void ob_puts_left(struct OutBuf *o, const char *s, unsigned width) {
    unsigned n = (unsigned)vu_strlen(s);
    ob_puts(o, s);
    if (n < width) ob_repeat(o, ' ', width - n);
}

static unsigned fmt_u64(char *dst, vu_u64 v) {
    char tmp[24];
    unsigned n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v);
    for (unsigned i = 0; i < n; ++i) dst[i] = tmp[n - 1u - i];
    dst[n] = 0;
    return n;
}

static void ob_u64(struct OutBuf *o, vu_u64 v) {
    char tmp[24];
    fmt_u64(tmp, v);
    ob_puts(o, tmp);
}

static void ob_hex(struct OutBuf *o, vu_u64 v, unsigned width) {
    static const char hex[] = "0123456789abcdef";
    char tmp[16];
    unsigned n = 0;
    do {
        tmp[n++] = hex[v & 15u];
        v >>= 4;
    } while (v && n < 16u);
    while (n < width && n < 16u) tmp[n++] = '0';
    for (unsigned i = n; i > 0; --i) ob_putc(o, tmp[i - 1u]);
}

/* Format fixed-point value (tenths) right-aligned into width, with optional '>' prefix. */
static void ob_fixed1_right(struct OutBuf *o, vu_u64 tenths, int lower_bound,
                            const char *unit, unsigned width) {
    char tmp[48];
    unsigned pos = 0;
    if (lower_bound) tmp[pos++] = '>';
    pos += fmt_u64(tmp + pos, tenths / 10u);
    tmp[pos++] = '.';
    tmp[pos++] = (char)('0' + (tenths % 10u));
    if (unit && *unit) {
        tmp[pos++] = ' ';
        while (*unit && pos + 1u < sizeof(tmp)) tmp[pos++] = *unit++;
    }
    tmp[pos] = 0;
    if (pos < width) ob_repeat(o, ' ', width - pos);
    ob_puts(o, tmp);
}

static void ob_time_right(struct OutBuf *o, vu_u32 ms, unsigned width) {
    char tmp[24];
    unsigned pos = 0;
    if (ms == 0) {
        tmp[pos++] = '<';
        tmp[pos++] = '1';
    } else {
        pos += fmt_u64(tmp + pos, ms);
    }
    tmp[pos++] = ' ';
    tmp[pos++] = 'm';
    tmp[pos++] = 's';
    tmp[pos] = 0;
    if (pos < width) ob_repeat(o, ' ', width - pos);
    ob_puts(o, tmp);
}

static void ob_flush(struct OutBuf *o) {
    if (o->len) {
        vu_print_n(o->buf, o->len);
        o->len = 0;
    }
}

static vu_u32 now_ms(void) {
    return (vu_u32)vibe_clock_ms();
}

static vu_u32 elapsed_ms(vu_u32 start, vu_u32 end) {
    return end - start;
}

static vu_u64 rotl64(vu_u64 x, unsigned r) {
    return (x << r) | (x >> (64u - r));
}

/* =========================================================================
 * Benchmark 1: 64-bit Integer ALU (SplitMix64 + rotate-XOR) + CRC-32
 * ========================================================================= */
struct Bench1Res {
    vu_u32 ms;
    vu_u64 bytes;
    vu_u64 alu_ops;
    vu_u64 acc;
    vu_u32 crc;
    int pass;
};

static struct Bench1Res run_bench1_alu_crc(int quick) {
    struct Bench1Res res;
    res.ms = 0;
    res.bytes = 0;
    res.alu_ops = 0;
    res.acc = 0;
    res.crc = 0;
    res.pass = 0;

    const unsigned block_bytes = 65536u;
    const unsigned words = block_bytes / 8u;
    const unsigned rounds = quick ? 8u : 32u;
    const vu_u64 expected_acc = quick ? 0x5fac172937685a01ull : 0x2b4aa894527e1379ull;
    const vu_u32 expected_crc = quick ? 0xc6e4e79cu : 0x101dc178u;

    vu_u64 *buf = (vu_u64 *)vibe_alloc(block_bytes);
    if (!buf) return res;

    vu_u64 s = 0x243f6a8885a308d3ull;
    vu_u64 acc = 0x6a09e667f3bcc908ull;
    vu_u32 crc = 0u;

    vu_u32 t0 = now_ms();
    for (unsigned r = 0; r < rounds; ++r) {
        for (unsigned i = 0; i < words; ++i) {
            s += 0x9e3779b97f4a7c15ull;
            vu_u64 z = s;
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
            z ^= (z >> 31);
            acc = rotl64(acc, 7u) ^ z;
            buf[i] = z;
        }
        crc = vu_crc32_update(crc, buf, block_bytes);
    }
    vu_u32 t1 = now_ms();

    res.ms = elapsed_ms(t0, t1);
    res.bytes = (vu_u64)rounds * block_bytes;
    res.alu_ops = (vu_u64)rounds * words * 9u;
    res.acc = acc;
    res.crc = crc;
    res.pass = (acc == expected_acc && crc == expected_crc);
    return res;
}

/* =========================================================================
 * Benchmark 2: SSE2 128-bit packed double MatVec + dot product
 * ========================================================================= */
struct Bench2Res {
    vu_u32 ms;
    vu_u64 flops;
    vu_u64 dot_bits;
    vu_u64 dot_int;
    unsigned iters;
    unsigned mismatches;
    int pass;
};

static vu_u32 xorshift32_next(vu_u32 *state) {
    vu_u32 x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

/* 2x unrolled 128-bit SSE2 packed-double dot product (a, b 16-byte aligned). */
static double sse2_dot_aligned(const double *a, const double *b, unsigned n) {
    const v2df *va = (const v2df *)a;
    const v2df *vb = (const v2df *)b;
    v2df acc0 = { 0.0, 0.0 };
    v2df acc1 = { 0.0, 0.0 };
    unsigned pairs = n >> 1;
    unsigned i = 0;
    for (; i + 1u < pairs; i += 2u) {
        acc0 += va[i] * vb[i];
        acc1 += va[i + 1u] * vb[i + 1u];
    }
    v2df sum = acc0 + acc1;
    if (i < pairs) sum += va[i] * vb[i];
    union {
        v2df v;
        double d[2];
    } u;
    u.v = sum;
    double out = u.d[0] + u.d[1];
    if (n & 1u) out += a[n - 1u] * b[n - 1u];
    return out;
}

static struct Bench2Res run_bench2_sse2(int quick) {
    struct Bench2Res res;
    res.ms = 0;
    res.flops = 0;
    res.dot_bits = 0;
    res.dot_int = 0;
    res.iters = quick ? 32u : 128u;
    res.mismatches = 0;
    res.pass = 0;

    const unsigned N = 128u;
    const vu_u64 expected_dot_int = 22154443ull;
    const vu_u64 expected_dot_bits = 0x40d520ccb0000000ull;

    /* 4 KiB page-aligned allocations guarantee 16-byte SSE2 alignment for all rows. */
    double *mat = (double *)vibe_alloc(N * N * (unsigned)sizeof(double));
    double *vec_x = (double *)vibe_alloc(N * (unsigned)sizeof(double));
    double *vec_y = (double *)vibe_alloc(N * (unsigned)sizeof(double));
    vu_i64 *x_int = (vu_i64 *)vibe_alloc(N * (unsigned)sizeof(vu_i64));
    vu_i64 *y_ref_int = (vu_i64 *)vibe_alloc(N * (unsigned)sizeof(vu_i64));
    if (!mat || !vec_x || !vec_y || !x_int || !y_ref_int) return res;

    vu_u32 rng = 0x13579bdfu;
    for (unsigned c = 0; c < N; ++c) {
        vu_i64 xv = (vu_i64)(xorshift32_next(&rng) & 15u) - 8;
        x_int[c] = xv;
        vec_x[c] = (double)xv * 0.25;
    }

    vu_u64 dot_ref_int = 0;
    for (unsigned r = 0; r < N; ++r) {
        vu_i64 row_acc = 0;
        double *row = mat + (unsigned long)r * N;
        for (unsigned c = 0; c < N; ++c) {
            vu_i64 av = (vu_i64)(xorshift32_next(&rng) & 31u) - 16;
            row[c] = (double)av * 0.125;
            row_acc += av * x_int[c];
        }
        y_ref_int[r] = row_acc;
        dot_ref_int += (vu_u64)(row_acc * row_acc);
    }

    double dot_val = 0.0;
    vu_u32 t0 = now_ms();
    for (unsigned it = 0; it < res.iters; ++it) {
        for (unsigned r = 0; r < N; ++r) {
            vec_y[r] = sse2_dot_aligned(mat + (unsigned long)r * N, vec_x, N);
        }
        dot_val = sse2_dot_aligned(vec_y, vec_y, N);
        /* Prevent the compiler from hoisting invariant iterations out of the loop. */
        __asm__ volatile ("" : "+x"(dot_val) : "r"(vec_y), "r"(vec_x) : "memory");
    }
    vu_u32 t1 = now_ms();

    unsigned bad = 0;
    for (unsigned r = 0; r < N; ++r) {
        double expected_y = (double)y_ref_int[r] * 0.03125;
        if (vec_y[r] != expected_y) ++bad;
    }

    union {
        double d;
        vu_u64 u;
    } bits;
    bits.d = dot_val;

    double expected_dot = (double)dot_ref_int * (1.0 / 1024.0);
    if (dot_val != expected_dot) ++bad;

    res.ms = elapsed_ms(t0, t1);
    res.flops = (vu_u64)res.iters * ((vu_u64)N * N * 2u + (vu_u64)N * 2u);
    res.dot_bits = bits.u;
    res.dot_int = dot_ref_int;
    res.mismatches = bad;
    res.pass = (bad == 0 && dot_ref_int == expected_dot_int &&
                bits.u == expected_dot_bits);
    return res;
}

/* =========================================================================
 * Benchmark 3: Memory Bandwidth (vibe_alloc 1 MiB fill + copy + verify)
 * ========================================================================= */
struct Bench3Res {
    vu_u32 ms;
    vu_u64 total_bytes;
    vu_u64 base_addr;
    vu_u64 cksum;
    vu_u32 crc;
    unsigned passes;
    unsigned mismatches;
    int aligned_ok;
    int zero_ok;
    int pass;
};

static struct Bench3Res run_bench3_mem(int quick) {
    struct Bench3Res res;
    res.ms = 0;
    res.total_bytes = 0;
    res.base_addr = 0;
    res.cksum = 0;
    res.crc = 0;
    res.passes = quick ? 2u : 8u;
    res.mismatches = 0;
    res.aligned_ok = 0;
    res.zero_ok = 1;
    res.pass = 0;

    const unsigned buf_bytes = 1024u * 1024u;
    const unsigned words = buf_bytes / 8u;
    const vu_u64 expected_cksum = quick ? 0xac31f41a0138f257ull : 0x34abeb18b3c0f64dull;
    const vu_u32 expected_crc = quick ? 0x4d0a0b22u : 0x2b4d3dbcu;

    vu_u64 *src = (vu_u64 *)vibe_alloc(buf_bytes);
    vu_u64 *dst = (vu_u64 *)vibe_alloc(buf_bytes);
    if (!src || !dst) return res;

    res.base_addr = (vu_u64)(unsigned long)src;
    res.aligned_ok = ((((unsigned long)src) & 4095ul) == 0 &&
                      (((unsigned long)dst) & 4095ul) == 0);

    /* Confirm vibe_alloc delivered zeroed pages. */
    vu_u64 zero_or = 0;
    for (unsigned i = 0; i < words; ++i) zero_or |= src[i] | dst[i];
    res.zero_ok = (zero_or == 0);

    vu_u64 cksum = 0xcbf29ce484222325ull;
    unsigned bad = 0;

    vu_u32 t0 = now_ms();
    for (unsigned p = 0; p < res.passes; ++p) {
        vu_u64 seed = 0x517cc1b727220a95ull + (vu_u64)p * 0x9e3779b97f4a7c15ull;

        /* 1. Sequential fill (1 MiB write) */
        for (unsigned i = 0; i < words; ++i) {
            src[i] = seed ^ ((vu_u64)i * 0x2545f4914f6cdd1dull);
        }
        __asm__ volatile ("" : : "r"(src) : "memory");

        /* 2. Sequential 4x-unrolled 64-bit copy (1 MiB read + 1 MiB write) */
        for (unsigned i = 0; i < words; i += 4u) {
            vu_u64 w0 = src[i];
            vu_u64 w1 = src[i + 1u];
            vu_u64 w2 = src[i + 2u];
            vu_u64 w3 = src[i + 3u];
            dst[i] = w0;
            dst[i + 1u] = w1;
            dst[i + 2u] = w2;
            dst[i + 3u] = w3;
        }
        __asm__ volatile ("" : : "r"(dst) : "memory");

        /* 3. Sequential verify + nonlinear checksum (1 MiB read) */
        for (unsigned i = 0; i < words; ++i) {
            vu_u64 expected = seed ^ ((vu_u64)i * 0x2545f4914f6cdd1dull);
            vu_u64 got = dst[i];
            if (got != expected) ++bad;
            cksum = rotl64(cksum, 7u) + got;
        }
    }
    vu_u32 t1 = now_ms();

    /* Final full-buffer CRC-32 digest of the copied 1 MiB block. */
    vu_u32 crc = vu_crc32_update(0u, dst, buf_bytes);

    res.ms = elapsed_ms(t0, t1);
    res.total_bytes = (vu_u64)res.passes * (vu_u64)buf_bytes * 4u;
    res.cksum = cksum;
    res.crc = crc;
    res.mismatches = bad;
    res.pass = (res.aligned_ok && res.zero_ok && bad == 0 &&
                cksum == expected_cksum && crc == expected_crc);
    return res;
}

/* =========================================================================
 * Benchmark 4: Syscall Latency (VIBE_CLOCK_MS loop)
 * ========================================================================= */
struct Bench4Res {
    vu_u32 ms;
    unsigned calls;
    int monotonic_ok;
    int pass;
};

static struct Bench4Res run_bench4_syscall(int quick) {
    struct Bench4Res res;
    res.calls = quick ? 256u : 1024u;
    res.ms = 0;
    res.monotonic_ok = 1;
    res.pass = 0;

    long first = vibe_clock_ms();
    if (first < 0) {
        res.monotonic_ok = 0;
        return res;
    }
    vu_u32 t0 = (vu_u32)first;
    vu_u32 prev = t0;

    for (unsigned i = 0; i < res.calls; ++i) {
        long cur = vibe_clock_ms();
        if (cur < 0) {
            res.monotonic_ok = 0;
            break;
        }
        vu_u32 now = (vu_u32)cur;
        if ((vu_u32)(now - prev) >= 0x80000000u) {
            res.monotonic_ok = 0;
        }
        prev = now;
    }

    res.ms = elapsed_ms(t0, prev);
    res.pass = res.monotonic_ok;
    return res;
}

static void print_usage(void) {
    vibe_print("usage: run bench64 [--quick|-q] [--help|-h]\n");
    vibe_print("  Runs 4 deterministic x86-64 ELF64 micro-benchmarks:\n");
    vibe_print("    1. 64-bit integer ALU + CRC-32 throughput\n");
    vibe_print("    2. SSE2 packed-double matrix-vector + dot product\n");
    vibe_print("    3. Memory bandwidth (1 MiB vibe_alloc fill/copy/verify)\n");
    vibe_print("    4. Syscall latency (VIBE_CLOCK_MS loop)\n");
}

int main(int argc, char **argv) {
    int quick = 0;
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--quick") == 0 || vu_strcmp(argv[i], "-q") == 0) {
            quick = 1;
        } else if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        } else {
            vibe_print("bench64: unknown argument: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_usage();
            return 2;
        }
    }

    vu_u32 suite_t0 = now_ms();
    struct Bench1Res b1 = run_bench1_alu_crc(quick);
    struct Bench2Res b2 = run_bench2_sse2(quick);
    struct Bench3Res b3 = run_bench3_mem(quick);
    struct Bench4Res b4 = run_bench4_syscall(quick);
    vu_u32 suite_ms = elapsed_ms(suite_t0, now_ms());

    struct OutBuf out;
    ob_init(&out, out_storage, (unsigned)sizeof(out_storage));

    ob_puts(&out, "VibeOS x86-64 Micro-Benchmark Suite (bench64)\n");
    ob_puts(&out, "Mode: ");
    ob_puts(&out, quick ? "quick" : "standard");
    ob_puts(&out, " (ELF64 Ring-3, SSE2 128-bit)\n");
    ob_repeat(&out, '-', 74u);
    ob_putc(&out, '\n');
    ob_puts_left(&out, "Benchmark", 22u);
    ob_puts_left(&out, "Workload", 20u);
    ob_puts_left(&out, "  Time", 9u);
    ob_puts_left(&out, "    Throughput", 17u);
    ob_puts(&out, "Check\n");
    ob_repeat(&out, '-', 74u);
    ob_putc(&out, '\n');

    /* Row 1: ALU64 + CRC-32 */
    {
        vu_u64 eff = b1.ms ? (vu_u64)b1.ms : 1ull;
        vu_u64 mib_s_10 = (b1.bytes * 10000ull) / (eff * 1048576ull);
        ob_puts_left(&out, "1. ALU64 + CRC-32", 22u);
        ob_puts_left(&out, quick ? "512 KiB / 590K op" : "2048 KiB / 2.36M op", 20u);
        ob_time_right(&out, b1.ms, 8u);
        ob_putc(&out, ' ');
        ob_fixed1_right(&out, mib_s_10, b1.ms == 0, "MiB/s", 16u);
        ob_puts(&out, "  ");
        ob_puts(&out, b1.pass ? "PASS\n" : "FAIL\n");
    }

    /* Row 2: SSE2 double MatVec + dot */
    {
        vu_u64 eff = b2.ms ? (vu_u64)b2.ms : 1ull;
        vu_u64 mflops_10 = (b2.flops * 10ull) / (eff * 1000ull);
        ob_puts_left(&out, "2. SSE2 MatVec+Dot", 22u);
        ob_puts_left(&out, quick ? "128x128 x32 (1.1M)" : "128x128 x128 (4.2M)", 20u);
        ob_time_right(&out, b2.ms, 8u);
        ob_putc(&out, ' ');
        ob_fixed1_right(&out, mflops_10, b2.ms == 0, "MFLOP/s", 16u);
        ob_puts(&out, "  ");
        ob_puts(&out, b2.pass ? "PASS\n" : "FAIL\n");
    }

    /* Row 3: Memory Bandwidth */
    {
        vu_u64 eff = b3.ms ? (vu_u64)b3.ms : 1ull;
        vu_u64 mib_s_10 = (b3.total_bytes * 10000ull) / (eff * 1048576ull);
        ob_puts_left(&out, "3. Mem BW (1 MiB)", 22u);
        ob_puts_left(&out, quick ? "8 MiB (2x f/c/v)" : "32 MiB (8x f/c/v)", 20u);
        ob_time_right(&out, b3.ms, 8u);
        ob_putc(&out, ' ');
        ob_fixed1_right(&out, mib_s_10, b3.ms == 0, "MiB/s", 16u);
        ob_puts(&out, "  ");
        ob_puts(&out, b3.pass ? "PASS\n" : "FAIL\n");
    }

    /* Row 4: Syscall Latency */
    {
        vu_u64 eff = b4.ms ? (vu_u64)b4.ms : 1ull;
        vu_u64 calls_ms_10 = ((vu_u64)b4.calls * 10ull) / eff;
        ob_puts_left(&out, "4. Syscall CLOCK_MS", 22u);
        ob_puts_left(&out, quick ? "256 int 0x80 calls" : "1024 int 0x80 calls", 20u);
        ob_time_right(&out, b4.ms, 8u);
        ob_putc(&out, ' ');
        ob_fixed1_right(&out, calls_ms_10, b4.ms == 0, "call/ms", 16u);
        ob_puts(&out, "  ");
        ob_puts(&out, b4.pass ? "PASS\n" : "FAIL\n");
    }

    ob_repeat(&out, '-', 74u);
    ob_putc(&out, '\n');

    /* Detailed verification summary */
    {
        vu_u64 eff1 = b1.ms ? (vu_u64)b1.ms : 1ull;
        ob_puts(&out, "  ALU64: ops/ms=");
        ob_u64(&out, b1.alu_ops / eff1);
        ob_puts(&out, " acc=0x");
        ob_hex(&out, b1.acc, 16u);
        ob_puts(&out, " crc32=0x");
        ob_hex(&out, b1.crc, 8u);
        ob_putc(&out, '\n');
    }
    {
        /* Exact fractional value: dot_int / 1024 -> print whole + 4 decimal digits */
        vu_u64 whole = b2.dot_int / 1024ull;
        vu_u64 frac4 = ((b2.dot_int % 1024ull) * 10000ull) / 1024ull;
        ob_puts(&out, "  SSE2 : dot=");
        ob_u64(&out, whole);
        ob_putc(&out, '.');
        if (frac4 < 1000u) ob_putc(&out, '0');
        if (frac4 < 100u) ob_putc(&out, '0');
        if (frac4 < 10u) ob_putc(&out, '0');
        ob_u64(&out, frac4);
        ob_puts(&out, " ieee754=0x");
        ob_hex(&out, b2.dot_bits, 16u);
        ob_puts(&out, " mismatches=");
        ob_u64(&out, b2.mismatches);
        ob_putc(&out, '\n');
    }
    {
        ob_puts(&out, "  MEM  : base=0x");
        ob_hex(&out, b3.base_addr, 8u);
        ob_puts(&out, " cksum=0x");
        ob_hex(&out, b3.cksum, 16u);
        ob_puts(&out, " crc32=0x");
        ob_hex(&out, b3.crc, 8u);
        ob_puts(&out, " err=");
        ob_u64(&out, b3.mismatches);
        ob_putc(&out, '\n');
    }
    {
        vu_u64 us_10 = ((vu_u64)b4.ms * 10000ull) / (vu_u64)b4.calls;
        ob_puts(&out, "  SYS  : ");
        ob_u64(&out, b4.calls);
        ob_puts(&out, " calls in ");
        ob_u64(&out, b4.ms);
        ob_puts(&out, " ms (");
        ob_u64(&out, us_10 / 10u);
        ob_putc(&out, '.');
        ob_u64(&out, us_10 % 10u);
        ob_puts(&out, " us/call, monotonic=");
        ob_puts(&out, b4.monotonic_ok ? "ok)\n" : "FAIL)\n");
    }

    int all_pass = b1.pass && b2.pass && b3.pass && b4.pass;
    ob_puts(&out, "Total elapsed: ");
    ob_u64(&out, suite_ms);
    ob_puts(&out, " ms\n");
    ob_puts(&out, all_pass ? "BENCH64 PASS\n" : "BENCH64 FAIL\n");
    ob_flush(&out);

    return all_pass ? 0 : 1;
}
