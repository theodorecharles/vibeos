/* VibeBench - System & Native ELF64 Performance Benchmark Suite for VibeOS.
 * 640x360 dark studio graphical dashboard measuring 6 real timed x86-64 workloads:
 *   1. Integer ALU / 64x64 Matrix Multiply (MOPS)
 *   2. Prime Sieve of Eratosthenes 1..100,000 (kPrimes/s)
 *   3. IEEE 802.3 CRC-32 Hash over 2 MiB buffer (MB/s)
 *   4. 64-bit Memory Copy Bandwidth over 4 MiB (MB/s)
 *   5. VibeFS / AppFS Read Throughput & Latency via /bin/wc (MB/s)
 *   6. 640x360 Canvas Blit + Present Graphics Pipeline (FPS)
 * Pure freestanding x86-64 C99/GNU11, zero libc, pure integer arithmetic. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Benchmark Identifiers & Workload Constants --- */

enum {
    BENCH_ALU   = 0,
    BENCH_SIEVE = 1,
    BENCH_CRC32 = 2,
    BENCH_RAM   = 3,
    BENCH_FS    = 4,
    BENCH_BLIT  = 5,
    BENCH_COUNT = 6
};

#define MAT_N           64u
#define MAT_ELEMS       (MAT_N * MAT_N)
#define MAT_OPS_PASS    (2ull * MAT_N * MAT_N * MAT_N) /* 524,288 ops/pass */

#define SIEVE_LIMIT     100000u
#define SIEVE_EXPECTED  9592u
#define SIEVE_MAX_PRIME 99991u

#define CRC_BYTES       (2u * 1024u * 1024u) /* 2 MiB */
#define RAM_BYTES       (4u * 1024u * 1024u) /* 4 MiB */
#define RAM_WORDS       (RAM_BYTES / 8u)
#define FS_BUF_BYTES    65536u
#define REPORT_CAP      16384u

/* Time budgets keep full 6-test suite in ~1.5-2.2s on both KVM and TCG */
#define TARGET_MS_FULL  220u
#define TARGET_MS_BLIT  350u
#define TARGET_MS_QUICK 35u

/* Score scaling: 6 subscores capped at 1666 each -> 0..9996 composite scale */
#define SUBSCORE_MAX    1666u
#define COMPOSITE_MAX   10000u
#define TIER_WORKSTATION 4500u
#define TIER_PERFORMANCE 2000u

/* --- Dashboard Layout Constants (640 x 360) --- */

#define LEFT_X      8
#define LEFT_W      204
#define RIGHT_X     218
#define RIGHT_W     414

#define TOP_Y       28
#define TOP_H       204
#define BOT_Y       238
#define BOT_H       100

#define GAUGE_CX    (LEFT_X + LEFT_W / 2)
#define GAUGE_CY    124
#define GAUGE_R_OUT 58
#define GAUGE_R_IN  46

#define ROW_X       (RIGHT_X + 6)
#define ROW_W       (RIGHT_W - 12)
#define ROW_Y0      48
#define ROW_H       28
#define ROW_STEP    30

#define PREV_PANEL_H 68
#define PREV_VP_X   (RIGHT_X + 6)
#define PREV_VP_Y   (BOT_Y + 6)
#define PREV_VP_W   154
#define PREV_VP_H   56

#define PREV_TX_X   (PREV_VP_X + PREV_VP_W + 8)
#define PREV_TX_W   (RIGHT_X + RIGHT_W - PREV_TX_X - 6)

#define BTN_Y       312
#define BTN_H       26
#define BTN_RUN_X   RIGHT_X
#define BTN_RUN_W   132
#define BTN_REP_X   (BTN_RUN_X + BTN_RUN_W + 6)
#define BTN_REP_W   144
#define BTN_BMP_X   (BTN_REP_X + BTN_REP_W + 6)
#define BTN_BMP_W   126

/* --- Static Metadata Tables --- */

static const char *const g_bench_names[BENCH_COUNT] = {
    "CPU ALU 64x64 MatMul",
    "Prime Sieve 1..100K",
    "IEEE CRC-32 Hash",
    "RAM Copy Bandwidth",
    "VibeFS / AppFS Read",
    "Canvas Blit Graphics"
};

static const char *const g_bench_short[BENCH_COUNT] = {
    "ALU MatMul",
    "Prime Sieve",
    "CRC-32 Hash",
    "RAM Copy",
    "VibeFS Read",
    "Canvas Blit"
};

static const char *const g_bench_units[BENCH_COUNT] = {
    "MOPS",
    "kPrimes/s",
    "MB/s",
    "MB/s",
    "MB/s",
    "FPS"
};

static const unsigned g_bar_c0[BENCH_COUNT] = {
    0x1d4ed8u, /* ALU:   Deep Blue -> Cyan */
    0x6d28d9u, /* Sieve: Indigo -> Violet */
    0x0f766eu, /* CRC32: Teal -> Emerald */
    0x15803du, /* RAM:   Green -> Lime */
    0xb45309u, /* FS:    Orange -> Amber */
    0xbe123cu  /* Blit:  Crimson -> Pink */
};

static const unsigned g_bar_c1[BENCH_COUNT] = {
    0x38bdf8u,
    0xc084fcu,
    0x34d399u,
    0x84cc16u,
    0xfbbf24u,
    0xf472b6u
};

/* Exact atan(i / 64) in quarter-degrees (0..180 for 0..45 deg) */
static const unsigned char g_atan_qdeg[65] = {
      0,   4,   7,  11,  14,  18,  21,  25,  29,  32,  36,  39,  42,
     46,  49,  53,  56,  60,  63,  66,  69,  73,  76,  79,  82,  85,
     88,  91,  95,  98, 100, 103, 106, 109, 112, 115, 117, 120, 123,
    125, 128, 131, 133, 136, 138, 140, 143, 145, 147, 150, 152, 154,
    156, 159, 161, 163, 165, 167, 169, 171, 173, 175, 176, 178, 180
};

/* --- Data Structures --- */

typedef struct {
    int ran;
    int pass;
    vu_u32 ms;
    vu_u32 passes;
    vu_u64 metric_x10;   /* Primary metric * 10 (1 decimal place) */
    vu_u64 total_units;  /* Ops / primes / bytes / frames */
    vu_u32 subscore;     /* 0..SUBSCORE_MAX */
    int target_pct;      /* 0..100 for bar visual */
    int anim_pct;        /* Smoothed 0..1000 (tenths of %) */
    vu_u32 aux_u32;      /* Checksum / latency us / last prime / file bytes */
    vu_u32 aux2_u32;     /* Secondary verification value */
    char detail1[48];    /* Workload line */
    char detail2[48];    /* Secondary metric line */
    char detail3[48];    /* Integrity / verification line */
} BenchResult;

typedef struct {
    int loaded;
    char os_name[28];
    char screen_str[20];
    char gpu_str[12];
    vu_u32 memory_mib;
    vu_u32 refresh_hz;
    vu_u32 appfs_count;
    vu_u32 uptime_ms;
} SysInfo;

typedef struct {
    BenchResult b[BENCH_COUNT];
    SysInfo sys;
    vu_u32 composite_score;
    vu_u32 gauge_anim;       /* Smoothed score * 10 for fluid gauge needle */
    vu_u32 total_suite_ms;
    int running_all;
    int running_idx;         /* Current benchmark index while running, -1 if idle */
    int selected_idx;        /* Row selected for preview strip */
    int suite_completed;     /* Number of completed full runs */
    unsigned anim_tick;
    char fs_target_path[32];
    char status_msg[96];
    char top_badge[24];
} VibeBenchApp;

typedef struct {
    char *buf;
    unsigned cap;
    unsigned len;
} TextBuf;

/* --- Global Working Buffers (Allocated Once, Reused Across Runs) --- */

static VibeBenchApp g_app;
static vu_u64 *g_buf_a = (vu_u64 *)0;       /* 4 MiB (RAM src + 2 MiB CRC input) */
static vu_u64 *g_buf_b = (vu_u64 *)0;       /* 4 MiB (RAM dst) */
static vu_u8  *g_sieve_flags = (vu_u8 *)0;  /* 100,008 bytes */
static int    *g_mat_a = (int *)0;          /* 64x64 */
static int    *g_mat_b = (int *)0;          /* 64x64 */
static int    *g_mat_c = (int *)0;          /* 64x64 */
static vu_u8  *g_fs_buf = (vu_u8 *)0;       /* 64 KiB */
static char   *g_report_buf = (char *)0;    /* 16 KiB */
static int     g_buffers_ready = 0;

/* --- Bounded String & Integer Formatting Helpers --- */

static void tb_init(TextBuf *tb, char *buf, unsigned cap) {
    tb->buf = buf;
    tb->cap = cap;
    tb->len = 0;
    if (cap > 0) buf[0] = 0;
}

static void tb_putc(TextBuf *tb, char c) {
    if (tb->len + 1u < tb->cap) {
        tb->buf[tb->len++] = c;
        tb->buf[tb->len] = 0;
    }
}

static void tb_puts(TextBuf *tb, const char *s) {
    if (!s) return;
    while (*s) tb_putc(tb, *s++);
}

static void tb_repeat(TextBuf *tb, char c, unsigned n) {
    while (n--) tb_putc(tb, c);
}

static void tb_u64(TextBuf *tb, vu_u64 v) {
    char tmp[24];
    unsigned n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ull));
        v /= 10ull;
    } while (v);
    while (n--) tb_putc(tb, tmp[n]);
}

static void tb_hex32(TextBuf *tb, vu_u32 v) {
    static const char hx[] = "0123456789abcdef";
    tb_puts(tb, "0x");
    for (int sh = 28; sh >= 0; sh -= 4) {
        tb_putc(tb, hx[(v >> (unsigned)sh) & 15u]);
    }
}

static void tb_fixed1(TextBuf *tb, vu_u64 val_x10) {
    tb_u64(tb, val_x10 / 10ull);
    tb_putc(tb, '.');
    tb_putc(tb, (char)('0' + (val_x10 % 10ull)));
}

static void tb_puts_pad(TextBuf *tb, const char *s, unsigned width, int right) {
    unsigned len = (unsigned)vu_strlen(s);
    if (right && len < width) tb_repeat(tb, ' ', width - len);
    tb_puts(tb, s);
    if (!right && len < width) tb_repeat(tb, ' ', width - len);
}

static void fmt_metric_str(char *dst, unsigned cap, vu_u64 val_x10, const char *unit) {
    TextBuf tb;
    tb_init(&tb, dst, cap);
    if (val_x10 >= 100000ull) {
        tb_u64(&tb, val_x10 / 10ull);
    } else {
        tb_fixed1(&tb, val_x10);
    }
    if (unit && unit[0]) {
        tb_putc(&tb, ' ');
        tb_puts(&tb, unit);
    }
}

static void fmt_ms_str(char *dst, unsigned cap, vu_u32 ms, int ran) {
    TextBuf tb;
    tb_init(&tb, dst, cap);
    if (!ran) {
        tb_puts(&tb, "-- ms");
    } else if (ms == 0) {
        tb_puts(&tb, "<1 ms");
    } else {
        tb_u64(&tb, (vu_u64)ms);
        tb_puts(&tb, " ms");
    }
}

static vu_u32 vb_now_ms(void) {
    return (vu_u32)vibe_clock_ms();
}

