/* VibeSys - Graphical Hardware, CPUID, Storage & System Explorer for VibeOS.
 *
 * 640x360 freestanding x86-64 ELF64 C99/GNU11 application built on art_gfx.h
 * and vibe_util.h. Zero host libc, pure integer arithmetic.
 *
 * Features:
 *   - Direct inline x86-64 `cpuid` hardware interrogation:
 *       * Live CPU Vendor String (leaf 0x0) & Brand String (0x80000002..0x80000004)
 *       * Family / Model / Stepping, CLFLUSH, Address Widths, L2 Cache, Hypervisor ID
 *       * 16 Live ISA Capability Flags (SSE, SSE2, SSE3, SSSE3, SSE4.1, SSE4.2,
 *         AVX, AVX2, AES-NI, RDRAND, RDTSCP, POPCNT, NX, 1GB Pages, MMX, LM64)
 *       * Live `rdtsc` clock frequency probe via vibe_clock_ms()
 *   - 4 Interactive Explorer Tabs (keys 1..4, Tab, or click):
 *       1. Overview & CPU     : Glowing VibeOS emblem, CPUID identity, 16 ISA
 *                               capability badges, RAM/Display/Uptime/OS cards
 *       2. Storage & Disks    : /proc/disks IDE/ATA/ATAPI hardware drives,
 *                               VibeFS utilization bar & /proc/files browser
 *       3. Audio & Subsystems : /proc/mixer + live HDA audio syscalls,
 *                               /proc/telemetry SSH/Net/Kernel counters, /proc/windows
 *       4. Packages & Boot    : /proc/snapshots bootloader rollback slots &
 *                               /proc/vpkg + /proc/apps installed inventory
 *   - Export full hardware spec sheet (/home/user/sysinfo.txt, key 'e')
 *     and 24-bit BMP screenshot (/home/user/vibesys.bmp, key 's').
 *   - CLI modes: --help, --self-test, --tab <1..4>.
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Constants, Limits & Palette Accents
 * ========================================================================= */

#define VS_POLL_MS          500u
#define VS_AUDIO_POLL_MS    80u
#define VS_FRAME_SLEEP_MS   35u

#define VS_SYSINFO_CAP      8192u
#define VS_DISKS_CAP        16384u
#define VS_FILES_CAP        32768u
#define VS_MIXER_CAP        16384u
#define VS_TELEM_CAP        16384u
#define VS_WINDOWS_CAP      16384u
#define VS_VPKG_CAP         16384u
#define VS_SNAPSHOTS_CAP    16384u
#define VS_APPS_CAP         32768u
#define VS_EXPORT_CAP       65536u

#define VS_ISA_COUNT        16
#define VS_MAX_DISKS        16
#define VS_MAX_FILES        256
#define VS_MAX_BUSES        6
#define VS_MAX_WINDOWS      64
#define VS_MAX_PKGS         192
#define VS_SNAP_SLOTS       3

/* Semantic Dark Studio accents */
#define VS_COL_CYAN         0x38bdf8u
#define VS_COL_TEAL         0x2dd4bfu
#define VS_COL_GREEN        0x22c55eu
#define VS_COL_LIME         0x84cc16u
#define VS_COL_AMBER        0xf59e0bu
#define VS_COL_RED          0xf43f5eu
#define VS_COL_VIOLET       0xa855f7u
#define VS_COL_PINK         0xf472b6u
#define VS_COL_DIM          0x526480u
#define VS_COL_ROW_ALT      0x0e1420u
#define VS_COL_BADGE_ON_BG  0x0f2b1eu
#define VS_COL_BADGE_ON_BD  0x22c55eu
#define VS_COL_BADGE_OFF_BG 0x111722u
#define VS_COL_BADGE_OFF_BD 0x263147u

enum {
    TAB_OVERVIEW = 0,
    TAB_STORAGE  = 1,
    TAB_AUDIO    = 2,
    TAB_PKGBOOT  = 3,
    TAB_COUNT    = 4
};

enum {
    SRC_SYSINFO   = 0,
    SRC_DISKS     = 1,
    SRC_FILES     = 2,
    SRC_MIXER     = 3,
    SRC_TELEM     = 4,
    SRC_WINDOWS   = 5,
    SRC_VPKG      = 6,
    SRC_SNAPSHOTS = 7,
    SRC_APPS      = 8,
    SRC_COUNT     = 9
};

enum {
    PKG_FILT_ALL  = 0,
    PKG_FILT_VPKG = 1,
    PKG_FILT_BASE = 2,
    PKG_FILT_COUNT = 3
};

static const char *const g_src_paths[SRC_COUNT] = {
    "/proc/sysinfo",
    "/proc/disks",
    "/proc/files",
    "/proc/mixer",
    "/proc/telemetry",
    "/proc/windows",
    "/proc/vpkg",
    "/proc/snapshots",
    "/proc/apps"
};

static const unsigned g_src_caps[SRC_COUNT] = {
    VS_SYSINFO_CAP,
    VS_DISKS_CAP,
    VS_FILES_CAP,
    VS_MIXER_CAP,
    VS_TELEM_CAP,
    VS_WINDOWS_CAP,
    VS_VPKG_CAP,
    VS_SNAPSHOTS_CAP,
    VS_APPS_CAP
};

static const char *const g_tab_labels[TAB_COUNT] = {
    "1:Overview",
    "2:Storage",
    "3:Audio/Sub",
    "4:Pkg/Boot"
};

static const char *const g_default_bus_names[VS_MAX_BUSES] = {
    "System", "Music", "Synth", "App", "Doom SFX", "Doom Mus"
};

/* =========================================================================
 * Data Structures
 * ========================================================================= */

typedef struct {
    char *buf;
    unsigned cap;
    unsigned len;
    int ok;
    long err;
} ProcSource;

typedef struct {
    char short_name[10];
    char full_name[24];
    int supported;
} IsaFlag;

typedef struct {
    vu_u32 max_basic_leaf;
    vu_u32 max_ext_leaf;
    vu_u32 leaf1_eax;
    vu_u32 leaf1_ebx;
    vu_u32 leaf1_ecx;
    vu_u32 leaf1_edx;
    vu_u32 leaf7_ebx;
    vu_u32 leaf7_ecx;
    vu_u32 ext1_ecx;
    vu_u32 ext1_edx;

    char vendor[16];
    char brand[52];
    char hypervisor[16];
    int has_hypervisor;

    vu_u32 family;
    vu_u32 model;
    vu_u32 stepping;
    vu_u32 clflush_bytes;
    vu_u32 logical_max;
    vu_u32 apic_id;
    vu_u32 l2_size_kb;
    vu_u32 l2_line_bytes;
    vu_u32 phys_bits;
    vu_u32 virt_bits;

    IsaFlag flags[VS_ISA_COUNT];
    int supported_count;

    /* Live RDTSC probe */
    vu_u64 tsc_first;
    vu_u64 tsc_prev;
    vu_u64 tsc_last;
    vu_u32 tsc_prev_ms;
    vu_u32 tsc_last_ms;
    vu_u64 tsc_khz;
    int tsc_valid;
    vu_u32 tsc_samples;
} CpuInfo;

typedef struct {
    char os_name[32];
    char screen_str[20];
    char gpu_str[16];
    char rtc_date[16];
    char rtc_time[16];
    vu_u32 uptime_ms;
    vu_u32 memory_mib;
    vu_u32 refresh_hz;
    vu_u32 frames;
    vu_u32 frame_ms;
    vu_u32 fs_used_nodes;
    vu_u32 fs_max_nodes;
    vu_u32 fs_files;
    vu_u32 fs_bytes;
    vu_u32 appfs_count;
    vu_u32 audio_vol;
    vu_u32 audio_muted;
} SysInfo;

typedef struct {
    char dev[16];
    char channel[16];
    char type[12];
    char model[44];
    char serial[20];
    char status[14];
    char raw_line[72];
    vu_u64 sectors;
    vu_u64 size_mib;
    vu_u64 size_kb;
    int present;
    int lba48;
} DiskInfo;

typedef struct {
    int is_dir;
    vu_u32 size;
    char path[68];
} FileEntry;

typedef struct {
    char name[14];
    int vol;
    int muted;
    int solo;
    int pan;
    int peak_l;
    int peak_r;
    int active;
} AudioBus;

typedef struct {
    char output_name[28];
    int proc_ok;
    int sys_ok;
    int available;
    int master_vol;
    int master_muted;
    int master_peak_l;
    int master_peak_r;
    int active_sources;
    int synth_active;
    vu_u32 native_queued;
    int active_tracks;
    AudioBus buses[VS_MAX_BUSES];
} AudioInfo;

typedef struct {
    int has_telem;
    vu_u64 frames_total;
    vu_u64 frames_slow;
    vu_u64 avg_frame_ms;
    vu_u64 max_frame_ms;
    vu_u64 syscalls_total;
    vu_u64 syscall_errors;
    vu_u64 x64_launches;
    vu_u64 x64_faults;
    vu_u64 canvas_blits;
    vu_u64 fs_reads;
    vu_u64 fs_writes;
    vu_u64 fs_errors;
    vu_u64 net_rx_packets;
    vu_u64 net_tx_packets;
    vu_u64 http_requests;
    vu_u64 ssh_connects;
    vu_u64 ssh_auth_ok;
    vu_u64 ssh_auth_fail;
    vu_u64 ssh_commands;
    vu_u64 audio_periods;
    vu_u64 audio_underruns;
    vu_u64 klog_stored;
    vu_u64 klog_capacity;
    vu_u64 warns_total;
    vu_u64 errors_total;
} TelemInfo;

typedef struct {
    vu_u32 id;
    vu_u32 desk;
    int minimized;
    char title[56];
} WinEntry;

typedef struct {
    char name[24];
    char version[16];
    char category[14];
    char crc_hex[12];
    char source[12];
    vu_u32 bytes;
    vu_u32 lba;
    int is_vpkg;
    int is_overlay;
} PkgEntry;

typedef struct {
    int slot_id;
    int valid;
    int active;
    int booted;
    int corrupt;
    char label[28];
    char version[20];
    char crc_hex[12];
    char status[14];
    char created[24];
    vu_u32 size_bytes;
    vu_u32 sectors;
    vu_u32 lba;
} SnapSlot;

typedef struct {
    int loaded;
    int active_slot;
    int booted_slot;
    int default_slot;
    int menu_enabled;
    int menu_timeout;
    int valid_count;
    char kernel_ver[28];
    char kernel_crc[16];
    SnapSlot slots[VS_SNAP_SLOTS];
} SnapState;

typedef struct {
    int buffers_ready;
    ProcSource src[SRC_COUNT];
    char *export_buf;

    CpuInfo cpu;
    SysInfo sys;

    /* Tab 2: Storage */
    int disks_proc_ok;
    char disk_ctrl[32];
    DiskInfo disks[VS_MAX_DISKS];
    int disk_count;
    int disk_scroll;

    FileEntry files[VS_MAX_FILES];
    int file_count;
    int file_dir_count;
    int file_reg_count;
    vu_u64 file_total_bytes;
    vu_u32 file_max_bytes;
    int file_sort_size;
    int file_scroll;

    /* Tab 3: Audio & Subsystems */
    AudioInfo audio;
    TelemInfo telem;
    WinEntry wins[VS_MAX_WINDOWS];
    int win_count;
    int win_open_count;
    int win_min_count;
    int win_scroll;

    /* Tab 4: Packages & Boot */
    int vpkg_ok;
    char vpkg_version[16];
    char vpkg_status[16];
    vu_u32 vpkg_db_lba;
    vu_u32 vpkg_data_lba;
    vu_u32 vpkg_data_sectors;
    vu_u32 vpkg_used_sectors;
    vu_u32 vpkg_installed;
    vu_u32 vpkg_capacity;
    vu_u32 vpkg_base_bin;
    vu_u32 vpkg_gen;

    PkgEntry pkgs[VS_MAX_PKGS];
    int pkg_count;
    int pkg_vpkg_count;
    int pkg_base_count;
    int pkg_filter;
    int pkg_scroll;

    SnapState snap;

    /* UI State */
    int active_tab;
    vu_u32 poll_count;
    vu_u32 frame_tick;
    vu_u32 last_poll_ms;
    vu_u32 last_audio_ms;
    char status_msg[96];
    char badge_text[24];
    vu_u32 badge_until_ms;
} VibeSysState;

static VibeSysState g_vs;

typedef struct {
    int want_refresh;
    int want_export_spec;
    int want_export_bmp;
} FrameActions;

/* =========================================================================
 * Bounded String Builder & Safe Parsing Helpers
 * ========================================================================= */

typedef struct {
    char *buf;
    unsigned cap;
    unsigned len;
    int truncated;
} StrBuf;

static void sb_init(StrBuf *sb, char *buf, unsigned cap) {
    sb->buf = buf;
    sb->cap = cap;
    sb->len = 0;
    sb->truncated = 0;
    if (cap > 0u) buf[0] = 0;
}

static void sb_putc(StrBuf *sb, char c) {
    if (sb->cap == 0u) return;
    if (sb->len + 1u < sb->cap) {
        sb->buf[sb->len++] = c;
        sb->buf[sb->len] = 0;
    } else {
        sb->truncated = 1;
    }
}

static void sb_puts(StrBuf *sb, const char *s) {
    if (!s) return;
    while (*s) sb_putc(sb, *s++);
}

static void sb_u64(StrBuf *sb, vu_u64 v) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ull));
        v /= 10ull;
    } while (v && n < 24);
    while (n > 0) sb_putc(sb, tmp[--n]);
}

static void sb_i64(StrBuf *sb, vu_i64 v) {
    if (v < 0) {
        sb_putc(sb, '-');
        sb_u64(sb, (vu_u64)(-(v + 1)) + 1ull);
    } else {
        sb_u64(sb, (vu_u64)v);
    }
}

static void sb_hex(StrBuf *sb, vu_u64 v, int width) {
    static const char hx[] = "0123456789abcdef";
    char tmp[16];
    int n = 0;
    do {
        tmp[n++] = hx[v & 15u];
        v >>= 4;
    } while (v && n < 16);
    while (n < width && n < 16) tmp[n++] = '0';
    while (n > 0) sb_putc(sb, tmp[--n]);
}

static void sb_pad_u64(StrBuf *sb, vu_u64 v, int width) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ull));
        v /= 10ull;
    } while (v && n < 24);
    while (n < width) { sb_putc(sb, '0'); --width; }
    while (n > 0) sb_putc(sb, tmp[--n]);
}

static void sb_size_bytes(StrBuf *sb, vu_u64 bytes) {
    if (bytes >= 1073741824ull) {
        vu_u64 gb10 = (bytes * 10ull) / 1073741824ull;
        sb_u64(sb, gb10 / 10ull);
        sb_putc(sb, '.');
        sb_u64(sb, gb10 % 10ull);
        sb_puts(sb, " GiB");
    } else if (bytes >= 1048576ull) {
        vu_u64 mb10 = (bytes * 10ull) / 1048576ull;
        sb_u64(sb, mb10 / 10ull);
        sb_putc(sb, '.');
        sb_u64(sb, mb10 % 10ull);
        sb_puts(sb, " MiB");
    } else if (bytes >= 1024ull) {
        vu_u64 kb10 = (bytes * 10ull) / 1024ull;
        sb_u64(sb, kb10 / 10ull);
        if (kb10 < 1000ull) {
            sb_putc(sb, '.');
            sb_u64(sb, kb10 % 10ull);
        }
        sb_puts(sb, " KiB");
    } else {
        sb_u64(sb, bytes);
        sb_puts(sb, " B");
    }
}

static void sb_size_mib(StrBuf *sb, vu_u64 mib, vu_u64 kb) {
    if (mib >= 1024ull) {
        vu_u64 gb10 = (mib * 10ull) / 1024ull;
        sb_u64(sb, gb10 / 10ull);
        sb_putc(sb, '.');
        sb_u64(sb, gb10 % 10ull);
        sb_puts(sb, " GiB");
    } else if (mib > 0ull) {
        sb_u64(sb, mib);
        sb_puts(sb, " MiB");
    } else if (kb > 0ull) {
        sb_u64(sb, kb);
        sb_puts(sb, " KiB");
    } else {
        sb_puts(sb, "--");
    }
}

static void sb_uptime_hms(StrBuf *sb, vu_u32 ms) {
    vu_u32 sec = ms / 1000u;
    vu_u32 hrs = sec / 3600u;
    vu_u32 mins = (sec / 60u) % 60u;
    vu_u32 secs = sec % 60u;
    sb_pad_u64(sb, hrs, 2);
    sb_putc(sb, ':');
    sb_pad_u64(sb, mins, 2);
    sb_putc(sb, ':');
    sb_pad_u64(sb, secs, 2);
}

static int vs_is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int vs_is_digit(char c) {
    return c >= '0' && c <= '9';
}

static int vs_is_hex(char c) {
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

static char *vs_trim_inplace(char *s) {
    while (*s && vs_is_space(*s)) ++s;
    unsigned long n = vu_strlen(s);
    while (n > 0ul && vs_is_space(s[n - 1ul])) s[--n] = 0;
    return s;
}

static int vs_starts_ci(const char *s, const char *pfx) {
    while (*pfx) {
        if (vu_tolower(*s) != vu_tolower(*pfx)) return 0;
        ++s;
        ++pfx;
    }
    return 1;
}

static int vs_contains_ci(const char *hay, const char *ndl) {
    if (!hay || !ndl || !ndl[0]) return 0;
    for (unsigned long i = 0; hay[i]; ++i) {
        unsigned long j = 0;
        while (ndl[j] && hay[i + j] &&
               vu_tolower(hay[i + j]) == vu_tolower(ndl[j])) {
            ++j;
        }
        if (!ndl[j]) return 1;
    }
    return 0;
}

static int vs_parse_u64_prefix(const char *s, vu_u64 *out) {
    if (!s) return 0;
    while (vs_is_space(*s)) ++s;
    if (!vs_is_digit(*s)) return 0;
    vu_u64 v = 0;
    while (vs_is_digit(*s)) {
        v = v * 10ull + (vu_u64)(*s - '0');
        ++s;
    }
    *out = v;
    return 1;
}

static int vs_parse_u64_strict(const char *s, vu_u64 *out) {
    if (!s || !*s) return 0;
    vu_u64 v = 0;
    while (*s) {
        if (!vs_is_digit(*s)) return 0;
        v = v * 10ull + (vu_u64)(*s - '0');
        ++s;
    }
    *out = v;
    return 1;
}

static int vs_parse_i32_strict(const char *s, int *out) {
    if (!s || !*s) return 0;
    int neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    else if (*s == '+') ++s;
    if (!vs_is_digit(*s)) return 0;
    long v = 0;
    while (*s) {
        if (!vs_is_digit(*s)) return 0;
        v = v * 10L + (*s - '0');
        ++s;
    }
    *out = (int)(neg ? -v : v);
    return 1;
}

static int vs_parse_bool(const char *v) {
    if (!v || !*v) return 0;
    return vu_stricmp(v, "1") == 0 || vu_stricmp(v, "on") == 0 ||
           vu_stricmp(v, "yes") == 0 || vu_stricmp(v, "true") == 0 ||
           vu_stricmp(v, "enabled") == 0 || vu_stricmp(v, "valid") == 0 ||
           vu_stricmp(v, "online") == 0;
}

static int vs_split_kv(char *tok, char **k_out, char **v_out) {
    char *eq = (char *)0;
    for (char *p = tok; *p; ++p) {
        if (*p == '=') { eq = p; break; }
    }
    if (!eq || eq == tok) return 0;
    *eq = 0;
    char *k = vs_trim_inplace(tok);
    char *v = vs_trim_inplace(eq + 1);
    /* Strip surrounding quotes on value */
    unsigned long vl = vu_strlen(v);
    if (vl >= 2ul && ((v[0] == '"' && v[vl - 1ul] == '"') ||
                      (v[0] == '\'' && v[vl - 1ul] == '\''))) {
        v[vl - 1ul] = 0;
        ++v;
    }
    *k_out = k;
    *v_out = v;
    return k[0] != 0;
}

/* Split whitespace tokens while keeping key="quoted value" or "quoted value" intact. */
static int vs_split_tokens_quoted(char *s, char *out[], int max_out) {
    int n = 0;
    while (*s && n < max_out) {
        while (*s && vs_is_space(*s)) ++s;
        if (!*s) break;
        out[n++] = s;
        char quote = 0;
        while (*s) {
            if (quote) {
                if (*s == quote) quote = 0;
            } else {
                if (*s == '"' || *s == '\'') quote = *s;
                else if (vs_is_space(*s)) break;
            }
            ++s;
        }
        if (*s) *s++ = 0;
    }
    return n;
}

static int vs_split_pipe(char *s, char *out[], int max_out) {
    int n = 0;
    while (*s && n < max_out) {
        char *start = s;
        while (*s && *s != '|') ++s;
        if (*s == '|') *s++ = 0;
        out[n++] = vs_trim_inplace(start);
    }
    return n;
}

static int vs_count_char(const char *s, char ch) {
    int c = 0;
    while (s && *s) { if (*s == ch) ++c; ++s; }
    return c;
}

static void vs_upper_copy(char *dst, const char *src, int cap) {
    if (cap <= 0) return;
    int i = 0;
    while (src && src[i] && i < cap - 1) {
        dst[i] = vu_toupper(src[i]);
        ++i;
    }
    dst[i] = 0;
}

static int vs_looks_like_hex8(const char *s, char *out, int cap) {
    if (!s || !*s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    int len = 0;
    while (s[len]) {
        if (!vs_is_hex(s[len])) return 0;
        ++len;
    }
    if (len < 6 || len > 8) return 0;
    ag_scpy(out, s, cap);
    return 1;
}

static void vs_set_status(const char *msg) {
    ag_scpy(g_vs.status_msg, msg, (int)sizeof(g_vs.status_msg));
}

static void vs_set_badge(const char *msg, vu_u32 duration_ms) {
    ag_scpy(g_vs.badge_text, msg, (int)sizeof(g_vs.badge_text));
    g_vs.badge_until_ms = (vu_u32)vibe_clock_ms() + duration_ms;
}

/* =========================================================================
 * Real x86-64 CPUID & RDTSC Hardware Probe
 * ========================================================================= */

static inline void vs_cpuid(vu_u32 leaf, vu_u32 subleaf,
                            vu_u32 *eax, vu_u32 *ebx,
                            vu_u32 *ecx, vu_u32 *edx) {
    vu_u32 a = 0, b = 0, c = 0, d = 0;
    __asm__ volatile ("cpuid"
                      : "=a"(a), "=b"(b), "=c"(c), "=d"(d)
                      : "a"(leaf), "c"(subleaf));
    if (eax) *eax = a;
    if (ebx) *ebx = b;
    if (ecx) *ecx = c;
    if (edx) *edx = d;
}

static inline vu_u64 vs_rdtsc(void) {
    vu_u32 lo = 0, hi = 0;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi) : : "memory");
    return ((vu_u64)hi << 32) | (vu_u64)lo;
}