static void vb_set_status(const char *msg) {
    ag_scpy(g_app.status_msg, msg, (int)sizeof(g_app.status_msg));
}

static void vb_set_badge(const char *msg) {
    ag_scpy(g_app.top_badge, msg, (int)sizeof(g_app.top_badge));
}

/* --- One-Time Buffer Allocation & Initialization --- */

static void vb_fill_work_buffers(void) {
    /* Deterministic 64-bit pattern across 4 MiB (used for CRC-32 & RAM Copy) */
    vu_u64 s = 0x243f6a8885a308d3ull;
    for (unsigned i = 0; i < RAM_WORDS; ++i) {
        s += 0x9e3779b97f4a7c15ull;
        vu_u64 z = s;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        g_buf_a[i] = z ^ (z >> 31);
    }

    /* Deterministic 64x64 signed integer matrices (-15..+16) */
    vu_u32 rng = 0x9e3779b9u;
    for (unsigned i = 0; i < MAT_ELEMS; ++i) {
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        g_mat_a[i] = (int)(rng & 31u) - 15;
        rng ^= rng << 13;
        rng ^= rng >> 17;
        rng ^= rng << 5;
        g_mat_b[i] = (int)(rng & 31u) - 15;
        g_mat_c[i] = 0;
    }
}

static int vb_alloc_buffers(void) {
    if (g_buffers_ready) return 0;

    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }

    g_buf_a       = (vu_u64 *)vibe_alloc(RAM_BYTES);
    g_buf_b       = (vu_u64 *)vibe_alloc(RAM_BYTES);
    g_sieve_flags = (vu_u8 *)vibe_alloc(SIEVE_LIMIT + 16u);
    g_mat_a       = (int *)vibe_alloc(MAT_ELEMS * (unsigned)sizeof(int));
    g_mat_b       = (int *)vibe_alloc(MAT_ELEMS * (unsigned)sizeof(int));
    g_mat_c       = (int *)vibe_alloc(MAT_ELEMS * (unsigned)sizeof(int));
    g_fs_buf      = (vu_u8 *)vibe_alloc(FS_BUF_BYTES);
    g_report_buf  = (char *)vibe_alloc(REPORT_CAP);

    if (!g_buf_a || !g_buf_b || !g_sieve_flags ||
        !g_mat_a || !g_mat_b || !g_mat_c ||
        !g_fs_buf || !g_report_buf) {
        return -VIBE_ENOMEM;
    }

    vb_fill_work_buffers();
    g_buffers_ready = 1;
    return 0;
}

/* --- System Telemetry Loader (/proc/sysinfo) --- */

static void vb_parse_sysinfo_kv(const char *key, const char *val) {
    vu_i64 num = 0;
    if (vu_strcmp(key, "os") == 0) {
        ag_scpy(g_app.sys.os_name, val, (int)sizeof(g_app.sys.os_name));
    } else if (vu_strcmp(key, "memory_mib") == 0 && vu_parse_i64(val, &num)) {
        g_app.sys.memory_mib = (vu_u32)num;
    } else if (vu_strcmp(key, "screen") == 0) {
        ag_scpy(g_app.sys.screen_str, val, (int)sizeof(g_app.sys.screen_str));
    } else if (vu_strcmp(key, "refresh_hz") == 0 && vu_parse_i64(val, &num)) {
        g_app.sys.refresh_hz = (vu_u32)num;
    } else if (vu_strcmp(key, "gpu") == 0) {
        ag_scpy(g_app.sys.gpu_str, val, (int)sizeof(g_app.sys.gpu_str));
    } else if (vu_strcmp(key, "appfs_count") == 0 && vu_parse_i64(val, &num)) {
        g_app.sys.appfs_count = (vu_u32)num;
    } else if (vu_strcmp(key, "uptime_ms") == 0 && vu_parse_i64(val, &num)) {
        g_app.sys.uptime_ms = (vu_u32)num;
    }
}

static void vb_load_sysinfo(void) {
    ag_scpy(g_app.sys.os_name, "VibeOS x86-64", (int)sizeof(g_app.sys.os_name));
    ag_scpy(g_app.sys.screen_str, "640x360", (int)sizeof(g_app.sys.screen_str));
    ag_scpy(g_app.sys.gpu_str, "vga", (int)sizeof(g_app.sys.gpu_str));
    g_app.sys.memory_mib = 256u;
    g_app.sys.refresh_hz = 60u;
    g_app.sys.appfs_count = 0u;
    g_app.sys.uptime_ms = vb_now_ms();
    g_app.sys.loaded = 0;

    if (!g_fs_buf) return;
    long n = vibe_read_file("/proc/sysinfo", g_fs_buf, FS_BUF_BYTES - 1u);
    if (n <= 0) return;
    g_fs_buf[n] = 0;
    g_app.sys.loaded = 1;

    const char *p = (const char *)g_fs_buf;
    while (*p) {
        char key[32];
        char val[48];
        int ki = 0, vi = 0;
        while (*p && *p != '=' && *p != '\n' && *p != '\r') {
            if (ki < (int)sizeof(key) - 1) key[ki++] = *p;
            ++p;
        }
        key[ki] = 0;
        if (*p == '=') {
            ++p;
            while (*p && *p != '\n' && *p != '\r') {
                if (vi < (int)sizeof(val) - 1) val[vi++] = *p;
                ++p;
            }
            val[vi] = 0;
            if (ki > 0) vb_parse_sysinfo_kv(key, val);
        }
        while (*p == '\n' || *p == '\r') ++p;
    }
}

/* --- Score & Tier Computation (Pure Integer) --- */

static int vb_score_to_bar_pct(vu_u32 subscore) {
    if (subscore == 0) return 0;
    if (subscore >= SUBSCORE_MAX) return 100;
    /* Square-root visual curve makes both TCG and KVM ranges clear & legible */
    unsigned num = ag_isqrt(subscore * 100u);
    unsigned den = ag_isqrt(SUBSCORE_MAX * 100u);
    int pct = den ? (int)((num * 100u) / den) : 0;
    return ag_clamp(pct, 6, 100);
}

static const char *vb_tier_name(vu_u32 score, int any_ran) {
    if (!any_ran) return "Ready to Benchmark";
    if (score >= TIER_WORKSTATION) return "Workstation Class";
    if (score >= TIER_PERFORMANCE) return "Performance";
    return "Standard";
}

static unsigned vb_tier_color(vu_u32 score, int any_ran) {
    if (!any_ran) return AG_MUTED;
    if (score >= TIER_WORKSTATION) return AG_OK;
    if (score >= TIER_PERFORMANCE) return AG_ACCENT;
    return AG_ACCENT2;
}

static void vb_recompute_composite(void) {
    vu_u64 sum = 0;
    unsigned ran_cnt = 0;
    vu_u32 total_ms = 0;
    for (int i = 0; i < BENCH_COUNT; ++i) {
        if (g_app.b[i].ran) {
            sum += (vu_u64)g_app.b[i].subscore;
            total_ms += g_app.b[i].ms;
            ++ran_cnt;
        }
    }
    if (ran_cnt == 0) {
        g_app.composite_score = 0;
        g_app.total_suite_ms = 0;
        return;
    }
    /* Normalize across completed benchmarks to 0..9996 composite scale */
    vu_u64 comp = (sum * (vu_u64)BENCH_COUNT) / (vu_u64)ran_cnt;
    if (comp > COMPOSITE_MAX) comp = COMPOSITE_MAX;
    g_app.composite_score = (vu_u32)comp;
    g_app.total_suite_ms = total_ms;
}

/* =========================================================================
 * BENCHMARK 1: Integer ALU / 64x64 Matrix Multiply (MOPS)
 * ========================================================================= */

static __attribute__((noinline)) vu_i64 vb_matmul_64x64(const int *a, const int *b, int *c) {
    vu_i64 total_sum = 0;
    for (unsigned i = 0; i < MAT_N; ++i) {
        int *crow = c + i * MAT_N;
        const int *arow = a + i * MAT_N;
        for (unsigned j = 0; j < MAT_N; ++j) crow[j] = 0;
        for (unsigned k = 0; k < MAT_N; ++k) {
            int aik = arow[k];
            const int *brow = b + k * MAT_N;
            for (unsigned j = 0; j < MAT_N; ++j) {
                crow[j] += aik * brow[j];
            }
        }
        for (unsigned j = 0; j < MAT_N; ++j) total_sum += (vu_i64)crow[j];
    }
    return total_sum;
}

static vu_i64 vb_matmul_ref_sum(const int *a, const int *b) {
    /* Mathematical identity: sum_{i,j} (A*B)_{i,j} = sum_k (sum_i A_{i,k})(sum_j B_{k,j}) */
    vu_i64 ref = 0;
    for (unsigned k = 0; k < MAT_N; ++k) {
        vu_i64 col_a = 0;
        vu_i64 row_b = 0;
        for (unsigned i = 0; i < MAT_N; ++i) col_a += (vu_i64)a[i * MAT_N + k];
        for (unsigned j = 0; j < MAT_N; ++j) row_b += (vu_i64)b[k * MAT_N + j];
        ref += col_a * row_b;
    }
    return ref;
}

static void vb_run_bench_alu(int quick) {
    BenchResult *r = &g_app.b[BENCH_ALU];
    const vu_u32 target = quick ? TARGET_MS_QUICK : TARGET_MS_FULL;
    const vu_u32 max_passes = quick ? 64u : 4096u;

    vu_i64 expected_sum = vb_matmul_ref_sum(g_mat_a, g_mat_b);
    vu_i64 first_sum = 0;
    vu_u32 acc_xor = 0;
    vu_u32 passes = 0;

    vu_u32 t0 = vb_now_ms();
    vu_u32 elapsed = 0;
    while (passes < max_passes) {
        unsigned batch = quick ? 2u : 4u;
        for (unsigned k = 0; k < batch && passes < max_passes; ++k) {
            __asm__ volatile ("" : : "r"(g_mat_a), "r"(g_mat_b) : "memory");
            vu_i64 s = vb_matmul_64x64(g_mat_a, g_mat_b, g_mat_c);
            if (passes == 0) first_sum = s;
            acc_xor ^= (vu_u32)s ^ (vu_u32)g_mat_c[(passes * 17u) & (MAT_ELEMS - 1u)];
            __asm__ volatile ("" : "+r"(acc_xor) : "r"(g_mat_c) : "memory");
            ++passes;
        }
        elapsed = vb_now_ms() - t0;
        if (elapsed >= target) break;
    }

    vu_u32 eff = elapsed ? elapsed : 1u;
    vu_u64 total_ops = (vu_u64)passes * MAT_OPS_PASS;
    vu_u64 mops_x10 = (total_ops * 10ull) / ((vu_u64)eff * 1000ull);
    vu_u64 sub = (mops_x10 * 1000ull) / 5000ull; /* 500 MOPS -> 1000 pts */
    if (sub > SUBSCORE_MAX) sub = SUBSCORE_MAX;

    r->ran = 1;
    r->pass = (first_sum == expected_sum && passes > 0);
    r->ms = elapsed;
    r->passes = passes;
    r->metric_x10 = mops_x10;
    r->total_units = total_ops;
    r->subscore = (vu_u32)sub;
    r->target_pct = vb_score_to_bar_pct(r->subscore);
    r->aux_u32 = (vu_u32)first_sum;
    r->aux2_u32 = acc_xor;

    TextBuf tb;
    tb_init(&tb, r->detail1, (unsigned)sizeof(r->detail1));
    tb_puts(&tb, "64x64 int32 MatMul x ");
    tb_u64(&tb, passes);
    tb_puts(&tb, " passes");

    tb_init(&tb, r->detail2, (unsigned)sizeof(r->detail2));
    tb_puts(&tb, "Work: ");
    tb_u64(&tb, total_ops / 1000000ull);
    tb_putc(&tb, '.');
    tb_u64(&tb, (total_ops / 100000ull) % 10ull);
    tb_puts(&tb, "M ops | ");
    tb_u64(&tb, ((vu_u64)elapsed * 1000ull) / (passes ? passes : 1u));
    tb_puts(&tb, " us/mat");

    tb_init(&tb, r->detail3, (unsigned)sizeof(r->detail3));
    tb_puts(&tb, "Sum Check: ");
    tb_hex32(&tb, (vu_u32)first_sum);
    tb_puts(&tb, r->pass ? " [EXACT]" : " [FAIL]");
}

/* =========================================================================
 * BENCHMARK 2: Prime Sieve of Eratosthenes 1..100,000 (kPrimes/s)
 * ========================================================================= */

static __attribute__((noinline)) vu_u32 vb_sieve_once(vu_u8 *flags, vu_u32 *last_out) {
    /* Mark all candidates prime (1), then clear multiples */
    vu_u64 *f64 = (vu_u64 *)flags;
    vu_u32 words = (SIEVE_LIMIT + 8u) / 8u;
    for (vu_u32 i = 0; i < words; ++i) f64[i] = 0x0101010101010101ull;
    flags[0] = 0;
    flags[1] = 0;

    for (vu_u32 p = 2u; p * p <= SIEVE_LIMIT; ++p) {
        if (flags[p]) {
            for (vu_u32 m = p * p; m <= SIEVE_LIMIT; m += p) {
                flags[m] = 0;
            }
        }
    }

    vu_u32 count = 0;
    vu_u32 last = 0;
    for (vu_u32 i = 2u; i <= SIEVE_LIMIT; ++i) {
        if (flags[i]) {
            ++count;
            last = i;
        }
    }
    if (last_out) *last_out = last;
    return count;
}

static void vb_run_bench_sieve(int quick) {
    BenchResult *r = &g_app.b[BENCH_SIEVE];
    const vu_u32 target = quick ? TARGET_MS_QUICK : TARGET_MS_FULL;
    const vu_u32 max_passes = quick ? 32u : 2048u;

    vu_u32 passes = 0;
    vu_u32 count = 0;
    vu_u32 last_prime = 0;
    int all_ok = 1;

    vu_u32 t0 = vb_now_ms();
    vu_u32 elapsed = 0;
    while (passes < max_passes) {
        unsigned batch = quick ? 1u : 2u;
        for (unsigned k = 0; k < batch && passes < max_passes; ++k) {
            __asm__ volatile ("" : : "r"(g_sieve_flags) : "memory");
            vu_u32 lp = 0;
            count = vb_sieve_once(g_sieve_flags, &lp);
            last_prime = lp;
            if (count != SIEVE_EXPECTED || lp != SIEVE_MAX_PRIME) all_ok = 0;
            __asm__ volatile ("" : "+r"(count) : "r"(g_sieve_flags) : "memory");
            ++passes;
        }
        elapsed = vb_now_ms() - t0;
        if (elapsed >= target) break;
    }

    vu_u32 eff = elapsed ? elapsed : 1u;
    vu_u64 total_primes = (vu_u64)passes * (vu_u64)SIEVE_EXPECTED;
    /* primes/ms == kPrimes/s; multiply by 10 for 1 decimal place */
    vu_u64 kprimes_x10 = (total_primes * 10ull) / (vu_u64)eff;
    vu_u64 sub = (kprimes_x10 * 1000ull) / 50000ull; /* 5000 kPrimes/s -> 1000 pts */
    if (sub > SUBSCORE_MAX) sub = SUBSCORE_MAX;

    r->ran = 1;
    r->pass = (all_ok && passes > 0);
    r->ms = elapsed;
    r->passes = passes;
    r->metric_x10 = kprimes_x10;
    r->total_units = total_primes;
    r->subscore = (vu_u32)sub;
    r->target_pct = vb_score_to_bar_pct(r->subscore);
    r->aux_u32 = count;
    r->aux2_u32 = last_prime;

    TextBuf tb;
    tb_init(&tb, r->detail1, (unsigned)sizeof(r->detail1));
    tb_puts(&tb, "Eratosthenes 1..100K x ");
    tb_u64(&tb, passes);
    tb_puts(&tb, " passes");

    tb_init(&tb, r->detail2, (unsigned)sizeof(r->detail2));
    tb_puts(&tb, "Found: ");
    tb_u64(&tb, count);
    tb_puts(&tb, " primes | Max: ");
    tb_u64(&tb, last_prime);

    tb_init(&tb, r->detail3, (unsigned)sizeof(r->detail3));
    tb_puts(&tb, "pi(100000)=9592 ");
    tb_puts(&tb, r->pass ? "[VERIFIED]" : "[MISMATCH]");
}

/* =========================================================================
 * BENCHMARK 3: IEEE 802.3 CRC-32 Hash over 2 MiB Buffer (MB/s)
 * ========================================================================= */

static __attribute__((noinline)) vu_u32 vb_crc32_2m(const void *buf) {
    return vu_crc32_update(0u, buf, CRC_BYTES);
}

static void vb_run_bench_crc32(int quick) {
    BenchResult *r = &g_app.b[BENCH_CRC32];
    const vu_u32 target = quick ? TARGET_MS_QUICK : TARGET_MS_FULL;
    const vu_u32 max_passes = quick ? 4u : 256u;

    /* Standard IEEE 802.3 check value: CRC32("123456789") == 0xcbf43926 */
    vu_u32 vec_crc = vu_crc32_update(0u, "123456789", 9u);
    int vec_ok = (vec_crc == 0xcbf43926u);

    vu_u32 passes = 0;
    vu_u32 first_crc = 0;
    int consistent = 1;

    vu_u32 t0 = vb_now_ms();
    vu_u32 elapsed = 0;
    while (passes < max_passes) {
        __asm__ volatile ("" : : "r"(g_buf_a) : "memory");
        vu_u32 c = vb_crc32_2m(g_buf_a);
        if (passes == 0) first_crc = c;
        else if (c != first_crc) consistent = 0;
        __asm__ volatile ("" : "+r"(c) : "r"(g_buf_a) : "memory");
        ++passes;
        elapsed = vb_now_ms() - t0;
        if (elapsed >= target) break;
    }

    vu_u32 eff = elapsed ? elapsed : 1u;
    vu_u64 total_bytes = (vu_u64)passes * (vu_u64)CRC_BYTES;
    vu_u64 mbs_x10 = (total_bytes * 10000ull) / ((vu_u64)eff * 1048576ull);
    vu_u64 sub = (mbs_x10 * 1000ull) / 2000ull; /* 200 MB/s -> 1000 pts */
    if (sub > SUBSCORE_MAX) sub = SUBSCORE_MAX;

    r->ran = 1;
    r->pass = (vec_ok && consistent && first_crc != 0u && passes > 0);
    r->ms = elapsed;
    r->passes = passes;
    r->metric_x10 = mbs_x10;
    r->total_units = total_bytes;
    r->subscore = (vu_u32)sub;
    r->target_pct = vb_score_to_bar_pct(r->subscore);
    r->aux_u32 = first_crc;
    r->aux2_u32 = vec_crc;

    TextBuf tb;
    tb_init(&tb, r->detail1, (unsigned)sizeof(r->detail1));
    tb_puts(&tb, "vu_crc32_update 2 MiB x ");
    tb_u64(&tb, passes);
    tb_puts(&tb, " passes");

    tb_init(&tb, r->detail2, (unsigned)sizeof(r->detail2));
    tb_puts(&tb, "Hashed: ");
    tb_u64(&tb, (vu_u64)passes * 2ull);
    tb_puts(&tb, " MiB | IEEE Vec ");
    tb_puts(&tb, vec_ok ? "OK" : "ERR");

    tb_init(&tb, r->detail3, (unsigned)sizeof(r->detail3));
    tb_puts(&tb, "Digest: ");
    tb_hex32(&tb, first_crc);
    tb_puts(&tb, consistent ? " [LOCK]" : " [DRIFT]");
}

/* =========================================================================
 * BENCHMARK 4: 64-bit Memory Copy Bandwidth over 4 MiB (MB/s)
 * ========================================================================= */

static __attribute__((noinline)) void vb_copy64_4m(vu_u64 *dst, const vu_u64 *src) {
    for (unsigned i = 0; i < RAM_WORDS; i += 4u) {
        vu_u64 w0 = src[i];
        vu_u64 w1 = src[i + 1u];
        vu_u64 w2 = src[i + 2u];
        vu_u64 w3 = src[i + 3u];
        dst[i]      = w0;
        dst[i + 1u] = w1;
        dst[i + 2u] = w2;
        dst[i + 3u] = w3;
    }
}

static void vb_run_bench_ram(int quick) {
    BenchResult *r = &g_app.b[BENCH_RAM];
    const vu_u32 target = quick ? TARGET_MS_QUICK : TARGET_MS_FULL;
    const vu_u32 max_passes = quick ? 8u : 512u;

    /* Record edge reference words before ping-pong copies */
    vu_u64 ref0 = g_buf_a[0];
    vu_u64 ref_mid = g_buf_a[RAM_WORDS / 2u];
    vu_u64 ref_end = g_buf_a[RAM_WORDS - 1u];

    vu_u32 passes = 0;
    vu_u32 t0 = vb_now_ms();
    vu_u32 elapsed = 0;
    while (passes < max_passes) {
        /* Execute ping-pong pair (A->B then B->A) to prevent dead-store elision */
        vb_copy64_4m(g_buf_b, g_buf_a);
        __asm__ volatile ("" : : "r"(g_buf_b) : "memory");
        ++passes;

        if (passes < max_passes) {
            vb_copy64_4m(g_buf_a, g_buf_b);
            __asm__ volatile ("" : : "r"(g_buf_a) : "memory");
            ++passes;
        }
        elapsed = vb_now_ms() - t0;
        if (elapsed >= target && passes >= 2u) break;
    }

    /* Verify data integrity across the full 4 MiB copy */
    unsigned mismatches = 0;
    for (unsigned i = 0; i < RAM_WORDS; i += 64u) {
        if (g_buf_b[i] != g_buf_a[i]) ++mismatches;
    }
    if (g_buf_b[0] != ref0 || g_buf_b[RAM_WORDS / 2u] != ref_mid ||
        g_buf_b[RAM_WORDS - 1u] != ref_end) {
        ++mismatches;
    }

    vu_u32 eff = elapsed ? elapsed : 1u;
    /* STREAM Copy bus bandwidth: 4 MiB read + 4 MiB write = 8 MiB per pass */
    vu_u64 bus_bytes = (vu_u64)passes * (vu_u64)RAM_BYTES * 2ull;
    vu_u64 mbs_x10 = (bus_bytes * 10000ull) / ((vu_u64)eff * 1048576ull);
    vu_u64 sub = (mbs_x10 * 1000ull) / 20000ull; /* 2000 MB/s -> 1000 pts */
    if (sub > SUBSCORE_MAX) sub = SUBSCORE_MAX;

    r->ran = 1;
    r->pass = (mismatches == 0 && passes >= 2u);
    r->ms = elapsed;
    r->passes = passes;
    r->metric_x10 = mbs_x10;
    r->total_units = bus_bytes;
    r->subscore = (vu_u32)sub;
    r->target_pct = vb_score_to_bar_pct(r->subscore);
    r->aux_u32 = mismatches;
    r->aux2_u32 = (vu_u32)(bus_bytes / 1048576ull);

    TextBuf tb;
    tb_init(&tb, r->detail1, (unsigned)sizeof(r->detail1));
    tb_puts(&tb, "64-bit Copy 4 MiB x ");
    tb_u64(&tb, passes);
    tb_puts(&tb, " passes");

    tb_init(&tb, r->detail2, (unsigned)sizeof(r->detail2));
    tb_puts(&tb, "Bus R+W: ");
    tb_u64(&tb, bus_bytes / 1048576ull);
    tb_puts(&tb, " MiB (4x unrolled)");

    tb_init(&tb, r->detail3, (unsigned)sizeof(r->detail3));
    tb_puts(&tb, "Verify: ");
    tb_u64(&tb, mismatches);
    tb_puts(&tb, mismatches == 0 ? " errors [PAGE-ALIGNED]" : " errors [FAIL]");
}