static void vs_store_u32_chars(char *dst, vu_u32 reg) {
    dst[0] = (char)(reg & 0xffu);
    dst[1] = (char)((reg >> 8) & 0xffu);
    dst[2] = (char)((reg >> 16) & 0xffu);
    dst[3] = (char)((reg >> 24) & 0xffu);
}

static void vs_clean_cpuid_str(char *dst, int cap, const char *raw, int raw_len) {
    if (cap <= 0) return;
    int out = 0;
    int prev_space = 1;
    for (int i = 0; i < raw_len && out < cap - 1; ++i) {
        unsigned char c = (unsigned char)raw[i];
        if (c == 0u) break;
        if (c < 32u || c > 126u) c = ' ';
        if (c == ' ') {
            if (prev_space) continue;
            prev_space = 1;
        } else {
            prev_space = 0;
        }
        dst[out++] = (char)c;
    }
    while (out > 0 && dst[out - 1] == ' ') --out;
    dst[out] = 0;
}

static void vs_set_isa(CpuInfo *c, int idx, const char *sh, const char *fl, int sup) {
    if (idx < 0 || idx >= VS_ISA_COUNT) return;
    ag_scpy(c->flags[idx].short_name, sh, (int)sizeof(c->flags[idx].short_name));
    ag_scpy(c->flags[idx].full_name, fl, (int)sizeof(c->flags[idx].full_name));
    c->flags[idx].supported = sup ? 1 : 0;
    if (sup) c->supported_count++;
}

static void vs_probe_cpuid(CpuInfo *c) {
    vu_memset(c, 0, sizeof(*c));
    vu_u32 a = 0, b = 0, cx = 0, d = 0;

    /* Leaf 0x00000000: Max Basic Leaf + Vendor String (EBX, EDX, ECX) */
    vs_cpuid(0u, 0u, &a, &b, &cx, &d);
    c->max_basic_leaf = a;
    {
        char raw_v[13];
        vs_store_u32_chars(raw_v + 0, b);
        vs_store_u32_chars(raw_v + 4, d);
        vs_store_u32_chars(raw_v + 8, cx);
        raw_v[12] = 0;
        vs_clean_cpuid_str(c->vendor, (int)sizeof(c->vendor), raw_v, 12);
        if (!c->vendor[0]) ag_scpy(c->vendor, "UnknownCPU", (int)sizeof(c->vendor));
    }

    /* Leaf 0x00000001: Signature + Feature Bits */
    if (c->max_basic_leaf >= 1u) {
        vs_cpuid(1u, 0u, &a, &b, &cx, &d);
        c->leaf1_eax = a;
        c->leaf1_ebx = b;
        c->leaf1_ecx = cx;
        c->leaf1_edx = d;

        vu_u32 base_fam = (a >> 8) & 0xfu;
        vu_u32 base_mod = (a >> 4) & 0xfu;
        vu_u32 ext_fam  = (a >> 20) & 0xffu;
        vu_u32 ext_mod  = (a >> 16) & 0xfu;
        c->stepping = a & 0xfu;
        c->family = (base_fam == 0xfu) ? (base_fam + ext_fam) : base_fam;
        c->model  = (base_fam == 0x6u || base_fam == 0xfu)
                    ? ((ext_mod << 4) | base_mod) : base_mod;

        c->clflush_bytes = ((b >> 8) & 0xffu) * 8u;
        c->logical_max = (d & (1u << 28)) ? ((b >> 16) & 0xffu) : 1u;
        if (c->logical_max == 0u) c->logical_max = 1u;
        c->apic_id = (b >> 24) & 0xffu;
        c->has_hypervisor = (cx & (1u << 31)) ? 1 : 0;
    }

    /* Leaf 0x00000007 subleaf 0: Structured Extended Features (AVX2, BMI2) */
    if (c->max_basic_leaf >= 7u) {
        vs_cpuid(7u, 0u, &a, &b, &cx, &d);
        c->leaf7_ebx = b;
        c->leaf7_ecx = cx;
    }

    /* Hypervisor Leaf 0x40000000 (only if HV bit ECX[31] is set) */
    if (c->has_hypervisor) {
        vs_cpuid(0x40000000u, 0u, &a, &b, &cx, &d);
        if (a >= 0x40000000u) {
            char raw_hv[13];
            vs_store_u32_chars(raw_hv + 0, b);
            vs_store_u32_chars(raw_hv + 4, cx);
            vs_store_u32_chars(raw_hv + 8, d);
            raw_hv[12] = 0;
            vs_clean_cpuid_str(c->hypervisor, (int)sizeof(c->hypervisor), raw_hv, 12);
        }
    }

    /* Extended Leaf 0x80000000: Max Extended Leaf */
    vs_cpuid(0x80000000u, 0u, &a, &b, &cx, &d);
    c->max_ext_leaf = a;

    /* Extended Leaf 0x80000001: Extended Feature Bits (NX, 1GB Pages, RDTSCP, LM) */
    if (c->max_ext_leaf >= 0x80000001u) {
        vs_cpuid(0x80000001u, 0u, &a, &b, &cx, &d);
        c->ext1_ecx = cx;
        c->ext1_edx = d;
    }

    /* Extended Leaves 0x80000002..0x80000004: 48-Byte CPU Brand String */
    if (c->max_ext_leaf >= 0x80000004u) {
        char raw_b[49];
        for (vu_u32 i = 0u; i < 3u; ++i) {
            vs_cpuid(0x80000002u + i, 0u, &a, &b, &cx, &d);
            vs_store_u32_chars(raw_b + i * 16u + 0u, a);
            vs_store_u32_chars(raw_b + i * 16u + 4u, b);
            vs_store_u32_chars(raw_b + i * 16u + 8u, cx);
            vs_store_u32_chars(raw_b + i * 16u + 12u, d);
        }
        raw_b[48] = 0;
        vs_clean_cpuid_str(c->brand, (int)sizeof(c->brand), raw_b, 48);
    }
    if (!c->brand[0]) {
        StrBuf sb;
        sb_init(&sb, c->brand, (unsigned)sizeof(c->brand));
        sb_puts(&sb, c->vendor);
        sb_puts(&sb, " x86-64 Family ");
        sb_u64(&sb, c->family);
        sb_puts(&sb, " Model ");
        sb_u64(&sb, c->model);
    }

    /* Extended Leaf 0x80000006: L2 Cache Details */
    if (c->max_ext_leaf >= 0x80000006u) {
        vs_cpuid(0x80000006u, 0u, &a, &b, &cx, &d);
        c->l2_line_bytes = cx & 0xffu;
        c->l2_size_kb = (cx >> 16) & 0xffffu;
    }

    /* Extended Leaf 0x80000008: Physical & Virtual Address Widths */
    if (c->max_ext_leaf >= 0x80000008u) {
        vs_cpuid(0x80000008u, 0u, &a, &b, &cx, &d);
        c->phys_bits = a & 0xffu;
        c->virt_bits = (a >> 8) & 0xffu;
    }
    if (c->phys_bits == 0u) c->phys_bits = 36u;
    if (c->virt_bits == 0u) c->virt_bits = 48u;

    /* Populate the 16 Live ISA Capability Flags */
    c->supported_count = 0;
    vs_set_isa(c,  0, "SSE",    "SSE",           (c->leaf1_edx & (1u << 25)) != 0u);
    vs_set_isa(c,  1, "SSE2",   "SSE2",          (c->leaf1_edx & (1u << 26)) != 0u);
    vs_set_isa(c,  2, "SSE3",   "SSE3",          (c->leaf1_ecx & (1u << 0))  != 0u);
    vs_set_isa(c,  3, "SSSE3",  "SSSE3",         (c->leaf1_ecx & (1u << 9))  != 0u);
    vs_set_isa(c,  4, "SSE4.1", "SSE4.1",        (c->leaf1_ecx & (1u << 19)) != 0u);
    vs_set_isa(c,  5, "SSE4.2", "SSE4.2",        (c->leaf1_ecx & (1u << 20)) != 0u);
    vs_set_isa(c,  6, "AVX",    "AVX",           (c->leaf1_ecx & (1u << 28)) != 0u);
    vs_set_isa(c,  7, "AVX2",   "AVX2",          (c->leaf7_ebx & (1u << 5))  != 0u);
    vs_set_isa(c,  8, "AES-NI", "AES-NI",        (c->leaf1_ecx & (1u << 25)) != 0u);
    vs_set_isa(c,  9, "RDRAND", "RDRAND",        (c->leaf1_ecx & (1u << 30)) != 0u);
    vs_set_isa(c, 10, "RDTSCP", "RDTSCP",        (c->ext1_edx  & (1u << 27)) != 0u);
    vs_set_isa(c, 11, "POPCNT", "POPCNT",        (c->leaf1_ecx & (1u << 23)) != 0u);
    vs_set_isa(c, 12, "NX",     "NX (XD)",       (c->ext1_edx  & (1u << 20)) != 0u);
    vs_set_isa(c, 13, "1GB PG", "1GB Pages",     (c->ext1_edx  & (1u << 26)) != 0u);
    vs_set_isa(c, 14, "MMX",    "MMX",           (c->leaf1_edx & (1u << 23)) != 0u);
    vs_set_isa(c, 15, "LM64",   "Long Mode 64",  (c->ext1_edx  & (1u << 29)) != 0u);
}

static void vs_rdtsc_begin(CpuInfo *c) {
    vu_u32 ms = (vu_u32)vibe_clock_ms();
    vu_u64 tsc = vs_rdtsc();
    c->tsc_first = tsc;
    c->tsc_prev = tsc;
    c->tsc_last = tsc;
    c->tsc_prev_ms = ms;
    c->tsc_last_ms = ms;
    c->tsc_khz = 0;
    c->tsc_valid = 0;
    c->tsc_samples = 0;
}

static void vs_rdtsc_sample(CpuInfo *c, vu_u32 min_dt_ms) {
    vu_u32 now_ms = (vu_u32)vibe_clock_ms();
    vu_u64 now_tsc = vs_rdtsc();
    c->tsc_last = now_tsc;
    c->tsc_last_ms = now_ms;

    vu_u32 dt_ms = (vu_u32)(now_ms - c->tsc_prev_ms);
    if (dt_ms >= min_dt_ms && dt_ms < 60000u && now_tsc > c->tsc_prev) {
        vu_u64 dtsc = now_tsc - c->tsc_prev;
        vu_u64 khz = dtsc / (vu_u64)dt_ms;
        if (khz > 0ull) {
            if (c->tsc_valid && c->tsc_khz > 0ull) {
                /* Smooth 75% previous + 25% new to suppress timer jitter */
                c->tsc_khz = (c->tsc_khz * 3ull + khz) / 4ull;
            } else {
                c->tsc_khz = khz;
            }
            c->tsc_valid = 1;
            c->tsc_samples++;
        }
        c->tsc_prev = now_tsc;
        c->tsc_prev_ms = now_ms;
    }
}

/* =========================================================================
 * Heap Allocation & /proc/ Snapshot Reader
 * ========================================================================= */

static int vs_alloc_buffers(void) {
    if (g_vs.buffers_ready) return 0;
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    for (int i = 0; i < SRC_COUNT; ++i) {
        g_vs.src[i].cap = g_src_caps[i];
        g_vs.src[i].buf = (char *)vibe_alloc(g_src_caps[i]);
        if (!g_vs.src[i].buf) return -VIBE_ENOMEM;
    }
    g_vs.export_buf = (char *)vibe_alloc(VS_EXPORT_CAP);
    if (!g_vs.export_buf) return -VIBE_ENOMEM;

    g_vs.buffers_ready = 1;
    return 0;
}

static void vs_read_proc(int idx) {
    ProcSource *ps = &g_vs.src[idx];
    if (!ps->buf || ps->cap < 2u) return;

    long rc = vibe_read_file(g_src_paths[idx], ps->buf, ps->cap - 1u);
    if (rc == -VIBE_ENOSPC) {
        rc = vibe_pread_file(g_src_paths[idx], ps->buf, ps->cap - 1u, 0u);
    }
    if (rc < 0) {
        ps->ok = 0;
        ps->err = rc;
        ps->len = 0;
        ps->buf[0] = 0;
        return;
    }
    unsigned n = (unsigned)rc;
    if (n >= ps->cap) n = ps->cap - 1u;
    ps->buf[n] = 0;
    ps->len = n;
    ps->ok = 1;
    ps->err = 0;
}

/* =========================================================================
 * Parser 1: /proc/sysinfo
 * ========================================================================= */

static void vs_parse_sysinfo(void) {
    SysInfo *s = &g_vs.sys;
    vu_memset(s, 0, sizeof(*s));
    ag_scpy(s->os_name, "VibeOS 0.3", (int)sizeof(s->os_name));
    ag_scpy(s->screen_str, "640x360", (int)sizeof(s->screen_str));
    ag_scpy(s->gpu_str, "vga", (int)sizeof(s->gpu_str));
    ag_scpy(s->rtc_date, "--", (int)sizeof(s->rtc_date));
    ag_scpy(s->rtc_time, "--", (int)sizeof(s->rtc_time));

    if (!g_vs.src[SRC_SYSINFO].ok) return;

    const char *p = g_vs.src[SRC_SYSINFO].buf;
    char line[128];
    while (*p) {
        int n = 0;
        while (*p && *p != '\n') {
            if (n < (int)sizeof(line) - 1) line[n++] = *p;
            ++p;
        }
        if (*p == '\n') ++p;
        line[n] = 0;
        char *ln = vs_trim_inplace(line);
        if (!ln[0] || ln[0] == '#') continue;

        char *k = (char *)0, *v = (char *)0;
        if (!vs_split_kv(ln, &k, &v)) continue;
        vu_u64 num = 0;

        if (vu_stricmp(k, "os") == 0) ag_scpy(s->os_name, v, (int)sizeof(s->os_name));
        else if (vu_stricmp(k, "screen") == 0) ag_scpy(s->screen_str, v, (int)sizeof(s->screen_str));
        else if (vu_stricmp(k, "gpu") == 0) ag_scpy(s->gpu_str, v, (int)sizeof(s->gpu_str));
        else if (vu_stricmp(k, "rtc_date") == 0) ag_scpy(s->rtc_date, v, (int)sizeof(s->rtc_date));
        else if (vu_stricmp(k, "rtc_time") == 0) ag_scpy(s->rtc_time, v, (int)sizeof(s->rtc_time));
        else if (vu_stricmp(k, "uptime_ms") == 0 && vs_parse_u64_prefix(v, &num)) s->uptime_ms = (vu_u32)num;
        else if (vu_stricmp(k, "memory_mib") == 0 && vs_parse_u64_prefix(v, &num)) s->memory_mib = (vu_u32)num;
        else if (vu_stricmp(k, "refresh_hz") == 0 && vs_parse_u64_prefix(v, &num)) s->refresh_hz = (vu_u32)num;
        else if (vu_stricmp(k, "frames") == 0 && vs_parse_u64_prefix(v, &num)) s->frames = (vu_u32)num;
        else if (vu_stricmp(k, "frame_ms") == 0 && vs_parse_u64_prefix(v, &num)) s->frame_ms = (vu_u32)num;
        else if (vu_stricmp(k, "fs_used_nodes") == 0 && vs_parse_u64_prefix(v, &num)) s->fs_used_nodes = (vu_u32)num;
        else if (vu_stricmp(k, "fs_max_nodes") == 0 && vs_parse_u64_prefix(v, &num)) s->fs_max_nodes = (vu_u32)num;
        else if (vu_stricmp(k, "fs_files") == 0 && vs_parse_u64_prefix(v, &num)) s->fs_files = (vu_u32)num;
        else if (vu_stricmp(k, "fs_bytes") == 0 && vs_parse_u64_prefix(v, &num)) s->fs_bytes = (vu_u32)num;
        else if (vu_stricmp(k, "appfs_count") == 0 && vs_parse_u64_prefix(v, &num)) s->appfs_count = (vu_u32)num;
        else if (vu_stricmp(k, "audio_vol") == 0 && vs_parse_u64_prefix(v, &num)) s->audio_vol = (vu_u32)num;
        else if (vu_stricmp(k, "audio_muted") == 0 && vs_parse_u64_prefix(v, &num)) s->audio_muted = (vu_u32)num;
    }
}

/* =========================================================================
 * Parser 2: /proc/disks (IDE/ATA/ATAPI Hardware Drives) & /proc/files
 * ========================================================================= */

static void vs_disk_init(DiskInfo *d) {
    vu_memset(d, 0, sizeof(*d));
    ag_scpy(d->type, "ATA", (int)sizeof(d->type));
    ag_scpy(d->status, "ONLINE", (int)sizeof(d->status));
    d->present = 1;
}

static void vs_disk_apply_kv(DiskInfo *d, const char *k, const char *v) {
    vu_u64 num = 0;
    if (vu_stricmp(k, "dev") == 0 || vu_stricmp(k, "device") == 0 ||
        vu_stricmp(k, "id") == 0 || vu_stricmp(k, "name") == 0 ||
        vu_stricmp(k, "disk") == 0) {
        ag_scpy(d->dev, v, (int)sizeof(d->dev));
    } else if (vu_stricmp(k, "channel") == 0 || vu_stricmp(k, "bus") == 0 ||
               vu_stricmp(k, "port") == 0 || vu_stricmp(k, "slot") == 0) {
        ag_scpy(d->channel, v, (int)sizeof(d->channel));
    } else if (vu_stricmp(k, "role") == 0 || vu_stricmp(k, "drive") == 0) {
        if (d->channel[0]) {
            char tmp[16];
            StrBuf sb;
            sb_init(&sb, tmp, (unsigned)sizeof(tmp));
            sb_puts(&sb, d->channel);
            sb_putc(&sb, '/');
            sb_puts(&sb, v);
            ag_scpy(d->channel, tmp, (int)sizeof(d->channel));
        } else {
            ag_scpy(d->channel, v, (int)sizeof(d->channel));
        }
    } else if (vu_stricmp(k, "type") == 0 || vu_stricmp(k, "proto") == 0 ||
               vu_stricmp(k, "iface") == 0 || vu_stricmp(k, "kind") == 0) {
        vs_upper_copy(d->type, v, (int)sizeof(d->type));
    } else if (vu_stricmp(k, "model") == 0 || vu_stricmp(k, "product") == 0) {
        ag_scpy(d->model, v, (int)sizeof(d->model));
    } else if (vu_stricmp(k, "serial") == 0 || vu_stricmp(k, "sn") == 0) {
        ag_scpy(d->serial, v, (int)sizeof(d->serial));
    } else if (vu_stricmp(k, "status") == 0 || vu_stricmp(k, "state") == 0) {
        vs_upper_copy(d->status, v, (int)sizeof(d->status));
    } else if (vu_stricmp(k, "present") == 0) {
        d->present = vs_parse_bool(v);
        if (!d->present) ag_scpy(d->status, "ABSENT", (int)sizeof(d->status));
    } else if (vu_stricmp(k, "lba48") == 0) {
        d->lba48 = vs_parse_bool(v);
    } else if (vu_stricmp(k, "sectors") == 0 || vu_stricmp(k, "lba_sectors") == 0 ||
               vu_stricmp(k, "total_sectors") == 0) {
        if (vs_parse_u64_prefix(v, &num)) d->sectors = num;
    } else if (vu_stricmp(k, "size_mib") == 0 || vu_stricmp(k, "mib") == 0 ||
               vu_stricmp(k, "size_mb") == 0 || vu_stricmp(k, "mb") == 0 ||
               vu_stricmp(k, "capacity_mib") == 0) {
        if (vs_parse_u64_prefix(v, &num)) d->size_mib = num;
    } else if (vu_stricmp(k, "size_kib") == 0 || vu_stricmp(k, "kib") == 0 ||
               vu_stricmp(k, "size_kb") == 0 || vu_stricmp(k, "kb") == 0) {
        if (vs_parse_u64_prefix(v, &num)) d->size_kb = num;
    } else if (vu_stricmp(k, "size_bytes") == 0 || vu_stricmp(k, "bytes") == 0) {
        if (vs_parse_u64_prefix(v, &num)) {
            d->size_kb = num / 1024ull;
            d->size_mib = num / 1048576ull;
        }
    } else if (vu_stricmp(k, "size") == 0 || vu_stricmp(k, "capacity") == 0) {
        if (vs_parse_u64_prefix(v, &num)) {
            if (vs_contains_ci(v, "gb") || vs_contains_ci(v, "gib")) {
                d->size_mib = num * 1024ull;
            } else if (vs_contains_ci(v, "kb") || vs_contains_ci(v, "kib")) {
                d->size_kb = num;
            } else if (vs_contains_ci(v, "mb") || vs_contains_ci(v, "mib")) {
                d->size_mib = num;
            } else if (num > 1048576ull) {
                d->size_mib = num / 1048576ull;
            } else {
                d->size_mib = num;
            }
        }
    }
}