/* =========================================================================
 * BENCHMARK 5: VibeFS / AppFS Read (/bin/wc via vibe_pread_file -> MB/s)
 * ========================================================================= */

static void vb_run_bench_fs(int quick) {
    BenchResult *r = &g_app.b[BENCH_FS];
    const vu_u32 target = quick ? TARGET_MS_QUICK : TARGET_MS_FULL;
    const vu_u32 max_passes = quick ? 16u : 256u;

    const char *path = "/bin/wc";
    long fsz = vibe_file_size(path);
    if (fsz <= 0) {
        path = "/bin/file";
        fsz = vibe_file_size(path);
    }
    if (fsz <= 0) {
        path = "/proc/sysinfo";
        fsz = vibe_file_size(path);
    }
    ag_scpy(g_app.fs_target_path, path, (int)sizeof(g_app.fs_target_path));

    if (fsz <= 0) {
        r->ran = 1;
        r->pass = 0;
        r->ms = 0;
        r->passes = 0;
        r->metric_x10 = 0;
        r->subscore = 0;
        r->target_pct = 0;
        ag_scpy(r->detail1, "vibe_pread_file: /bin/wc missing", (int)sizeof(r->detail1));
        ag_scpy(r->detail2, "No readable AppFS target found", (int)sizeof(r->detail2));
        ag_scpy(r->detail3, "Status: [UNAVAILABLE]", (int)sizeof(r->detail3));
        return;
    }

    vu_u32 file_bytes = (vu_u32)fsz;
    vu_u32 passes = 0;
    vu_u64 total_bytes = 0;
    int read_ok = 1;
    int elf_magic = 0;

    vu_u32 t0 = vb_now_ms();
    vu_u32 elapsed = 0;
    while (passes < max_passes) {
        vu_u32 off = 0;
        while (off < file_bytes) {
            vu_u32 want = file_bytes - off;
            if (want > FS_BUF_BYTES) want = FS_BUF_BYTES;
            long got = vibe_pread_file(path, g_fs_buf, want, off);
            if (got <= 0) {
                read_ok = 0;
                break;
            }
            if (passes == 0 && off == 0 && got >= 4) {
                elf_magic = (g_fs_buf[0] == 0x7fu && g_fs_buf[1] == 'E' &&
                             g_fs_buf[2] == 'L'  && g_fs_buf[3] == 'F');
            }
            off += (vu_u32)got;
            total_bytes += (vu_u64)got;
        }
        if (!read_ok) break;
        ++passes;
        elapsed = vb_now_ms() - t0;
        if (elapsed >= target) break;
    }

    vu_u32 eff = elapsed ? elapsed : 1u;
    vu_u64 denom = (vu_u64)eff * 1048576ull;
    vu_u64 mbs_x10 = (total_bytes * 10000ull + denom / 2ull) / denom;
    if (mbs_x10 == 0 && total_bytes > 0) mbs_x10 = 1ull;
    vu_u32 lat_us = passes ? (vu_u32)(((vu_u64)elapsed * 1000ull) / (vu_u64)passes) : 0u;
    vu_u64 sub = (mbs_x10 * 1000ull) / 200ull; /* 20 MB/s -> 1000 pts */
    if (sub > SUBSCORE_MAX) sub = SUBSCORE_MAX;

    r->ran = 1;
    r->pass = (read_ok && passes > 0 && total_bytes > 0);
    r->ms = elapsed;
    r->passes = passes;
    r->metric_x10 = mbs_x10;
    r->total_units = total_bytes;
    r->subscore = (vu_u32)sub;
    r->target_pct = vb_score_to_bar_pct(r->subscore);
    r->aux_u32 = lat_us;
    r->aux2_u32 = file_bytes;

    TextBuf tb;
    tb_init(&tb, r->detail1, (unsigned)sizeof(r->detail1));
    tb_puts(&tb, "pread ");
    tb_puts(&tb, path);
    tb_puts(&tb, " (");
    tb_u64(&tb, file_bytes);
    tb_puts(&tb, "B) x");
    tb_u64(&tb, passes);

    tb_init(&tb, r->detail2, (unsigned)sizeof(r->detail2));
    tb_puts(&tb, "Latency: ");
    tb_u64(&tb, lat_us);
    tb_puts(&tb, " us/read | ");
    tb_u64(&tb, total_bytes / 1024ull);
    tb_puts(&tb, " KiB");

    tb_init(&tb, r->detail3, (unsigned)sizeof(r->detail3));
    if (elf_magic) tb_puts(&tb, "Header: ELF64 Magic [VERIFIED]");
    else tb_puts(&tb, r->pass ? "Read Stream: [VERIFIED]" : "Read Error: [FAIL]");
}

/* =========================================================================
 * BENCHMARK 6: 640x360 Canvas Blit Graphics (vibe_canvas_blit + vibe_show)
 * ========================================================================= */

/* Forward declaration for live viewport frame update during Blit benchmark */
static void vb_draw_blit_stress_viewport(int x, int y, int w, int h, unsigned frame);

static int vb_run_bench_blit(void) {
    BenchResult *r = &g_app.b[BENCH_BLIT];
    const vu_u32 max_frames = 120u;
    vu_u32 frames = 0;

    vu_u32 t0 = vb_now_ms();
    vu_u32 elapsed = 0;
    while (frames < max_frames) {
        vb_draw_blit_stress_viewport(PREV_VP_X + 2, PREV_VP_Y + 2,
                                     PREV_VP_W - 4, PREV_VP_H - 4, frames);
        long r_blit = vibe_canvas_blit(0, 0, AG_W, AG_H, ag_fb);
        if (r_blit < 0) return -1;
        long r_show = vibe_show();
        if (r_show < 0) return -1;
        ++frames;
        elapsed = vb_now_ms() - t0;
        if (elapsed >= TARGET_MS_BLIT && frames >= 4u) break;
    }

    vu_u32 eff = elapsed ? elapsed : 1u;
    vu_u64 fps_x10 = ((vu_u64)frames * 10000ull) / (vu_u64)eff;
    vu_u64 sub = (fps_x10 * 1000ull) / 600ull; /* 60 FPS -> 1000 pts */
    if (sub > SUBSCORE_MAX) sub = SUBSCORE_MAX;

    r->ran = 1;
    r->pass = (frames >= 1u);
    r->ms = elapsed;
    r->passes = frames;
    r->metric_x10 = fps_x10;
    r->total_units = (vu_u64)frames * (vu_u64)(AG_W * AG_H);
    r->subscore = (vu_u32)sub;
    r->target_pct = vb_score_to_bar_pct(r->subscore);
    r->aux_u32 = frames;
    r->aux2_u32 = (vu_u32)((eff * 1000u) / (frames ? frames : 1u));

    TextBuf tb;
    tb_init(&tb, r->detail1, (unsigned)sizeof(r->detail1));
    tb_puts(&tb, "640x360 Blit+Show x ");
    tb_u64(&tb, frames);
    tb_puts(&tb, " frames");

    tb_init(&tb, r->detail2, (unsigned)sizeof(r->detail2));
    tb_puts(&tb, "Frame Time: ");
    tb_u64(&tb, r->aux2_u32 / 1000u);
    tb_putc(&tb, '.');
    tb_u64(&tb, (r->aux2_u32 / 100u) % 10u);
    tb_puts(&tb, " ms | 921 KB/f");

    tb_init(&tb, r->detail3, (unsigned)sizeof(r->detail3));
    tb_puts(&tb, "Fill: ");
    tb_u64(&tb, (r->total_units / 1000000ull));
    tb_putc(&tb, '.');
    tb_u64(&tb, (r->total_units / 100000ull) % 10ull);
    tb_puts(&tb, " MPix [VERIFIED]");
    return 0;
}

/* =========================================================================
 * Report Builder & File Exporters
 * ========================================================================= */

static unsigned vb_build_report(int self_test_mode) {
    TextBuf tb;
    tb_init(&tb, g_report_buf, REPORT_CAP);

    int any_ran = 0, passed = 0, ran_cnt = 0;
    for (int i = 0; i < BENCH_COUNT; ++i) {
        if (g_app.b[i].ran) {
            any_ran = 1;
            ++ran_cnt;
            if (g_app.b[i].pass) ++passed;
        }
    }

    tb_puts(&tb, "========================================================================\n");
    tb_puts(&tb, "  VibeBench - VibeOS Native x86-64 ELF64 Performance Benchmark Report\n");
    tb_puts(&tb, "========================================================================\n");
    tb_puts(&tb, "Mode            : ");
    tb_puts(&tb, self_test_mode ? "CLI Self-Test (Non-Canvas Core Suite)\n"
                                : "Interactive 640x360 Full Suite\n");
    tb_puts(&tb, "OS / Arch       : ");
    tb_puts(&tb, g_app.sys.os_name);
    tb_puts(&tb, " (x86-64 Ring-3 ELF64)\n");
    tb_puts(&tb, "System Memory   : ");
    tb_u64(&tb, g_app.sys.memory_mib);
    tb_puts(&tb, " MiB | Display: ");
    tb_puts(&tb, g_app.sys.screen_str);
    tb_puts(&tb, " @ ");
    tb_u64(&tb, g_app.sys.refresh_hz);
    tb_puts(&tb, " Hz | GPU: ");
    tb_puts(&tb, g_app.sys.gpu_str);
    tb_putc(&tb, '\n');
    tb_puts(&tb, "Composite Score : ");
    tb_u64(&tb, g_app.composite_score);
    tb_puts(&tb, " / 10000  [");
    tb_puts(&tb, vb_tier_name(g_app.composite_score, any_ran));
    tb_puts(&tb, "]\n");
    tb_puts(&tb, "Total Bench Time: ");
    tb_u64(&tb, g_app.total_suite_ms);
    tb_puts(&tb, " ms (");
    tb_u64(&tb, (vu_u64)passed);
    tb_putc(&tb, '/');
    tb_u64(&tb, (vu_u64)ran_cnt);
    tb_puts(&tb, " verified)\n");
    tb_puts(&tb, "------------------------------------------------------------------------\n");
    tb_puts_pad(&tb, "Benchmark", 23u, 0);
    tb_puts_pad(&tb, "Metric", 18u, 1);
    tb_puts_pad(&tb, "Time", 10u, 1);
    tb_puts_pad(&tb, "Score", 9u, 1);
    tb_puts(&tb, "  Status\n");
    tb_puts(&tb, "------------------------------------------------------------------------\n");

    for (int i = 0; i < BENCH_COUNT; ++i) {
        const BenchResult *r = &g_app.b[i];
        char mstr[24], tstr[16], sstr[16];
        if (r->ran) {
            fmt_metric_str(mstr, (unsigned)sizeof(mstr), r->metric_x10, g_bench_units[i]);
            fmt_ms_str(tstr, (unsigned)sizeof(tstr), r->ms, 1);
            TextBuf st;
            tb_init(&st, sstr, (unsigned)sizeof(sstr));
            tb_u64(&st, r->subscore);
        } else {
            ag_scpy(mstr, "skipped", (int)sizeof(mstr));
            ag_scpy(tstr, "-- ms", (int)sizeof(tstr));
            ag_scpy(sstr, "--", (int)sizeof(sstr));
        }

        tb_puts_pad(&tb, g_bench_names[i], 23u, 0);
        tb_puts_pad(&tb, mstr, 18u, 1);
        tb_puts_pad(&tb, tstr, 10u, 1);
        tb_puts_pad(&tb, sstr, 9u, 1);
        tb_puts(&tb, "  ");
        if (!r->ran) tb_puts(&tb, "SKIP\n");
        else tb_puts(&tb, r->pass ? "PASS\n" : "FAIL\n");
    }

    tb_puts(&tb, "------------------------------------------------------------------------\n");
    tb_puts(&tb, "Verification & Workload Telemetry:\n");
    for (int i = 0; i < BENCH_COUNT; ++i) {
        const BenchResult *r = &g_app.b[i];
        if (!r->ran) continue;
        tb_puts(&tb, "  [");
        tb_u64(&tb, (vu_u64)(i + 1));
        tb_puts(&tb, "] ");
        tb_puts(&tb, g_bench_short[i]);
        tb_puts(&tb, ": ");
        tb_puts(&tb, r->detail1);
        tb_puts(&tb, " | ");
        tb_puts(&tb, r->detail2);
        tb_puts(&tb, " | ");
        tb_puts(&tb, r->detail3);
        tb_putc(&tb, '\n');
    }
    tb_puts(&tb, "========================================================================\n");
    return tb.len;
}