static void vs_disk_finalize(DiskInfo *d, int idx) {
    if (!d->dev[0]) {
        StrBuf sb;
        sb_init(&sb, d->dev, (unsigned)sizeof(d->dev));
        sb_puts(&sb, "ide");
        sb_u64(&sb, (vu_u64)(idx / 2));
        sb_putc(&sb, ':');
        sb_u64(&sb, (vu_u64)(idx % 2));
    }
    if (!d->channel[0]) {
        static const char *const ch_names[4] = { "pri/mst", "pri/slv", "sec/mst", "sec/slv" };
        ag_scpy(d->channel, ch_names[idx & 3], (int)sizeof(d->channel));
    }
    if (d->sectors > 0ull) {
        if (d->size_kb == 0ull) d->size_kb = d->sectors / 2ull;
        if (d->size_mib == 0ull && d->sectors >= 2048ull) d->size_mib = d->sectors / 2048ull;
    } else if (d->size_mib > 0ull) {
        d->sectors = d->size_mib * 2048ull;
        if (d->size_kb == 0ull) d->size_kb = d->size_mib * 1024ull;
    } else if (d->size_kb > 0ull) {
        d->sectors = d->size_kb * 2ull;
        d->size_mib = d->size_kb / 1024ull;
    }
    if (!d->model[0]) {
        if (d->raw_line[0]) ag_scpy(d->model, d->raw_line, (int)sizeof(d->model));
        else ag_scpy(d->model, "IDE Storage Device", (int)sizeof(d->model));
    }
}

static int vs_is_disk_type_tok(const char *t) {
    return vu_stricmp(t, "ATA") == 0 || vu_stricmp(t, "ATAPI") == 0 ||
           vu_stricmp(t, "IDE") == 0 || vu_stricmp(t, "SATA") == 0 ||
           vu_stricmp(t, "AHCI") == 0 || vu_stricmp(t, "NVME") == 0 ||
           vu_stricmp(t, "VIRTIO") == 0 || vu_stricmp(t, "CDROM") == 0 ||
           vu_stricmp(t, "PATA") == 0;
}

static void vs_parse_disks(void) {
    g_vs.disk_count = 0;
    g_vs.disks_proc_ok = g_vs.src[SRC_DISKS].ok;
    ag_scpy(g_vs.disk_ctrl, "Legacy PIIX/IDE ATA", (int)sizeof(g_vs.disk_ctrl));

    if (!g_vs.src[SRC_DISKS].ok || g_vs.src[SRC_DISKS].len == 0u) return;

    int indexed_used[VS_MAX_DISKS];
    vu_memset(indexed_used, 0, sizeof(indexed_used));
    int used_prefixed = 0;

    const char *p = g_vs.src[SRC_DISKS].buf;
    char line[192];
    while (*p) {
        int n = 0;
        while (*p && *p != '\n') {
            if (n < (int)sizeof(line) - 1) line[n++] = *p;
            ++p;
        }
        if (*p == '\n') ++p;
        line[n] = 0;
        char *ln = vs_trim_inplace(line);
        if (!ln[0] || ln[0] == '#' || ln[0] == '-' || ln[0] == '=') continue;
        if (vs_starts_ci(ln, "DEV ") && vs_contains_ci(ln, "MODEL")) continue;
        if (vs_starts_ci(ln, "ID ") && vs_contains_ci(ln, "MODEL")) continue;

        /* Case A: Prefixed scalar keys like disk0_model=QEMU HARDDISK */
        if (vs_starts_ci(ln, "disk") && vs_is_digit(ln[4]) && ln[5] == '_') {
            int idx = (int)(ln[4] - '0');
            if (idx >= 0 && idx < VS_MAX_DISKS) {
                char *k = (char *)0, *v = (char *)0;
                if (vs_split_kv(ln + 6, &k, &v)) {
                    if (!indexed_used[idx]) {
                        vs_disk_init(&g_vs.disks[idx]);
                        indexed_used[idx] = 1;
                    }
                    vs_disk_apply_kv(&g_vs.disks[idx], k, v);
                    used_prefixed = 1;
                    continue;
                }
            }
        }

        int pipes = vs_count_char(ln, '|');
        int eqs = vs_count_char(ln, '=');

        /* Case B: Single global key=value header */
        if (pipes == 0 && eqs == 1 && vs_count_char(ln, ' ') == 0 && vs_count_char(ln, '\t') == 0) {
            char *k = (char *)0, *v = (char *)0;
            if (vs_split_kv(ln, &k, &v)) {
                if (vu_stricmp(k, "controller") == 0 || vu_stricmp(k, "bus") == 0) {
                    ag_scpy(g_vs.disk_ctrl, v, (int)sizeof(g_vs.disk_ctrl));
                }
            }
            continue;
        }

        if (g_vs.disk_count >= VS_MAX_DISKS) continue;

        DiskInfo d;
        vs_disk_init(&d);
        ag_scpy(d.raw_line, ln, (int)sizeof(d.raw_line));

        if (pipes >= 2) {
            /* Case C: Pipe-separated columns */
            char *f[10];
            int nf = vs_split_pipe(ln, f, 10);
            int fi = 0;
            if (nf > 0 && f[0][0]) ag_scpy(d.dev, f[fi++], (int)sizeof(d.dev));
            for (int i = fi; i < nf; ++i) {
                char *k = (char *)0, *v = (char *)0;
                vu_u64 num = 0;
                if (vs_split_kv(f[i], &k, &v)) {
                    vs_disk_apply_kv(&d, k, v);
                } else if (vs_is_disk_type_tok(f[i])) {
                    vs_upper_copy(d.type, f[i], (int)sizeof(d.type));
                } else if (vs_contains_ci(f[i], "primary") || vs_contains_ci(f[i], "secondary") ||
                           vs_contains_ci(f[i], "master") || vs_contains_ci(f[i], "slave") ||
                           vs_contains_ci(f[i], "pri/") || vs_contains_ci(f[i], "sec/")) {
                    ag_scpy(d.channel, f[i], (int)sizeof(d.channel));
                } else if (vs_parse_u64_strict(f[i], &num)) {
                    if (d.sectors == 0ull) d.sectors = num;
                    else if (d.size_mib == 0ull) d.size_mib = num;
                } else if ((vs_contains_ci(f[i], "mib") || vs_contains_ci(f[i], "mb") ||
                            vs_contains_ci(f[i], "gib") || vs_contains_ci(f[i], "gb")) &&
                           vs_parse_u64_prefix(f[i], &num)) {
                    vs_disk_apply_kv(&d, "size", f[i]);
                } else if (!d.model[0] && f[i][0]) {
                    ag_scpy(d.model, f[i], (int)sizeof(d.model));
                }
            }
        } else if (eqs >= 2) {
            /* Case D: Multi-token key=value line (supports quoted and unquoted model=...) */
            char *toks[20];
            int nt = vs_split_tokens_quoted(ln, toks, 20);
            int in_model = 0;
            for (int i = 0; i < nt; ++i) {
                char *k = (char *)0, *v = (char *)0;
                if (vs_split_kv(toks[i], &k, &v)) {
                    in_model = (vu_stricmp(k, "model") == 0 || vu_stricmp(k, "product") == 0);
                    vs_disk_apply_kv(&d, k, v);
                } else if (vu_stricmp(toks[i], "disk") == 0 || vu_stricmp(toks[i], "drive") == 0) {
                    in_model = 0;
                    continue;
                } else if (in_model && !vs_is_disk_type_tok(toks[i])) {
                    unsigned long ml = vu_strlen(d.model);
                    if (ml + 1ul + vu_strlen(toks[i]) < sizeof(d.model)) {
                        if (ml > 0ul) d.model[ml++] = ' ';
                        ag_scpy(d.model + ml, toks[i], (int)(sizeof(d.model) - ml));
                    }
                } else if (!d.dev[0]) {
                    in_model = 0;
                    if (vs_is_digit(toks[i][0]) && toks[i][1] == 0) {
                        StrBuf dsb;
                        sb_init(&dsb, d.dev, (unsigned)sizeof(d.dev));
                        sb_puts(&dsb, "disk");
                        sb_puts(&dsb, toks[i]);
                    } else {
                        ag_scpy(d.dev, toks[i], (int)sizeof(d.dev));
                    }
                } else if (vs_is_disk_type_tok(toks[i])) {
                    in_model = 0;
                    vs_upper_copy(d.type, toks[i], (int)sizeof(d.type));
                } else {
                    in_model = 0;
                }
            }
        } else {
            /* Case E: Whitespace-delimited line (e.g. "ide0:0 ATA 128MiB QEMU HARDDISK") */
            char *toks[20];
            int nt = vs_split_tokens_quoted(ln, toks, 20);
            if (nt < 2) continue;
            int idx = 0;
            if (vu_stricmp(toks[0], "disk") == 0 || vu_stricmp(toks[0], "drive") == 0) idx = 1;
            if (idx < nt) ag_scpy(d.dev, toks[idx++], (int)sizeof(d.dev));
            StrBuf model_sb;
            sb_init(&model_sb, d.model, (unsigned)sizeof(d.model));
            for (int i = idx; i < nt; ++i) {
                char *k = (char *)0, *v = (char *)0;
                vu_u64 num = 0;
                if (vs_split_kv(toks[i], &k, &v)) {
                    vs_disk_apply_kv(&d, k, v);
                } else if (vs_is_disk_type_tok(toks[i])) {
                    vs_upper_copy(d.type, toks[i], (int)sizeof(d.type));
                } else if (vu_stricmp(toks[i], "primary") == 0 || vu_stricmp(toks[i], "secondary") == 0 ||
                           vu_stricmp(toks[i], "master") == 0 || vu_stricmp(toks[i], "slave") == 0) {
                    vs_disk_apply_kv(&d, d.channel[0] ? "role" : "channel", toks[i]);
                } else if (vs_parse_u64_strict(toks[i], &num) && d.sectors == 0ull && num >= 64ull) {
                    d.sectors = num;
                } else if ((vs_contains_ci(toks[i], "mib") || vs_contains_ci(toks[i], "mb") ||
                            vs_contains_ci(toks[i], "gib") || vs_contains_ci(toks[i], "gb") ||
                            vs_contains_ci(toks[i], "kib")) &&
                           vs_parse_u64_prefix(toks[i], &num)) {
                    vs_disk_apply_kv(&d, "size", toks[i]);
                } else {
                    /* Strip quotes if token was quoted */
                    char *t = toks[i];
                    unsigned long tl = vu_strlen(t);
                    if (tl >= 2ul && t[0] == '"' && t[tl - 1ul] == '"') {
                        t[tl - 1ul] = 0;
                        ++t;
                    }
                    if (model_sb.len > 0u) sb_putc(&model_sb, ' ');
                    sb_puts(&model_sb, t);
                }
            }
        }

        if (d.present) {
            vs_disk_finalize(&d, g_vs.disk_count);
            vu_memcpy(&g_vs.disks[g_vs.disk_count++], &d, sizeof(d));
        }
    }

    if (used_prefixed && g_vs.disk_count == 0) {
        int compact = 0;
        for (int i = 0; i < VS_MAX_DISKS; ++i) {
            if (!indexed_used[i] || !g_vs.disks[i].present) continue;
            vs_disk_finalize(&g_vs.disks[i], i);
            if (compact != i) {
                vu_memcpy(&g_vs.disks[compact], &g_vs.disks[i], sizeof(DiskInfo));
            }
            ++compact;
        }
        g_vs.disk_count = compact;
    }
}

static void vs_sort_files(void) {
    for (int i = 1; i < g_vs.file_count; ++i) {
        FileEntry cur;
        vu_memcpy(&cur, &g_vs.files[i], sizeof(cur));
        int j = i - 1;
        while (j >= 0) {
            int swap = 0;
            if (g_vs.file_sort_size) {
                if (cur.is_dir != g_vs.files[j].is_dir) swap = (cur.is_dir < g_vs.files[j].is_dir);
                else if (cur.size != g_vs.files[j].size) swap = (cur.size > g_vs.files[j].size);
                else swap = vu_stricmp(cur.path, g_vs.files[j].path) < 0;
            } else {
                swap = vu_stricmp(cur.path, g_vs.files[j].path) < 0;
            }
            if (!swap) break;
            vu_memcpy(&g_vs.files[j + 1], &g_vs.files[j], sizeof(cur));
            --j;
        }
        vu_memcpy(&g_vs.files[j + 1], &cur, sizeof(cur));
    }
}

static void vs_parse_files(void) {
    g_vs.file_count = 0;
    g_vs.file_dir_count = 0;
    g_vs.file_reg_count = 0;
    g_vs.file_total_bytes = 0;
    g_vs.file_max_bytes = 1u;

    if (!g_vs.src[SRC_FILES].ok) return;

    const char *p = g_vs.src[SRC_FILES].buf;
    char line[160];
    while (*p) {
        int n = 0;
        while (*p && *p != '\n') {
            if (n < (int)sizeof(line) - 1) line[n++] = *p;
            ++p;
        }
        if (*p == '\n') ++p;
        line[n] = 0;
        char *ln = vs_trim_inplace(line);
        if (!ln[0] || ln[0] == '#') continue;

        /* Format from kernel/x64/services.inc: "F 1234 /home/user/file" or "D 0 /home/user" */
        int is_dir = (ln[0] == 'D' || ln[0] == 'd');
        if (!((ln[0] == 'F' || ln[0] == 'f' || is_dir) && vs_is_space(ln[1]))) continue;

        char *q = ln + 2;
        while (*q && vs_is_space(*q)) ++q;
        vu_u64 sz = 0;
        while (vs_is_digit(*q)) {
            sz = sz * 10ull + (vu_u64)(*q - '0');
            ++q;
        }
        while (*q && vs_is_space(*q)) ++q;
        if (!*q) continue;

        if (is_dir) g_vs.file_dir_count++;
        else {
            g_vs.file_reg_count++;
            g_vs.file_total_bytes += sz;
            if ((vu_u32)sz > g_vs.file_max_bytes) g_vs.file_max_bytes = (vu_u32)sz;
        }

        if (g_vs.file_count < VS_MAX_FILES) {
            FileEntry *fe = &g_vs.files[g_vs.file_count++];
            fe->is_dir = is_dir;
            fe->size = (vu_u32)sz;
            ag_scpy(fe->path, q, (int)sizeof(fe->path));
        }
    }
    vs_sort_files();
}

/* =========================================================================
 * Parser 3: /proc/mixer + Live Audio Syscalls, /proc/telemetry, /proc/windows
 * ========================================================================= */

static void vs_probe_audio_syscalls(void) {
    AudioInfo *a = &g_vs.audio;
    long info = vibe_audio_info();
    if (info >= 0) {
        a->sys_ok = 1;
        a->available = (int)((unsigned long)info & 1u);
        a->master_muted = (int)(((unsigned long)info >> 1) & 1u);
        a->master_vol = (int)(((unsigned long)info >> 8) & 0xffu);
        a->active_sources = (int)(((unsigned long)info >> 16) & 0xffu);

        long mp = vibe_audio_bus_peak(255u);
        if (mp >= 0) {
            a->master_peak_l = (int)((unsigned long)mp & 0xffu);
            a->master_peak_r = (int)(((unsigned long)mp >> 8) & 0xffu);
        }
        for (int b = 0; b < VS_MAX_BUSES; ++b) {
            long bg = vibe_audio_bus_get((unsigned)b);
            if (bg >= 0) {
                a->buses[b].vol = (int)((unsigned long)bg & 0xffu);
                a->buses[b].muted = (int)(((unsigned long)bg >> 8) & 1u);
                a->buses[b].solo = (int)(((unsigned long)bg >> 9) & 1u);
                a->buses[b].pan = (int)(((unsigned long)bg >> 16) & 0xffu) - 100;
            }
            long bp = vibe_audio_bus_peak((unsigned)b);
            if (bp >= 0) {
                a->buses[b].peak_l = (int)((unsigned long)bp & 0xffu);
                a->buses[b].peak_r = (int)(((unsigned long)bp >> 8) & 0xffu);
            }
        }
    } else {
        a->sys_ok = 0;
    }
}

static void vs_parse_mixer(void) {
    AudioInfo *a = &g_vs.audio;
    vu_memset(a, 0, sizeof(*a));
    ag_scpy(a->output_name, "Unknown", (int)sizeof(a->output_name));
    for (int b = 0; b < VS_MAX_BUSES; ++b) {
        ag_scpy(a->buses[b].name, g_default_bus_names[b], (int)sizeof(a->buses[b].name));
        a->buses[b].vol = 100;
    }

    /* Fall back to /proc/sysinfo audio fields initially */
    a->master_vol = (int)g_vs.sys.audio_vol;
    a->master_muted = (int)g_vs.sys.audio_muted;

    if (g_vs.src[SRC_MIXER].ok) {
        a->proc_ok = 1;
        const char *p = g_vs.src[SRC_MIXER].buf;
        char line[192];
        while (*p) {
            int n = 0;
            while (*p && *p != '\n') {
                if (n < (int)sizeof(line) - 1) line[n++] = *p;
                ++p;
            }
            if (*p == '\n') ++p;
            line[n] = 0;
            char *ln = vs_trim_inplace(line);
            if (!ln[0] || ln[0] == '#') continue;

            if (vs_starts_ci(ln, "bus ")) {
                char *toks[14];
                int nt = vs_split_tokens_quoted(ln, toks, 14);
                int bidx = -1;
                if (nt >= 2 && vs_parse_i32_strict(toks[1], &bidx) &&
                    bidx >= 0 && bidx < VS_MAX_BUSES) {
                    AudioBus *bs = &a->buses[bidx];
                    for (int i = 2; i < nt; ++i) {
                        char *k = (char *)0, *v = (char *)0;
                        int iv = 0;
                        if (!vs_split_kv(toks[i], &k, &v)) continue;
                        if (vu_stricmp(k, "name") == 0) ag_scpy(bs->name, v, (int)sizeof(bs->name));
                        else if (vu_stricmp(k, "vol") == 0 && vs_parse_i32_strict(v, &iv)) bs->vol = iv;
                        else if (vu_stricmp(k, "muted") == 0 && vs_parse_i32_strict(v, &iv)) bs->muted = iv;
                        else if (vu_stricmp(k, "solo") == 0 && vs_parse_i32_strict(v, &iv)) bs->solo = iv;
                        else if (vu_stricmp(k, "pan") == 0 && vs_parse_i32_strict(v, &iv)) bs->pan = iv;
                        else if (vu_stricmp(k, "peak_l") == 0 && vs_parse_i32_strict(v, &iv)) bs->peak_l = iv;
                        else if (vu_stricmp(k, "peak_r") == 0 && vs_parse_i32_strict(v, &iv)) bs->peak_r = iv;
                        else if (vu_stricmp(k, "active") == 0 && vs_parse_i32_strict(v, &iv)) bs->active = iv;
                    }
                }
                continue;
            }
            if (vs_starts_ci(ln, "track ")) {
                if (vs_contains_ci(ln, "active=1")) a->active_tracks++;
                continue;
            }

            char *k = (char *)0, *v = (char *)0;
            if (!vs_split_kv(ln, &k, &v)) continue;
            vu_u64 num = 0;
            if (vu_stricmp(k, "output") == 0) ag_scpy(a->output_name, v, (int)sizeof(a->output_name));
            else if (vu_stricmp(k, "available") == 0) a->available = vs_parse_bool(v);
            else if (vu_stricmp(k, "master_vol") == 0 && vs_parse_u64_prefix(v, &num)) a->master_vol = (int)num;
            else if (vu_stricmp(k, "master_muted") == 0) a->master_muted = vs_parse_bool(v);
            else if (vu_stricmp(k, "master_peak_l") == 0 && vs_parse_u64_prefix(v, &num)) a->master_peak_l = (int)num;
            else if (vu_stricmp(k, "master_peak_r") == 0 && vs_parse_u64_prefix(v, &num)) a->master_peak_r = (int)num;
            else if (vu_stricmp(k, "active_sources") == 0 && vs_parse_u64_prefix(v, &num)) a->active_sources = (int)num;
            else if (vu_stricmp(k, "synth_active") == 0 && vs_parse_u64_prefix(v, &num)) a->synth_active = (int)num;
            else if (vu_stricmp(k, "native_queued") == 0 && vs_parse_u64_prefix(v, &num)) a->native_queued = (vu_u32)num;
        }
    }

    /* Enrich with live real-time VIBE_AUDIO syscalls */
    vs_probe_audio_syscalls();
    if (vu_stricmp(a->output_name, "Unknown") == 0) {
        ag_scpy(a->output_name, a->available ? "Intel HDA" : "No Audio Device",
                (int)sizeof(a->output_name));
    }
}

static void vs_parse_telemetry(void) {
    TelemInfo *t = &g_vs.telem;
    vu_memset(t, 0, sizeof(*t));

    if (!g_vs.src[SRC_TELEM].ok) {
        t->frames_total = g_vs.sys.frames;
        t->avg_frame_ms = g_vs.sys.frame_ms;
        t->max_frame_ms = g_vs.sys.frame_ms;
        return;
    }

    t->has_telem = 1;
    const char *p = g_vs.src[SRC_TELEM].buf;
    char line[160];
    while (*p) {
        int n = 0;
        while (*p && *p != '\n') {
            if (n < (int)sizeof(line) - 1) line[n++] = *p;
            ++p;
        }
        if (*p == '\n') ++p;
        line[n] = 0;
        char *ln = vs_trim_inplace(line);
        if (!ln[0] || ln[0] == '#') continue;

        char *k = (char *)0, *v = (char *)0;
        vu_u64 num = 0;
        if (!vs_split_kv(ln, &k, &v) || !vs_parse_u64_prefix(v, &num)) continue;

        if (vu_stricmp(k, "frames_total") == 0) t->frames_total = num;
        else if (vu_stricmp(k, "frames_slow") == 0) t->frames_slow = num;
        else if (vu_stricmp(k, "avg_frame_ms") == 0) t->avg_frame_ms = num;
        else if (vu_stricmp(k, "max_frame_ms") == 0) t->max_frame_ms = num;
        else if (vu_stricmp(k, "syscalls_total") == 0) t->syscalls_total = num;
        else if (vu_stricmp(k, "syscall_errors") == 0) t->syscall_errors = num;
        else if (vu_stricmp(k, "x64_launches") == 0) t->x64_launches = num;
        else if (vu_stricmp(k, "x64_faults") == 0) t->x64_faults = num;
        else if (vu_stricmp(k, "canvas_blits") == 0) t->canvas_blits = num;
        else if (vu_stricmp(k, "fs_reads") == 0) t->fs_reads = num;
        else if (vu_stricmp(k, "fs_writes") == 0) t->fs_writes = num;
        else if (vu_stricmp(k, "fs_errors") == 0) t->fs_errors = num;
        else if (vu_stricmp(k, "net_rx_packets") == 0) t->net_rx_packets = num;
        else if (vu_stricmp(k, "net_tx_packets") == 0) t->net_tx_packets = num;
        else if (vu_stricmp(k, "http_requests") == 0) t->http_requests = num;
        else if (vu_stricmp(k, "ssh_connects") == 0) t->ssh_connects = num;
        else if (vu_stricmp(k, "ssh_auth_ok") == 0) t->ssh_auth_ok = num;
        else if (vu_stricmp(k, "ssh_auth_fail") == 0) t->ssh_auth_fail = num;
        else if (vu_stricmp(k, "ssh_commands") == 0) t->ssh_commands = num;
        else if (vu_stricmp(k, "audio_periods") == 0) t->audio_periods = num;
        else if (vu_stricmp(k, "audio_underruns") == 0) t->audio_underruns = num;
        else if (vu_stricmp(k, "klog_stored") == 0) t->klog_stored = num;
        else if (vu_stricmp(k, "klog_capacity") == 0) t->klog_capacity = num;
        else if (vu_stricmp(k, "warns_total") == 0) t->warns_total = num;
        else if (vu_stricmp(k, "errors_total") == 0) t->errors_total = num;
    }
}

static void vs_parse_windows(void) {
    g_vs.win_count = 0;
    g_vs.win_open_count = 0;
    g_vs.win_min_count = 0;
    if (!g_vs.src[SRC_WINDOWS].ok) return;

    const char *p = g_vs.src[SRC_WINDOWS].buf;
    char line[160];
    while (*p && g_vs.win_count < VS_MAX_WINDOWS) {
        int n = 0;
        while (*p && *p != '\n') {
            if (n < (int)sizeof(line) - 1) line[n++] = *p;
            ++p;
        }
        if (*p == '\n') ++p;
        line[n] = 0;
        char *ln = vs_trim_inplace(line);
        if (!ln[0] || ln[0] == '#') continue;

        /* Format from kernel/x64/services.inc: "0 desk=1 open Terminal" */
        WinEntry w;
        vu_memset(&w, 0, sizeof(w));
        w.desk = 1u;

        vu_u64 id = 0;
        char *q = ln;
        if (vs_is_digit(*q)) {
            while (vs_is_digit(*q)) { id = id * 10ull + (vu_u64)(*q - '0'); ++q; }
            w.id = (vu_u32)id;
            while (*q && vs_is_space(*q)) ++q;
        }
        if (vs_starts_ci(q, "desk=")) {
            q += 5;
            vu_u64 dk = 0;
            while (vs_is_digit(*q)) { dk = dk * 10ull + (vu_u64)(*q - '0'); ++q; }
            if (dk > 0ull) w.desk = (vu_u32)dk;
            while (*q && vs_is_space(*q)) ++q;
        }
        if (vs_starts_ci(q, "min ")) {
            w.minimized = 1;
            q += 4;
        } else if (vs_starts_ci(q, "open ")) {
            w.minimized = 0;
            q += 5;
        }
        while (*q && vs_is_space(*q)) ++q;
        ag_scpy(w.title, *q ? q : "(untitled)", (int)sizeof(w.title));

        if (w.minimized) g_vs.win_min_count++;
        else g_vs.win_open_count++;
        vu_memcpy(&g_vs.wins[g_vs.win_count++], &w, sizeof(w));
    }
}

/* =========================================================================
 * Parser 4: /proc/vpkg, /proc/apps & /proc/snapshots
 * ========================================================================= */

static int vs_pkg_exists(const char *name) {
    for (int i = 0; i < g_vs.pkg_count; ++i) {
        if (vu_stricmp(g_vs.pkgs[i].name, name) == 0) return 1;
    }
    return 0;
}

static void vs_parse_vpkg_and_apps(void) {
    g_vs.vpkg_ok = g_vs.src[SRC_VPKG].ok;
    ag_scpy(g_vs.vpkg_version, "VPKGDB01", (int)sizeof(g_vs.vpkg_version));
    ag_scpy(g_vs.vpkg_status, g_vs.vpkg_ok ? "mounted" : "standby", (int)sizeof(g_vs.vpkg_status));
    g_vs.vpkg_db_lba = 0;
    g_vs.vpkg_data_lba = 0;
    g_vs.vpkg_data_sectors = 0;
    g_vs.vpkg_used_sectors = 0;
    g_vs.vpkg_installed = 0;
    g_vs.vpkg_capacity = 0;
    g_vs.vpkg_base_bin = 0;
    g_vs.vpkg_gen = 0;

    g_vs.pkg_count = 0;
    g_vs.pkg_vpkg_count = 0;
    g_vs.pkg_base_count = 0;

    /* 1. Parse /proc/vpkg */
    if (g_vs.src[SRC_VPKG].ok) {
        const char *p = g_vs.src[SRC_VPKG].buf;
        char line[192];
        while (*p) {
            int n = 0;
            while (*p && *p != '\n') {
                if (n < (int)sizeof(line) - 1) line[n++] = *p;
                ++p;
            }
            if (*p == '\n') ++p;
            line[n] = 0;
            char *ln = vs_trim_inplace(line);
            if (!ln[0] || ln[0] == '#') continue;

            int eqs = vs_count_char(ln, '=');
            int pipes = vs_count_char(ln, '|');

            /* Top-level scalar header key=value */
            if (pipes == 0 && eqs == 1 && vs_count_char(ln, ' ') == 0 && vs_count_char(ln, '\t') == 0) {
                char *k = (char *)0, *v = (char *)0;
                vu_u64 num = 0;
                if (vs_split_kv(ln, &k, &v)) {
                    if (vu_stricmp(k, "version") == 0) ag_scpy(g_vs.vpkg_version, v, (int)sizeof(g_vs.vpkg_version));
                    else if (vu_stricmp(k, "status") == 0) ag_scpy(g_vs.vpkg_status, v, (int)sizeof(g_vs.vpkg_status));
                    else if (vu_stricmp(k, "db_lba") == 0 && vs_parse_u64_prefix(v, &num)) g_vs.vpkg_db_lba = (vu_u32)num;
                    else if (vu_stricmp(k, "data_lba") == 0 && vs_parse_u64_prefix(v, &num)) g_vs.vpkg_data_lba = (vu_u32)num;
                    else if (vu_stricmp(k, "data_sectors") == 0 && vs_parse_u64_prefix(v, &num)) g_vs.vpkg_data_sectors = (vu_u32)num;
                    else if (vu_stricmp(k, "used_sectors") == 0 && vs_parse_u64_prefix(v, &num)) g_vs.vpkg_used_sectors = (vu_u32)num;
                    else if (vu_stricmp(k, "installed") == 0 && vs_parse_u64_prefix(v, &num)) g_vs.vpkg_installed = (vu_u32)num;
                    else if (vu_stricmp(k, "capacity") == 0 && vs_parse_u64_prefix(v, &num)) g_vs.vpkg_capacity = (vu_u32)num;
                    else if (vu_stricmp(k, "base_bin") == 0 && vs_parse_u64_prefix(v, &num)) g_vs.vpkg_base_bin = (vu_u32)num;
                    else if (vu_stricmp(k, "generation") == 0 && vs_parse_u64_prefix(v, &num)) g_vs.vpkg_gen = (vu_u32)num;
                }
                continue;
            }

            if (g_vs.pkg_count >= VS_MAX_PKGS) continue;

            PkgEntry pe;
            vu_memset(&pe, 0, sizeof(pe));
            pe.is_vpkg = 1;
            ag_scpy(pe.version, "1.0", (int)sizeof(pe.version));
            ag_scpy(pe.category, "PKG", (int)sizeof(pe.category));
            ag_scpy(pe.crc_hex, "--------", (int)sizeof(pe.crc_hex));
            ag_scpy(pe.source, "vpkg", (int)sizeof(pe.source));

            if (eqs >= 2) {
                char *toks[14];
                int nt = vs_split_tokens_quoted(ln, toks, 14);
                for (int i = 0; i < nt; ++i) {
                    char *k = (char *)0, *v = (char *)0;
                    vu_u64 num = 0;
                    if (!vs_split_kv(toks[i], &k, &v)) continue;
                    if (vu_stricmp(k, "pkg") == 0 || vu_stricmp(k, "name") == 0)
                        ag_scpy(pe.name, v, (int)sizeof(pe.name));
                    else if (vu_stricmp(k, "version") == 0 || vu_stricmp(k, "ver") == 0)
                        ag_scpy(pe.version, v, (int)sizeof(pe.version));
                    else if (vu_stricmp(k, "category") == 0 || vu_stricmp(k, "cat") == 0)
                        vs_upper_copy(pe.category, v, (int)sizeof(pe.category));
                    else if ((vu_stricmp(k, "bytes") == 0 || vu_stricmp(k, "size") == 0) &&
                             vs_parse_u64_prefix(v, &num))
                        pe.bytes = (vu_u32)num;
                    else if (vu_stricmp(k, "lba") == 0 && vs_parse_u64_prefix(v, &num))
                        pe.lba = (vu_u32)num;
                    else if (vu_stricmp(k, "crc") == 0 || vu_stricmp(k, "crc32") == 0)
                        ag_scpy(pe.crc_hex, v, (int)sizeof(pe.crc_hex));
                    else if (vu_stricmp(k, "source") == 0) {
                        ag_scpy(pe.source, v, (int)sizeof(pe.source));
                        if (vu_stricmp(v, "overlay") == 0) pe.is_overlay = 1;
                    }
                }
            } else if (pipes >= 2) {
                char *f[8];
                int nf = vs_split_pipe(ln, f, 8);
                if (nf >= 2) {
                    ag_scpy(pe.name, f[0], (int)sizeof(pe.name));
                    ag_scpy(pe.version, f[1], (int)sizeof(pe.version));
                    if (nf >= 3) vs_upper_copy(pe.category, f[2], (int)sizeof(pe.category));
                    vu_u64 num = 0;
                    if (nf >= 4 && vs_parse_u64_prefix(f[3], &num)) pe.bytes = (vu_u32)num;
                }
            }

            if (pe.name[0]) {
                vu_memcpy(&g_vs.pkgs[g_vs.pkg_count++], &pe, sizeof(pe));
                g_vs.pkg_vpkg_count++;
            }
        }
    }

    /* 2. Parse /proc/apps for Base /bin AppFS executables */
    if (g_vs.src[SRC_APPS].ok) {
        const char *p = g_vs.src[SRC_APPS].buf;
        char line[128];
        while (*p && g_vs.pkg_count < VS_MAX_PKGS) {
            int n = 0;
            while (*p && *p != '\n') {
                if (n < (int)sizeof(line) - 1) line[n++] = *p;
                ++p;
            }
            if (*p == '\n') ++p;
            line[n] = 0;
            char *ln = vs_trim_inplace(line);
            if (!ln[0]) continue;

            /* Format: "<size> <path>" e.g. "41200 /bin/vibesys" */
            vu_u64 sz = 0;
            char *q = ln;
            if (!vs_is_digit(*q)) continue;
            while (vs_is_digit(*q)) { sz = sz * 10ull + (vu_u64)(*q - '0'); ++q; }
            while (*q && vs_is_space(*q)) ++q;
            if (!vs_starts_ci(q, "/bin/")) continue;
            const char *bname = q + 5;
            if (!bname[0] || vs_pkg_exists(bname)) continue;

            PkgEntry pe;
            vu_memset(&pe, 0, sizeof(pe));
            ag_scpy(pe.name, bname, (int)sizeof(pe.name));
            ag_scpy(pe.version, "0.3", (int)sizeof(pe.version));
            ag_scpy(pe.category, "APPFS", (int)sizeof(pe.category));
            ag_scpy(pe.crc_hex, "appfs", (int)sizeof(pe.crc_hex));
            ag_scpy(pe.source, "base", (int)sizeof(pe.source));
            pe.bytes = (vu_u32)sz;
            pe.is_vpkg = 0;

            vu_memcpy(&g_vs.pkgs[g_vs.pkg_count++], &pe, sizeof(pe));
            g_vs.pkg_base_count++;
        }
    }
    if (g_vs.vpkg_base_bin == 0u) g_vs.vpkg_base_bin = (vu_u32)g_vs.pkg_base_count;
}

static void vs_snap_init(SnapState *st) {
    vu_memset(st, 0, sizeof(*st));
    st->menu_timeout = 5;
    ag_scpy(st->kernel_ver, g_vs.sys.os_name[0] ? g_vs.sys.os_name : "VibeOS 0.3",
            (int)sizeof(st->kernel_ver));
    for (int i = 0; i < VS_SNAP_SLOTS; ++i) {
        st->slots[i].slot_id = i + 1;
        ag_scpy(st->slots[i].label, "(empty)", (int)sizeof(st->slots[i].label));
        ag_scpy(st->slots[i].version, "--", (int)sizeof(st->slots[i].version));
        ag_scpy(st->slots[i].crc_hex, "--------", (int)sizeof(st->slots[i].crc_hex));
        ag_scpy(st->slots[i].status, "EMPTY", (int)sizeof(st->slots[i].status));
    }
}

static void vs_snap_apply_kv(SnapSlot *sl, const char *k, const char *v) {
    vu_u64 num = 0;
    char hex[12];
    if (vu_stricmp(k, "valid") == 0 || vu_stricmp(k, "used") == 0 ||
        vu_stricmp(k, "occupied") == 0) {
        sl->valid = vs_parse_bool(v);
        if (sl->valid && vu_stricmp(sl->status, "EMPTY") == 0)
            ag_scpy(sl->status, "VALID", (int)sizeof(sl->status));
    } else if (vu_stricmp(k, "state") == 0 || vu_stricmp(k, "status") == 0) {
        if (vu_stricmp(v, "empty") == 0 || vu_stricmp(v, "free") == 0 ||
            vu_stricmp(v, "unused") == 0) {
            sl->valid = 0;
            sl->corrupt = 0;
            ag_scpy(sl->status, "EMPTY", (int)sizeof(sl->status));
        } else {
            sl->valid = 1;
            vs_upper_copy(sl->status, v, (int)sizeof(sl->status));
            if (vs_contains_ci(v, "corrupt") || vs_contains_ci(v, "fail") ||
                vs_contains_ci(v, "bad")) {
                sl->corrupt = 1;
            }
            if (vu_stricmp(v, "active") == 0) sl->active = 1;
            if (vu_stricmp(v, "booted") == 0) sl->booted = 1;
        }
    } else if (vu_stricmp(k, "label") == 0 || vu_stricmp(k, "name") == 0) {
        ag_scpy(sl->label, v, (int)sizeof(sl->label));
        if (v[0] && vu_stricmp(v, "empty") != 0 && vu_stricmp(v, "(empty)") != 0 &&
            vu_strcmp(v, "-") != 0) {
            sl->valid = 1;
        }
    } else if (vu_stricmp(k, "version") == 0 || vu_stricmp(k, "ver") == 0 ||
               vu_stricmp(k, "kernel") == 0) {
        ag_scpy(sl->version, v, (int)sizeof(sl->version));
    } else if (vu_stricmp(k, "crc") == 0 || vu_stricmp(k, "crc32") == 0) {
        if (vs_looks_like_hex8(v, hex, (int)sizeof(hex)))
            ag_scpy(sl->crc_hex, hex, (int)sizeof(sl->crc_hex));
        else
            ag_scpy(sl->crc_hex, v, (int)sizeof(sl->crc_hex));
    } else if ((vu_stricmp(k, "size") == 0 || vu_stricmp(k, "bytes") == 0) &&
               vs_parse_u64_prefix(v, &num)) {
        sl->size_bytes = (vu_u32)num;
    } else if (vu_stricmp(k, "sectors") == 0 && vs_parse_u64_prefix(v, &num)) {
        sl->sectors = (vu_u32)num;
        if (sl->size_bytes == 0u) sl->size_bytes = sl->sectors * 512u;
    } else if (vu_stricmp(k, "lba") == 0 && vs_parse_u64_prefix(v, &num)) {
        sl->lba = (vu_u32)num;
    } else if (vu_stricmp(k, "created") == 0 || vu_stricmp(k, "date") == 0 ||
               vu_stricmp(k, "time") == 0 || vu_stricmp(k, "timestamp") == 0) {
        ag_scpy(sl->created, v, (int)sizeof(sl->created));
    } else if (vu_stricmp(k, "active") == 0) {
        sl->active = vs_parse_bool(v);
    } else if (vu_stricmp(k, "booted") == 0) {
        sl->booted = vs_parse_bool(v);
    }
}

static void vs_snap_apply_tokens(SnapSlot *sl, char *toks[], int count) {
    for (int i = 0; i < count; ++i) {
        char *it = toks[i];
        if (!it || !it[0]) continue;
        char *k = (char *)0, *v = (char *)0;
        if (vs_split_kv(it, &k, &v)) {
            vs_snap_apply_kv(sl, k, v);
            continue;
        }
        vu_u64 num = 0;
        char hex[12];
        if (vu_stricmp(it, "empty") == 0 || vu_stricmp(it, "free") == 0) {
            sl->valid = 0;
            ag_scpy(sl->status, "EMPTY", (int)sizeof(sl->status));
        } else if (vu_stricmp(it, "valid") == 0 || vu_stricmp(it, "ok") == 0 ||
                   vu_stricmp(it, "pass") == 0 || vu_stricmp(it, "active") == 0 ||
                   vu_stricmp(it, "booted") == 0 || vu_stricmp(it, "corrupt") == 0) {
            vs_snap_apply_kv(sl, "status", it);
        } else if (vs_looks_like_hex8(it, hex, (int)sizeof(hex)) &&
                   (!vs_parse_u64_strict(it, &num) || sl->sectors > 0u || sl->size_bytes > 0u)) {
            ag_scpy(sl->crc_hex, hex, (int)sizeof(sl->crc_hex));
            sl->valid = 1;
        } else if (vs_parse_u64_strict(it, &num)) {
            if (sl->sectors == 0u && num > 0ull && num <= 8192ull) {
                sl->sectors = (vu_u32)num;
                if (sl->size_bytes == 0u) sl->size_bytes = sl->sectors * 512u;
            } else if (sl->size_bytes == 0u && num > 8192ull) {
                sl->size_bytes = (vu_u32)num;
                if (sl->sectors == 0u) sl->sectors = (sl->size_bytes + 511u) / 512u;
            }
        } else if (vu_strcmp(sl->label, "(empty)") == 0 && vu_strcmp(it, "-") != 0) {
            ag_scpy(sl->label, it, (int)sizeof(sl->label));
            sl->valid = 1;
        }
    }
    if (sl->valid && vu_stricmp(sl->status, "EMPTY") == 0) {
        ag_scpy(sl->status, "VALID", (int)sizeof(sl->status));
    }
}