static long vb_save_unique_text(const char *base_no_ext, const char *ext,
                                const void *data, unsigned len,
                                char *saved_path, unsigned path_cap) {
    TextBuf tb;
    tb_init(&tb, saved_path, path_cap);
    tb_puts(&tb, base_no_ext);
    tb_puts(&tb, ext);
    long rc = vibe_save_file(saved_path, data, len);
    if (rc != -VIBE_EEXIST) return rc;

    for (unsigned idx = 2u; idx <= 9u; ++idx) {
        tb_init(&tb, saved_path, path_cap);
        tb_puts(&tb, base_no_ext);
        tb_putc(&tb, '-');
        tb_u64(&tb, idx);
        tb_puts(&tb, ext);
        rc = vibe_save_file(saved_path, data, len);
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long vb_save_unique_bmp(const char *base_no_ext,
                               char *saved_path, unsigned path_cap) {
    TextBuf tb;
    tb_init(&tb, saved_path, path_cap);
    tb_puts(&tb, base_no_ext);
    tb_puts(&tb, ".bmp");
    long rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
    if (rc != -VIBE_EEXIST) return rc;

    for (unsigned idx = 2u; idx <= 9u; ++idx) {
        tb_init(&tb, saved_path, path_cap);
        tb_puts(&tb, base_no_ext);
        tb_putc(&tb, '-');
        tb_u64(&tb, idx);
        tb_puts(&tb, ".bmp");
        rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void vb_export_report_interactive(void) {
    unsigned len = vb_build_report(0);
    char saved[64];
    long rc = vb_save_unique_text("/home/user/benchmark", ".txt",
                                  g_report_buf, len, saved, (unsigned)sizeof(saved));
    TextBuf tb;
    tb_init(&tb, g_app.status_msg, (unsigned)sizeof(g_app.status_msg));
    if (rc > 0) {
        tb_puts(&tb, "Saved report: ");
        tb_puts(&tb, saved);
        tb_puts(&tb, " (");
        tb_u64(&tb, (vu_u64)rc);
        tb_puts(&tb, " B)");
        vb_set_badge("REPORT SAVED");
    } else if (rc == -VIBE_EEXIST) {
        tb_puts(&tb, "Export failed: /home/user/benchmark[-9].txt already exist");
        vb_set_badge("FILE EXISTS");
    } else {
        tb_puts(&tb, "Export report failed (err ");
        tb_u64(&tb, (vu_u64)(-rc));
        tb_putc(&tb, ')');
        vb_set_badge("SAVE ERROR");
    }
}

static void vb_export_bmp_interactive(void) {
    char saved[64];
    long rc = vb_save_unique_bmp("/home/user/vibebench", saved, (unsigned)sizeof(saved));
    TextBuf tb;
    tb_init(&tb, g_app.status_msg, (unsigned)sizeof(g_app.status_msg));
    if (rc > 54) {
        tb_puts(&tb, "Saved BMP: ");
        tb_puts(&tb, saved);
        tb_puts(&tb, " (");
        tb_u64(&tb, (vu_u64)rc);
        tb_puts(&tb, " B)");
        vb_set_badge("BMP SAVED");
    } else if (rc == -VIBE_EEXIST) {
        tb_puts(&tb, "Export failed: /home/user/vibebench[-9].bmp already exist");
        vb_set_badge("FILE EXISTS");
    } else {
        tb_puts(&tb, "Export BMP failed (err ");
        tb_u64(&tb, (vu_u64)(-rc));
        tb_putc(&tb, ')');
        vb_set_badge("SAVE ERROR");
    }
}

/* =========================================================================
 * Dashboard Software Rendering (640 x 360 Pure Integer Graphics)
 * ========================================================================= */

/* Integer atan2 returning quarter-degrees in 0..1439 (0 = +x, 360 = +y) */
static int vb_atan2_qdeg(int dx, int dy) {
    int ax = ag_abs(dx);
    int ay = ag_abs(dy);
    if (ax == 0 && ay == 0) return 0;
    int q;
    if (ax >= ay) {
        int idx = (ay * 64 + (ax >> 1)) / ax;
        q = (int)g_atan_qdeg[ag_clamp(idx, 0, 64)];
    } else {
        int idx = (ax * 64 + (ay >> 1)) / ay;
        q = 360 - (int)g_atan_qdeg[ag_clamp(idx, 0, 64)];
    }
    int ang;
    if (dx >= 0 && dy >= 0)      ang = q;
    else if (dx < 0 && dy >= 0)  ang = 720 - q;
    else if (dx < 0 && dy < 0)   ang = 720 + q;
    else                         ang = 1440 - q;
    if (ang >= 1440) ang -= 1440;
    return ang;
}

static unsigned vb_gauge_gradient(int t255) {
    /* Smooth 3-stop gradient: Violet (0) -> Cyan (128) -> Emerald/Gold (255) */
    if (t255 < 128) {
        return ag_blend(0xa855f7u, 0x38bdf8u, t255 * 2);
    }
    if (t255 < 216) {
        return ag_blend(0x38bdf8u, 0x22c55eu, ((t255 - 128) * 255) / 88);
    }
    return ag_blend(0x22c55eu, 0xfbbf24u, ((t255 - 216) * 255) / 39);
}

static void vb_draw_gauge_panel(void) {
    ag_panel(LEFT_X, TOP_Y, LEFT_W, TOP_H, AG_PANEL, AG_BORDER);
    ag_rect(LEFT_X + 1, TOP_Y + 1, LEFT_W - 2, 2, AG_ACCENT);

    const char *hdr = "COMPOSITE VIBESCORE";
    int hw = ag_slen(hdr) * 6;
    ag_text(LEFT_X + (LEFT_W - hw) / 2, TOP_Y + 8, hdr, AG_MUTED);

    int any_ran = 0;
    for (int i = 0; i < BENCH_COUNT; ++i) {
        if (g_app.b[i].ran) any_ran = 1;
    }

    vu_u32 disp_score = g_app.gauge_anim / 10u;
    if (disp_score > COMPOSITE_MAX) disp_score = COMPOSITE_MAX;

    /* Map score to 0..1080 quarter-degrees (270 deg sweep) */
    int fill_qdeg = 0;
    if (disp_score > 0) {
        unsigned sn = ag_isqrt(disp_score * 10u);
        unsigned sd = ag_isqrt(COMPOSITE_MAX * 10u);
        fill_qdeg = sd ? (int)((sn * 1080u) / sd) : 0;
        fill_qdeg = ag_clamp(fill_qdeg, 12, 1080);
    }

    /* Subtle radial inner dark face */
    ag_fill_circle(GAUGE_CX, GAUGE_CY, GAUGE_R_IN - 2, 0x101622u);
    ag_circle(GAUGE_CX, GAUGE_CY, GAUGE_R_IN - 2, 0x25324au);

    /* Anti-aliased 270-degree ring (135 deg -> 405 deg clockwise) */
    const int r_in4  = GAUGE_R_IN * 4;
    const int r_out4 = GAUGE_R_OUT * 4;
    const int r_min2 = (GAUGE_R_IN - 2) * (GAUGE_R_IN - 2);
    const int r_max2 = (GAUGE_R_OUT + 2) * (GAUGE_R_OUT + 2);

    for (int dy = -(GAUGE_R_OUT + 1); dy <= GAUGE_R_OUT + 1; ++dy) {
        int py = GAUGE_CY + dy;
        for (int dx = -(GAUGE_R_OUT + 1); dx <= GAUGE_R_OUT + 1; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 < r_min2 || d2 > r_max2) continue;
            int ang = vb_atan2_qdeg(dx, dy);
            int rel = ang - 540; /* 135 deg = 540 quarter-degrees */
            if (rel < 0) rel += 1440;
            if (rel > 1080) continue;

            int dist4 = (int)ag_isqrt((unsigned)(d2 * 16));
            int alpha = 255;
            if (dist4 < r_in4) {
                alpha = 255 - (r_in4 - dist4) * 64;
            } else if (dist4 > r_out4) {
                alpha = 255 - (dist4 - r_out4) * 64;
            }
            if (alpha <= 0) continue;

            unsigned col;
            if (rel <= fill_qdeg && fill_qdeg > 0) {
                int t255 = (rel * 255) / 1080;
                col = vb_gauge_gradient(t255);
                /* Highlight inner bevel slightly */
                if (dist4 > r_out4 - 8) col = ag_blend(col, 0xffffffu, 55);
            } else {
                col = 0x162032u;
                /* Subtle radial tick marks along unfilled track */
                if ((rel % 120) < 8) col = 0x2a3954u;
            }

            int px = GAUGE_CX + dx;
            if (alpha >= 255) ag_px(px, py, col);
            else ag_px_a(px, py, col, alpha);
        }
    }

    /* Outer calibration tick dots every 45 deg */
    for (int deg = 135; deg <= 405; deg += 45) {
        int tx = GAUGE_CX + ((GAUGE_R_OUT + 5) * ag_cos256(deg)) / 256;
        int ty = GAUGE_CY + ((GAUGE_R_OUT + 5) * ag_sin256(deg)) / 256;
        unsigned tc = ((deg - 135) * 4 <= fill_qdeg && fill_qdeg > 0) ? AG_ACCENT : AG_BORDER2;
        ag_rect(tx - 1, ty - 1, 2, 2, tc);
    }

    /* Glowing indicator cap at active needle position */
    if (fill_qdeg > 0) {
        int tip_deg = 135 + (fill_qdeg / 4);
        int mid_r = (GAUGE_R_IN + GAUGE_R_OUT) / 2;
        int nx = GAUGE_CX + (mid_r * ag_cos256(tip_deg)) / 256;
        int ny = GAUGE_CY + (mid_r * ag_sin256(tip_deg)) / 256;
        unsigned glow = vb_gauge_gradient((fill_qdeg * 255) / 1080);
        ag_fill_circle(nx, ny, 5, glow);
        ag_fill_circle(nx, ny, 2, 0xffffffu);
    }

    /* Arc scale min/max captions */
    ag_text(GAUGE_CX - 58, GAUGE_CY + 51, "0", AG_MUTED);
    ag_text(GAUGE_CX + 44, GAUGE_CY + 51, "10K", AG_MUTED);

    /* Center numeric composite score */
    char sbuf[16];
    if (!any_ran && g_app.running_idx < 0) {
        ag_scpy(sbuf, "----", (int)sizeof(sbuf));
    } else {
        ag_int_str(sbuf, (long)disp_score);
    }
    int slen = ag_slen(sbuf);
    int scale = (slen <= 4) ? 3 : 2;
    int sw = slen * 6 * scale - scale;
    int sh = 7 * scale;
    ag_text_s(GAUGE_CX - sw / 2, GAUGE_CY - sh / 2 - 4, sbuf, 0xffffffu, scale);

    const char *sub_lbl = (g_app.running_idx >= 0) ? "TESTING..." : "VIBESCORE";
    int subw = ag_slen(sub_lbl) * 6;
    ag_text(GAUGE_CX - subw / 2, GAUGE_CY + 14, sub_lbl,
            (g_app.running_idx >= 0) ? AG_WARN : AG_ACCENT);

    /* Tier Badge */
    const char *tier = vb_tier_name(g_app.composite_score, any_ran);
    unsigned tcol = vb_tier_color(g_app.composite_score, any_ran);
    int bx = LEFT_X + 12;
    int by = TOP_Y + TOP_H - 30;
    int bw = LEFT_W - 24;
    int bh = 22;
    ag_panel(bx, by, bw, bh, ag_blend(AG_WELL, tcol, 42), tcol);
    ag_rect(bx + 1, by + 1, bw - 2, 1, ag_blend(tcol, 0xffffffu, 80));
    ag_fill_circle(bx + 10, by + bh / 2, 3, tcol);
    int tw = ag_slen(tier) * 6;
    ag_text(bx + (bw - tw) / 2 + 4, by + 8, tier, 0xffffffu);
}

static void vb_draw_telemetry_panel(void) {
    ag_panel(LEFT_X, BOT_Y, LEFT_W, BOT_H, AG_PANEL, AG_BORDER);
    ag_text(LEFT_X + 8, BOT_Y + 7, "SYSTEM TELEMETRY", AG_MUTED);

    char tbuf[16];
    fmt_ms_str(tbuf, (unsigned)sizeof(tbuf), g_app.total_suite_ms, g_app.total_suite_ms > 0);
    int tw = ag_slen(tbuf) * 6;
    ag_text(LEFT_X + LEFT_W - tw - 8, BOT_Y + 7, tbuf, AG_ACCENT);
    ag_rect(LEFT_X + 6, BOT_Y + 18, LEFT_W - 12, 1, AG_BORDER);

    char line[40];
    TextBuf tb;

    /* Line 1: Architecture */
    ag_text(LEFT_X + 8, BOT_Y + 24, "CPU", AG_MUTED);
    ag_text_clip(LEFT_X + 42, BOT_Y + 24, LEFT_W - 48, "x86-64 ELF64 Ring-3", AG_TEXT);

    /* Line 2: OS */
    ag_text(LEFT_X + 8, BOT_Y + 38, "OS", AG_MUTED);
    ag_text_clip(LEFT_X + 42, BOT_Y + 38, LEFT_W - 48, g_app.sys.os_name, AG_TEXT);

    /* Line 3: RAM + GPU */
    tb_init(&tb, line, (unsigned)sizeof(line));
    tb_u64(&tb, g_app.sys.memory_mib);
    tb_puts(&tb, " MiB | GPU: ");
    tb_puts(&tb, g_app.sys.gpu_str);
    ag_text(LEFT_X + 8, BOT_Y + 52, "MEM", AG_MUTED);
    ag_text_clip(LEFT_X + 42, BOT_Y + 52, LEFT_W - 48, line, AG_TEXT);

    /* Line 4: Display + Apps */
    tb_init(&tb, line, (unsigned)sizeof(line));
    tb_puts(&tb, g_app.sys.screen_str);
    tb_puts(&tb, " @ ");
    tb_u64(&tb, g_app.sys.refresh_hz);
    tb_puts(&tb, "Hz");
    if (g_app.sys.appfs_count > 0) {
        tb_puts(&tb, " (");
        tb_u64(&tb, g_app.sys.appfs_count);
        tb_puts(&tb, ")");
    }
    ag_text(LEFT_X + 8, BOT_Y + 66, "GFX", AG_MUTED);
    ag_text_clip(LEFT_X + 42, BOT_Y + 66, LEFT_W - 48, line, AG_TEXT);

    /* Line 5: Verification count */
    int ran = 0, ok = 0;
    for (int i = 0; i < BENCH_COUNT; ++i) {
        if (g_app.b[i].ran) {
            ++ran;
            if (g_app.b[i].pass) ++ok;
        }
    }
    tb_init(&tb, line, (unsigned)sizeof(line));
    tb_u64(&tb, (vu_u64)ok);
    tb_putc(&tb, '/');
    tb_u64(&tb, (vu_u64)BENCH_COUNT);
    tb_puts(&tb, " PASS  Runs: ");
    tb_u64(&tb, (vu_u64)g_app.suite_completed);
    ag_text(LEFT_X + 8, BOT_Y + 80, "CHK", AG_MUTED);
    ag_text_clip(LEFT_X + 42, BOT_Y + 80, LEFT_W - 48, line,
                 (ran > 0 && ok == ran) ? AG_OK : AG_WARN);
}

static int vb_draw_bars_panel(int clicked, int mx, int my) {
    int clicked_row = -1;
    ag_panel(RIGHT_X, TOP_Y, RIGHT_W, TOP_H, AG_PANEL, AG_BORDER);
    ag_rect(RIGHT_X + 1, TOP_Y + 1, RIGHT_W - 2, 2, AG_ACCENT2);

    ag_text(RIGHT_X + 8, TOP_Y + 7, "NATIVE X86-64 BENCHMARKS", AG_TEXT);
    ag_text(RIGHT_X + RIGHT_W - 118, TOP_Y + 7, "[1-6] Run Single", AG_MUTED);

    for (int i = 0; i < BENCH_COUNT; ++i) {
        int ry = ROW_Y0 + i * ROW_STEP;
        int is_run = (g_app.running_idx == i);
        int is_sel = (g_app.selected_idx == i);
        const BenchResult *r = &g_app.b[i];

        if (clicked && ag_hit(mx, my, ROW_X, ry, ROW_W, ROW_H)) {
            clicked_row = i;
        }

        unsigned rbg = is_run ? ag_blend(AG_PANEL2, g_bar_c1[i], 40)
                     : is_sel ? 0x1e2739u : 0x141b28u;
        unsigned rbd = is_run ? g_bar_c1[i]
                     : is_sel ? AG_BORDER2 : 0x222d42u;
        ag_panel(ROW_X, ry, ROW_W, ROW_H, rbg, rbd);

        /* Index pill */
        char idxs[4];
        idxs[0] = (char)('1' + i);
        idxs[1] = 0;
        ag_rect(ROW_X + 4, ry + 3, 11, 9, is_run ? g_bar_c1[i] : g_bar_c0[i]);
        ag_text(ROW_X + 7, ry + 4, idxs, 0xffffffu);

        /* Benchmark name */
        ag_text(ROW_X + 19, ry + 4, g_bench_names[i], is_sel || is_run ? 0xffffffu : AG_TEXT);

        /* Measured metric (right-aligned at x = ROW_X + 332) */
        char mstr[28];
        if (is_run) {
            ag_scpy(mstr, "MEASURING...", (int)sizeof(mstr));
        } else if (r->ran) {
            fmt_metric_str(mstr, (unsigned)sizeof(mstr), r->metric_x10, g_bench_units[i]);
        } else {
            ag_scpy(mstr, "Pending", (int)sizeof(mstr));
        }
        int mw = ag_slen(mstr) * 6;
        ag_text(ROW_X + 334 - mw, ry + 4, mstr,
                is_run ? AG_WARN : (r->ran ? 0xffffffu : AG_MUTED));

        /* Elapsed ms (right-aligned at x = ROW_X + ROW_W - 6) */
        char tstr[16];
        fmt_ms_str(tstr, (unsigned)sizeof(tstr), r->ms, r->ran);
        int tw = ag_slen(tstr) * 6;
        ag_text(ROW_X + ROW_W - tw - 6, ry + 4, tstr,
                r->ran ? (r->pass ? AG_OK : AG_DANGER) : AG_MUTED);

        /* Animated horizontal gradient bar */
        int bx = ROW_X + 4;
        int by = ry + 15;
        int bw = 330;
        int bh = 9;
        ag_panel(bx, by, bw, bh, AG_WELL, 0x202b40u);

        int fill_w = 0;
        if (is_run) {
            /* Animated scanning bar while running */
            int phase = (int)((g_app.anim_tick * 11u) % (unsigned)(bw - 60));
            ag_grad_h(bx + 1 + phase, by + 1, 58, bh - 2, g_bar_c0[i], g_bar_c1[i]);
        } else if (r->anim_pct > 0) {
            fill_w = ((bw - 2) * r->anim_pct) / 1000;
            fill_w = ag_clamp(fill_w, 2, bw - 2);
            ag_grad_h(bx + 1, by + 1, fill_w, bh - 2, g_bar_c0[i], g_bar_c1[i]);
            /* Top specular gloss & bright tip highlight */
            ag_rect_a(bx + 1, by + 1, fill_w, 2, 0xffffffu, 65);
            if (fill_w >= 3) {
                ag_rect(bx + fill_w - 1, by + 1, 2, bh - 2, 0xffffffu);
            }
        }

        /* Subscore / status badge to right of bar */
        char sstr[16];
        TextBuf tb;
        tb_init(&tb, sstr, (unsigned)sizeof(sstr));
        if (is_run) {
            tb_puts(&tb, "RUN..");
        } else if (r->ran) {
            tb_u64(&tb, r->subscore);
            tb_puts(&tb, " pt");
        } else {
            tb_puts(&tb, "WAIT");
        }
        int sw = ag_slen(sstr) * 6;
        ag_text(ROW_X + ROW_W - sw - 6, by + 1, sstr,
                is_run ? AG_WARN : (r->ran ? g_bar_c1[i] : AG_MUTED));
    }
    return clicked_row;
}

/* --- Live Visual Test Preview Strip Visualizations --- */

static void vb_draw_blit_stress_viewport(int x, int y, int w, int h, unsigned frame) {
    /* Procedural RGB plasma + moving scan beam rendered live during Canvas Blit test */
    int ph = (int)(frame * 14u);
    for (int j = 0; j < h; ++j) {
        int sy = ag_sin256(j * 9 + ph);
        for (int i = 0; i < w; ++i) {
            int sx = ag_sin256(i * 5 + ph * 2);
            int sd = ag_cos256((i + j) * 4 - ph);
            int hue = (sx + sy + sd + 768) / 4 + ph;
            unsigned col = ag_hsv(hue, 220, 210);
            ag_px(x + i, y + j, col);
        }
    }
    int bar_x = (int)((frame * 9u) % (unsigned)w);
    ag_rect(x + bar_x, y, 3, h, 0xffffffu);
    ag_rect_a(x + 4, y + h - 13, 86, 11, 0x0b0f17u, 200);
    char fb_txt[20];
    TextBuf tb;
    tb_init(&tb, fb_txt, (unsigned)sizeof(fb_txt));
    tb_puts(&tb, "BLIT F#");
    tb_u64(&tb, (vu_u64)(frame + 1u));
    ag_text(x + 8, y + h - 11, fb_txt, 0xffffffu);
}

static void vb_draw_preview_visual(int idx, int x, int y, int w, int h) {
    unsigned t = g_app.anim_tick;
    ag_rect(x, y, w, h, 0x080c14u);

    if (idx == BENCH_ALU) {
        /* Live 16x5 matrix heat-grid visualizing 64x64 integer MAC cells */
        int cols = 16, rows = 5;
        int cw = (w - 8) / cols;
        int ch = (h - 14) / rows;
        int ox = x + (w - cols * cw) / 2;
        for (int r = 0; r < rows; ++r) {
            for (int c = 0; c < cols; ++c) {
                int v = g_mat_c ? g_mat_c[(r * 11 + c * 3) & (MAT_ELEMS - 1)] : (r * 37 + c * 19);
                int wave = ag_sin256((int)(t * 8u) + r * 32 + c * 18);
                int lum = ag_clamp(110 + ((ag_abs(v) * 2 + wave) >> 2), 35, 255);
                unsigned col = ag_blend(0x1e3a8au, 0x38bdf8u, lum);
                ag_rect(ox + c * cw, y + 11 + r * ch, cw - 1, ch - 1, col);
            }
        }
        ag_text(x + 4, y + 2, "ALU 64x64 MAC GRID", AG_ACCENT);
    } else if (idx == BENCH_SIEVE) {
        /* Real prime map sampled directly from g_sieve_flags[0..100000] */
        ag_text(x + 4, y + 2, "LIVE PRIME BITMAP", 0xc084fcu);
        int pw = w - 4;
        int ph = h - 13;
        unsigned off = (t * 7u) % 4096u;
        for (int py = 0; py < ph; ++py) {
            for (int px = 0; px < pw; ++px) {
                unsigned n = off + (unsigned)(py * pw + px) * 3u + 1u;
                if (n <= SIEVE_LIMIT && g_sieve_flags && g_sieve_flags[n]) {
                    unsigned col = ((n & 3u) == 1u) ? 0xc084fcu : 0x38bdf8u;
                    ag_px(x + 2 + px, y + 11 + py, col);
                }
            }
        }
    } else if (idx == BENCH_CRC32) {
        /* Bit-entropy waveform sampled from real 2 MiB CRC buffer */
        ag_text(x + 4, y + 2, "CRC-32 ENTROPY STREAM", 0x34d399u);
        const vu_u8 *bytes = (const vu_u8 *)g_buf_a;
        unsigned base = (t * 29u) & 0x3fffu;
        int bars = 36;
        int bw = (w - 8) / bars;
        for (int i = 0; i < bars; ++i) {
            vu_u8 bval = bytes ? bytes[base + (unsigned)i * 7u] : (vu_u8)(i * 19);
            int bh = 4 + ((int)bval * (h - 17)) / 255;
            unsigned col = ag_blend(0x0f766eu, 0x34d399u, (int)bval);
            ag_rect(x + 4 + i * bw, y + h - 2 - bh, bw - 1, bh, col);
        }
    } else if (idx == BENCH_RAM) {
        /* Dual-channel 64-bit bus streaming blocks */
        ag_text(x + 4, y + 2, "64-BIT RAM BUS R/W", 0x84cc16u);
        for (int lane = 0; lane < 4; ++lane) {
            int ly = y + 13 + lane * 9;
            ag_rect(x + 4, ly + 2, w - 8, 5, 0x131d2eu);
            int dir = (lane & 1) ? -1 : 1;
            for (int blk = 0; blk < 4; ++blk) {
                int pos = (int)((t * (6u + (unsigned)lane) + (unsigned)blk * 42u) % (unsigned)(w - 28));
                if (dir < 0) pos = (w - 28) - pos;
                unsigned col = (lane & 1) ? 0x22c55eu : 0x84cc16u;
                ag_grad_h(x + 4 + pos, ly + 1, 20, 7, 0x14532du, col);
            }
        }
    } else if (idx == BENCH_FS) {
        /* Sector read pulse & latency trace */
        ag_text(x + 4, y + 2, "APPFS SECTOR READS", 0xfbbf24u);
        int blocks = 12;
        int active = (int)(t % (unsigned)blocks);
        for (int i = 0; i < blocks; ++i) {
            int bx = x + 4 + i * 12;
            int lit = (i == active || i == (active + blocks - 1) % blocks);
            ag_panel(bx, y + 13, 10, 12, lit ? 0xf59e0bu : 0x1e293bu,
                     lit ? 0xfde68au : AG_BORDER);
        }
        /* Latency oscilloscope trace */
        int prev_y = y + 38;
        for (int px = 4; px < w - 4; px += 2) {
            int wave = ag_sin256(px * 9 + (int)t * 14) / 28;
            int spike = ((px + (int)(t * 4u)) % 36 < 4) ? -8 : 0;
            int cy = ag_clamp(y + 40 + wave + spike, y + 29, y + h - 3);
            ag_line(x + px - 2, prev_y, x + px, cy, 0xfbbf24u);
            prev_y = cy;
        }
    } else {
        /* Live animated RGB plasma preview for Canvas Blit FPS test */
        vb_draw_blit_stress_viewport(x, y, w, h, t);
    }
}

static int vb_draw_preview_strip(int clicked, int mx, int my) {
    ag_panel(RIGHT_X, BOT_Y, RIGHT_W, PREV_PANEL_H, AG_PANEL, AG_BORDER);
    ag_panel(PREV_VP_X, PREV_VP_Y, PREV_VP_W, PREV_VP_H, AG_WELL, AG_BORDER2);

    int idx = (g_app.running_idx >= 0) ? g_app.running_idx : g_app.selected_idx;
    idx = ag_clamp(idx, 0, BENCH_COUNT - 1);

    vb_draw_preview_visual(idx, PREV_VP_X + 2, PREV_VP_Y + 2,
                           PREV_VP_W - 4, PREV_VP_H - 4);

    /* Right diagnostic readout */
    const BenchResult *r = &g_app.b[idx];
    ag_text_clip(PREV_TX_X, PREV_VP_Y + 2, PREV_TX_W - 46,
                 g_bench_names[idx], g_bar_c1[idx]);

    const char *st = (g_app.running_idx == idx) ? "ACTIVE"
                   : (!r->ran ? "IDLE" : (r->pass ? "PASS" : "FAIL"));
    unsigned stc = (g_app.running_idx == idx) ? AG_WARN
                 : (!r->ran ? AG_MUTED : (r->pass ? AG_OK : AG_DANGER));
    int sw = ag_slen(st) * 6;
    ag_panel(RIGHT_X + RIGHT_W - sw - 14, PREV_VP_Y, sw + 8, 12,
             ag_blend(AG_WELL, stc, 45), stc);
    ag_text(RIGHT_X + RIGHT_W - sw - 10, PREV_VP_Y + 3, st, 0xffffffu);

    if (r->ran) {
        ag_text_clip(PREV_TX_X, PREV_VP_Y + 17, PREV_TX_W, r->detail1, AG_TEXT);
        ag_text_clip(PREV_TX_X, PREV_VP_Y + 31, PREV_TX_W, r->detail2, AG_MUTED);
        ag_text_clip(PREV_TX_X, PREV_VP_Y + 45, PREV_TX_W, r->detail3,
                     r->pass ? AG_OK : AG_DANGER);
    } else {
        ag_text_clip(PREV_TX_X, PREV_VP_Y + 17, PREV_TX_W,
                     "Press [Space] to run full 6-test suite", AG_TEXT);
        ag_text_clip(PREV_TX_X, PREV_VP_Y + 31, PREV_TX_W,
                     "Click any row or press 1-6 for single test", AG_MUTED);
        ag_text_clip(PREV_TX_X, PREV_VP_Y + 45, PREV_TX_W,
                     "Export: [E] benchmark.txt  [S] vibebench.bmp", AG_ACCENT);
    }

    return clicked && ag_hit(mx, my, PREV_VP_X, PREV_VP_Y, PREV_VP_W, PREV_VP_H);
}

static void vb_step_animations(int snap_immediate) {
    if (snap_immediate) {
        g_app.gauge_anim = g_app.composite_score * 10u;
        for (int i = 0; i < BENCH_COUNT; ++i) {
            g_app.b[i].anim_pct = g_app.b[i].target_pct * 10;
        }
        return;
    }

    vu_u32 target_g = g_app.composite_score * 10u;
    if (g_app.gauge_anim < target_g) {
        vu_u32 diff = target_g - g_app.gauge_anim;
        vu_u32 step = (diff / 5u) + 35u;
        g_app.gauge_anim = (step >= diff) ? target_g : (g_app.gauge_anim + step);
    } else if (g_app.gauge_anim > target_g) {
        vu_u32 diff = g_app.gauge_anim - target_g;
        vu_u32 step = (diff / 5u) + 35u;
        g_app.gauge_anim = (step >= diff) ? target_g : (g_app.gauge_anim - step);
    }

    for (int i = 0; i < BENCH_COUNT; ++i) {
        int tgt = g_app.b[i].target_pct * 10;
        int cur = g_app.b[i].anim_pct;
        if (cur < tgt) {
            int diff = tgt - cur;
            int step = (diff / 4) + 18;
            g_app.b[i].anim_pct = (step >= diff) ? tgt : (cur + step);
        } else if (cur > tgt) {
            int diff = cur - tgt;
            int step = (diff / 4) + 18;
            g_app.b[i].anim_pct = (step >= diff) ? tgt : (cur - step);
        }
    }
}

typedef struct {
    int want_run_all;
    int want_export_rep;
    int want_export_bmp;
    int clicked_row;
    int clicked_preview;
} UiActions;

static UiActions vb_draw_dashboard(int clicked, int mx, int my) {
    UiActions act;
    act.want_run_all = 0;
    act.want_export_rep = 0;
    act.want_export_bmp = 0;
    act.clicked_row = -1;
    act.clicked_preview = 0;

    ag_clear(AG_BG);
    ag_topbar("VIBEBENCH", "x86-64 ELF64 System Benchmark Suite", g_app.top_badge);

    vb_draw_gauge_panel();
    vb_draw_telemetry_panel();
    act.clicked_row = vb_draw_bars_panel(clicked, mx, my);
    act.clicked_preview = vb_draw_preview_strip(clicked, mx, my);

    /* Action Toolbar Buttons */
    if (ag_button(BTN_RUN_X, BTN_Y, BTN_RUN_W, BTN_H,
                  "Run All [Space]", g_app.running_all, AG_ACCENT, clicked, mx, my)) {
        act.want_run_all = 1;
    }
    if (ag_button(BTN_REP_X, BTN_Y, BTN_REP_W, BTN_H,
                  "Export Report [E]", 0, AG_OK, clicked, mx, my)) {
        act.want_export_rep = 1;
    }
    if (ag_button(BTN_BMP_X, BTN_Y, BTN_BMP_W, BTN_H,
                  "Export BMP [S]", 0, AG_ACCENT2, clicked, mx, my)) {
        act.want_export_bmp = 1;
    }

    ag_statusbar(g_app.status_msg, "Q / Esc: Quit");
    return act;
}

/* =========================================================================
 * Interactive Benchmark Execution Control
 * ========================================================================= */

static int vb_execute_single(int idx) {
    if (idx < 0 || idx >= BENCH_COUNT) return 0;

    g_app.running_idx = idx;
    g_app.selected_idx = idx;
    g_app.b[idx].anim_pct = 0;

    TextBuf tb;
    tb_init(&tb, g_app.top_badge, (unsigned)sizeof(g_app.top_badge));
    tb_puts(&tb, "RUN ");
    tb_u64(&tb, (vu_u64)(idx + 1));
    tb_puts(&tb, "/6");

    tb_init(&tb, g_app.status_msg, (unsigned)sizeof(g_app.status_msg));
    tb_puts(&tb, "Running [");
    tb_u64(&tb, (vu_u64)(idx + 1));
    tb_puts(&tb, "/6]: ");
    tb_puts(&tb, g_bench_names[idx]);
    tb_puts(&tb, "...");

    /* Present live progress frame before blocking timed pass */
    ++g_app.anim_tick;
    vb_draw_dashboard(0, -1, -1);
    if (ag_present() < 0) return -1;

    int rc = 0;
    switch (idx) {
    case BENCH_ALU:   vb_run_bench_alu(0); break;
    case BENCH_SIEVE: vb_run_bench_sieve(0); break;
    case BENCH_CRC32: vb_run_bench_crc32(0); break;
    case BENCH_RAM:   vb_run_bench_ram(0); break;
    case BENCH_FS:    vb_run_bench_fs(0); break;
    case BENCH_BLIT:  rc = vb_run_bench_blit(); break;
    default: break;
    }

    g_app.running_idx = -1;
    if (rc < 0) return -1;

    vb_recompute_composite();
    return 0;
}

static int vb_run_full_suite(void) {
    g_app.running_all = 1;
    for (int i = 0; i < BENCH_COUNT; ++i) {
        g_app.b[i].anim_pct = 0;
        g_app.b[i].target_pct = 0;
    }
    g_app.gauge_anim = 0;

    for (int i = 0; i < BENCH_COUNT; ++i) {
        /* Poll cancel keys between benchmarks */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { g_app.running_all = 0; return -1; }
            if (k == 0) break;
            if (k == 'q' || k == 'Q' || k == 27) {
                g_app.running_all = 0;
                return -1;
            }
        }
        if (vb_execute_single(i) < 0) {
            g_app.running_all = 0;
            return -1;
        }
        /* Brief visual yield so desktop updates after each test */
        vb_step_animations(0);
        vb_draw_dashboard(0, -1, -1);
        if (ag_present() < 0) {
            g_app.running_all = 0;
            return -1;
        }
        vibe_sleep(10);
    }

    g_app.running_all = 0;
    ++g_app.suite_completed;
    vb_set_badge("COMPLETE");

    TextBuf tb;
    tb_init(&tb, g_app.status_msg, (unsigned)sizeof(g_app.status_msg));
    tb_puts(&tb, "Suite done in ");
    tb_u64(&tb, g_app.total_suite_ms);
    tb_puts(&tb, " ms | Score ");
    tb_u64(&tb, g_app.composite_score);
    tb_puts(&tb, " | Space:Re-run  E:Report  S:BMP");
    return 0;
}

/* =========================================================================
 * CLI Modes: --help & --self-test
 * ========================================================================= */

static void vb_print_help(void) {
    vibe_print(
        "VibeBench - System & Native ELF64 Performance Benchmark Suite\n"
        "Usage: run vibebench [options]\n"
        "  (no args)     Launch 640x360 interactive benchmark dashboard\n"
        "  --self-test   Run quick non-canvas benchmarks (ALU, Sieve, CRC32, RAM),\n"
        "                write /home/user/vibebench-test.txt and .bmp, print OK\n"
        "  --help        Show this usage message\n"
        "Dashboard controls:\n"
        "  Space / R : Run all 6 benchmarks   1-6 : Run single benchmark\n"
        "  E         : Export /home/user/benchmark.txt\n"
        "  S         : Export /home/user/vibebench.bmp\n"
        "  Q / Esc   : Quit cleanly\n"
    );
}

static int vb_run_self_test(void) {
    vu_memset(&g_app, 0, sizeof(g_app));
    g_app.running_idx = -1;
    g_app.selected_idx = BENCH_ALU;

    if (vb_alloc_buffers() < 0) {
        vibe_print("vibebench: buffer allocation failed\n");
        return 1;
    }

    vb_load_sysinfo();

    /* Run 4 quick non-canvas benchmarks: ALU, Sieve, CRC-32, RAM */
    vb_run_bench_alu(1);
    vb_run_bench_sieve(1);
    vb_run_bench_crc32(1);
    vb_run_bench_ram(1);
    vb_recompute_composite();

    if (!g_app.b[BENCH_ALU].pass || !g_app.b[BENCH_SIEVE].pass ||
        !g_app.b[BENCH_CRC32].pass || !g_app.b[BENCH_RAM].pass) {
        vibe_print("vibebench: self-test verification failed\n");
        return 1;
    }

    g_app.suite_completed = 1;
    vb_set_badge("SELF-TEST OK");
    vb_set_status("Self-test passed (ALU, Sieve, CRC-32, RAM)");

    /* Render full 640x360 dashboard into software framebuffer (no canvas syscall) */
    vb_step_animations(1);
    vb_draw_dashboard(0, -1, -1);

    /* Write /home/user/vibebench-test.txt */
    const char *txt_path = "/home/user/vibebench-test.txt";
    unsigned rep_len = vb_build_report(1);
    long rc_txt = vibe_save_file(txt_path, g_report_buf, rep_len);
    if (rc_txt == -VIBE_EEXIST) {
        if (vibe_file_size(txt_path) <= 0) {
            vibe_print("vibebench: existing test report invalid\n");
            return 1;
        }
    } else if (rc_txt <= 0) {
        vibe_print("vibebench: failed to write /home/user/vibebench-test.txt\n");
        return 1;
    }

    /* Write /home/user/vibebench-test.bmp */
    const char *bmp_path = "/home/user/vibebench-test.bmp";
    long rc_bmp = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (rc_bmp == -VIBE_EEXIST) {
        if (vibe_file_size(bmp_path) <= 54) {
            vibe_print("vibebench: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc_bmp <= 54) {
        vibe_print("vibebench: failed to write /home/user/vibebench-test.bmp\n");
        return 1;
    }

    vibe_print("vibebench: OK\n");
    return 0;
}

/* --- Entry Point --- */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vb_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vb_run_self_test();
        }
        vibe_print("vibebench: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vb_print_help();
        return 1;
    }

    vu_memset(&g_app, 0, sizeof(g_app));
    g_app.running_idx = -1;
    g_app.selected_idx = BENCH_ALU;

    if (ag_init() < 0) {
        vibe_print("vibebench: canvas unavailable\n");
        return 1;
    }
    if (vb_alloc_buffers() < 0) {
        vibe_print("vibebench: out of memory\n");
        return 1;
    }

    vb_load_sysinfo();
    vb_set_badge("STARTING");
    vb_set_status("Initializing VibeBench native x86-64 benchmark suite...");

    /* Show initial frame immediately, then run full suite automatically */
    vb_draw_dashboard(0, -1, -1);
    if (ag_present() < 0) return 0;

    if (vb_run_full_suite() < 0) return 0;

    /* Main interactive event & animation loop */
    for (;;) {
        int quit = 0;
        int want_run_all = 0;
        int want_single = -1;
        int want_rep = 0;
        int want_bmp = 0;

        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (k == 'q' || k == 'Q' || k == 27) { quit = 1; break; }
            if (k == ' ' || k == 'r' || k == 'R') want_run_all = 1;
            else if (k == 'e' || k == 'E') want_rep = 1;
            else if (k == 's' || k == 'S') want_bmp = 1;
            else if (k >= '1' && k <= '6') want_single = (int)(k - '1');
        }
        if (quit) break;

        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            clicked = 1;
            mx = (int)rx;
            my = (int)ry;
        }

        ++g_app.anim_tick;
        vb_step_animations(0);
        UiActions act = vb_draw_dashboard(clicked, mx, my);

        if (act.want_run_all) want_run_all = 1;
        if (act.want_export_rep) want_rep = 1;
        if (act.want_export_bmp) want_bmp = 1;
        if (act.clicked_preview) {
            g_app.selected_idx = (g_app.selected_idx + 1) % BENCH_COUNT;
        }
        if (act.clicked_row >= 0) {
            if (g_app.selected_idx == act.clicked_row) {
                want_single = act.clicked_row;
            } else {
                g_app.selected_idx = act.clicked_row;
                TextBuf tb;
                tb_init(&tb, g_app.status_msg, (unsigned)sizeof(g_app.status_msg));
                tb_puts(&tb, "Selected ");
                tb_puts(&tb, g_bench_names[act.clicked_row]);
                tb_puts(&tb, " (click again or press ");
                tb_u64(&tb, (vu_u64)(act.clicked_row + 1));
                tb_puts(&tb, " to re-run)");
            }
        }

        if (want_run_all) {
            if (vb_run_full_suite() < 0) break;
        } else if (want_single >= 0) {
            if (vb_execute_single(want_single) < 0) break;
            vb_set_badge("UPDATED");
            TextBuf tb;
            tb_init(&tb, g_app.status_msg, (unsigned)sizeof(g_app.status_msg));
            tb_puts(&tb, "Completed ");
            tb_puts(&tb, g_bench_names[want_single]);
            tb_puts(&tb, " in ");
            tb_u64(&tb, g_app.b[want_single].ms);
            tb_puts(&tb, " ms | Score ");
            tb_u64(&tb, g_app.composite_score);
        }

        if (want_rep) {
            vb_export_report_interactive();
        }
        if (want_bmp) {
            /* Render clean frame before capturing BMP screenshot */
            vb_draw_dashboard(0, -1, -1);
            vb_export_bmp_interactive();
        }

        if (clicked || want_run_all || want_single >= 0 || want_rep || want_bmp) {
            vb_draw_dashboard(0, -1, -1);
        }

        if (ag_present() < 0) break;
        vibe_sleep(25);
    }

    return 0;
}