static void vs_parse_snapshots(void) {
    SnapState *st = &g_vs.snap;
    vs_snap_init(st);
    if (!g_vs.src[SRC_SNAPSHOTS].ok) return;
    st->loaded = 1;

    const char *p = g_vs.src[SRC_SNAPSHOTS].buf;
    char line[192];
    while (*p) {
        int n = 0;
        while (*p && *p != '\n') {
            if (n < (int)sizeof(line) - 1) line[n++] = *p;
            ++p;
        }
        if (*p == '\n') ++p;
        line[n] = 0;
        char *ln = vs_trim_inplace(line);
        if (!ln[0] || ln[0] == '#' || ln[0] == '-' || ln[0] == '=') continue;
        if (vs_starts_ci(ln, "SLOT ") && vs_contains_ci(ln, "LABEL")) continue;

        /* Case A: slot1_label=baseline */
        if (vs_starts_ci(ln, "slot") && ln[4] >= '1' && ln[4] <= '3' && ln[5] == '_') {
            int sidx = (int)(ln[4] - '1');
            char *k = (char *)0, *v = (char *)0;
            if (vs_split_kv(ln + 6, &k, &v)) {
                vs_snap_apply_kv(&st->slots[sidx], k, v);
                continue;
            }
        }
        /* Case B: slot1=valid|baseline|... */
        if (vs_starts_ci(ln, "slot") && ln[4] >= '1' && ln[4] <= '3' && ln[5] == '=') {
            int sidx = (int)(ln[4] - '1');
            char *rest = ln + 6;
            char *items[12];
            int ni = vs_count_char(rest, '|') > 0
                     ? vs_split_pipe(rest, items, 12)
                     : vs_split_tokens_quoted(rest, items, 12);
            vs_snap_apply_tokens(&st->slots[sidx], items, ni);
            continue;
        }
        /* Case C: Pipe-delimited slot row */
        if (vs_count_char(ln, '|') >= 2) {
            char *f[12];
            int nf = vs_split_pipe(ln, f, 12);
            int sidx = -1;
            if (f[0][0] >= '1' && f[0][0] <= '3' && f[0][1] == 0) sidx = f[0][0] - '1';
            else if (vs_starts_ci(f[0], "slot") && f[0][4] >= '1' && f[0][4] <= '3') sidx = f[0][4] - '1';
            if (sidx >= 0 && sidx < VS_SNAP_SLOTS) {
                vs_snap_apply_tokens(&st->slots[sidx], f + 1, nf - 1);
                continue;
            }
        }
        /* Case D: "slot 1 ...", "slot=1 ...", "[1] ...", "1 ..." */
        if (vs_starts_ci(ln, "slot ") || vs_starts_ci(ln, "slot=") ||
            (ln[0] == '[' && ln[1] >= '1' && ln[1] <= '3' && ln[2] == ']') ||
            (ln[0] >= '1' && ln[0] <= '3' && vs_is_space(ln[1]))) {
            char *toks[16];
            int nt = vs_split_tokens_quoted(ln, toks, 16);
            int sidx = -1, start = 1;
            if (nt >= 2 && vu_stricmp(toks[0], "slot") == 0 &&
                toks[1][0] >= '1' && toks[1][0] <= '3' && toks[1][1] == 0) {
                sidx = toks[1][0] - '1';
                start = 2;
            } else if (vs_starts_ci(toks[0], "slot=") && toks[0][5] >= '1' && toks[0][5] <= '3') {
                sidx = toks[0][5] - '1';
                start = 1;
            } else if (toks[0][0] == '[' && toks[0][1] >= '1' && toks[0][1] <= '3') {
                sidx = toks[0][1] - '1';
                start = 1;
            } else if (toks[0][0] >= '1' && toks[0][0] <= '3' && toks[0][1] == 0) {
                sidx = toks[0][0] - '1';
                start = 1;
            }
            if (sidx >= 0 && sidx < VS_SNAP_SLOTS) {
                vs_snap_apply_tokens(&st->slots[sidx], toks + start, nt - start);
                continue;
            }
        }

        /* Case E: Global key=value */
        char *k = (char *)0, *v = (char *)0;
        if (vs_split_kv(ln, &k, &v)) {
            vu_u64 num = 0;
            if (vu_stricmp(k, "active_slot") == 0 || vu_stricmp(k, "active") == 0) {
                if (vs_parse_u64_prefix(v, &num) && num <= 3ull) st->active_slot = (int)num;
            } else if (vu_stricmp(k, "booted_slot") == 0 || vu_stricmp(k, "boot_slot") == 0 ||
                       vu_stricmp(k, "booted") == 0) {
                if (vs_parse_u64_prefix(v, &num) && num <= 3ull) st->booted_slot = (int)num;
            } else if (vu_stricmp(k, "default_slot") == 0 || vu_stricmp(k, "next_slot") == 0) {
                if (vs_parse_u64_prefix(v, &num) && num <= 3ull) st->default_slot = (int)num;
            } else if (vu_stricmp(k, "menu") == 0 || vu_stricmp(k, "boot_menu") == 0 ||
                       vu_stricmp(k, "menu_enabled") == 0) {
                st->menu_enabled = vs_parse_bool(v);
            } else if ((vu_stricmp(k, "menu_timeout") == 0 || vu_stricmp(k, "timeout") == 0) &&
                       vs_parse_u64_prefix(v, &num)) {
                st->menu_timeout = (int)num;
            } else if (vu_stricmp(k, "kernel_version") == 0 || vu_stricmp(k, "version") == 0) {
                ag_scpy(st->kernel_ver, v, (int)sizeof(st->kernel_ver));
            } else if (vu_stricmp(k, "kernel_crc") == 0 || vu_stricmp(k, "crc32") == 0) {
                ag_scpy(st->kernel_crc, v, (int)sizeof(st->kernel_crc));
            }
        }
    }

    st->valid_count = 0;
    for (int i = 0; i < VS_SNAP_SLOTS; ++i) {
        SnapSlot *sl = &st->slots[i];
        if (sl->slot_id == st->active_slot) sl->active = 1;
        if (sl->slot_id == st->booted_slot) sl->booted = 1;
        if (sl->valid) st->valid_count++;
    }
}

/* =========================================================================
 * Poll Orchestrator
 * ========================================================================= */

static void vs_poll_all(void) {
    for (int i = 0; i < SRC_COUNT; ++i) {
        vs_read_proc(i);
    }
    vs_parse_sysinfo();
    vs_parse_disks();
    vs_parse_files();
    vs_parse_mixer();
    vs_parse_telemetry();
    vs_parse_windows();
    vs_parse_vpkg_and_apps();
    vs_parse_snapshots();
    vs_rdtsc_sample(&g_vs.cpu, 150u);

    g_vs.poll_count++;
    vu_u32 now = (vu_u32)vibe_clock_ms();
    g_vs.last_poll_ms = now;
    g_vs.last_audio_ms = now;
}

/* =========================================================================
 * Spec Sheet Builder (/home/user/sysinfo.txt) & BMP Exporter
 * ========================================================================= */

static unsigned vs_build_spec_sheet(void) {
    StrBuf sb;
    sb_init(&sb, g_vs.export_buf, VS_EXPORT_CAP);

    const CpuInfo *c = &g_vs.cpu;
    const SysInfo *s = &g_vs.sys;

    sb_puts(&sb, "====================================================================\n");
    sb_puts(&sb, "  VibeSys Hardware, CPUID, Storage & System Specification Sheet\n");
    sb_puts(&sb, "====================================================================\n");
    sb_puts(&sb, "OS Build       : "); sb_puts(&sb, s->os_name); sb_putc(&sb, '\n');
    sb_puts(&sb, "RTC Timestamp  : "); sb_puts(&sb, s->rtc_date); sb_putc(&sb, ' ');
    sb_puts(&sb, s->rtc_time); sb_putc(&sb, '\n');
    sb_puts(&sb, "Uptime         : "); sb_uptime_hms(&sb, s->uptime_ms);
    sb_puts(&sb, " ("); sb_u64(&sb, s->uptime_ms); sb_puts(&sb, " ms)\n");
    sb_puts(&sb, "Memory         : "); sb_u64(&sb, s->memory_mib); sb_puts(&sb, " MiB\n");
    sb_puts(&sb, "Display / GPU  : "); sb_puts(&sb, s->screen_str);
    sb_puts(&sb, " @ "); sb_u64(&sb, s->refresh_hz); sb_puts(&sb, " Hz (");
    sb_puts(&sb, s->gpu_str); sb_puts(&sb, ", frame=");
    sb_u64(&sb, s->frame_ms); sb_puts(&sb, " ms)\n");

    sb_puts(&sb, "\n--- [1] LIVE CPUID & RDTSC HARDWARE TELEMETRY ---\n");
    sb_puts(&sb, "CPU Vendor     : "); sb_puts(&sb, c->vendor); sb_putc(&sb, '\n');
    sb_puts(&sb, "CPU Brand      : "); sb_puts(&sb, c->brand); sb_putc(&sb, '\n');
    sb_puts(&sb, "Signature      : Family "); sb_u64(&sb, c->family);
    sb_puts(&sb, ", Model "); sb_u64(&sb, c->model);
    sb_puts(&sb, ", Stepping "); sb_u64(&sb, c->stepping);
    sb_puts(&sb, " (EAX=0x"); sb_hex(&sb, c->leaf1_eax, 8); sb_puts(&sb, ")\n");
    sb_puts(&sb, "CPUID Leaves   : Basic=0x"); sb_hex(&sb, c->max_basic_leaf, 2);
    sb_puts(&sb, ", Extended=0x"); sb_hex(&sb, c->max_ext_leaf, 8); sb_putc(&sb, '\n');
    sb_puts(&sb, "Hypervisor     : ");
    if (c->has_hypervisor) {
        sb_puts(&sb, c->hypervisor[0] ? c->hypervisor : "Detected (CPUID ECX[31])");
    } else {
        sb_puts(&sb, "None (Bare Metal)");
    }
    sb_putc(&sb, '\n');
    sb_puts(&sb, "Addressing     : "); sb_u64(&sb, c->phys_bits);
    sb_puts(&sb, "-bit Physical / "); sb_u64(&sb, c->virt_bits); sb_puts(&sb, "-bit Virtual\n");
    sb_puts(&sb, "Cache / Line   : CLFLUSH="); sb_u64(&sb, c->clflush_bytes);
    sb_puts(&sb, " B, L2="); sb_u64(&sb, c->l2_size_kb);
    sb_puts(&sb, " KiB (line "); sb_u64(&sb, c->l2_line_bytes); sb_puts(&sb, " B)\n");
    sb_puts(&sb, "Logical CPUs   : max_id="); sb_u64(&sb, c->logical_max);
    sb_puts(&sb, ", APIC ID="); sb_u64(&sb, c->apic_id); sb_putc(&sb, '\n');
    sb_puts(&sb, "RDTSC Probe    : ");
    if (c->tsc_valid && c->tsc_khz > 0ull) {
        vu_u64 mhz = c->tsc_khz / 1000ull;
        vu_u64 tenths = (c->tsc_khz % 1000ull) / 100ull;
        sb_puts(&sb, "~"); sb_u64(&sb, mhz); sb_putc(&sb, '.'); sb_u64(&sb, tenths);
        sb_puts(&sb, " MHz ("); sb_u64(&sb, c->tsc_khz); sb_puts(&sb, " kHz)");
    } else {
        sb_puts(&sb, "calibrating");
    }
    sb_puts(&sb, ", TSC=0x"); sb_hex(&sb, c->tsc_last, 16); sb_putc(&sb, '\n');

    sb_puts(&sb, "ISA Features ("); sb_u64(&sb, (vu_u64)c->supported_count);
    sb_puts(&sb, "/16 supported):\n");
    for (int i = 0; i < VS_ISA_COUNT; ++i) {
        sb_puts(&sb, "  [");
        sb_puts(&sb, c->flags[i].supported ? "YES" : " no");
        sb_puts(&sb, "] ");
        sb_puts(&sb, c->flags[i].full_name);
        sb_putc(&sb, '\n');
    }
    sb_puts(&sb, "Raw Masks      : L1_ECX=0x"); sb_hex(&sb, c->leaf1_ecx, 8);
    sb_puts(&sb, " L1_EDX=0x"); sb_hex(&sb, c->leaf1_edx, 8);
    sb_puts(&sb, " L7_EBX=0x"); sb_hex(&sb, c->leaf7_ebx, 8);
    sb_puts(&sb, " E1_EDX=0x"); sb_hex(&sb, c->ext1_edx, 8); sb_putc(&sb, '\n');

    sb_puts(&sb, "\n--- [2] STORAGE, DISKS & VIBEFS ---\n");
    sb_puts(&sb, "Controller     : "); sb_puts(&sb, g_vs.disk_ctrl); sb_putc(&sb, '\n');
    sb_puts(&sb, "/proc/disks    : ");
    if (!g_vs.disks_proc_ok) {
        sb_puts(&sb, "unavailable (standby)\n");
    } else if (g_vs.disk_count == 0) {
        sb_puts(&sb, "0 drives reported\n");
    } else {
        sb_u64(&sb, (vu_u64)g_vs.disk_count); sb_puts(&sb, " drive(s) detected\n");
        for (int i = 0; i < g_vs.disk_count; ++i) {
            const DiskInfo *d = &g_vs.disks[i];
            sb_puts(&sb, "  "); sb_puts(&sb, d->dev);
            sb_puts(&sb, " ["); sb_puts(&sb, d->channel);
            sb_puts(&sb, "] "); sb_puts(&sb, d->type);
            sb_puts(&sb, " | "); sb_puts(&sb, d->model);
            sb_puts(&sb, " | "); sb_size_mib(&sb, d->size_mib, d->size_kb);
            sb_puts(&sb, " ("); sb_u64(&sb, d->sectors); sb_puts(&sb, " sectors) ");
            sb_puts(&sb, d->status); sb_putc(&sb, '\n');
        }
    }
    vu_u32 pct = (s->fs_max_nodes > 0u) ? ((s->fs_used_nodes * 100u) / s->fs_max_nodes) : 0u;
    sb_puts(&sb, "VibeFS Nodes   : "); sb_u64(&sb, s->fs_used_nodes);
    sb_puts(&sb, " / "); sb_u64(&sb, s->fs_max_nodes);
    sb_puts(&sb, " ("); sb_u64(&sb, pct); sb_puts(&sb, "%)\n");
    sb_puts(&sb, "VibeFS Files   : "); sb_u64(&sb, s->fs_files);
    sb_puts(&sb, " files, "); sb_size_bytes(&sb, s->fs_bytes);
    sb_puts(&sb, " (dirs="); sb_u64(&sb, (vu_u64)g_vs.file_dir_count);
    sb_puts(&sb, ", AppFS="); sb_u64(&sb, s->appfs_count); sb_puts(&sb, ")\n");

    sb_puts(&sb, "\n--- [3] AUDIO, SUBSYSTEMS & WINDOWS ---\n");
    sb_puts(&sb, "Audio Output   : "); sb_puts(&sb, g_vs.audio.output_name);
    sb_puts(&sb, g_vs.audio.available ? " (AVAILABLE)" : " (OFFLINE)"); sb_putc(&sb, '\n');
    sb_puts(&sb, "Master Mixer   : vol="); sb_u64(&sb, (vu_u64)g_vs.audio.master_vol);
    sb_puts(&sb, "% muted="); sb_u64(&sb, (vu_u64)g_vs.audio.master_muted);
    sb_puts(&sb, " peak="); sb_u64(&sb, (vu_u64)g_vs.audio.master_peak_l);
    sb_putc(&sb, '/'); sb_u64(&sb, (vu_u64)g_vs.audio.master_peak_r);
    sb_puts(&sb, " active_src="); sb_u64(&sb, (vu_u64)g_vs.audio.active_sources); sb_putc(&sb, '\n');
    for (int b = 0; b < VS_MAX_BUSES; ++b) {
        const AudioBus *bs = &g_vs.audio.buses[b];
        sb_puts(&sb, "  Bus "); sb_u64(&sb, (vu_u64)b); sb_putc(&sb, ' ');
        sb_puts(&sb, bs->name); sb_puts(&sb, ": vol="); sb_u64(&sb, (vu_u64)bs->vol);
        sb_puts(&sb, "% pan="); sb_i64(&sb, bs->pan);
        sb_puts(&sb, " mute="); sb_u64(&sb, (vu_u64)bs->muted);
        sb_puts(&sb, " solo="); sb_u64(&sb, (vu_u64)bs->solo); sb_putc(&sb, '\n');
    }
    const TelemInfo *t = &g_vs.telem;
    sb_puts(&sb, "Network / SSH  : rx="); sb_u64(&sb, t->net_rx_packets);
    sb_puts(&sb, " tx="); sb_u64(&sb, t->net_tx_packets);
    sb_puts(&sb, " http="); sb_u64(&sb, t->http_requests);
    sb_puts(&sb, " ssh_conn="); sb_u64(&sb, t->ssh_connects);
    sb_puts(&sb, " auth_ok="); sb_u64(&sb, t->ssh_auth_ok);
    sb_puts(&sb, " auth_fail="); sb_u64(&sb, t->ssh_auth_fail);
    sb_puts(&sb, " cmds="); sb_u64(&sb, t->ssh_commands); sb_putc(&sb, '\n');
    sb_puts(&sb, "Kernel / ELF64 : syscalls="); sb_u64(&sb, t->syscalls_total);
    sb_puts(&sb, " err="); sb_u64(&sb, t->syscall_errors);
    sb_puts(&sb, " x64_runs="); sb_u64(&sb, t->x64_launches);
    sb_puts(&sb, " faults="); sb_u64(&sb, t->x64_faults);
    sb_puts(&sb, " fs_r="); sb_u64(&sb, t->fs_reads);
    sb_puts(&sb, " fs_w="); sb_u64(&sb, t->fs_writes); sb_putc(&sb, '\n');
    sb_puts(&sb, "Open Windows   : "); sb_u64(&sb, (vu_u64)g_vs.win_count);
    sb_puts(&sb, " (open="); sb_u64(&sb, (vu_u64)g_vs.win_open_count);
    sb_puts(&sb, ", min="); sb_u64(&sb, (vu_u64)g_vs.win_min_count); sb_puts(&sb, ")\n");
    for (int i = 0; i < g_vs.win_count && i < 24; ++i) {
        sb_puts(&sb, "  #"); sb_u64(&sb, g_vs.wins[i].id);
        sb_puts(&sb, " desk="); sb_u64(&sb, g_vs.wins[i].desk);
        sb_puts(&sb, g_vs.wins[i].minimized ? " [MIN]  " : " [OPEN] ");
        sb_puts(&sb, g_vs.wins[i].title); sb_putc(&sb, '\n');
    }

    sb_puts(&sb, "\n--- [4] PACKAGES & BOOTLOADER SNAPSHOTS ---\n");
    sb_puts(&sb, "VPKG Store     : "); sb_puts(&sb, g_vs.vpkg_status);
    sb_puts(&sb, " (installed="); sb_u64(&sb, (vu_u64)g_vs.pkg_vpkg_count);
    sb_puts(&sb, ", base_bin="); sb_u64(&sb, g_vs.vpkg_base_bin);
    sb_puts(&sb, ", used_sec="); sb_u64(&sb, g_vs.vpkg_used_sectors);
    sb_putc(&sb, '/'); sb_u64(&sb, g_vs.vpkg_data_sectors); sb_puts(&sb, ")\n");
    for (int i = 0; i < g_vs.pkg_count && i < 40; ++i) {
        const PkgEntry *pe = &g_vs.pkgs[i];
        if (!pe->is_vpkg && i >= 16) continue;
        sb_puts(&sb, "  "); sb_puts(&sb, pe->name);
        sb_puts(&sb, " v"); sb_puts(&sb, pe->version);
        sb_puts(&sb, " ["); sb_puts(&sb, pe->source);
        sb_puts(&sb, "] "); sb_size_bytes(&sb, pe->bytes);
        sb_puts(&sb, " crc="); sb_puts(&sb, pe->crc_hex); sb_putc(&sb, '\n');
    }
    sb_puts(&sb, "Snapshots      : ");
    sb_puts(&sb, g_vs.snap.loaded ? "LIVE" : "standby");
    sb_puts(&sb, " active="); sb_u64(&sb, (vu_u64)g_vs.snap.active_slot);
    sb_puts(&sb, " booted="); sb_u64(&sb, (vu_u64)g_vs.snap.booted_slot);
    sb_puts(&sb, " menu="); sb_puts(&sb, g_vs.snap.menu_enabled ? "ON" : "OFF");
    sb_putc(&sb, '\n');
    for (int i = 0; i < VS_SNAP_SLOTS; ++i) {
        const SnapSlot *sl = &g_vs.snap.slots[i];
        sb_puts(&sb, "  Slot "); sb_u64(&sb, (vu_u64)sl->slot_id);
        sb_puts(&sb, ": ["); sb_puts(&sb, sl->status);
        sb_puts(&sb, "] label="); sb_puts(&sb, sl->label);
        sb_puts(&sb, " ver="); sb_puts(&sb, sl->version);
        sb_puts(&sb, " crc="); sb_puts(&sb, sl->crc_hex);
        if (sl->active) sb_puts(&sb, " *ACTIVE");
        if (sl->booted) sb_puts(&sb, " *BOOTED");
        sb_putc(&sb, '\n');
    }

    if (sb.truncated && sb.cap > 48u) {
        static const char trunc[] = "\n... [spec sheet truncated at 64 KiB]\n";
        unsigned tl = (unsigned)vu_strlen(trunc);
        unsigned st = sb.cap - tl - 1u;
        vu_memcpy(sb.buf + st, trunc, tl);
        sb.buf[st + tl] = 0;
        sb.len = st + tl;
    }
    return sb.len;
}

static long vs_save_unique_text(const char *base_no_ext, const char *ext,
                                const char *data, unsigned len,
                                char *saved_path, int saved_cap) {
    char path[128];
    StrBuf sb;
    sb_init(&sb, path, (unsigned)sizeof(path));
    sb_puts(&sb, base_no_ext);
    sb_puts(&sb, ext);
    long rc = vibe_save_file(path, data, len);
    if (rc >= 0) {
        ag_scpy(saved_path, path, saved_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;
    for (unsigned idx = 2u; idx <= 99u; ++idx) {
        sb_init(&sb, path, (unsigned)sizeof(path));
        sb_puts(&sb, base_no_ext);
        sb_putc(&sb, '-');
        sb_u64(&sb, idx);
        sb_puts(&sb, ext);
        rc = vibe_save_file(path, data, len);
        if (rc >= 0) {
            ag_scpy(saved_path, path, saved_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long vs_save_unique_bmp(const char *base_no_ext, char *saved_path, int saved_cap) {
    char path[128];
    StrBuf sb;
    sb_init(&sb, path, (unsigned)sizeof(path));
    sb_puts(&sb, base_no_ext);
    sb_puts(&sb, ".bmp");
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        ag_scpy(saved_path, path, saved_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;
    for (unsigned idx = 2u; idx <= 99u; ++idx) {
        sb_init(&sb, path, (unsigned)sizeof(path));
        sb_puts(&sb, base_no_ext);
        sb_putc(&sb, '-');
        sb_u64(&sb, idx);
        sb_puts(&sb, ".bmp");
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            ag_scpy(saved_path, path, saved_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void vs_export_spec_interactive(void) {
    unsigned len = vs_build_spec_sheet();
    char saved[128];
    saved[0] = 0;
    long rc = vs_save_unique_text("/home/user/sysinfo", ".txt",
                                  g_vs.export_buf, len, saved, (int)sizeof(saved));
    if (rc >= 0) {
        char msg[96];
        StrBuf sb;
        sb_init(&sb, msg, (unsigned)sizeof(msg));
        sb_puts(&sb, "Exported spec sheet: ");
        sb_puts(&sb, saved);
        sb_puts(&sb, " (");
        sb_u64(&sb, len);
        sb_puts(&sb, " B)");
        vs_set_status(msg);
        vs_set_badge("SPEC SAVED", 1800u);
    } else {
        vs_set_status("Export failed: cannot write /home/user/sysinfo.txt");
        vs_set_badge("SPEC ERR", 1800u);
    }
}

static void vs_export_bmp_interactive(void) {
    char saved[128];
    saved[0] = 0;
    long rc = vs_save_unique_bmp("/home/user/vibesys", saved, (int)sizeof(saved));
    if (rc > 54) {
        char msg[96];
        StrBuf sb;
        sb_init(&sb, msg, (unsigned)sizeof(msg));
        sb_puts(&sb, "Saved screenshot: ");
        sb_puts(&sb, saved);
        vs_set_status(msg);
        vs_set_badge("BMP SAVED", 1800u);
    } else {
        vs_set_status("BMP export failed: cannot write /home/user/vibesys.bmp");
        vs_set_badge("BMP ERR", 1800u);
    }
}

/* =========================================================================
 * UI Drawing Primitives (Badges, Bars, Glowing VibeOS Emblem)
 * ========================================================================= */

static void vs_draw_pill(int x, int y, int w, int h, const char *text,
                         unsigned bg, unsigned bd, unsigned fg) {
    ag_panel(x, y, w, h, bg, bd);
    int tw = ag_slen(text) * 6;
    int tx = x + (w - tw) / 2;
    int ty = y + (h - 7) / 2;
    if (tx < x + 3) tx = x + 3;
    ag_text_clip(tx, ty, w - 4, text, fg);
}

static void vs_draw_section_hdr(int x, int y, int w, const char *title,
                                unsigned accent, const char *right_pill,
                                unsigned pill_col) {
    ag_grad_h(x + 1, y + 1, w - 2, 17, 0x162033u, 0x1c2840u);
    ag_rect(x + 1, y + 18, w - 2, 1, AG_BORDER);
    ag_rect(x + 6, y + 5, 3, 9, accent);
    int pw = 0;
    if (right_pill && right_pill[0]) {
        pw = ag_slen(right_pill) * 6 + 10;
        if (pw > 160) pw = 160;
        vs_draw_pill(x + w - pw - 5, y + 3, pw, 13, right_pill,
                     ag_blend(AG_WELL, pill_col, 48), pill_col, pill_col);
    }
    int max_tw = w - 20 - (pw > 0 ? pw + 8 : 0);
    if (max_tw > 12) ag_text_clip(x + 13, y + 6, max_tw, title, AG_TEXT);
}

static void vs_draw_bar(int x, int y, int w, int h, int pct, unsigned col) {
    pct = ag_clamp(pct, 0, 100);
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    int inner = w - 2;
    int fill = (inner * pct) / 100;
    if (fill > 0) {
        ag_grad_h(x + 1, y + 1, fill, h - 2, ag_blend(col, 0x0b1220u, 70), col);
    }
}

static void vs_draw_vibeos_emblem(int x, int y, int w, int h) {
    ag_grad_v(x, y, w, h, 0x111a2eu, 0x0b101cu);
    ag_frame(x, y, w, h, AG_BORDER2);
    ag_rect(x + 1, y + 1, w - 2, 2, VS_COL_CYAN);

    int cx = x + w / 2;
    int cy = y + 42;

    /* Concentric cyan/violet atmospheric glow rings */
    int pulse = (int)(g_vs.frame_tick & 31u);
    if (pulse > 16) pulse = 32 - pulse;
    for (int r = 34; r >= 8; r -= 2) {
        int a = ((36 - r) * (20 + pulse / 2)) / 36;
        unsigned col = (r > 22) ? VS_COL_VIOLET : VS_COL_CYAN;
        for (int dy = -r; dy <= r; ++dy) {
            int py = cy + dy;
            if (py <= y + 2 || py >= y + h - 2) continue;
            int dx = (int)ag_isqrt((unsigned)(r * r - dy * dy));
            ag_px_a(cx - dx, py, col, a * 2);
            ag_px_a(cx + dx, py, col, a * 2);
        }
    }
    /* Inner luminous core disc */
    ag_fill_circle(cx, cy, 24, 0x0f1c32u);
    ag_circle(cx, cy, 25, ag_blend(VS_COL_CYAN, VS_COL_VIOLET, 96));
    ag_circle(cx, cy, 24, VS_COL_CYAN);

    /* Stylized crystal 'V' emblem */
    ag_tri(cx - 14, cy - 11, cx - 6, cy - 11, cx, cy + 13, VS_COL_CYAN);
    ag_tri(cx + 14, cy - 11, cx + 6, cy - 11, cx, cy + 13, VS_COL_VIOLET);
    ag_tri(cx - 6, cy - 11, cx + 6, cy - 11, cx, cy + 4, 0x0f1c32u);
    ag_thick_line(cx - 12, cy - 10, cx, cy + 12, 1, 0x9be7ffu);
    ag_thick_line(cx + 12, cy - 10, cx, cy + 12, 1, 0xd8b4feu);
    ag_fill_circle(cx, cy - 13, 2, 0xffffffu);

    /* Crisp title & architecture subtitle below emblem */
    const char *title = g_vs.sys.os_name[0] ? g_vs.sys.os_name : "VibeOS 0.3";
    int tw = ag_slen(title) * 6;
    ag_text(cx - tw / 2, y + 76, title, 0xffffffu);
    ag_text(cx - 36, y + 90, "x86-64 ELF64", VS_COL_TEAL);
}

/* =========================================================================
 * Tab 1: Overview & CPU
 * ========================================================================= */

static void vs_draw_tab_overview(void) {
    const CpuInfo *c = &g_vs.cpu;
    const SysInfo *s = &g_vs.sys;

    /* 1. Top-Left: Glowing VibeOS Badge (x=6..157, y=50..157, w=152, h=108) */
    vs_draw_vibeos_emblem(6, 50, 152, 108);

    /* 2. Top-Right: Live CPUID Processor Identity Card (x=164..633, y=50..157, w=470, h=108) */
    int cx = 164, cy = 50, cw = 470, ch = 108;
    ag_panel(cx, cy, cw, ch, AG_PANEL, AG_BORDER);

    char hv_pill[24];
    unsigned hv_col = VS_COL_CYAN;
    if (c->has_hypervisor) {
        StrBuf sb;
        sb_init(&sb, hv_pill, (unsigned)sizeof(hv_pill));
        sb_puts(&sb, "VM:");
        if (vs_contains_ci(c->hypervisor, "TCG")) sb_puts(&sb, "QEMU-TCG");
        else if (vs_contains_ci(c->hypervisor, "KVM")) sb_puts(&sb, "KVM");
        else if (vs_contains_ci(c->hypervisor, "VMware")) sb_puts(&sb, "VMWARE");
        else if (vs_contains_ci(c->hypervisor, "VBox")) sb_puts(&sb, "VBOX");
        else if (c->hypervisor[0]) sb_puts(&sb, c->hypervisor);
        else sb_puts(&sb, "HYPERVISOR");
        hv_col = VS_COL_VIOLET;
    } else {
        ag_scpy(hv_pill, "BARE METAL", (int)sizeof(hv_pill));
        hv_col = VS_COL_GREEN;
    }
    vs_draw_section_hdr(cx, cy, cw, "LIVE CPUID PROCESSOR IDENTITY", VS_COL_CYAN, hv_pill, hv_col);

    /* Brand string highlight bar */
    ag_panel(cx + 8, cy + 23, cw - 16, 20, AG_WELL, AG_BORDER);
    ag_rect(cx + 9, cy + 24, 3, 18, VS_COL_CYAN);
    ag_text_clip(cx + 16, cy + 30, cw - 28, c->brand, 0xffffffu);

    /* Row 1: Vendor | Family/Model/Stepping | Leaves */
    ag_text(cx + 10, cy + 50, "VENDOR:", AG_MUTED);
    ag_text_clip(cx + 56, cy + 50, 108, c->vendor, VS_COL_TEAL);

    char sig_buf[36];
    {
        StrBuf sb;
        sb_init(&sb, sig_buf, (unsigned)sizeof(sig_buf));
        sb_puts(&sb, "F:"); sb_u64(&sb, c->family);
        sb_puts(&sb, " M:"); sb_u64(&sb, c->model);
        sb_puts(&sb, " S:"); sb_u64(&sb, c->stepping);
    }
    ag_text(cx + 170, cy + 50, "SIG:", AG_MUTED);
    ag_text(cx + 196, cy + 50, sig_buf, AG_TEXT);

    char leaf_buf[32];
    {
        StrBuf sb;
        sb_init(&sb, leaf_buf, (unsigned)sizeof(leaf_buf));
        sb_puts(&sb, "0x"); sb_hex(&sb, c->max_basic_leaf, 2);
        sb_puts(&sb, " / 0x"); sb_hex(&sb, c->max_ext_leaf, 8);
    }
    ag_text(cx + 304, cy + 50, "LEAF:", AG_MUTED);
    ag_text(cx + 336, cy + 50, leaf_buf, AG_TEXT);

    /* Row 2: Addressing | CLFLUSH | L2 Cache */
    char addr_buf[24];
    {
        StrBuf sb;
        sb_init(&sb, addr_buf, (unsigned)sizeof(addr_buf));
        sb_u64(&sb, c->phys_bits); sb_puts(&sb, "p/");
        sb_u64(&sb, c->virt_bits); sb_puts(&sb, "v bit");
    }
    ag_text(cx + 10, cy + 66, "ADDR:", AG_MUTED);
    ag_text(cx + 44, cy + 66, addr_buf, AG_TEXT);

    char cl_buf[20];
    {
        StrBuf sb;
        sb_init(&sb, cl_buf, (unsigned)sizeof(cl_buf));
        sb_u64(&sb, c->clflush_bytes); sb_puts(&sb, " B");
    }
    ag_text(cx + 170, cy + 66, "LINE:", AG_MUTED);
    ag_text(cx + 202, cy + 66, cl_buf, AG_TEXT);

    char l2_buf[28];
    {
        StrBuf sb;
        sb_init(&sb, l2_buf, (unsigned)sizeof(l2_buf));
        if (c->l2_size_kb > 0u) {
            sb_u64(&sb, c->l2_size_kb); sb_puts(&sb, " KiB");
        } else {
            sb_puts(&sb, "N/A");
        }
        sb_puts(&sb, "  APIC:"); sb_u64(&sb, c->apic_id);
    }
    ag_text(cx + 304, cy + 66, "L2:", AG_MUTED);
    ag_text(cx + 324, cy + 66, l2_buf, AG_TEXT);

    /* Row 3: Live RDTSC Clock Probe Strip */
    ag_panel(cx + 8, cy + 81, cw - 16, 20, AG_WELL, AG_BORDER);
    ag_text(cx + 14, cy + 88, "RDTSC:", VS_COL_AMBER);
    char tsc_buf[48];
    {
        StrBuf sb;
        sb_init(&sb, tsc_buf, (unsigned)sizeof(tsc_buf));
        if (c->tsc_valid && c->tsc_khz > 0ull) {
            vu_u64 mhz = c->tsc_khz / 1000ull;
            vu_u64 d1 = (c->tsc_khz % 1000ull) / 100ull;
            sb_puts(&sb, "~"); sb_u64(&sb, mhz); sb_putc(&sb, '.'); sb_u64(&sb, d1);
            sb_puts(&sb, " MHz");
        } else {
            sb_puts(&sb, "probing...");
        }
        sb_puts(&sb, "  0x");
        sb_hex(&sb, c->tsc_last, 12);
    }
    ag_text_clip(cx + 54, cy + 88, 286, tsc_buf, AG_TEXT);

    /* Mini live clock activity gauge on right of RDTSC strip */
    int gx = cx + cw - 122;
    int gy = cy + 85;
    ag_panel(gx, gy, 108, 12, 0x090d14u, AG_BORDER);
    int gpct = 0;
    if (c->tsc_valid && c->tsc_khz > 0ull) {
        vu_u64 mhz = c->tsc_khz / 1000ull;
        gpct = ag_clamp((int)((mhz * 100ull) / 4500ull), 8, 100);
    } else {
        gpct = 20 + (int)((g_vs.frame_tick * 5u) % 60u);
    }
    int gw = (104 * gpct) / 100;
    ag_grad_h(gx + 2, gy + 2, gw, 8, VS_COL_AMBER, VS_COL_CYAN);

    /* 3. Middle Panel: 16 Green/Dim ISA Capability Badges (x=6..633, y=164..247, w=628, h=84) */
    int ix = 6, iy = 164, iw = 628, ih = 84;
    ag_panel(ix, iy, iw, ih, AG_PANEL, AG_BORDER);
    char isa_pill[24];
    {
        StrBuf sb;
        sb_init(&sb, isa_pill, (unsigned)sizeof(isa_pill));
        sb_u64(&sb, (vu_u64)c->supported_count);
        sb_puts(&sb, " / 16 ACTIVE");
    }
    vs_draw_section_hdr(ix, iy, iw, "x86-64 ISA CAPABILITY MATRIX (LIVE CPUID)",
                        VS_COL_GREEN, isa_pill, VS_COL_GREEN);

    /* 8 columns x 2 rows = 16 badges (w=72, h=24, gap_x=5, gap_y=6) */
    for (int i = 0; i < VS_ISA_COUNT; ++i) {
        int col = i & 7;
        int row = i >> 3;
        int bx = ix + 8 + col * 77;
        int by = iy + 24 + row * 29;
        int on = c->flags[i].supported;

        unsigned bg = on ? VS_COL_BADGE_ON_BG : VS_COL_BADGE_OFF_BG;
        unsigned bd = on ? VS_COL_BADGE_ON_BD : VS_COL_BADGE_OFF_BD;
        unsigned fg = on ? 0xdcfce7u : VS_COL_DIM;

        ag_panel(bx, by, 72, 24, bg, bd);
        if (on) {
            ag_rect(bx + 1, by + 1, 70, 2, VS_COL_GREEN);
            ag_fill_circle(bx + 9, by + 12, 3, VS_COL_GREEN);
        } else {
            ag_circle(bx + 9, by + 12, 3, VS_COL_DIM);
        }
        ag_text_clip(bx + 17, by + 9, 52, c->flags[i].short_name, fg);
    }

    /* 4. Bottom Row: 4 Live Metric Cards (RAM, Display, Uptime, OS Build) y=254..336, h=82 */
    int card_y = 254, card_h = 82, card_w = 152;

    /* Card 1: RAM / Memory */
    int c1x = 6;
    ag_panel(c1x, card_y, card_w, card_h, AG_PANEL, AG_BORDER);
    ag_rect(c1x + 1, card_y + 1, card_w - 2, 2, VS_COL_CYAN);
    ag_text(c1x + 8, card_y + 8, "MEMORY / RAM", AG_MUTED);
    {
        char mb[24];
        StrBuf sb;
        sb_init(&sb, mb, (unsigned)sizeof(mb));
        if (s->memory_mib > 0u) {
            sb_u64(&sb, s->memory_mib); sb_puts(&sb, " MiB");
        } else {
            sb_puts(&sb, "-- MiB");
        }
        ag_text_s(c1x + 8, card_y + 24, mb, 0xffffffu, 2);
    }
    ag_text(c1x + 8, card_y + 49, "ELF64 Slot: 64 MiB", VS_COL_CYAN);
    {
        char sub[28];
        StrBuf sb;
        sb_init(&sb, sub, (unsigned)sizeof(sub));
        sb_puts(&sb, "Addr: "); sb_u64(&sb, c->phys_bits);
        sb_puts(&sb, "b phys / "); sb_u64(&sb, c->virt_bits); sb_putc(&sb, 'b');
        ag_text_clip(c1x + 8, card_y + 64, card_w - 14, sub, AG_MUTED);
    }

    /* Card 2: Display & GPU */
    int c2x = 164;
    ag_panel(c2x, card_y, card_w, card_h, AG_PANEL, AG_BORDER);
    ag_rect(c2x + 1, card_y + 1, card_w - 2, 2, VS_COL_VIOLET);
    ag_text(c2x + 8, card_y + 8, "DISPLAY & GPU", AG_MUTED);
    ag_text_s(c2x + 8, card_y + 24, s->screen_str, 0xffffffu,
              ag_slen(s->screen_str) <= 11 ? 2 : 1);
    {
        char g1[28], g2[28];
        StrBuf sb;
        sb_init(&sb, g1, (unsigned)sizeof(g1));
        sb_puts(&sb, "GPU: "); sb_puts(&sb, s->gpu_str);
        sb_puts(&sb, " @ "); sb_u64(&sb, s->refresh_hz); sb_puts(&sb, "Hz");
        ag_text_clip(c2x + 8, card_y + 49, card_w - 14, g1, VS_COL_VIOLET);

        sb_init(&sb, g2, (unsigned)sizeof(g2));
        sb_puts(&sb, "Frame: "); sb_u64(&sb, s->frame_ms);
        sb_puts(&sb, "ms  #"); sb_u64(&sb, s->frames);
        ag_text_clip(c2x + 8, card_y + 64, card_w - 14, g2, AG_MUTED);
    }

    /* Card 3: Uptime & RTC */
    int c3x = 322;
    ag_panel(c3x, card_y, card_w, card_h, AG_PANEL, AG_BORDER);
    ag_rect(c3x + 1, card_y + 1, card_w - 2, 2, VS_COL_GREEN);
    ag_text(c3x + 8, card_y + 8, "UPTIME & RTC", AG_MUTED);
    {
        char up[20];
        StrBuf sb;
        sb_init(&sb, up, (unsigned)sizeof(up));
        sb_uptime_hms(&sb, s->uptime_ms);
        ag_text_s(c3x + 8, card_y + 24, up, 0xffffffu, 2);

        char d1[28], d2[28];
        sb_init(&sb, d1, (unsigned)sizeof(d1));
        sb_puts(&sb, "Date: "); sb_puts(&sb, s->rtc_date);
        ag_text_clip(c3x + 8, card_y + 49, card_w - 14, d1, VS_COL_GREEN);

        sb_init(&sb, d2, (unsigned)sizeof(d2));
        sb_puts(&sb, "Time: "); sb_puts(&sb, s->rtc_time);
        ag_text_clip(c3x + 8, card_y + 64, card_w - 14, d2, AG_MUTED);
    }

    /* Card 4: OS Build & VibeFS */
    int c4x = 480;
    ag_panel(c4x, card_y, card_w, card_h, AG_PANEL, AG_BORDER);
    ag_rect(c4x + 1, card_y + 1, card_w - 2, 2, VS_COL_AMBER);
    ag_text(c4x + 8, card_y + 8, "OS BUILD & VFS", AG_MUTED);
    ag_text_s(c4x + 8, card_y + 24, s->os_name, 0xffffffu,
              ag_slen(s->os_name) <= 11 ? 2 : 1);
    {
        char o1[28], o2[28];
        StrBuf sb;
        sb_init(&sb, o1, (unsigned)sizeof(o1));
        sb_puts(&sb, "VFS: "); sb_u64(&sb, s->fs_used_nodes);
        sb_putc(&sb, '/'); sb_u64(&sb, s->fs_max_nodes);
        sb_puts(&sb, " nodes");
        ag_text_clip(c4x + 8, card_y + 49, card_w - 14, o1, VS_COL_AMBER);

        sb_init(&sb, o2, (unsigned)sizeof(o2));
        sb_puts(&sb, "Files:"); sb_u64(&sb, s->fs_files);
        sb_puts(&sb, "  Apps:"); sb_u64(&sb, s->appfs_count);
        ag_text_clip(c4x + 8, card_y + 64, card_w - 14, o2, AG_MUTED);
    }
}

/* =========================================================================
 * Tab 2: Storage & Disks
 * ========================================================================= */

static void vs_draw_tab_storage(int clicked, int mx, int my) {
    const SysInfo *s = &g_vs.sys;

    /* 1. Top Panel: IDE / ATA / ATAPI Hardware Drives (/proc/disks) y=50..185, h=136 */
    int dx = 6, dy = 50, dw = 628, dh = 136;
    ag_panel(dx, dy, dw, dh, AG_PANEL, AG_BORDER);

    char dp_pill[24];
    unsigned dp_col = VS_COL_AMBER;
    if (g_vs.disks_proc_ok) {
        StrBuf sb;
        sb_init(&sb, dp_pill, (unsigned)sizeof(dp_pill));
        sb_u64(&sb, (vu_u64)g_vs.disk_count);
        sb_puts(&sb, " DRIVES");
        dp_col = g_vs.disk_count > 0 ? VS_COL_GREEN : VS_COL_AMBER;
    } else {
        ag_scpy(dp_pill, "STANDBY", (int)sizeof(dp_pill));
    }
    vs_draw_section_hdr(dx, dy, dw, "HARDWARE STORAGE & IDE/ATA/ATAPI DRIVES (/proc/disks)",
                        VS_COL_CYAN, dp_pill, dp_col);

    /* Column header strip */
    ag_rect(dx + 2, dy + 20, dw - 4, 14, 0x121927u);
    ag_text(dx + 8,   dy + 24, "DEVICE",   AG_MUTED);
    ag_text(dx + 74,  dy + 24, "CHANNEL",  AG_MUTED);
    ag_text(dx + 142, dy + 24, "TYPE",     AG_MUTED);
    ag_text(dx + 194, dy + 24, "HARDWARE MODEL", AG_MUTED);
    ag_text(dx + 430, dy + 24, "CAPACITY", AG_MUTED);
    ag_text(dx + 500, dy + 24, "SECTORS",  AG_MUTED);
    ag_text(dx + 572, dy + 24, "STATE",    AG_MUTED);

    if (g_vs.disks_proc_ok && g_vs.disk_count > 0) {
        int vis = 6;
        int max_sc = g_vs.disk_count > vis ? g_vs.disk_count - vis : 0;
        g_vs.disk_scroll = ag_clamp(g_vs.disk_scroll, 0, max_sc);

        for (int r = 0; r < vis && (g_vs.disk_scroll + r) < g_vs.disk_count; ++r) {
            const DiskInfo *d = &g_vs.disks[g_vs.disk_scroll + r];
            int ry = dy + 36 + r * 16;
            if (r & 1) ag_rect(dx + 2, ry, dw - 4, 16, VS_COL_ROW_ALT);

            ag_text_clip(dx + 8, ry + 4, 62, d->dev, VS_COL_CYAN);
            ag_text_clip(dx + 74, ry + 4, 64, d->channel, AG_MUTED);

            unsigned tcol = VS_COL_GREEN;
            if (vs_contains_ci(d->type, "ATAPI") || vs_contains_ci(d->type, "CD")) tcol = VS_COL_AMBER;
            else if (vs_contains_ci(d->type, "NVME") || vs_contains_ci(d->type, "VIRT")) tcol = VS_COL_VIOLET;
            vs_draw_pill(dx + 140, ry + 2, 46, 12, d->type,
                         ag_blend(AG_WELL, tcol, 48), tcol, tcol);

            ag_text_clip(dx + 194, ry + 4, 230, d->model, 0xffffffu);

            char cap_s[20], sec_s[20];
            StrBuf sb;
            sb_init(&sb, cap_s, (unsigned)sizeof(cap_s));
            sb_size_mib(&sb, d->size_mib, d->size_kb);
            ag_text_clip(dx + 430, ry + 4, 66, cap_s, VS_COL_TEAL);

            sb_init(&sb, sec_s, (unsigned)sizeof(sec_s));
            if (d->sectors > 0ull) sb_u64(&sb, d->sectors);
            else sb_puts(&sb, "--");
            ag_text_clip(dx + 500, ry + 4, 68, sec_s, AG_TEXT);

            unsigned scol = vs_contains_ci(d->status, "ERR") ? VS_COL_RED
                          : (vs_contains_ci(d->status, "NO") ? VS_COL_AMBER : VS_COL_GREEN);
            ag_text_clip(dx + 572, ry + 4, 52, d->status, scol);
        }
    } else {
        /* Clean fallback info when /proc/disks is not exposed by running kernel */
        ag_panel(dx + 10, dy + 42, dw - 20, 44, AG_WELL, AG_BORDER);
        ag_text(dx + 20, dy + 50,
                g_vs.disks_proc_ok ? "/proc/disks reported 0 attached drives."
                                   : "/proc/disks not exposed by kernel (ENOENT) - displaying live sysinfo volume:",
                VS_COL_AMBER);
        ag_text(dx + 20, dy + 66,
                "Controller: Legacy Primary IDE (0x1F0)   Volume: VibeFS + Read-Only AppFS",
                AG_MUTED);

        int ry = dy + 94;
        ag_rect(dx + 2, ry, dw - 4, 18, VS_COL_ROW_ALT);
        ag_text(dx + 8, ry + 5, "ide0:0", VS_COL_CYAN);
        ag_text(dx + 74, ry + 5, "pri/mst", AG_MUTED);
        vs_draw_pill(dx + 140, ry + 3, 46, 12, "IDE",
                     ag_blend(AG_WELL, VS_COL_CYAN, 48), VS_COL_CYAN, VS_COL_CYAN);
        ag_text(dx + 194, ry + 5, "VibeOS Boot Volume (via /proc/sysinfo)", AG_TEXT);
        char fsb[24];
        StrBuf sb;
        sb_init(&sb, fsb, (unsigned)sizeof(fsb));
        sb_size_bytes(&sb, s->fs_bytes);
        ag_text(dx + 430, ry + 5, fsb, VS_COL_TEAL);
        ag_text(dx + 500, ry + 5, "VibeFS", AG_MUTED);
        ag_text(dx + 572, ry + 5, "MOUNTED", VS_COL_GREEN);
    }

    /* 2. Middle Bar: VibeFS Utilization (x=6..633, y=192..243, w=628, h=52) */
    int ux = 6, uy = 192, uw = 628, uh = 52;
    ag_panel(ux, uy, uw, uh, AG_PANEL, AG_BORDER);

    int node_pct = (s->fs_max_nodes > 0u)
                   ? (int)((s->fs_used_nodes * 100u) / s->fs_max_nodes) : 0;
    unsigned bar_col = node_pct >= 90 ? VS_COL_RED
                     : (node_pct >= 70 ? VS_COL_AMBER : VS_COL_CYAN);

    char u_hdr[96];
    {
        StrBuf sb;
        sb_init(&sb, u_hdr, (unsigned)sizeof(u_hdr));
        sb_puts(&sb, "VIBEFS UTILIZATION: ");
        sb_u64(&sb, s->fs_used_nodes); sb_putc(&sb, '/'); sb_u64(&sb, s->fs_max_nodes);
        sb_puts(&sb, " nodes ("); sb_u64(&sb, (vu_u64)node_pct); sb_puts(&sb, "%)");
    }
    ag_text(ux + 10, uy + 7, u_hdr, AG_TEXT);

    char u_right[64];
    {
        StrBuf sb;
        sb_init(&sb, u_right, (unsigned)sizeof(u_right));
        sb_puts(&sb, "Files:"); sb_u64(&sb, s->fs_files);
        sb_puts(&sb, "  Data:"); sb_size_bytes(&sb, s->fs_bytes);
        sb_puts(&sb, "  AppFS:"); sb_u64(&sb, s->appfs_count);
    }
    int urw = ag_slen(u_right) * 6;
    ag_text(ux + uw - urw - 10, uy + 7, u_right, VS_COL_TEAL);

    vs_draw_bar(ux + 10, uy + 20, uw - 20, 14, node_pct, bar_col);
    {
        char pct_s[16];
        StrBuf sb;
        sb_init(&sb, pct_s, (unsigned)sizeof(pct_s));
        sb_u64(&sb, (vu_u64)node_pct); sb_puts(&sb, "% USED");
        ag_text(ux + uw / 2 - 22, uy + 24, pct_s, 0xffffffu);
    }

    char u_sub[96];
    {
        StrBuf sb;
        sb_init(&sb, u_sub, (unsigned)sizeof(u_sub));
        sb_puts(&sb, "Scanned /proc/files: ");
        sb_u64(&sb, (vu_u64)g_vs.file_reg_count); sb_puts(&sb, " files, ");
        sb_u64(&sb, (vu_u64)g_vs.file_dir_count); sb_puts(&sb, " dirs, ");
        sb_size_bytes(&sb, g_vs.file_total_bytes);
        sb_puts(&sb, " total   (F: Sort, J/K: Scroll)");
    }
    ag_text(ux + 10, uy + 39, u_sub, AG_MUTED);

    /* 3. Bottom Panel: /proc/files Explorer (x=6..633, y=250..336, w=628, h=87) */
    int fx = 6, fy = 250, fw = 628, fh = 87;
    ag_panel(fx, fy, fw, fh, AG_PANEL, AG_BORDER);
    ag_grad_h(fx + 1, fy + 1, fw - 2, 17, 0x162033u, 0x1c2840u);
    ag_rect(fx + 1, fy + 18, fw - 2, 1, AG_BORDER);
    ag_rect(fx + 6, fy + 5, 3, 9, VS_COL_TEAL);
    ag_text(fx + 13, fy + 6, "VIBEFS FILESYSTEM ENTRIES (/proc/files)", AG_TEXT);

    if (ag_button(fx + fw - 134, fy + 2, 74, 15,
                  g_vs.file_sort_size ? "SORT:SIZE" : "SORT:PATH",
                  g_vs.file_sort_size, VS_COL_TEAL, clicked, mx, my)) {
        g_vs.file_sort_size = !g_vs.file_sort_size;
        vs_sort_files();
        g_vs.file_scroll = 0;
    }
    if (ag_button(fx + fw - 56, fy + 2, 24, 15, "UP", 0, VS_COL_CYAN, clicked, mx, my)) {
        g_vs.file_scroll = ag_max(0, g_vs.file_scroll - 4);
    }
    if (ag_button(fx + fw - 29, fy + 2, 24, 15, "DN", 0, VS_COL_CYAN, clicked, mx, my)) {
        int max_sc = g_vs.file_count > 5 ? g_vs.file_count - 5 : 0;
        g_vs.file_scroll = ag_min(max_sc, g_vs.file_scroll + 4);
    }

    int fvis = 5;
    int fmax = g_vs.file_count > fvis ? g_vs.file_count - fvis : 0;
    g_vs.file_scroll = ag_clamp(g_vs.file_scroll, 0, fmax);

    if (g_vs.file_count == 0) {
        ag_text(fx + 14, fy + 44, "/proc/files empty or unavailable.", AG_MUTED);
    } else {
        for (int r = 0; r < fvis && (g_vs.file_scroll + r) < g_vs.file_count; ++r) {
            const FileEntry *fe = &g_vs.files[g_vs.file_scroll + r];
            int ry = fy + 21 + r * 13;
            if (r & 1) ag_rect(fx + 2, ry, fw - 4, 13, VS_COL_ROW_ALT);

            vs_draw_pill(fx + 6, ry + 1, 34, 11, fe->is_dir ? "DIR" : "FILE",
                         fe->is_dir ? 0x102438u : 0x0f2b1eu,
                         fe->is_dir ? VS_COL_CYAN : VS_COL_GREEN,
                         fe->is_dir ? VS_COL_CYAN : VS_COL_GREEN);
            ag_text_clip(fx + 46, ry + 3, 354, fe->path, fe->is_dir ? VS_COL_CYAN : AG_TEXT);

            char szs[20];
            StrBuf sb;
            sb_init(&sb, szs, (unsigned)sizeof(szs));
            if (fe->is_dir) sb_puts(&sb, "<dir>");
            else sb_size_bytes(&sb, fe->size);
            ag_text_clip(fx + 408, ry + 3, 66, szs, AG_MUTED);

            /* Relative size bar */
            if (!fe->is_dir && g_vs.file_max_bytes > 0u) {
                int rel = (int)(((vu_u64)fe->size * 100ull) / (vu_u64)g_vs.file_max_bytes);
                vs_draw_bar(fx + 480, ry + 3, 140, 7, rel, VS_COL_TEAL);
            }
        }
    }
}

/* =========================================================================
 * Tab 3: Audio & Subsystems
 * ========================================================================= */

static void vs_draw_kv_row(int x, int y, int val_x, const char *k, vu_u64 v, unsigned vcol) {
    ag_text(x, y, k, AG_MUTED);
    char num[24];
    StrBuf sb;
    sb_init(&sb, num, (unsigned)sizeof(num));
    sb_u64(&sb, v);
    ag_text(val_x, y, num, vcol);
}

static void vs_draw_tab_audio(int clicked, int mx, int my) {
    const AudioInfo *a = &g_vs.audio;
    const TelemInfo *t = &g_vs.telem;

    /* 1. Top-Left: HDA Audio & Multi-Channel Mixer (x=6..315, y=50..201, w=310, h=152) */
    int ax = 6, ay = 50, aw = 310, ah = 152;
    ag_panel(ax, ay, aw, ah, AG_PANEL, AG_BORDER);

    const char *apill = !a->available ? "OFFLINE"
                      : (a->master_muted ? "MUTED" : "HDA ONLINE");
    unsigned acol = !a->available ? VS_COL_DIM
                  : (a->master_muted ? VS_COL_AMBER : VS_COL_GREEN);
    vs_draw_section_hdr(ax, ay, aw, "HDA AUDIO & MIXER (/proc/mixer)",
                        VS_COL_GREEN, apill, acol);

    /* Device & Master Volume */
    ag_text(ax + 8, ay + 24, "OUT:", AG_MUTED);
    ag_text_clip(ax + 36, ay + 24, 152, a->output_name, 0xffffffu);

    char src_s[24];
    {
        StrBuf sb;
        sb_init(&sb, src_s, (unsigned)sizeof(src_s));
        sb_puts(&sb, "SRC:"); sb_u64(&sb, (vu_u64)a->active_sources);
        sb_puts(&sb, " SYN:"); sb_u64(&sb, (vu_u64)a->synth_active);
    }
    ag_text(ax + 196, ay + 24, src_s, VS_COL_CYAN);

    ag_text(ax + 8, ay + 39, "MASTER:", AG_MUTED);
    vs_draw_bar(ax + 54, ay + 38, 128, 10, a->master_vol,
                a->master_muted ? VS_COL_AMBER : VS_COL_GREEN);
    {
        char mv[12];
        StrBuf sb;
        sb_init(&sb, mv, (unsigned)sizeof(mv));
        sb_u64(&sb, (vu_u64)a->master_vol); sb_putc(&sb, '%');
        ag_text(ax + 188, ay + 39, mv, AG_TEXT);
    }
    /* Master L/R live VU peak */
    ag_text(ax + 224, ay + 39, "VU", AG_MUTED);
    vs_draw_bar(ax + 240, ay + 37, 62, 5, (a->master_peak_l * 100) / 255, VS_COL_TEAL);
    vs_draw_bar(ax + 240, ay + 44, 62, 5, (a->master_peak_r * 100) / 255, VS_COL_CYAN);

    /* 6 Audio Bus Channels */
    ag_rect(ax + 2, ay + 54, aw - 4, 1, AG_BORDER);
    for (int b = 0; b < VS_MAX_BUSES; ++b) {
        const AudioBus *bs = &a->buses[b];
        int by = ay + 58 + b * 15;
        if (b & 1) ag_rect(ax + 2, by, aw - 4, 15, VS_COL_ROW_ALT);

        ag_text_clip(ax + 8, by + 4, 58, bs->name, bs->active ? VS_COL_CYAN : AG_TEXT);
        vs_draw_bar(ax + 70, by + 3, 96, 8, bs->vol,
                    bs->muted ? VS_COL_DIM : (bs->solo ? VS_COL_AMBER : VS_COL_CYAN));

        char binfo[24];
        StrBuf sb;
        sb_init(&sb, binfo, (unsigned)sizeof(binfo));
        sb_u64(&sb, (vu_u64)bs->vol); sb_putc(&sb, '%');
        if (bs->muted) sb_puts(&sb, " M");
        else if (bs->solo) sb_puts(&sb, " S");
        else if (bs->active) sb_puts(&sb, " *");
        ag_text_clip(ax + 172, by + 4, 48, binfo,
                     bs->muted ? VS_COL_AMBER : (bs->active ? VS_COL_GREEN : AG_MUTED));

        /* Live bus L/R peaks */
        int pl = ag_clamp((bs->peak_l * 100) / 255, 0, 100);
        int pr = ag_clamp((bs->peak_r * 100) / 255, 0, 100);
        vs_draw_bar(ax + 224, by + 2, 78, 4, pl, VS_COL_GREEN);
        vs_draw_bar(ax + 224, by + 8, 78, 4, pr, VS_COL_TEAL);
    }

    /* 2. Top-Right: SSH, Network & Kernel Telemetry (/proc/telemetry) x=322..633, y=50..201, w=312, h=152 */
    int tx = 322, ty = 50, tw = 312, th = 152;
    ag_panel(tx, ty, tw, th, AG_PANEL, AG_BORDER);
    vs_draw_section_hdr(tx, ty, tw, "NET, SSH & KERNEL (/proc/telemetry)",
                        VS_COL_VIOLET, t->has_telem ? "LIVE" : "SYSINFO",
                        t->has_telem ? VS_COL_GREEN : VS_COL_AMBER);

    /* Left column: Network & SSH */
    int lx = tx + 10, lvx = tx + 86;
    ag_text(lx, ty + 24, "NETWORK & SSH", VS_COL_CYAN);
    vs_draw_kv_row(lx, ty + 38,  lvx, "NET RX:",   t->net_rx_packets, AG_TEXT);
    vs_draw_kv_row(lx, ty + 52,  lvx, "NET TX:",   t->net_tx_packets, AG_TEXT);
    vs_draw_kv_row(lx, ty + 66,  lvx, "HTTP Req:", t->http_requests,  VS_COL_TEAL);
    vs_draw_kv_row(lx, ty + 80,  lvx, "SSH Conn:", t->ssh_connects,   VS_COL_CYAN);
    vs_draw_kv_row(lx, ty + 94,  lvx, "Auth OK:",  t->ssh_auth_ok,    VS_COL_GREEN);
    vs_draw_kv_row(lx, ty + 108, lvx, "Auth Fail:", t->ssh_auth_fail,
                   t->ssh_auth_fail > 0ull ? VS_COL_AMBER : AG_MUTED);
    vs_draw_kv_row(lx, ty + 122, lvx, "SSH Cmds:", t->ssh_commands,   AG_TEXT);

    /* Divider */
    ag_rect(tx + 158, ty + 22, 1, 114, AG_BORDER);

    /* Right column: Kernel, ELF64 & I/O */
    int rx = tx + 166, rvx = tx + 242;
    ag_text(rx, ty + 24, "KERNEL & ELF64", VS_COL_VIOLET);
    vs_draw_kv_row(rx, ty + 38,  rvx, "Syscalls:", t->syscalls_total, AG_TEXT);
    vs_draw_kv_row(rx, ty + 52,  rvx, "Sys Err:",  t->syscall_errors,
                   t->syscall_errors > 0ull ? VS_COL_AMBER : AG_MUTED);
    vs_draw_kv_row(rx, ty + 66,  rvx, "x64 Runs:", t->x64_launches,   VS_COL_VIOLET);
    vs_draw_kv_row(rx, ty + 80,  rvx, "FS Reads:", t->fs_reads,       VS_COL_TEAL);
    vs_draw_kv_row(rx, ty + 94,  rvx, "FS Write:", t->fs_writes,      VS_COL_TEAL);
    vs_draw_kv_row(rx, ty + 108, rvx, "Frames:",   t->frames_total,   AG_TEXT);
    vs_draw_kv_row(rx, ty + 122, rvx, "Aud Per:",  t->audio_periods,  VS_COL_GREEN);

    /* Bottom telemetry footer bar */
    ag_rect(tx + 2, ty + 137, tw - 4, 13, 0x101725u);
    char tfoot[64];
    {
        StrBuf sb;
        sb_init(&sb, tfoot, (unsigned)sizeof(tfoot));
        sb_puts(&sb, "Frame avg/max:"); sb_u64(&sb, t->avg_frame_ms);
        sb_putc(&sb, '/'); sb_u64(&sb, t->max_frame_ms);
        sb_puts(&sb, "ms  Klog:"); sb_u64(&sb, t->klog_stored);
        sb_puts(&sb, "  Err:"); sb_u64(&sb, t->errors_total);
    }
    ag_text_clip(tx + 8, ty + 140, tw - 16, tfoot, AG_MUTED);

    /* 3. Bottom Panel: Open Desktop Windows (/proc/windows) x=6..633, y=208..336, w=628, h=129 */
    int wx = 6, wy = 208, ww = 628, wh = 129;
    ag_panel(wx, wy, ww, wh, AG_PANEL, AG_BORDER);
    ag_grad_h(wx + 1, wy + 1, ww - 2, 17, 0x162033u, 0x1c2840u);
    ag_rect(wx + 1, wy + 18, ww - 2, 1, AG_BORDER);
    ag_rect(wx + 6, wy + 5, 3, 9, VS_COL_AMBER);
    ag_text(wx + 13, wy + 6, "OPEN DESKTOP WINDOWS (/proc/windows)", AG_TEXT);

    char wpill[32];
    {
        StrBuf sb;
        sb_init(&sb, wpill, (unsigned)sizeof(wpill));
        sb_u64(&sb, (vu_u64)g_vs.win_open_count); sb_puts(&sb, " OPEN / ");
        sb_u64(&sb, (vu_u64)g_vs.win_min_count); sb_puts(&sb, " MIN");
    }
    vs_draw_pill(wx + ww - 162, wy + 3, 100, 13, wpill,
                 ag_blend(AG_WELL, VS_COL_CYAN, 48), VS_COL_CYAN, VS_COL_CYAN);

    if (ag_button(wx + ww - 56, wy + 2, 24, 15, "UP", 0, VS_COL_CYAN, clicked, mx, my)) {
        g_vs.win_scroll = ag_max(0, g_vs.win_scroll - 4);
    }
    if (ag_button(wx + ww - 29, wy + 2, 24, 15, "DN", 0, VS_COL_CYAN, clicked, mx, my)) {
        int max_sc = g_vs.win_count > 7 ? g_vs.win_count - 7 : 0;
        g_vs.win_scroll = ag_min(max_sc, g_vs.win_scroll + 4);
    }

    ag_rect(wx + 2, wy + 20, ww - 4, 13, 0x121927u);
    ag_text(wx + 10,  wy + 23, "ID",        AG_MUTED);
    ag_text(wx + 56,  wy + 23, "WORKSPACE", AG_MUTED);
    ag_text(wx + 132, wy + 23, "STATE",     AG_MUTED);
    ag_text(wx + 204, wy + 23, "WINDOW TITLE", AG_MUTED);

    int wvis = 7;
    int wmax = g_vs.win_count > wvis ? g_vs.win_count - wvis : 0;
    g_vs.win_scroll = ag_clamp(g_vs.win_scroll, 0, wmax);

    if (g_vs.win_count == 0) {
        ag_text(wx + 14, wy + 64,
                g_vs.src[SRC_WINDOWS].ok ? "No active desktop windows reported."
                                         : "/proc/windows unavailable.",
                AG_MUTED);
    } else {
        for (int r = 0; r < wvis && (g_vs.win_scroll + r) < g_vs.win_count; ++r) {
            const WinEntry *w = &g_vs.wins[g_vs.win_scroll + r];
            int ry = wy + 35 + r * 13;
            if (r & 1) ag_rect(wx + 2, ry, ww - 4, 13, VS_COL_ROW_ALT);

            char ids[12], dks[16];
            StrBuf sb;
            sb_init(&sb, ids, (unsigned)sizeof(ids));
            sb_putc(&sb, '#'); sb_u64(&sb, w->id);
            ag_text(wx + 10, ry + 3, ids, VS_COL_CYAN);

            sb_init(&sb, dks, (unsigned)sizeof(dks));
            sb_puts(&sb, "Desk "); sb_u64(&sb, w->desk);
            ag_text(wx + 56, ry + 3, dks, AG_TEXT);

            vs_draw_pill(wx + 130, ry + 1, 56, 11, w->minimized ? "MIN" : "OPEN",
                         w->minimized ? 0x2c210du : 0x0f2b1eu,
                         w->minimized ? VS_COL_AMBER : VS_COL_GREEN,
                         w->minimized ? VS_COL_AMBER : VS_COL_GREEN);

            ag_text_clip(wx + 204, ry + 3, 412, w->title,
                         w->minimized ? AG_MUTED : 0xffffffu);
        }
    }
}

/* =========================================================================
 * Tab 4: Packages & Boot
 * ========================================================================= */

static int vs_pkg_matches_filter(const PkgEntry *pe) {
    if (g_vs.pkg_filter == PKG_FILT_VPKG) return pe->is_vpkg;
    if (g_vs.pkg_filter == PKG_FILT_BASE) return !pe->is_vpkg;
    return 1;
}

static void vs_draw_tab_pkgboot(int clicked, int mx, int my) {
    const SnapState *st = &g_vs.snap;

    /* 1. Top Panel: Bootloader Snapshot Slots (/proc/snapshots) x=6..633, y=50..161, w=628, h=112 */
    int sx = 6, sy = 50, sw = 628, sh = 112;
    ag_panel(sx, sy, sw, sh, AG_PANEL, AG_BORDER);

    char sp_pill[32];
    {
        StrBuf sb;
        sb_init(&sb, sp_pill, (unsigned)sizeof(sp_pill));
        if (st->loaded) {
            sb_u64(&sb, (vu_u64)st->valid_count); sb_puts(&sb, "/3 SLOTS  MENU:");
            sb_puts(&sb, st->menu_enabled ? "ON" : "OFF");
        } else {
            sb_puts(&sb, "STANDBY");
        }
    }
    vs_draw_section_hdr(sx, sy, sw, "BOOTLOADER SNAPSHOT SLOTS (/proc/snapshots)",
                        VS_COL_VIOLET, sp_pill, st->loaded ? VS_COL_GREEN : VS_COL_AMBER);

    /* 3 Snapshot Slot Cards (w=198, h=82, gap=9) */
    for (int i = 0; i < VS_SNAP_SLOTS; ++i) {
        const SnapSlot *sl = &st->slots[i];
        int bx = sx + 8 + i * 207;
        int by = sy + 24;
        int bw = 198, bh = 82;

        unsigned bd = sl->corrupt ? VS_COL_RED
                    : (sl->booted ? VS_COL_GREEN
                    : (sl->active ? VS_COL_CYAN
                    : (sl->valid ? AG_BORDER2 : AG_BORDER)));
        ag_panel(bx, by, bw, bh, AG_WELL, bd);
        if (sl->active || sl->booted || sl->corrupt) {
            ag_rect(bx + 1, by + 1, bw - 2, 2, bd);
        }

        char slot_hdr[16];
        StrBuf sb;
        sb_init(&sb, slot_hdr, (unsigned)sizeof(slot_hdr));
        sb_puts(&sb, "SLOT "); sb_u64(&sb, (vu_u64)sl->slot_id);
        ag_text(bx + 8, by + 8, slot_hdr, 0xffffffu);

        const char *badge = sl->corrupt ? "CORRUPT"
                          : (sl->booted ? "BOOTED"
                          : (sl->active ? "ACTIVE" : sl->status));
        unsigned bcol = sl->corrupt ? VS_COL_RED
                      : (sl->booted ? VS_COL_GREEN
                      : (sl->active ? VS_COL_CYAN
                      : (sl->valid ? VS_COL_TEAL : VS_COL_DIM)));
        vs_draw_pill(bx + bw - 68, by + 5, 62, 13, badge,
                     ag_blend(AG_WELL, bcol, 48), bcol, bcol);

        ag_text(bx + 8, by + 25, "LABEL:", AG_MUTED);
        ag_text_clip(bx + 48, by + 25, 142, sl->label,
                     sl->valid ? 0xffffffu : VS_COL_DIM);

        ag_text(bx + 8, by + 39, "VER:", AG_MUTED);
        ag_text_clip(bx + 36, by + 39, 154, sl->version,
                     sl->valid ? VS_COL_CYAN : VS_COL_DIM);

        ag_text(bx + 8, by + 53, "CRC:", AG_MUTED);
        ag_text_clip(bx + 36, by + 53, 86, sl->crc_hex,
                     sl->valid ? VS_COL_TEAL : VS_COL_DIM);

        char szb[28];
        sb_init(&sb, szb, (unsigned)sizeof(szb));
        if (sl->size_bytes > 0u) {
            sb_size_bytes(&sb, sl->size_bytes);
            if (sl->lba > 0u) { sb_puts(&sb, " @"); sb_u64(&sb, sl->lba); }
        } else if (sl->sectors > 0u) {
            sb_u64(&sb, sl->sectors); sb_puts(&sb, " sec");
        } else if (sl->created[0]) {
            sb_puts(&sb, sl->created);
        } else {
            sb_puts(&sb, st->loaded ? "Available slot" : "Kernel standby");
        }
        ag_text_clip(bx + 8, by + 67, bw - 16, szb, AG_MUTED);
    }

    /* 2. Bottom Panel: Installed Packages (/proc/vpkg + /proc/apps) x=6..633, y=168..336, w=628, h=169 */
    int px = 6, py = 168, pw = 628, ph = 169;
    ag_panel(px, py, pw, ph, AG_PANEL, AG_BORDER);
    ag_grad_h(px + 1, py + 1, pw - 2, 17, 0x162033u, 0x1c2840u);
    ag_rect(px + 1, py + 18, pw - 2, 1, AG_BORDER);
    ag_rect(px + 6, py + 5, 3, 9, VS_COL_GREEN);

    char pk_hdr[64];
    {
        StrBuf sb;
        sb_init(&sb, pk_hdr, (unsigned)sizeof(pk_hdr));
        sb_puts(&sb, "PACKAGES (/proc/vpkg: ");
        sb_puts(&sb, g_vs.vpkg_status);
        sb_puts(&sb, ")  VPKG:"); sb_u64(&sb, (vu_u64)g_vs.pkg_vpkg_count);
        sb_puts(&sb, "  BASE:"); sb_u64(&sb, (vu_u64)g_vs.pkg_base_count);
    }
    ag_text_clip(px + 13, py + 6, 390, pk_hdr, AG_TEXT);

    static const char *const filt_names[PKG_FILT_COUNT] = { "ALL", "VPKG", "BASE" };
    if (ag_button(px + pw - 134, py + 2, 74, 15, filt_names[g_vs.pkg_filter],
                  g_vs.pkg_filter != PKG_FILT_ALL, VS_COL_GREEN, clicked, mx, my)) {
        g_vs.pkg_filter = (g_vs.pkg_filter + 1) % PKG_FILT_COUNT;
        g_vs.pkg_scroll = 0;
    }
    if (ag_button(px + pw - 56, py + 2, 24, 15, "UP", 0, VS_COL_CYAN, clicked, mx, my)) {
        g_vs.pkg_scroll = ag_max(0, g_vs.pkg_scroll - 6);
    }
    if (ag_button(px + pw - 29, py + 2, 24, 15, "DN", 0, VS_COL_CYAN, clicked, mx, my)) {
        g_vs.pkg_scroll += 6;
    }

    /* VPKG Store info strip */
    ag_rect(px + 2, py + 20, pw - 4, 14, 0x121927u);
    ag_text(px + 8,   py + 24, "PACKAGE",  AG_MUTED);
    ag_text(px + 168, py + 24, "VERSION",  AG_MUTED);
    ag_text(px + 252, py + 24, "CATEGORY", AG_MUTED);
    ag_text(px + 340, py + 24, "SIZE",     AG_MUTED);
    ag_text(px + 422, py + 24, "CRC32",    AG_MUTED);
    ag_text(px + 516, py + 24, "SOURCE",   AG_MUTED);

    /* Count matching packages */
    int matched[VS_MAX_PKGS];
    int mcount = 0;
    for (int i = 0; i < g_vs.pkg_count; ++i) {
        if (vs_pkg_matches_filter(&g_vs.pkgs[i])) matched[mcount++] = i;
    }

    int pvis = 10;
    int pmax = mcount > pvis ? mcount - pvis : 0;
    g_vs.pkg_scroll = ag_clamp(g_vs.pkg_scroll, 0, pmax);

    if (mcount == 0) {
        ag_text(px + 14, py + 62,
                g_vs.pkg_filter == PKG_FILT_VPKG
                    ? "No vpkg packages installed yet (click filter for ALL / BASE AppFS)."
                    : "No packages reported by /proc/vpkg or /proc/apps.",
                AG_MUTED);
    } else {
        for (int r = 0; r < pvis && (g_vs.pkg_scroll + r) < mcount; ++r) {
            const PkgEntry *pe = &g_vs.pkgs[matched[g_vs.pkg_scroll + r]];
            int ry = py + 36 + r * 13;
            if (r & 1) ag_rect(px + 2, ry, pw - 4, 13, VS_COL_ROW_ALT);

            ag_text_clip(px + 8, ry + 3, 154, pe->name, pe->is_vpkg ? 0xffffffu : AG_TEXT);
            ag_text_clip(px + 168, ry + 3, 78, pe->version, VS_COL_CYAN);
            ag_text_clip(px + 252, ry + 3, 82, pe->category, AG_MUTED);

            char szs[20];
            StrBuf sb;
            sb_init(&sb, szs, (unsigned)sizeof(szs));
            sb_size_bytes(&sb, pe->bytes);
            ag_text_clip(px + 340, ry + 3, 76, szs, VS_COL_TEAL);

            ag_text_clip(px + 422, ry + 3, 86, pe->crc_hex, AG_MUTED);

            unsigned scol = pe->is_overlay ? VS_COL_VIOLET
                          : (pe->is_vpkg ? VS_COL_GREEN : VS_COL_CYAN);
            const char *slab = pe->is_overlay ? "OVERLAY"
                             : (pe->is_vpkg ? "VPKG" : "BASE");
            vs_draw_pill(px + 516, ry + 1, 62, 11, slab,
                         ag_blend(AG_WELL, scol, 48), scol, scol);
        }
    }
}

/* =========================================================================
 * Main Frame Compositor & Keyboard Scroll Helper
 * ========================================================================= */

static FrameActions vs_draw_frame(int clicked, int mx, int my) {
    FrameActions act;
    act.want_refresh = 0;
    act.want_export_spec = 0;
    act.want_export_bmp = 0;

    ag_clear(AG_BG);

    /* Top Bar */
    vu_u32 now = (vu_u32)vibe_clock_ms();
    char badge[24];
    if (g_vs.badge_text[0] && (int)(g_vs.badge_until_ms - now) > 0) {
        ag_scpy(badge, g_vs.badge_text, (int)sizeof(badge));
    } else {
        StrBuf sb;
        sb_init(&sb, badge, (unsigned)sizeof(badge));
        sb_puts(&sb, g_vs.cpu.vendor[0] ? g_vs.cpu.vendor : "x86-64");
    }
    ag_topbar("VibeSys", "Hardware, CPUID & System Explorer", badge);

    /* Tab & Action Strip (y=26..46) */
    static const int tab_w[TAB_COUNT] = { 100, 96, 104, 98 };
    int tx = 6;
    for (int t = 0; t < TAB_COUNT; ++t) {
        if (ag_button(tx, 26, tab_w[t], 20, g_tab_labels[t],
                      g_vs.active_tab == t, VS_COL_CYAN, clicked, mx, my)) {
            g_vs.active_tab = t;
        }
        tx += tab_w[t] + 4;
    }

    if (ag_button(434, 26, 54, 20, "R:REF", 0, VS_COL_CYAN, clicked, mx, my)) {
        act.want_refresh = 1;
    }
    if (ag_button(492, 26, 68, 20, "E:SPEC", 0, VS_COL_TEAL, clicked, mx, my)) {
        act.want_export_spec = 1;
    }
    if (ag_button(564, 26, 70, 20, "S:BMP", 0, VS_COL_VIOLET, clicked, mx, my)) {
        act.want_export_bmp = 1;
    }

    /* Active Tab Body */
    switch (g_vs.active_tab) {
    case TAB_OVERVIEW: vs_draw_tab_overview();                    break;
    case TAB_STORAGE:  vs_draw_tab_storage(clicked, mx, my);      break;
    case TAB_AUDIO:    vs_draw_tab_audio(clicked, mx, my);        break;
    case TAB_PKGBOOT:  vs_draw_tab_pkgboot(clicked, mx, my);      break;
    default:           vs_draw_tab_overview();                    break;
    }

    /* Bottom Status Bar */
    ag_statusbar(g_vs.status_msg, "1-4:Tab  R:Ref  E:Spec  S:BMP  Q:Quit");
    return act;
}

static void vs_scroll_active(int delta) {
    if (g_vs.active_tab == TAB_STORAGE) {
        int max_sc = g_vs.file_count > 5 ? g_vs.file_count - 5 : 0;
        g_vs.file_scroll = ag_clamp(g_vs.file_scroll + delta, 0, max_sc);
    } else if (g_vs.active_tab == TAB_AUDIO) {
        int max_sc = g_vs.win_count > 7 ? g_vs.win_count - 7 : 0;
        g_vs.win_scroll = ag_clamp(g_vs.win_scroll + delta, 0, max_sc);
    } else if (g_vs.active_tab == TAB_PKGBOOT) {
        int mcount = 0;
        for (int i = 0; i < g_vs.pkg_count; ++i) {
            if (vs_pkg_matches_filter(&g_vs.pkgs[i])) ++mcount;
        }
        int max_sc = mcount > 10 ? mcount - 10 : 0;
        g_vs.pkg_scroll = ag_clamp(g_vs.pkg_scroll + delta, 0, max_sc);
    }
}

/* =========================================================================
 * CLI Modes: --help & --self-test
 * ========================================================================= */

static void vs_print_help(void) {
    vibe_print(
        "VibeSys - Graphical Hardware, CPUID, Storage & System Explorer (640x360)\n"
        "Usage: run vibesys [options]\n"
        "  (no args)      Launch interactive 640x360 hardware & system explorer\n"
        "  --tab <1..4>   Start on tab 1=Overview, 2=Storage, 3=Audio/Sub, 4=Pkg/Boot\n"
        "  --self-test    Probe live CPUID/RDTSC + /proc/*, render Overview BMP\n"
        "                 to /home/user/vibesys-test.bmp, print OK, exit 0\n"
        "  --help         Show this help text\n"
        "Controls:\n"
        "  1-4 / Tab : Switch tabs       R : Refresh /proc/* & RDTSC probe\n"
        "  J/K/U/D   : Scroll list       F : Toggle Storage sort / Pkg filter\n"
        "  E         : Export full hardware spec sheet (/home/user/sysinfo.txt)\n"
        "  S         : Save 24-bit BMP screenshot (/home/user/vibesys.bmp)\n"
        "  Q / Esc   : Quit cleanly\n"
    );
}

static int vs_run_self_test(void) {
    vu_memset(&g_vs, 0, sizeof(g_vs));
    if (vs_alloc_buffers() < 0) {
        vibe_print("vibesys: buffer allocation failed\n");
        return 1;
    }

    /* 1. Live x86-64 CPUID & RDTSC probe */
    vs_probe_cpuid(&g_vs.cpu);
    if (!g_vs.cpu.vendor[0] || !g_vs.cpu.brand[0] || g_vs.cpu.max_basic_leaf < 1u) {
        vibe_print("vibesys: cpuid probe failed\n");
        return 1;
    }
    /* On x86-64, SSE (flag 0) and SSE2 (flag 1) must be reported supported */
    if (!g_vs.cpu.flags[0].supported || !g_vs.cpu.flags[1].supported) {
        vibe_print("vibesys: unexpected missing SSE/SSE2 cpuid bits\n");
        return 1;
    }

    vs_rdtsc_begin(&g_vs.cpu);
    vibe_sleep(20u);
    vs_rdtsc_sample(&g_vs.cpu, 1u);
    if (g_vs.cpu.tsc_last == g_vs.cpu.tsc_first) {
        vibe_print("vibesys: rdtsc did not advance\n");
        return 1;
    }

    /* 2. Poll all live /proc/ sources */
    vs_poll_all();

    /* 3. Exercise spec sheet builder and all 4 graphical tabs (ending on Overview) */
    unsigned spec_len = vs_build_spec_sheet();
    if (spec_len < 128u) {
        vibe_print("vibesys: spec sheet generation failed\n");
        return 1;
    }

    vs_set_badge("SELF-TEST OK", 5000u);
    vs_set_status("CPUID + RDTSC + /proc/* verified");

    g_vs.active_tab = TAB_STORAGE;  vs_draw_frame(0, -1, -1);
    g_vs.active_tab = TAB_AUDIO;    vs_draw_frame(0, -1, -1);
    g_vs.active_tab = TAB_PKGBOOT;  vs_draw_frame(0, -1, -1);
    g_vs.active_tab = TAB_OVERVIEW; vs_draw_frame(0, -1, -1);

    /* 4. Render Overview BMP to /home/user/vibesys-test.bmp */
    const char *bmp_path = "/home/user/vibesys-test.bmp";
    long rc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        if (vibe_file_size(bmp_path) <= 54) {
            vibe_print("vibesys: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc <= 54) {
        vibe_print("vibesys: failed to write /home/user/vibesys-test.bmp\n");
        return 1;
    }

    vibe_print("vibesys: OK\n");
    return 0;
}

/* =========================================================================
 * Main Entry Point & Interactive Event Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    int start_tab = TAB_OVERVIEW;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vs_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vs_run_self_test();
        }
        if (ag_streq(argv[i], "--tab") && i + 1 < argc) {
            const char *tv = argv[++i];
            if (tv[0] >= '1' && tv[0] <= '4' && tv[1] == 0) {
                start_tab = (int)(tv[0] - '1');
                continue;
            }
            vibe_print("vibesys: --tab requires 1..4\n");
            return 1;
        }
        vibe_print("vibesys: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vs_print_help();
        return 1;
    }

    vu_memset(&g_vs, 0, sizeof(g_vs));
    g_vs.active_tab = start_tab;

    if (ag_init() < 0) {
        vibe_print("vibesys: canvas unavailable\n");
        return 1;
    }
    if (vs_alloc_buffers() < 0) {
        vibe_print("vibesys: out of memory\n");
        return 1;
    }

    /* Probe real CPUID + start RDTSC calibration */
    vs_probe_cpuid(&g_vs.cpu);
    vs_rdtsc_begin(&g_vs.cpu);
    vs_poll_all();
    vibe_sleep(20u);
    vs_rdtsc_sample(&g_vs.cpu, 1u);

    vs_set_status("Live CPUID & /proc/* hardware explorer | 1-4 Tabs, E:Spec, S:BMP");

    for (;;) {
        int quit = 0;
        int want_refresh = 0;
        int want_spec = 0;
        int want_bmp = 0;

        /* Drain all queued keyboard input */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) { quit = 1; break; }
            else if (k >= '1' && k <= '4') { g_vs.active_tab = (int)(k - '1'); }
            else if (k == '\t') { g_vs.active_tab = (g_vs.active_tab + 1) % TAB_COUNT; }
            else if (k == 'r' || k == 'R') { want_refresh = 1; }
            else if (k == 'e' || k == 'E') { want_spec = 1; }
            else if (k == 's' || k == 'S') { want_bmp = 1; }
            else if (k == 'j' || k == 'J' || k == '+') { vs_scroll_active(1); }
            else if (k == 'k' || k == 'K' || k == '-') { vs_scroll_active(-1); }
            else if (k == 'd' || k == 'D' || k == ']') { vs_scroll_active(6); }
            else if (k == 'u' || k == 'U' || k == '[') { vs_scroll_active(-6); }
            else if (k == 'f' || k == 'F') {
                if (g_vs.active_tab == TAB_STORAGE) {
                    g_vs.file_sort_size = !g_vs.file_sort_size;
                    vs_sort_files();
                    g_vs.file_scroll = 0;
                } else if (g_vs.active_tab == TAB_PKGBOOT) {
                    g_vs.pkg_filter = (g_vs.pkg_filter + 1) % PKG_FILT_COUNT;
                    g_vs.pkg_scroll = 0;
                }
            }
        }
        if (quit) break;

        /* Poll pointer click */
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

        /* Periodic live polling & RDTSC update */
        vu_u32 now = (vu_u32)vibe_clock_ms();
        if (want_refresh || (vu_u32)(now - g_vs.last_poll_ms) >= VS_POLL_MS) {
            vs_poll_all();
            if (want_refresh) {
                vs_set_badge("REFRESHED", 900u);
                vs_set_status("Refreshed live /proc/* telemetry and RDTSC frequency probe");
            }
        } else if (g_vs.active_tab == TAB_AUDIO &&
                   (vu_u32)(now - g_vs.last_audio_ms) >= VS_AUDIO_POLL_MS) {
            vs_probe_audio_syscalls();
            g_vs.last_audio_ms = now;
        } else {
            vs_rdtsc_sample(&g_vs.cpu, 250u);
        }

        g_vs.frame_tick++;
        FrameActions act = vs_draw_frame(clicked, mx, my);

        if (act.want_refresh) {
            vs_poll_all();
            vs_set_badge("REFRESHED", 900u);
            vs_set_status("Refreshed live /proc/* telemetry and RDTSC frequency probe");
            vs_draw_frame(0, -1, -1);
        }
        if (want_spec || act.want_export_spec) {
            vs_export_spec_interactive();
            vs_draw_frame(0, -1, -1);
        }
        if (want_bmp || act.want_export_bmp) {
            vs_draw_frame(0, -1, -1);
            vs_export_bmp_interactive();
            vs_draw_frame(0, -1, -1);
        } else if (clicked) {
            vs_draw_frame(0, -1, -1);
        }

        if (ag_present() < 0) break;
        vibe_sleep(VS_FRAME_SLEEP_MS);
    }

    return 0;
}
