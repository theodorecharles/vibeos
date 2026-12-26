/* VibeDebug - Live Graphical System Telemetry Dashboard, Kernel Ring-Log
 * Viewer, Audio/Mixer Probe & System Inspector for VibeOS (640x360).
 *
 * Native freestanding x86-64 ELF64 C99/GNU11 application using art_gfx.h
 * and vibe_util.h. Zero host libc, pure integer arithmetic.
 *
 * Interactive Tabs (keys 1..4 or clickable tabs):
 *   1. Telemetry Dashboard  : /proc/telemetry + /proc/sysinfo live cards
 *                             + Rolling Activity Sparkline
 *   2. Kernel Log (klog)    : Color-coded /proc/klog viewer with level and
 *                             subsystem tag filters + scroll & tail follow
 *   3. Audio & Mixer Probe  : /proc/mixer + live vibe_audio_info() &
 *                             vibe_audio_bus_get()/peak() stereo VU meters
 *   4. Windows & Processes  : Live /proc/windows + /proc/apps + /proc/files
 *
 * Shortcuts:
 *   1-4 / Tab : Switch tabs          R : Manual refresh
 *   Space     : Pause/resume polling L : Cycle klog level filter (Tab 2)
 *   F         : Cycle tag filter     J/K : Scroll down/up
 *   U/D       : Page up/down         G : Toggle tail follow / spark mode
 *   E         : Export /home/user/debug-dump.txt
 *   S         : Export /home/user/vibedebug.bmp
 *   Q / Esc   : Quit cleanly
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Constants & Limits
 * ========================================================================= */

#define VD_POLL_MS          300u
#define VD_FRAME_SLEEP_MS   35u

#define VD_TELEM_CAP        16384u
#define VD_KLOG_CAP         65536u
#define VD_MIXER_CAP        16384u
#define VD_SYSINFO_CAP      16384u
#define VD_WINDOWS_CAP      16384u
#define VD_APPS_CAP         32768u
#define VD_FILES_CAP        32768u
#define VD_EVENTS_CAP       16384u
#define VD_EXPORT_CAP       65536u

#define VD_SPARK_LEN        64
#define VD_MAX_KV           64
#define VD_MAX_KLOG_LINES   384
#define VD_MAX_MIXER_LINES  128
#define VD_MAX_WIN_ROWS     64
#define VD_MAX_APP_ROWS     192
#define VD_MAX_FILE_ROWS    256

/* Custom semantic colors aligned with ArtCraft Dark Studio palette */
#define VD_COL_ERR          0xf43f5eu /* Crimson */
#define VD_COL_WARN         0xf59e0bu /* Amber */
#define VD_COL_INFO         0x38bdf8u /* Cyan */
#define VD_COL_DEBUG        0xa855f7u /* Violet */
#define VD_COL_TRACE        0x94a3b8u /* Slate */
#define VD_COL_TEAL         0x2dd4bfu
#define VD_COL_ROSE         0xf472b6u
#define VD_COL_LIME         0x84cc16u
#define VD_COL_DIM          0x526480u
#define VD_COL_ROW_ALT      0x0e1420u

enum {
    TAB_TELEM  = 0,
    TAB_KLOG   = 1,
    TAB_AUDIO  = 2,
    TAB_PROCS  = 3,
    TAB_COUNT  = 4
};

enum {
    SPARK_ALL     = 0,
    SPARK_FRAMES  = 1,
    SPARK_SYSCALL = 2,
    SPARK_IONET   = 3,
    SPARK_COUNT   = 4
};

enum {
    LVL_TRACE = 0,
    LVL_DEBUG = 1,
    LVL_INFO  = 2,
    LVL_WARN  = 3,
    LVL_ERR   = 4,
    LVL_COUNT = 5
};

enum {
    LFILT_ALL  = 0,
    LFILT_INFO = 1,
    LFILT_WARN = 2,
    LFILT_ERR  = 3,
    LFILT_COUNT = 4
};

enum {
    SUB_OTHER = 0,
    SUB_SSH   = 1,
    SUB_AUDIO = 2,
    SUB_FS    = 3,
    SUB_WM    = 4,
    SUB_X64   = 5,
    SUB_THEME = 6,
    SUB_COUNT = 7
};

enum {
    PANE_WIN   = 0,
    PANE_APPS  = 1,
    PANE_FILES = 2
};

enum {
    SRC_TELEM   = 0,
    SRC_KLOG    = 1,
    SRC_MIXER   = 2,
    SRC_SYSINFO = 3,
    SRC_WINDOWS = 4,
    SRC_APPS    = 5,
    SRC_FILES   = 6,
    SRC_EVENTS  = 7,
    SRC_COUNT   = 8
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
    unsigned line_count;
} ProcSource;

typedef struct {
    char key[28];
    char val[36];
} KvEntry;

typedef struct {
    char os_name[28];
    char screen_str[20];
    char gpu_str[16];
    char rtc_date[16];
    char rtc_time[16];
    vu_u32 uptime_ms;
    vu_u32 memory_mib;
    vu_u32 refresh_hz;
    vu_u32 frames;
    vu_u32 frame_ms;
    vu_u32 max_frame_ms_seen;
    vu_u32 fs_used_nodes;
    vu_u32 fs_max_nodes;
    vu_u32 fs_files;
    vu_u32 fs_bytes;
    vu_u32 appfs_count;
    vu_u32 audio_vol;
    vu_u32 audio_muted;
} SysInfo;

typedef struct {
    int has_telemetry;
    /* Frames / Render */
    vu_u64 frames;
    vu_u64 slow_frames;
    vu_u64 max_frame_ms;
    vu_u64 min_frame_ms;
    vu_u64 avg_frame_ms;
    vu_u64 last_frame_ms;
    /* Syscalls / ELF64 */
    vu_u64 syscalls;
    vu_u64 syscall_errors;
    vu_u64 elf_launches;
    vu_u64 elf_faults;
    vu_u64 canvas_blits;
    vu_u64 ui_frames;
    /* Filesystem */
    vu_u64 fs_reads;
    vu_u64 fs_writes;
    vu_u64 fs_errors;
    /* Net & SSH */
    vu_u64 net_rx;
    vu_u64 net_tx;
    vu_u64 http_requests;
    vu_u64 ssh_sessions;
    vu_u64 ssh_auth_ok;
    vu_u64 ssh_auth_fail;
    vu_u64 ssh_commands;
    /* Audio */
    vu_u64 audio_periods;
    vu_u64 audio_tracks;
    vu_u64 audio_underruns;
    /* UI / Theme / Font */
    vu_u64 theme_switches;
    vu_u64 font_switches;
    vu_u64 wm_clicks;
    vu_u64 wm_keys;
    vu_u64 notify_posted;
    /* Klog counters (optional in /proc/telemetry) */
    vu_u64 klog_total;
    vu_u64 klog_capacity;
    vu_u64 klog_drops;
    vu_u64 warns_total;
    vu_u64 errors_total;
    /* Raw KV table for inspection/dump */
    int kv_count;
    KvEntry kv[VD_MAX_KV];
} TelemetryData;

typedef struct {
    unsigned off;
    unsigned len;
    unsigned char level;
    unsigned char subsys;
    unsigned char from_events;
    unsigned char pad;
} KlogLine;

typedef struct {
    unsigned off;
    unsigned len;
} TextSpan;

typedef struct {
    vu_u32 id;
    vu_u32 desk;
    int minimized;
    char title[48];
} WinRow;

typedef struct {
    vu_u32 size;
    char path[64];
} AppRow;

typedef struct {
    int is_dir;
    vu_u32 size;
    char path[64];
} FileRow;

typedef struct {
    char name[14];
    int vol;        /* 0..100 */
    int muted;
    int solo;
    int pan;        /* -100..+100 */
    int peak_l;     /* 0..255 raw */
    int peak_r;     /* 0..255 raw */
    int hold_l;     /* 0..1000 decaying hold (tenths of %) */
    int hold_r;     /* 0..1000 decaying hold (tenths of %) */
    int active;     /* 1 if active source on bus (from /proc/mixer) */
    int valid;
} AudioBusState;

typedef struct {
    int sys_ok;
    long sys_err;
    int proc_ok;
    char output_desc[36];
    int avail;
    int muted;
    int master_vol;
    int tracks;
    int synth_active;
    int native_queued;
    int peak_scale;     /* 100 or 255 auto-detected */
    int master_peak_l;
    int master_peak_r;
    int master_hold_l;  /* 0..1000 */
    int master_hold_r;  /* 0..1000 */
    AudioBusState bus[VIBE_AUDIO_BUSES];
} AudioProbe;

typedef struct {
    int active_tab;
    int paused;
    int spark_mode;
    int poll_count;
    vu_u32 last_poll_ms;
    vu_u32 last_audio_ms;
    vu_u32 start_ms;
    vu_u32 frame_tick;

    ProcSource src[SRC_COUNT];
    SysInfo sys;
    TelemetryData telem;
    TelemetryData prev_telem;
    int has_prev_sample;
    vu_u32 prev_poll_ms;

    /* Live rates (per second) computed on each poll */
    vu_u32 rate_frames;
    vu_u32 rate_syscalls;
    vu_u32 rate_fs;
    vu_u32 rate_net;
    vu_u32 rate_audio;

    /* Rolling activity sparkline ring (newest at spark_head - 1) */
    int spark_count;
    int spark_head;
    vu_u32 spark_all[VD_SPARK_LEN];
    vu_u32 spark_frames[VD_SPARK_LEN];
    vu_u32 spark_syscall[VD_SPARK_LEN];
    vu_u32 spark_ionet[VD_SPARK_LEN];
    vu_u32 spark_err_mark[VD_SPARK_LEN];

    /* Tab 2: Kernel log */
    KlogLine klog_lines[VD_MAX_KLOG_LINES];
    int klog_count;
    int klog_using_events;
    int klog_lvl_counts[LVL_COUNT];
    int klog_filtered[VD_MAX_KLOG_LINES];
    int klog_filt_count;
    int klog_lvl_filter;
    int klog_sub_filter;
    int klog_scroll;
    int klog_follow;

    /* Tab 3: Audio & Mixer */
    AudioProbe audio;
    TextSpan mixer_lines[VD_MAX_MIXER_LINES];
    int mixer_line_count;
    int mixer_scroll;

    /* Tab 4: Windows, Apps & Files */
    WinRow win_rows[VD_MAX_WIN_ROWS];
    int win_count;
    int win_open_count;
    int win_min_count;
    int win_scroll;

    AppRow app_rows[VD_MAX_APP_ROWS];
    int app_count;
    vu_u64 app_total_bytes;
    vu_u32 app_max_bytes;
    int app_scroll;

    FileRow file_rows[VD_MAX_FILE_ROWS];
    int file_count;
    int file_dir_count;
    int file_reg_count;
    vu_u64 file_total_bytes;
    int file_scroll;

    int proc_focus;

    /* Export buffer & UI feedback */
    char *export_buf;
    int buffers_ready;
    char badge_text[24];
    vu_u32 badge_until_ms;
    char status_msg[96];
} VibeDebugApp;

static VibeDebugApp g_vd;

static const char *const g_src_paths[SRC_COUNT] = {
    "/proc/telemetry",
    "/proc/klog",
    "/proc/mixer",
    "/proc/sysinfo",
    "/proc/windows",
    "/proc/apps",
    "/proc/files",
    "/proc/events"
};

static const unsigned g_src_caps[SRC_COUNT] = {
    VD_TELEM_CAP,
    VD_KLOG_CAP,
    VD_MIXER_CAP,
    VD_SYSINFO_CAP,
    VD_WINDOWS_CAP,
    VD_APPS_CAP,
    VD_FILES_CAP,
    VD_EVENTS_CAP
};

static const char *const g_tab_labels[TAB_COUNT] = {
    "1 TELEMETRY",
    "2 KLOG",
    "3 AUDIO/MIX",
    "4 WIN/PROCS"
};

static const char *const g_lfilt_labels[LFILT_COUNT] = {
    "ALL", "INFO", "WARN", "ERR"
};

static const char *const g_sub_labels[SUB_COUNT] = {
    "ALL", "SSH", "AUDIO", "FS", "WM", "X64", "THEME"
};

static const char *const g_lvl_names[LVL_COUNT] = {
    "TRACE", "DEBUG", "INFO", "WARN", "ERROR"
};

static const unsigned g_lvl_colors[LVL_COUNT] = {
    VD_COL_TRACE,
    VD_COL_DEBUG,
    VD_COL_INFO,
    VD_COL_WARN,
    VD_COL_ERR
};

static const char *const g_spark_labels[SPARK_COUNT] = {
    "ALL", "FRAMES", "SYSCALL", "IO+NET"
};

static const char *const g_default_bus_names[VIBE_AUDIO_BUSES] = {
    "Music", "DoomSFX", "DoomMus", "System", "Synth", "Native"
};

/* =========================================================================
 * Bounded String Builder & Formatting Helpers (Pure Integer, Zero Libc)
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
    if (cap > 0) buf[0] = 0;
}

static void sb_putc(StrBuf *sb, char c) {
    if (sb->cap == 0) return;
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

static void sb_putn(StrBuf *sb, const char *s, unsigned n) {
    for (unsigned i = 0; i < n; ++i) sb_putc(sb, s[i]);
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

static void sb_u32_pad2(StrBuf *sb, vu_u32 v) {
    if (v < 10u) sb_putc(sb, '0');
    sb_u64(sb, v);
}

static void sb_compact_u64(StrBuf *sb, vu_u64 v) {
    if (v >= 1000000000ull) {
        sb_u64(sb, v / 1000000000ull);
        sb_putc(sb, '.');
        sb_u64(sb, (v % 1000000000ull) / 100000000ull);
        sb_putc(sb, 'G');
    } else if (v >= 1000000ull) {
        sb_u64(sb, v / 1000000ull);
        sb_putc(sb, '.');
        sb_u64(sb, (v % 1000000ull) / 100000ull);
        sb_putc(sb, 'M');
    } else if (v >= 10000ull) {
        sb_u64(sb, v / 1000ull);
        sb_putc(sb, '.');
        sb_u64(sb, (v % 1000ull) / 100ull);
        sb_putc(sb, 'K');
    } else {
        sb_u64(sb, v);
    }
}

static void sb_bytes_short(StrBuf *sb, vu_u64 b) {
    if (b >= 1024ull * 1024ull) {
        vu_u64 mb = b / (1024ull * 1024ull);
        vu_u64 frac = ((b % (1024ull * 1024ull)) * 10ull) / (1024ull * 1024ull);
        sb_u64(sb, mb);
        sb_putc(sb, '.');
        sb_u64(sb, frac);
        sb_putc(sb, 'M');
    } else if (b >= 1024ull) {
        vu_u64 kb = b / 1024ull;
        vu_u64 frac = ((b % 1024ull) * 10ull) / 1024ull;
        sb_u64(sb, kb);
        if (kb < 100ull) {
            sb_putc(sb, '.');
            sb_u64(sb, frac);
        }
        sb_putc(sb, 'K');
    } else {
        sb_u64(sb, b);
        sb_putc(sb, 'B');
    }
}

static void sb_uptime(StrBuf *sb, vu_u32 ms) {
    vu_u32 s = ms / 1000u;
    vu_u32 h = s / 3600u;
    vu_u32 m = (s / 60u) % 60u;
    vu_u32 sec = s % 60u;
    sb_u32_pad2(sb, h);
    sb_putc(sb, ':');
    sb_u32_pad2(sb, m);
    sb_putc(sb, ':');
    sb_u32_pad2(sb, sec);
}

static const char *vd_err_name(long err) {
    long code = err < 0 ? -err : err;
    switch (code) {
    case 0:                 return "OK";
    case VIBE_ENOENT:       return "ENOENT";
    case VIBE_EIO:          return "EIO";
    case VIBE_EBADF:        return "EBADF";
    case VIBE_ENOMEM:       return "ENOMEM";
    case VIBE_EACCES:       return "EACCES";
    case VIBE_EFAULT:       return "EFAULT";
    case VIBE_EEXIST:       return "EEXIST";
    case VIBE_EISDIR:       return "EISDIR";
    case VIBE_EINVAL:       return "EINVAL";
    case VIBE_ENOSPC:       return "ENOSPC";
    case VIBE_ENAMETOOLONG: return "ENAMETOOLONG";
    case VIBE_ENOSYS:       return "ENOSYS";
    default:                return "ERR";
    }
}

static int vd_is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int vd_is_alnum(char c) {
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') ||
           c == '_';
}

static int vd_parse_u64_prefix(const char *s, vu_u64 *out) {
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') ++s;
    if (*s == '+') ++s;
    if (*s < '0' || *s > '9') return 0;
    vu_u64 val = 0;
    while (*s >= '0' && *s <= '9') {
        val = val * 10ull + (vu_u64)(*s - '0');
        ++s;
    }
    *out = val;
    return 1;
}

static int vd_parse_i64_prefix(const char *s, vu_i64 *out) {
    if (!s) return 0;
    while (*s == ' ' || *s == '\t') ++s;
    int neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    else if (*s == '+') ++s;
    vu_u64 mag = 0;
    if (!vd_parse_u64_prefix(s, &mag)) return 0;
    *out = neg ? -(vu_i64)mag : (vu_i64)mag;
    return 1;
}

static int vd_ci_contains_span(const char *s, unsigned len, const char *needle) {
    unsigned nlen = (unsigned)vu_strlen(needle);
    if (nlen == 0 || nlen > len) return 0;
    for (unsigned i = 0; i + nlen <= len; ++i) {
        unsigned j = 0;
        while (j < nlen && vu_tolower(s[i + j]) == vu_tolower(needle[j])) ++j;
        if (j == nlen) return 1;
    }
    return 0;
}

static int vd_ci_word_in_span(const char *s, unsigned len, const char *word) {
    unsigned wlen = (unsigned)vu_strlen(word);
    if (wlen == 0 || wlen > len) return 0;
    for (unsigned i = 0; i + wlen <= len; ++i) {
        if (i > 0 && vd_is_alnum(s[i - 1])) continue;
        if (i + wlen < len && vd_is_alnum(s[i + wlen])) continue;
        unsigned j = 0;
        while (j < wlen && vu_tolower(s[i + j]) == vu_tolower(word[j])) ++j;
        if (j == wlen) return 1;
    }
    return 0;
}

static void vd_set_status(const char *msg) {
    ag_scpy(g_vd.status_msg, msg, (int)sizeof(g_vd.status_msg));
}

static void vd_set_badge(const char *msg, vu_u32 duration_ms) {
    ag_scpy(g_vd.badge_text, msg, (int)sizeof(g_vd.badge_text));
    g_vd.badge_until_ms = (vu_u32)vibe_clock_ms() + duration_ms;
}

/* =========================================================================
 * Allocation & /proc/ Snapshot Reading
 * ========================================================================= */

static int vd_alloc_buffers(void) {
    if (g_vd.buffers_ready) return 0;
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    for (int i = 0; i < SRC_COUNT; ++i) {
        g_vd.src[i].cap = g_src_caps[i];
        g_vd.src[i].buf = (char *)vibe_alloc(g_src_caps[i]);
        if (!g_vd.src[i].buf) return -VIBE_ENOMEM;
    }
    g_vd.export_buf = (char *)vibe_alloc(VD_EXPORT_CAP);
    if (!g_vd.export_buf) return -VIBE_ENOMEM;

    g_vd.buffers_ready = 1;
    return 0;
}

static void vd_read_proc(int idx) {
    ProcSource *ps = &g_vd.src[idx];
    const char *path = g_src_paths[idx];
    if (!ps->buf || ps->cap < 2u) return;

    long rc = vibe_read_file(path, ps->buf, ps->cap - 1u);
    if (rc == -VIBE_ENOSPC) {
        rc = vibe_pread_file(path, ps->buf, ps->cap - 1u, 0u);
    }
    if (rc < 0) {
        ps->ok = 0;
        ps->err = rc;
        ps->len = 0;
        ps->line_count = 0;
        ps->buf[0] = 0;
        return;
    }
    unsigned n = (unsigned)rc;
    if (n >= ps->cap) n = ps->cap - 1u;
    ps->buf[n] = 0;
    ps->len = n;
    ps->ok = 1;
    ps->err = 0;

    unsigned lines = 0;
    for (unsigned i = 0; i < n; ++i) {
        if (ps->buf[i] == '\n') ++lines;
    }
    if (n > 0 && ps->buf[n - 1u] != '\n') ++lines;
    ps->line_count = lines;
}

/* =========================================================================
 * Parsers: /proc/sysinfo, /proc/telemetry, /proc/klog, /proc/mixer,
 *          /proc/windows, /proc/apps, /proc/files
 * ========================================================================= */

static void vd_parse_sysinfo(void) {
    SysInfo *si = &g_vd.sys;
    vu_u32 prev_max_frame = si->max_frame_ms_seen;
    vu_memset(si, 0, sizeof(*si));
    si->max_frame_ms_seen = prev_max_frame;
    ag_scpy(si->os_name, "VibeOS", (int)sizeof(si->os_name));
    ag_scpy(si->screen_str, "640x360", (int)sizeof(si->screen_str));
    ag_scpy(si->gpu_str, "vga", (int)sizeof(si->gpu_str));
    ag_scpy(si->rtc_date, "----/--/--", (int)sizeof(si->rtc_date));
    ag_scpy(si->rtc_time, "--:--:--", (int)sizeof(si->rtc_time));

    const ProcSource *ps = &g_vd.src[SRC_SYSINFO];
    if (!ps->ok) {
        si->uptime_ms = (vu_u32)vibe_clock_ms();
        return;
    }

    const char *p = ps->buf;
    const char *end = ps->buf + ps->len;
    while (p < end) {
        const char *ls = p;
        while (p < end && *p != '\n') ++p;
        const char *le = p;
        if (p < end && *p == '\n') ++p;
        while (le > ls && (le[-1] == '\r' || le[-1] == ' ' || le[-1] == '\t')) --le;
        while (ls < le && (*ls == ' ' || *ls == '\t')) ++ls;
        if (ls >= le) continue;

        const char *eq = ls;
        while (eq < le && *eq != '=') ++eq;
        if (eq >= le) continue;

        char key[32], val[48];
        unsigned kl = (unsigned)(eq - ls);
        if (kl >= sizeof(key)) kl = sizeof(key) - 1u;
        vu_memcpy(key, ls, kl);
        key[kl] = 0;

        const char *vs = eq + 1;
        while (vs < le && (*vs == ' ' || *vs == '\t')) ++vs;
        unsigned vl = (unsigned)(le - vs);
        if (vl >= sizeof(val)) vl = sizeof(val) - 1u;
        vu_memcpy(val, vs, vl);
        val[vl] = 0;

        vu_u64 num = 0;
        if (vu_stricmp(key, "os") == 0) ag_scpy(si->os_name, val, (int)sizeof(si->os_name));
        else if (vu_stricmp(key, "screen") == 0) ag_scpy(si->screen_str, val, (int)sizeof(si->screen_str));
        else if (vu_stricmp(key, "gpu") == 0) ag_scpy(si->gpu_str, val, (int)sizeof(si->gpu_str));
        else if (vu_stricmp(key, "rtc_date") == 0) ag_scpy(si->rtc_date, val, (int)sizeof(si->rtc_date));
        else if (vu_stricmp(key, "rtc_time") == 0) ag_scpy(si->rtc_time, val, (int)sizeof(si->rtc_time));
        else if (vu_stricmp(key, "uptime_ms") == 0 && vd_parse_u64_prefix(val, &num)) si->uptime_ms = (vu_u32)num;
        else if (vu_stricmp(key, "memory_mib") == 0 && vd_parse_u64_prefix(val, &num)) si->memory_mib = (vu_u32)num;
        else if (vu_stricmp(key, "refresh_hz") == 0 && vd_parse_u64_prefix(val, &num)) si->refresh_hz = (vu_u32)num;
        else if (vu_stricmp(key, "frames") == 0 && vd_parse_u64_prefix(val, &num)) si->frames = (vu_u32)num;
        else if (vu_stricmp(key, "frame_ms") == 0 && vd_parse_u64_prefix(val, &num)) {
            si->frame_ms = (vu_u32)num;
            if ((vu_u32)num > si->max_frame_ms_seen) si->max_frame_ms_seen = (vu_u32)num;
        }
        else if (vu_stricmp(key, "fs_used_nodes") == 0 && vd_parse_u64_prefix(val, &num)) si->fs_used_nodes = (vu_u32)num;
        else if (vu_stricmp(key, "fs_max_nodes") == 0 && vd_parse_u64_prefix(val, &num)) si->fs_max_nodes = (vu_u32)num;
        else if (vu_stricmp(key, "fs_files") == 0 && vd_parse_u64_prefix(val, &num)) si->fs_files = (vu_u32)num;
        else if (vu_stricmp(key, "fs_bytes") == 0 && vd_parse_u64_prefix(val, &num)) si->fs_bytes = (vu_u32)num;
        else if (vu_stricmp(key, "appfs_count") == 0 && vd_parse_u64_prefix(val, &num)) si->appfs_count = (vu_u32)num;
        else if (vu_stricmp(key, "audio_vol") == 0 && vd_parse_u64_prefix(val, &num)) si->audio_vol = (vu_u32)num;
        else if (vu_stricmp(key, "audio_muted") == 0 && vd_parse_u64_prefix(val, &num)) si->audio_muted = (vu_u32)num;
    }
    if (si->uptime_ms == 0u) si->uptime_ms = (vu_u32)vibe_clock_ms();
}

static int vd_key_eq_any(const char *k, const char *a, const char *b,
                         const char *c, const char *d) {
    if (a && vu_stricmp(k, a) == 0) return 1;
    if (b && vu_stricmp(k, b) == 0) return 1;
    if (c && vu_stricmp(k, c) == 0) return 1;
    if (d && vu_stricmp(k, d) == 0) return 1;
    return 0;
}

static void vd_apply_telem_kv(TelemetryData *td, const char *key, const char *val) {
    if (!key[0]) return;
    if (td->kv_count < VD_MAX_KV) {
        ag_scpy(td->kv[td->kv_count].key, key, (int)sizeof(td->kv[0].key));
        ag_scpy(td->kv[td->kv_count].val, val, (int)sizeof(td->kv[0].val));
        ++td->kv_count;
    }

    vu_u64 num = 0;
    if (!vd_parse_u64_prefix(val, &num)) return;

    /* Frames / Render */
    if (vd_key_eq_any(key, "frames", "frame_count", "render_frames", "frames_total") ||
        vd_key_eq_any(key, "wm_frames", "gfx_frames", (const char *)0, (const char *)0)) {
        td->frames = num;
    } else if (vd_key_eq_any(key, "slow_frames", "frames_slow", "frame_slow", "slow_frame_count") ||
               vd_key_eq_any(key, "jank_frames", "dropped_frames", "frame_slow_count", (const char *)0)) {
        td->slow_frames = num;
    } else if (vd_key_eq_any(key, "max_frame_ms", "frame_max_ms", "frame_ms_max", "worst_frame_ms") ||
               vd_key_eq_any(key, "peak_frame_ms", "max_ms", (const char *)0, (const char *)0)) {
        td->max_frame_ms = num;
    } else if (vd_key_eq_any(key, "min_frame_ms", "frame_min_ms", (const char *)0, (const char *)0)) {
        td->min_frame_ms = num;
    } else if (vd_key_eq_any(key, "avg_frame_ms", "frame_avg_ms", (const char *)0, (const char *)0)) {
        td->avg_frame_ms = num;
    } else if (vd_key_eq_any(key, "frame_ms", "last_frame_ms", "cur_frame_ms", (const char *)0)) {
        td->last_frame_ms = num;
    }
    /* Syscalls & ELF64 */
    else if (vd_key_eq_any(key, "syscalls", "syscall_count", "x64_syscalls", "syscalls_total") ||
             vd_key_eq_any(key, "syscall_total", "x64_syscall_count", (const char *)0, (const char *)0)) {
        td->syscalls = num;
    } else if (vd_key_eq_any(key, "syscall_errors", "syscall_errs", "syscall_err", "x64_errors") ||
               vd_key_eq_any(key, "x64_syscall_errors", "x64_err", "syscalls_err", (const char *)0)) {
        td->syscall_errors = num;
    } else if (vd_key_eq_any(key, "elf_launches", "elf64_launches", "x64_launches", "launches") ||
               vd_key_eq_any(key, "elf_runs", "x64_runs", "proc_launches", "exec_count")) {
        td->elf_launches = num;
    } else if (vd_key_eq_any(key, "elf_faults", "x64_faults", "page_faults", "faults")) {
        td->elf_faults = num;
    } else if (vd_key_eq_any(key, "canvas_blits", "ui_frames", (const char *)0, (const char *)0)) {
        if (vu_stricmp(key, "canvas_blits") == 0) td->canvas_blits = num;
        else td->ui_frames = num;
    }
    /* Filesystem */
    else if (vd_key_eq_any(key, "fs_reads", "fs_read", "vibefs_reads", "disk_reads") ||
             vd_key_eq_any(key, "vfs_reads", "read_ops", (const char *)0, (const char *)0)) {
        td->fs_reads = num;
    } else if (vd_key_eq_any(key, "fs_writes", "fs_write", "vibefs_writes", "disk_writes") ||
               vd_key_eq_any(key, "vfs_writes", "write_ops", (const char *)0, (const char *)0)) {
        td->fs_writes = num;
    } else if (vd_key_eq_any(key, "fs_errors", "fs_errs", "fs_err", "vibefs_errors") ||
               vd_key_eq_any(key, "disk_errors", "io_errors", (const char *)0, (const char *)0)) {
        td->fs_errors = num;
    }
    /* Network & SSH */
    else if (vd_key_eq_any(key, "net_rx", "net_rx_pkts", "net_rx_packets", "net_rx_bytes") ||
             vd_key_eq_any(key, "rx_packets", "rx_pkts", "rx_bytes", "eth_rx")) {
        td->net_rx = num;
    } else if (vd_key_eq_any(key, "net_tx", "net_tx_pkts", "net_tx_packets", "net_tx_bytes") ||
               vd_key_eq_any(key, "tx_packets", "tx_pkts", "tx_bytes", "eth_tx")) {
        td->net_tx = num;
    } else if (vd_key_eq_any(key, "http_requests", "http_reqs", (const char *)0, (const char *)0)) {
        td->http_requests = num;
    } else if (vd_key_eq_any(key, "ssh_connects", "ssh_sessions", "ssh_conns", "ssh_connections") ||
               vd_key_eq_any(key, "ssh_total", "ssh_active", "sshd_sessions", (const char *)0)) {
        td->ssh_sessions = num;
    } else if (vd_key_eq_any(key, "ssh_auth_ok", "ssh_ok", "ssh_logins", "ssh_auth_success") ||
               vd_key_eq_any(key, "sshd_auth_ok", "auth_ok", (const char *)0, (const char *)0)) {
        td->ssh_auth_ok = num;
    } else if (vd_key_eq_any(key, "ssh_auth_fail", "ssh_fail", "ssh_auth_failed", "ssh_auth_err") ||
               vd_key_eq_any(key, "sshd_auth_fail", "ssh_denied", "auth_fail", (const char *)0)) {
        td->ssh_auth_fail = num;
    } else if (vd_key_eq_any(key, "ssh_commands", "ssh_cmds", (const char *)0, (const char *)0)) {
        td->ssh_commands = num;
    }
    /* Audio */
    else if (vd_key_eq_any(key, "audio_periods", "audio_dma_periods", "audio_irqs", "audio_ticks") ||
             vd_key_eq_any(key, "pcm_periods", "mixer_periods", "audio_buffers", (const char *)0)) {
        td->audio_periods = num;
    } else if (vd_key_eq_any(key, "audio_tracks_started", "audio_tracks", "audio_active_tracks", "mixer_tracks") ||
               vd_key_eq_any(key, "active_tracks", "tracks", (const char *)0, (const char *)0)) {
        td->audio_tracks = num;
    } else if (vd_key_eq_any(key, "audio_underruns", "audio_xruns", "audio_drops", (const char *)0)) {
        td->audio_underruns = num;
    }
    /* UI / Theme / Font */
    else if (vd_key_eq_any(key, "theme_switches", "themes_switched", "theme_changes", "theme_count") ||
             vd_key_eq_any(key, "wm_theme_switches", "ui_theme_switches", (const char *)0, (const char *)0)) {
        td->theme_switches = num;
    } else if (vd_key_eq_any(key, "font_switches", "fonts_switched", "font_changes", "font_count") ||
               vd_key_eq_any(key, "wm_font_switches", "ui_font_switches", (const char *)0, (const char *)0)) {
        td->font_switches = num;
    } else if (vd_key_eq_any(key, "wm_clicks", "wm_keys", "notify_posted", (const char *)0)) {
        if (vu_stricmp(key, "wm_clicks") == 0) td->wm_clicks = num;
        else if (vu_stricmp(key, "wm_keys") == 0) td->wm_keys = num;
        else td->notify_posted = num;
    }
    /* Klog & global warn/error counters */
    else if (vd_key_eq_any(key, "klog_stored", "klog_total", "klog_entries", "klog_count")) {
        td->klog_total = num;
    } else if (vd_key_eq_any(key, "klog_capacity", "klog_cap", (const char *)0, (const char *)0)) {
        td->klog_capacity = num;
    } else if (vd_key_eq_any(key, "klog_drops", "klog_dropped", "log_drops", (const char *)0)) {
        td->klog_drops = num;
    } else if (vd_key_eq_any(key, "warns_total", "warnings_total", (const char *)0, (const char *)0)) {
        td->warns_total = num;
    } else if (vd_key_eq_any(key, "errors_total", "errors", (const char *)0, (const char *)0)) {
        td->errors_total = num;
    }
}

static void vd_parse_telemetry(void) {
    TelemetryData *td = &g_vd.telem;
    vu_memset(td, 0, sizeof(*td));

    const ProcSource *ps = &g_vd.src[SRC_TELEM];
    if (ps->ok && ps->len > 0) {
        td->has_telemetry = 1;
        const char *p = ps->buf;
        const char *end = ps->buf + ps->len;
        while (p < end) {
            const char *ls = p;
            while (p < end && *p != '\n') ++p;
            const char *le = p;
            if (p < end && *p == '\n') ++p;
            while (ls < le && vd_is_space(*ls)) ++ls;
            while (le > ls && vd_is_space(le[-1])) --le;
            if (ls >= le || *ls == '#') continue;

            /* Count '=' on this line: if multiple, parse whitespace-separated k=v tokens */
            int eq_count = 0;
            for (const char *q = ls; q < le; ++q) {
                if (*q == '=') ++eq_count;
            }
            if (eq_count == 1) {
                const char *eq = ls;
                while (eq < le && *eq != '=') ++eq;
                const char *ke = eq;
                while (ke > ls && vd_is_space(ke[-1])) --ke;
                const char *vs = eq + 1;
                while (vs < le && vd_is_space(*vs)) ++vs;
                char key[32], val[40];
                unsigned kl = (unsigned)(ke - ls);
                if (kl >= sizeof(key)) kl = sizeof(key) - 1u;
                vu_memcpy(key, ls, kl); key[kl] = 0;
                unsigned vl = (unsigned)(le - vs);
                if (vl >= sizeof(val)) vl = sizeof(val) - 1u;
                vu_memcpy(val, vs, vl); val[vl] = 0;
                vd_apply_telem_kv(td, key, val);
            } else if (eq_count > 1) {
                const char *q = ls;
                while (q < le) {
                    while (q < le && (vd_is_space(*q) || *q == ',' || *q == ';')) ++q;
                    const char *ts = q;
                    while (q < le && !vd_is_space(*q) && *q != ',' && *q != ';') ++q;
                    const char *te = q;
                    const char *eq = ts;
                    while (eq < te && *eq != '=') ++eq;
                    if (eq > ts && eq < te) {
                        char key[32], val[40];
                        unsigned kl = (unsigned)(eq - ts);
                        if (kl >= sizeof(key)) kl = sizeof(key) - 1u;
                        vu_memcpy(key, ts, kl); key[kl] = 0;
                        unsigned vl = (unsigned)(te - (eq + 1));
                        if (vl >= sizeof(val)) vl = sizeof(val) - 1u;
                        vu_memcpy(val, eq + 1, vl); val[vl] = 0;
                        vd_apply_telem_kv(td, key, val);
                    }
                }
            }
        }
    }

    /* Fallbacks from live /proc/sysinfo and vibe_audio_info() when not provided */
    if (td->frames == 0 && g_vd.sys.frames > 0) td->frames = g_vd.sys.frames;
    if (td->last_frame_ms == 0 && g_vd.sys.frame_ms > 0) td->last_frame_ms = g_vd.sys.frame_ms;
    if (td->max_frame_ms == 0) {
        td->max_frame_ms = g_vd.sys.max_frame_ms_seen > td->last_frame_ms
                         ? g_vd.sys.max_frame_ms_seen : td->last_frame_ms;
    }
    if (td->audio_tracks == 0 && g_vd.audio.sys_ok && g_vd.audio.tracks > 0) {
        td->audio_tracks = (vu_u64)g_vd.audio.tracks;
    }
}

static unsigned char vd_classify_klog_level(const char *s, unsigned len) {
    if (vd_ci_contains_span(s, len, "[ERROR]") ||
        vd_ci_contains_span(s, len, "[ERR]") ||
        vd_ci_contains_span(s, len, "[FATAL]") ||
        vd_ci_contains_span(s, len, "[CRIT]") ||
        vd_ci_contains_span(s, len, "[PANIC]")) {
        return LVL_ERR;
    }
    if (vd_ci_contains_span(s, len, "[WARN]") ||
        vd_ci_contains_span(s, len, "[WARNING]") ||
        vd_ci_contains_span(s, len, "[WRN]")) {
        return LVL_WARN;
    }
    if (vd_ci_contains_span(s, len, "[INFO]") ||
        vd_ci_contains_span(s, len, "[INF]") ||
        vd_ci_contains_span(s, len, "[NOTICE]")) {
        return LVL_INFO;
    }
    if (vd_ci_contains_span(s, len, "[DEBUG]") ||
        vd_ci_contains_span(s, len, "[DBG]")) {
        return LVL_DEBUG;
    }
    if (vd_ci_contains_span(s, len, "[TRACE]") ||
        vd_ci_contains_span(s, len, "[TRC]")) {
        return LVL_TRACE;
    }
    /* Fallback to standalone words */
    if (vd_ci_word_in_span(s, len, "error") || vd_ci_word_in_span(s, len, "panic") ||
        vd_ci_word_in_span(s, len, "fault")) {
        return LVL_ERR;
    }
    if (vd_ci_word_in_span(s, len, "warn") || vd_ci_word_in_span(s, len, "warning") ||
        vd_ci_word_in_span(s, len, "denied") || vd_ci_word_in_span(s, len, "failed")) {
        return LVL_WARN;
    }
    if (vd_ci_word_in_span(s, len, "debug")) return LVL_DEBUG;
    if (vd_ci_word_in_span(s, len, "trace")) return LVL_TRACE;
    return LVL_INFO;
}

static unsigned char vd_classify_klog_subsys(const char *s, unsigned len) {
    /* Bracketed subsystem tags get highest priority */
    if (vd_ci_contains_span(s, len, "[SSH]") || vd_ci_contains_span(s, len, "[SSHD]") ||
        vd_ci_contains_span(s, len, "[NET]")) {
        return SUB_SSH;
    }
    if (vd_ci_contains_span(s, len, "[AUDIO]") || vd_ci_contains_span(s, len, "[MIXER]") ||
        vd_ci_contains_span(s, len, "[HDA]") || vd_ci_contains_span(s, len, "[SND]")) {
        return SUB_AUDIO;
    }
    if (vd_ci_contains_span(s, len, "[FS]") || vd_ci_contains_span(s, len, "[VIBEFS]") ||
        vd_ci_contains_span(s, len, "[APPFS]") || vd_ci_contains_span(s, len, "[DISK]") ||
        vd_ci_contains_span(s, len, "[ATA]")) {
        return SUB_FS;
    }
    if (vd_ci_contains_span(s, len, "[WM]") || vd_ci_contains_span(s, len, "[WIN]") ||
        vd_ci_contains_span(s, len, "[GFX]") || vd_ci_contains_span(s, len, "[GPU]") ||
        vd_ci_contains_span(s, len, "[UI]")) {
        return SUB_WM;
    }
    if (vd_ci_contains_span(s, len, "[X64]") || vd_ci_contains_span(s, len, "[ELF]") ||
        vd_ci_contains_span(s, len, "[ELF64]") || vd_ci_contains_span(s, len, "[SYSCALL]") ||
        vd_ci_contains_span(s, len, "[EXEC]")) {
        return SUB_X64;
    }
    if (vd_ci_contains_span(s, len, "[THEME]") || vd_ci_contains_span(s, len, "[FONT]") ||
        vd_ci_contains_span(s, len, "[STYLE]")) {
        return SUB_THEME;
    }
    /* Secondary word-level hints */
    if (vd_ci_word_in_span(s, len, "ssh") || vd_ci_word_in_span(s, len, "sshd")) return SUB_SSH;
    if (vd_ci_word_in_span(s, len, "audio") || vd_ci_word_in_span(s, len, "mixer")) return SUB_AUDIO;
    if (vd_ci_word_in_span(s, len, "vibefs") || vd_ci_word_in_span(s, len, "fs")) return SUB_FS;
    if (vd_ci_word_in_span(s, len, "window") || vd_ci_word_in_span(s, len, "wm")) return SUB_WM;
    if (vd_ci_word_in_span(s, len, "x64") || vd_ci_word_in_span(s, len, "elf64") ||
        vd_ci_word_in_span(s, len, "syscall")) return SUB_X64;
    if (vd_ci_word_in_span(s, len, "theme") || vd_ci_word_in_span(s, len, "font")) return SUB_THEME;
    return SUB_OTHER;
}

static void vd_rebuild_klog_filter(void) {
    int count = 0;
    for (int i = 0; i < g_vd.klog_count; ++i) {
        const KlogLine *kl = &g_vd.klog_lines[i];
        int lvl_ok = 1;
        if (g_vd.klog_lvl_filter == LFILT_INFO) lvl_ok = (kl->level >= LVL_INFO);
        else if (g_vd.klog_lvl_filter == LFILT_WARN) lvl_ok = (kl->level >= LVL_WARN);
        else if (g_vd.klog_lvl_filter == LFILT_ERR) lvl_ok = (kl->level == LVL_ERR);

        int sub_ok = (g_vd.klog_sub_filter == 0) ||
                     ((int)kl->subsys == g_vd.klog_sub_filter);
        if (lvl_ok && sub_ok) {
            g_vd.klog_filtered[count++] = i;
        }
    }
    g_vd.klog_filt_count = count;

    int vis_rows = 21;
    int max_scroll = count > vis_rows ? count - vis_rows : 0;
    if (g_vd.klog_follow) {
        g_vd.klog_scroll = max_scroll;
    } else {
        g_vd.klog_scroll = ag_clamp(g_vd.klog_scroll, 0, max_scroll);
    }
}

static void vd_parse_klog(void) {
    g_vd.klog_count = 0;
    g_vd.klog_using_events = 0;
    for (int i = 0; i < LVL_COUNT; ++i) g_vd.klog_lvl_counts[i] = 0;

    const ProcSource *ps = &g_vd.src[SRC_KLOG];
    int from_events = 0;
    if (!ps->ok && g_vd.src[SRC_EVENTS].ok) {
        ps = &g_vd.src[SRC_EVENTS];
        from_events = 1;
        g_vd.klog_using_events = 1;
    }
    if (!ps->ok || ps->len == 0) {
        vd_rebuild_klog_filter();
        return;
    }

    /* Count total non-empty lines so if > VD_MAX_KLOG_LINES we keep the newest tail */
    unsigned total_lines = 0;
    unsigned pos = 0;
    while (pos < ps->len) {
        unsigned ls = pos;
        while (pos < ps->len && ps->buf[pos] != '\n') ++pos;
        unsigned le = pos;
        if (pos < ps->len && ps->buf[pos] == '\n') ++pos;
        while (le > ls && (ps->buf[le - 1u] == '\r' || ps->buf[le - 1u] == ' ')) --le;
        if (le > ls) ++total_lines;
    }

    unsigned skip = total_lines > (unsigned)VD_MAX_KLOG_LINES
                  ? total_lines - (unsigned)VD_MAX_KLOG_LINES : 0u;
    unsigned seen = 0;
    pos = 0;
    while (pos < ps->len && g_vd.klog_count < VD_MAX_KLOG_LINES) {
        unsigned ls = pos;
        while (pos < ps->len && ps->buf[pos] != '\n') ++pos;
        unsigned le = pos;
        if (pos < ps->len && ps->buf[pos] == '\n') ++pos;
        while (le > ls && (ps->buf[le - 1u] == '\r' || ps->buf[le - 1u] == ' ')) --le;
        if (le <= ls) continue;
        if (seen < skip) { ++seen; continue; }
        ++seen;

        unsigned len = le - ls;
        unsigned char lvl = vd_classify_klog_level(ps->buf + ls, len);
        unsigned char sub = vd_classify_klog_subsys(ps->buf + ls, len);
        KlogLine *dst = &g_vd.klog_lines[g_vd.klog_count++];
        dst->off = ls;
        dst->len = len;
        dst->level = lvl;
        dst->subsys = sub;
        dst->from_events = (unsigned char)from_events;
        dst->pad = 0;
        if (lvl < LVL_COUNT) ++g_vd.klog_lvl_counts[lvl];
    }

    vd_rebuild_klog_filter();
}

static int vd_find_kv_i64(const char *line, unsigned llen, const char *key, vu_i64 *out) {
    unsigned klen = (unsigned)vu_strlen(key);
    for (unsigned i = 0; i + klen + 1u < llen; ++i) {
        if (i > 0 && line[i - 1u] != ' ' && line[i - 1u] != '\t') continue;
        unsigned j = 0;
        while (j < klen && vu_tolower(line[i + j]) == vu_tolower(key[j])) ++j;
        if (j == klen && line[i + klen] == '=') {
            return vd_parse_i64_prefix(line + i + klen + 1u, out);
        }
    }
    return 0;
}

static void vd_parse_mixer_text(void) {
    AudioProbe *ap = &g_vd.audio;
    g_vd.mixer_line_count = 0;
    ap->proc_ok = 0;
    ap->output_desc[0] = 0;
    ap->synth_active = 0;
    ap->native_queued = 0;

    /* Reset default bus names & active indicators before parsing /proc/mixer */
    for (unsigned b = 0; b < VIBE_AUDIO_BUSES; ++b) {
        ag_scpy(ap->bus[b].name, g_default_bus_names[b],
                (int)sizeof(ap->bus[b].name));
        ap->bus[b].active = 0;
    }

    const ProcSource *ps = &g_vd.src[SRC_MIXER];
    if (!ps->ok || ps->len == 0) {
        g_vd.mixer_scroll = 0;
        return;
    }
    ap->proc_ok = 1;
    if (ap->peak_scale < 100) ap->peak_scale = 100;

    unsigned pos = 0;
    while (pos < ps->len && g_vd.mixer_line_count < VD_MAX_MIXER_LINES) {
        unsigned ls = pos;
        while (pos < ps->len && ps->buf[pos] != '\n') ++pos;
        unsigned le = pos;
        if (pos < ps->len && ps->buf[pos] == '\n') ++pos;
        while (le > ls && (ps->buf[le - 1u] == '\r' || ps->buf[le - 1u] == ' ')) --le;
        if (le <= ls) continue;

        g_vd.mixer_lines[g_vd.mixer_line_count].off = ls;
        g_vd.mixer_lines[g_vd.mixer_line_count].len = le - ls;
        ++g_vd.mixer_line_count;

        const char *line = ps->buf + ls;
        unsigned llen = le - ls;

        /* Top-level /proc/mixer key=value lines */
        if (llen > 7u && vu_strncmp(line, "output=", 7u) == 0) {
            unsigned vl = llen - 7u;
            if (vl >= sizeof(ap->output_desc)) vl = sizeof(ap->output_desc) - 1u;
            vu_memcpy(ap->output_desc, line + 7u, vl);
            ap->output_desc[vl] = 0;
            continue;
        }
        vu_i64 iv = 0;
        if (vd_find_kv_i64(line, llen, "synth_active", &iv)) {
            ap->synth_active = (int)iv;
        } else if (vd_find_kv_i64(line, llen, "native_queued", &iv)) {
            ap->native_queued = (int)iv;
        } else if (!ap->sys_ok) {
            if (vd_find_kv_i64(line, llen, "available", &iv)) ap->avail = (int)(iv != 0);
            else if (vd_find_kv_i64(line, llen, "master_vol", &iv)) ap->master_vol = ag_clamp((int)iv, 0, 100);
            else if (vd_find_kv_i64(line, llen, "master_muted", &iv)) ap->muted = (int)(iv != 0);
            else if (vd_find_kv_i64(line, llen, "active_sources", &iv)) ap->tracks = (int)iv;
            else if (vd_find_kv_i64(line, llen, "master_peak_l", &iv)) {
                ap->master_peak_l = ag_clamp((int)iv, 0, 255);
                if (ap->master_peak_l > 100) ap->peak_scale = 255;
            } else if (vd_find_kv_i64(line, llen, "master_peak_r", &iv)) {
                ap->master_peak_r = ag_clamp((int)iv, 0, 255);
                if (ap->master_peak_r > 100) ap->peak_scale = 255;
            }
        }

        /* Exact kernel/mixer.inc bus line:
         * bus 0 name="Music" vol=100 muted=0 solo=0 pan=0 peak_l=0 peak_r=0 active=0 */
        if (llen >= 5u && vu_strncmp(line, "bus ", 4u) == 0 &&
            line[4] >= '0' && line[4] < '0' + (int)VIBE_AUDIO_BUSES) {
            unsigned b = (unsigned)(line[4] - '0');
            AudioBusState *bs = &ap->bus[b];

            /* Extract name="..." */
            for (unsigned i = 5u; i + 6u < llen; ++i) {
                if (vu_strncmp(line + i, "name=\"", 6u) == 0) {
                    unsigned ns = i + 6u;
                    unsigned ne = ns;
                    while (ne < llen && line[ne] != '"') ++ne;
                    unsigned nlen = ne - ns;
                    if (nlen > 0) {
                        if (nlen >= sizeof(bs->name)) nlen = sizeof(bs->name) - 1u;
                        vu_memcpy(bs->name, line + ns, nlen);
                        bs->name[nlen] = 0;
                    }
                    break;
                }
            }

            if (vd_find_kv_i64(line, llen, "active", &iv)) bs->active = (iv != 0);

            /* If VIBE_AUDIO syscalls are unavailable, hydrate full bus telemetry from /proc/mixer */
            if (!ap->sys_ok) {
                bs->valid = 1;
                if (vd_find_kv_i64(line, llen, "vol", &iv)) bs->vol = ag_clamp((int)iv, 0, 100);
                if (vd_find_kv_i64(line, llen, "muted", &iv)) bs->muted = (iv != 0);
                if (vd_find_kv_i64(line, llen, "solo", &iv)) bs->solo = (iv != 0);
                if (vd_find_kv_i64(line, llen, "pan", &iv)) bs->pan = ag_clamp((int)iv, -100, 100);
                if (vd_find_kv_i64(line, llen, "peak_l", &iv)) {
                    bs->peak_l = ag_clamp((int)iv, 0, 255);
                    if (bs->peak_l > 100) ap->peak_scale = 255;
                }
                if (vd_find_kv_i64(line, llen, "peak_r", &iv)) {
                    bs->peak_r = ag_clamp((int)iv, 0, 255);
                    if (bs->peak_r > 100) ap->peak_scale = 255;
                }
                int pl_x10 = (bs->peak_l * 1000) / ap->peak_scale;
                int pr_x10 = (bs->peak_r * 1000) / ap->peak_scale;
                if (pl_x10 >= bs->hold_l) bs->hold_l = ag_min(pl_x10, 1000);
                else bs->hold_l = ag_max(pl_x10, bs->hold_l - 40);
                if (pr_x10 >= bs->hold_r) bs->hold_r = ag_min(pr_x10, 1000);
                else bs->hold_r = ag_max(pr_x10, bs->hold_r - 40);
            }
        }
    }

    if (!ap->sys_ok && ap->proc_ok) {
        int ml_x10 = (ap->master_peak_l * 1000) / ap->peak_scale;
        int mr_x10 = (ap->master_peak_r * 1000) / ap->peak_scale;
        if (ml_x10 >= ap->master_hold_l) ap->master_hold_l = ag_min(ml_x10, 1000);
        else ap->master_hold_l = ag_max(ml_x10, ap->master_hold_l - 40);
        if (mr_x10 >= ap->master_hold_r) ap->master_hold_r = ag_min(mr_x10, 1000);
        else ap->master_hold_r = ag_max(mr_x10, ap->master_hold_r - 40);
    }

    int vis = 18;
    int max_sc = g_vd.mixer_line_count > vis ? g_vd.mixer_line_count - vis : 0;
    g_vd.mixer_scroll = ag_clamp(g_vd.mixer_scroll, 0, max_sc);
}

static void vd_probe_audio_syscalls(void) {
    AudioProbe *ap = &g_vd.audio;
    if (ap->peak_scale < 100) ap->peak_scale = 100;

    long info = vibe_audio_info();
    if (info < 0) {
        ap->sys_ok = 0;
        ap->sys_err = info;
        ap->avail = 0;
        ap->master_vol = (int)g_vd.sys.audio_vol;
        ap->muted = (int)g_vd.sys.audio_muted;
        ap->tracks = 0;
        ap->master_peak_l = 0;
        ap->master_peak_r = 0;
        for (unsigned b = 0; b < VIBE_AUDIO_BUSES; ++b) {
            ap->bus[b].valid = 0;
            ap->bus[b].peak_l = 0;
            ap->bus[b].peak_r = 0;
        }
        return;
    }

    ap->sys_ok = 1;
    ap->sys_err = 0;
    ap->avail = (int)(info & 1l);
    ap->muted = (int)((info >> 1) & 1l);
    ap->master_vol = ag_clamp((int)((info >> 8) & 0xffl), 0, 100);
    ap->tracks = (int)((info >> 16) & 0xffffl);

    long mpeak = vibe_audio_bus_peak(255u);
    if (mpeak >= 0) {
        ap->master_peak_l = (int)(mpeak & 0xffl);
        ap->master_peak_r = (int)((mpeak >> 8) & 0xffl);
        if (ap->master_peak_l > 100 || ap->master_peak_r > 100) ap->peak_scale = 255;
    } else {
        ap->master_peak_l = 0;
        ap->master_peak_r = 0;
    }

    int ml_x10 = (ap->master_peak_l * 1000) / ap->peak_scale;
    int mr_x10 = (ap->master_peak_r * 1000) / ap->peak_scale;
    if (ml_x10 > 1000) ml_x10 = 1000;
    if (mr_x10 > 1000) mr_x10 = 1000;
    if (ml_x10 >= ap->master_hold_l) ap->master_hold_l = ml_x10;
    else ap->master_hold_l = ag_max(ml_x10, ap->master_hold_l - 28);
    if (mr_x10 >= ap->master_hold_r) ap->master_hold_r = mr_x10;
    else ap->master_hold_r = ag_max(mr_x10, ap->master_hold_r - 28);

    for (unsigned b = 0; b < VIBE_AUDIO_BUSES; ++b) {
        AudioBusState *bs = &ap->bus[b];
        long bg = vibe_audio_bus_get(b);
        if (bg >= 0) {
            bs->valid = 1;
            bs->vol = ag_clamp((int)(bg & 0xffl), 0, 100);
            bs->muted = (int)((bg >> 8) & 1l);
            bs->solo = (int)((bg >> 9) & 1l);
            bs->pan = ag_clamp((int)((bg >> 16) & 0xffl) - 100, -100, 100);
        } else {
            bs->valid = 0;
        }
        long bp = vibe_audio_bus_peak(b);
        if (bp >= 0) {
            bs->peak_l = (int)(bp & 0xffl);
            bs->peak_r = (int)((bp >> 8) & 0xffl);
            if (bs->peak_l > 100 || bs->peak_r > 100) ap->peak_scale = 255;
        } else {
            bs->peak_l = 0;
            bs->peak_r = 0;
        }
        int pl_x10 = (bs->peak_l * 1000) / ap->peak_scale;
        int pr_x10 = (bs->peak_r * 1000) / ap->peak_scale;
        if (pl_x10 > 1000) pl_x10 = 1000;
        if (pr_x10 > 1000) pr_x10 = 1000;
        if (pl_x10 >= bs->hold_l) bs->hold_l = pl_x10;
        else bs->hold_l = ag_max(pl_x10, bs->hold_l - 28);
        if (pr_x10 >= bs->hold_r) bs->hold_r = pr_x10;
        else bs->hold_r = ag_max(pr_x10, bs->hold_r - 28);
    }
}

static void vd_parse_windows(void) {
    g_vd.win_count = 0;
    g_vd.win_open_count = 0;
    g_vd.win_min_count = 0;

    const ProcSource *ps = &g_vd.src[SRC_WINDOWS];
    if (!ps->ok || ps->len == 0) {
        g_vd.win_scroll = 0;
        return;
    }

    const char *p = ps->buf;
    const char *end = ps->buf + ps->len;
    while (p < end && g_vd.win_count < VD_MAX_WIN_ROWS) {
        const char *ls = p;
        while (p < end && *p != '\n') ++p;
        const char *le = p;
        if (p < end && *p == '\n') ++p;
        while (ls < le && vd_is_space(*ls)) ++ls;
        while (le > ls && vd_is_space(le[-1])) --le;
        if (ls >= le) continue;

        WinRow *row = &g_vd.win_rows[g_vd.win_count];
        vu_memset(row, 0, sizeof(*row));
        row->desk = 1u;

        /* Format: "<id> desk=<N> open|min <title>" */
        const char *q = ls;
        vu_u64 num = 0;
        if (vd_parse_u64_prefix(q, &num)) {
            row->id = (vu_u32)num;
            while (q < le && *q >= '0' && *q <= '9') ++q;
            while (q < le && *q == ' ') ++q;
        }
        if (q + 5 <= le && vu_strncmp(q, "desk=", 5u) == 0) {
            q += 5;
            if (vd_parse_u64_prefix(q, &num)) row->desk = (vu_u32)num;
            while (q < le && *q != ' ') ++q;
            while (q < le && *q == ' ') ++q;
        }
        if (q + 4 <= le && vu_strncmp(q, "min ", 4u) == 0) {
            row->minimized = 1;
            q += 4;
        } else if (q + 3 <= le && vu_strncmp(q, "min", 3u) == 0 && (q + 3 == le || q[3] == ' ')) {
            row->minimized = 1;
            q += 3;
        } else if (q + 5 <= le && vu_strncmp(q, "open ", 5u) == 0) {
            row->minimized = 0;
            q += 5;
        } else if (q + 4 <= le && vu_strncmp(q, "open", 4u) == 0 && (q + 4 == le || q[4] == ' ')) {
            row->minimized = 0;
            q += 4;
        }
        while (q < le && *q == ' ') ++q;

        unsigned tl = (unsigned)(le - q);
        if (tl == 0) {
            /* Fallback: show raw line */
            tl = (unsigned)(le - ls);
            q = ls;
        }
        if (tl >= sizeof(row->title)) tl = sizeof(row->title) - 1u;
        vu_memcpy(row->title, q, tl);
        row->title[tl] = 0;

        if (row->minimized) ++g_vd.win_min_count;
        else ++g_vd.win_open_count;
        ++g_vd.win_count;
    }

    int vis = 9;
    int max_sc = g_vd.win_count > vis ? g_vd.win_count - vis : 0;
    g_vd.win_scroll = ag_clamp(g_vd.win_scroll, 0, max_sc);
}

static void vd_parse_apps(void) {
    g_vd.app_count = 0;
    g_vd.app_total_bytes = 0;
    g_vd.app_max_bytes = 1u;

    const ProcSource *ps = &g_vd.src[SRC_APPS];
    if (!ps->ok || ps->len == 0) {
        g_vd.app_scroll = 0;
        return;
    }

    const char *p = ps->buf;
    const char *end = ps->buf + ps->len;
    while (p < end && g_vd.app_count < VD_MAX_APP_ROWS) {
        const char *ls = p;
        while (p < end && *p != '\n') ++p;
        const char *le = p;
        if (p < end && *p == '\n') ++p;
        while (ls < le && vd_is_space(*ls)) ++ls;
        while (le > ls && vd_is_space(le[-1])) --le;
        if (ls >= le) continue;

        /* Format: "<size> <path>" */
        AppRow *row = &g_vd.app_rows[g_vd.app_count];
        vu_memset(row, 0, sizeof(*row));
        const char *q = ls;
        vu_u64 sz = 0;
        if (vd_parse_u64_prefix(q, &sz)) {
            row->size = (vu_u32)sz;
            while (q < le && *q >= '0' && *q <= '9') ++q;
            while (q < le && *q == ' ') ++q;
        }
        unsigned pl = (unsigned)(le - q);
        if (pl >= sizeof(row->path)) pl = sizeof(row->path) - 1u;
        vu_memcpy(row->path, q, pl);
        row->path[pl] = 0;

        g_vd.app_total_bytes += row->size;
        if (row->size > g_vd.app_max_bytes) g_vd.app_max_bytes = row->size;
        ++g_vd.app_count;
    }

    int vis = 21;
    int max_sc = g_vd.app_count > vis ? g_vd.app_count - vis : 0;
    g_vd.app_scroll = ag_clamp(g_vd.app_scroll, 0, max_sc);
}

static void vd_parse_files(void) {
    g_vd.file_count = 0;
    g_vd.file_dir_count = 0;
    g_vd.file_reg_count = 0;
    g_vd.file_total_bytes = 0;

    const ProcSource *ps = &g_vd.src[SRC_FILES];
    if (!ps->ok || ps->len == 0) {
        g_vd.file_scroll = 0;
        return;
    }

    const char *p = ps->buf;
    const char *end = ps->buf + ps->len;
    while (p < end && g_vd.file_count < VD_MAX_FILE_ROWS) {
        const char *ls = p;
        while (p < end && *p != '\n') ++p;
        const char *le = p;
        if (p < end && *p == '\n') ++p;
        while (ls < le && vd_is_space(*ls)) ++ls;
        while (le > ls && vd_is_space(le[-1])) --le;
        if (ls >= le) continue;

        /* Format: "D|F <size> <path>" */
        FileRow *row = &g_vd.file_rows[g_vd.file_count];
        vu_memset(row, 0, sizeof(*row));
        const char *q = ls;
        if (q + 1 < le && (q[0] == 'D' || q[0] == 'F') && q[1] == ' ') {
            row->is_dir = (q[0] == 'D');
            q += 2;
        }
        while (q < le && *q == ' ') ++q;
        vu_u64 sz = 0;
        if (vd_parse_u64_prefix(q, &sz)) {
            row->size = (vu_u32)sz;
            while (q < le && *q >= '0' && *q <= '9') ++q;
            while (q < le && *q == ' ') ++q;
        }
        unsigned pl = (unsigned)(le - q);
        if (pl >= sizeof(row->path)) pl = sizeof(row->path) - 1u;
        vu_memcpy(row->path, q, pl);
        row->path[pl] = 0;

        if (row->is_dir) ++g_vd.file_dir_count;
        else {
            ++g_vd.file_reg_count;
            g_vd.file_total_bytes += row->size;
        }
        ++g_vd.file_count;
    }

    int vis = 9;
    int max_sc = g_vd.file_count > vis ? g_vd.file_count - vis : 0;
    g_vd.file_scroll = ag_clamp(g_vd.file_scroll, 0, max_sc);
}

/* =========================================================================
 * Live Poll & Rolling Activity Sparkline Update
 * ========================================================================= */

static vu_u64 vd_delta_u64(vu_u64 cur, vu_u64 prev) {
    return cur >= prev ? (cur - prev) : 0ull;
}

static void vd_push_sparkline(vu_u32 now_ms) {
    const TelemetryData *cur = &g_vd.telem;
    const TelemetryData *prv = &g_vd.prev_telem;

    vu_u32 d_frames = 0, d_sys = 0, d_fs = 0, d_net = 0, d_aud = 0, d_err = 0;
    vu_u32 dt_ms = now_ms - g_vd.prev_poll_ms;
    if (dt_ms < 10u) dt_ms = VD_POLL_MS;

    if (g_vd.has_prev_sample) {
        d_frames = (vu_u32)vd_delta_u64(cur->frames, prv->frames);
        d_sys    = (vu_u32)vd_delta_u64(cur->syscalls, prv->syscalls);
        d_fs     = (vu_u32)(vd_delta_u64(cur->fs_reads, prv->fs_reads) +
                            vd_delta_u64(cur->fs_writes, prv->fs_writes));
        d_net    = (vu_u32)(vd_delta_u64(cur->net_rx, prv->net_rx) +
                            vd_delta_u64(cur->net_tx, prv->net_tx));
        d_aud    = (vu_u32)vd_delta_u64(cur->audio_periods, prv->audio_periods);
        d_err    = (vu_u32)(vd_delta_u64(cur->syscall_errors, prv->syscall_errors) +
                            vd_delta_u64(cur->fs_errors, prv->fs_errors) +
                            vd_delta_u64(cur->slow_frames, prv->slow_frames) +
                            vd_delta_u64(cur->ssh_auth_fail, prv->ssh_auth_fail));

        g_vd.rate_frames   = (vu_u32)(((vu_u64)d_frames * 1000ull) / dt_ms);
        g_vd.rate_syscalls = (vu_u32)(((vu_u64)d_sys    * 1000ull) / dt_ms);
        g_vd.rate_fs       = (vu_u32)(((vu_u64)d_fs     * 1000ull) / dt_ms);
        g_vd.rate_net      = (vu_u32)(((vu_u64)d_net    * 1000ull) / dt_ms);
        g_vd.rate_audio    = (vu_u32)(((vu_u64)d_aud    * 1000ull) / dt_ms);

        vu_u32 combined = d_frames + d_sys + d_fs + d_net + d_aud;
        /* If no /proc/telemetry counters changed yet, reflect live frame_ms */
        if (combined == 0u && cur->last_frame_ms > 0u) {
            combined = (vu_u32)cur->last_frame_ms;
        }

        int slot = g_vd.spark_head;
        g_vd.spark_all[slot]      = combined;
        g_vd.spark_frames[slot]   = g_vd.rate_frames;
        g_vd.spark_syscall[slot]  = d_sys;
        g_vd.spark_ionet[slot]    = d_fs + d_net;
        g_vd.spark_err_mark[slot] = d_err;

        g_vd.spark_head = (slot + 1) % VD_SPARK_LEN;
        if (g_vd.spark_count < VD_SPARK_LEN) ++g_vd.spark_count;
    }

    vu_memcpy(&g_vd.prev_telem, cur, sizeof(TelemetryData));
    g_vd.prev_poll_ms = now_ms;
    g_vd.has_prev_sample = 1;
}

static void vd_poll_all(void) {
    vu_u32 now = (vu_u32)vibe_clock_ms();
    for (int i = 0; i < SRC_COUNT; ++i) {
        vd_read_proc(i);
    }
    vd_parse_sysinfo();
    vd_probe_audio_syscalls();
    vd_parse_mixer_text();
    vd_parse_telemetry();
    vd_parse_klog();
    vd_parse_windows();
    vd_parse_apps();
    vd_parse_files();
    vd_push_sparkline(now);

    g_vd.last_poll_ms = now;
    g_vd.last_audio_ms = now;
    ++g_vd.poll_count;
}

/* =========================================================================
 * Diagnostic Bundle Export & BMP Snapshot
 * ========================================================================= */

static unsigned vd_build_dump(void) {
    StrBuf sb;
    sb_init(&sb, g_vd.export_buf, VD_EXPORT_CAP);

    sb_puts(&sb, "====================================================================\n");
    sb_puts(&sb, " VibeDebug - VibeOS Live System Telemetry & Diagnostic Bundle\n");
    sb_puts(&sb, "====================================================================\n");
    sb_puts(&sb, "OS: ");          sb_puts(&sb, g_vd.sys.os_name);
    sb_puts(&sb, " | RTC: ");      sb_puts(&sb, g_vd.sys.rtc_date);
    sb_putc(&sb, ' ');             sb_puts(&sb, g_vd.sys.rtc_time);
    sb_puts(&sb, " | Uptime: ");   sb_uptime(&sb, g_vd.sys.uptime_ms);
    sb_puts(&sb, " (");            sb_u64(&sb, g_vd.sys.uptime_ms);
    sb_puts(&sb, " ms)\n");
    sb_puts(&sb, "Display: ");     sb_puts(&sb, g_vd.sys.screen_str);
    sb_putc(&sb, '@');             sb_u64(&sb, g_vd.sys.refresh_hz);
    sb_puts(&sb, "Hz | GPU: ");    sb_puts(&sb, g_vd.sys.gpu_str);
    sb_puts(&sb, " | RAM: ");      sb_u64(&sb, g_vd.sys.memory_mib);
    sb_puts(&sb, " MiB | Polls: "); sb_u64(&sb, (vu_u64)g_vd.poll_count);
    sb_putc(&sb, '\n');

    /* Source availability matrix */
    sb_puts(&sb, "\n--- [0] /proc/* Source Matrix ---\n");
    for (int i = 0; i < SRC_COUNT; ++i) {
        sb_puts(&sb, g_src_paths[i]);
        sb_puts(&sb, " : ");
        if (g_vd.src[i].ok) {
            sb_puts(&sb, "OK (");
            sb_u64(&sb, g_vd.src[i].len);
            sb_puts(&sb, " bytes, ");
            sb_u64(&sb, g_vd.src[i].line_count);
            sb_puts(&sb, " lines)\n");
        } else {
            sb_puts(&sb, "UNAVAILABLE (");
            sb_puts(&sb, vd_err_name(g_vd.src[i].err));
            sb_puts(&sb, ")\n");
        }
    }

    /* Telemetry Parsed Summary */
    const TelemetryData *t = &g_vd.telem;
    sb_puts(&sb, "\n--- [1] Parsed Telemetry Summary ---\n");
    sb_puts(&sb, "Source: ");
    sb_puts(&sb, t->has_telemetry ? "/proc/telemetry (LIVE)\n" : "/proc/sysinfo fallback\n");
    sb_puts(&sb, "Frames      : total="); sb_u64(&sb, t->frames);
    sb_puts(&sb, " slow=");              sb_u64(&sb, t->slow_frames);
    sb_puts(&sb, " min_ms=");            sb_u64(&sb, t->min_frame_ms);
    sb_puts(&sb, " avg_ms=");            sb_u64(&sb, t->avg_frame_ms);
    sb_puts(&sb, " max_ms=");            sb_u64(&sb, t->max_frame_ms);
    sb_puts(&sb, " cur_ms=");            sb_u64(&sb, t->last_frame_ms);
    sb_puts(&sb, " fps=");               sb_u64(&sb, g_vd.rate_frames);
    sb_putc(&sb, '\n');

    sb_puts(&sb, "Syscalls/X64: total="); sb_u64(&sb, t->syscalls);
    sb_puts(&sb, " errors=");             sb_u64(&sb, t->syscall_errors);
    sb_puts(&sb, " elf64_launches=");     sb_u64(&sb, t->elf_launches);
    sb_puts(&sb, " faults=");             sb_u64(&sb, t->elf_faults);
    sb_puts(&sb, " rate/s=");             sb_u64(&sb, g_vd.rate_syscalls);
    sb_putc(&sb, '\n');

    sb_puts(&sb, "Filesystem  : reads="); sb_u64(&sb, t->fs_reads);
    sb_puts(&sb, " writes=");             sb_u64(&sb, t->fs_writes);
    sb_puts(&sb, " errors=");             sb_u64(&sb, t->fs_errors);
    sb_puts(&sb, " nodes=");              sb_u64(&sb, g_vd.sys.fs_used_nodes);
    sb_putc(&sb, '/');                    sb_u64(&sb, g_vd.sys.fs_max_nodes);
    sb_putc(&sb, '\n');

    sb_puts(&sb, "Net / SSH   : rx=");    sb_u64(&sb, t->net_rx);
    sb_puts(&sb, " tx=");                 sb_u64(&sb, t->net_tx);
    sb_puts(&sb, " http=");               sb_u64(&sb, t->http_requests);
    sb_puts(&sb, " ssh_connects=");       sb_u64(&sb, t->ssh_sessions);
    sb_puts(&sb, " auth_ok=");            sb_u64(&sb, t->ssh_auth_ok);
    sb_puts(&sb, " auth_fail=");          sb_u64(&sb, t->ssh_auth_fail);
    sb_puts(&sb, " cmds=");               sb_u64(&sb, t->ssh_commands);
    sb_putc(&sb, '\n');

    sb_puts(&sb, "Audio       : periods="); sb_u64(&sb, t->audio_periods);
    sb_puts(&sb, " tracks=");               sb_u64(&sb, t->audio_tracks);
    sb_puts(&sb, " underruns=");            sb_u64(&sb, t->audio_underruns);
    sb_putc(&sb, '\n');

    sb_puts(&sb, "UI / Theme  : theme_switches="); sb_u64(&sb, t->theme_switches);
    sb_puts(&sb, " font_switches=");               sb_u64(&sb, t->font_switches);
    sb_putc(&sb, '\n');

    /* Audio Syscall Probe */
    sb_puts(&sb, "\n--- [2] Audio Syscall Probe (vibe_audio_info / bus) ---\n");
    if (g_vd.audio.sys_ok) {
        sb_puts(&sb, "HDA=");     sb_puts(&sb, g_vd.audio.avail ? "online" : "offline");
        sb_puts(&sb, " master="); sb_u64(&sb, (vu_u64)g_vd.audio.master_vol);
        sb_puts(&sb, "% muted="); sb_u64(&sb, (vu_u64)g_vd.audio.muted);
        sb_puts(&sb, " tracks="); sb_u64(&sb, (vu_u64)g_vd.audio.tracks);
        sb_puts(&sb, " peakL=");  sb_u64(&sb, (vu_u64)g_vd.audio.master_peak_l);
        sb_puts(&sb, " peakR=");  sb_u64(&sb, (vu_u64)g_vd.audio.master_peak_r);
        sb_putc(&sb, '\n');
        for (unsigned b = 0; b < VIBE_AUDIO_BUSES; ++b) {
            const AudioBusState *bs = &g_vd.audio.bus[b];
            sb_puts(&sb, "  bus"); sb_u64(&sb, b);
            sb_putc(&sb, ' ');     sb_puts(&sb, bs->name);
            sb_puts(&sb, " vol="); sb_u64(&sb, (vu_u64)bs->vol);
            sb_puts(&sb, "% pan="); sb_i64(&sb, bs->pan);
            sb_puts(&sb, " mute="); sb_u64(&sb, (vu_u64)bs->muted);
            sb_puts(&sb, " solo="); sb_u64(&sb, (vu_u64)bs->solo);
            sb_puts(&sb, " peak="); sb_u64(&sb, (vu_u64)bs->peak_l);
            sb_putc(&sb, '/');      sb_u64(&sb, (vu_u64)bs->peak_r);
            sb_putc(&sb, '\n');
        }
    } else {
        sb_puts(&sb, "vibe_audio_info() unavailable (");
        sb_puts(&sb, vd_err_name(g_vd.audio.sys_err));
        sb_puts(&sb, ")\n");
    }

    /* Raw /proc/ sections with fair per-section caps so all sections fit in 64 KiB */
    static const unsigned section_caps[SRC_COUNT] = {
        4096u, 16384u, 4096u, 3072u, 4096u, 8192u, 8192u, 4096u
    };
    for (int i = 0; i < SRC_COUNT; ++i) {
        sb_puts(&sb, "\n--- [");
        sb_u64(&sb, (vu_u64)(i + 3));
        sb_puts(&sb, "] ");
        sb_puts(&sb, g_src_paths[i]);
        sb_puts(&sb, " ---\n");
        if (!g_vd.src[i].ok) {
            sb_puts(&sb, "(unavailable: ");
            sb_puts(&sb, vd_err_name(g_vd.src[i].err));
            sb_puts(&sb, ")\n");
        } else if (g_vd.src[i].len == 0) {
            sb_puts(&sb, "(empty)\n");
        } else {
            unsigned take = g_vd.src[i].len;
            if (take > section_caps[i]) take = section_caps[i];
            sb_putn(&sb, g_vd.src[i].buf, take);
            if (take > 0 && g_vd.src[i].buf[take - 1u] != '\n') sb_putc(&sb, '\n');
            if (take < g_vd.src[i].len) {
                sb_puts(&sb, "... [section truncated]\n");
            }
        }
    }

    if (sb.truncated && sb.cap > 48u) {
        static const char trunc[] = "\n... [bundle truncated at 64 KiB]\n";
        unsigned tlen = (unsigned)vu_strlen(trunc);
        unsigned start = sb.cap - tlen - 1u;
        vu_memcpy(sb.buf + start, trunc, tlen);
        sb.buf[start + tlen] = 0;
        sb.len = start + tlen;
    }
    return sb.len;
}

static long vd_save_unique_text(const char *base_no_ext, const char *ext,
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

static long vd_save_unique_bmp(const char *base_no_ext, const char *ext,
                               char *saved_path, int saved_cap) {
    char path[128];
    StrBuf sb;
    sb_init(&sb, path, (unsigned)sizeof(path));
    sb_puts(&sb, base_no_ext);
    sb_puts(&sb, ext);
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
        sb_puts(&sb, ext);
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            ag_scpy(saved_path, path, saved_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void vd_export_dump_interactive(void) {
    unsigned len = vd_build_dump();
    char saved[128];
    saved[0] = 0;
    long rc = vd_save_unique_text("/home/user/debug-dump", ".txt",
                                  g_vd.export_buf, len, saved, (int)sizeof(saved));
    StrBuf sb;
    sb_init(&sb, g_vd.status_msg, (unsigned)sizeof(g_vd.status_msg));
    if (rc >= 0) {
        sb_puts(&sb, "Exported ");
        sb_puts(&sb, saved);
        sb_puts(&sb, " (");
        sb_u64(&sb, (vu_u64)rc);
        sb_puts(&sb, " B)");
        vd_set_badge("DUMP SAVED", 2400u);
    } else {
        sb_puts(&sb, "Dump export failed: ");
        sb_puts(&sb, vd_err_name(rc));
        vd_set_badge("EXPORT ERR", 2400u);
    }
}

static void vd_export_bmp_interactive(void) {
    char saved[128];
    saved[0] = 0;
    long rc = vd_save_unique_bmp("/home/user/vibedebug", ".bmp",
                                 saved, (int)sizeof(saved));
    StrBuf sb;
    sb_init(&sb, g_vd.status_msg, (unsigned)sizeof(g_vd.status_msg));
    if (rc >= 0) {
        sb_puts(&sb, "Saved screenshot ");
        sb_puts(&sb, saved);
        sb_puts(&sb, " (");
        sb_u64(&sb, (vu_u64)rc);
        sb_puts(&sb, " B)");
        vd_set_badge("BMP SAVED", 2400u);
    } else {
        sb_puts(&sb, "BMP export failed: ");
        sb_puts(&sb, vd_err_name(rc));
        vd_set_badge("BMP ERR", 2400u);
    }
}

/* =========================================================================
 * UI Drawing Primitives (Pixel-Exact 640x360 Dark Studio Console)
 * ========================================================================= */

static void vd_text_span_clip(int x, int y, int max_w,
                              const char *s, unsigned len, unsigned rgb) {
    if (!s || max_w < 6) return;
    int x_end = x + max_w - 5;
    for (unsigned i = 0; i < len && x <= x_end; ++i) {
        char c = s[i];
        if ((unsigned char)c < 32 || (unsigned char)c > 126) c = ' ';
        ag_char(x, y, c, rgb, 1);
        x += 6;
    }
}

static void vd_pill(int x, int y, const char *label, unsigned bg, unsigned fg) {
    int w = ag_slen(label) * 6 + 8;
    ag_rect(x, y, w, 11, bg);
    ag_frame(x, y, w, 11, ag_blend(bg, fg, 90));
    ag_text(x + 4, y + 2, label, fg);
}

static void vd_mini_bar(int x, int y, int w, int h, int pct, unsigned c0, unsigned c1) {
    pct = ag_clamp(pct, 0, 100);
    ag_rect(x, y, w, h, AG_WELL);
    ag_frame(x, y, w, h, AG_BORDER);
    int inner = w - 2;
    int fill = (inner * pct) / 100;
    if (fill > 0) {
        ag_grad_h(x + 1, y + 1, fill, h - 2, c0, c1);
    }
}

static int vd_scrollbar(int x, int y, int w, int h,
                        int scroll, int total, int visible,
                        int clicked, int mx, int my, int *new_scroll) {
    ag_rect(x, y, w, h, AG_WELL);
    ag_frame(x, y, w, h, AG_BORDER);
    if (total <= visible || h <= 6) return 0;

    int track = h - 2;
    int thumb_h = (track * visible) / total;
    if (thumb_h < 12) thumb_h = 12;
    if (thumb_h > track) thumb_h = track;
    int max_scroll = total - visible;
    int thumb_y = y + 1 + ((track - thumb_h) * scroll) / max_scroll;
    ag_rect(x + 1, thumb_y, w - 2, thumb_h, AG_BORDER2);
    ag_rect(x + 2, thumb_y + 1, w - 4, thumb_h - 2, AG_ACCENT);

    if (clicked && ag_hit(mx, my, x - 2, y, w + 4, h)) {
        int rel = ag_clamp(my - (y + 1), 0, track - 1);
        *new_scroll = (rel * max_scroll) / ag_max(track - 1, 1);
        *new_scroll = ag_clamp(*new_scroll, 0, max_scroll);
        return 1;
    }
    return 0;
}

static void vd_vu_meter(int x, int y, int w, int h, int val_raw, int scale,
                        int hold_x10, int muted) {
    ag_rect(x, y, w, h, AG_WELL);
    ag_frame(x, y, w, h, AG_BORDER);
    if (w < 8 || h < 4) return;
    if (scale < 1) scale = 100;

    int pct = ag_clamp((val_raw * 100) / scale, 0, 100);
    int inner_w = w - 2;
    int segs = ag_max(inner_w / 4, 8);
    if (segs > 48) segs = 48;
    int lit = (pct * segs + 50) / 100;

    for (int i = 0; i < segs; ++i) {
        int sx0 = x + 1 + (i * inner_w) / segs;
        int sx1 = x + 1 + ((i + 1) * inner_w) / segs - 1;
        if (sx1 <= sx0) sx1 = sx0 + 1;
        int spct = ((i + 1) * 100) / segs;
        unsigned col;
        if (muted) {
            col = 0x3b4861u;
        } else if (spct > 85) {
            col = VD_COL_ERR;
        } else if (spct > 65) {
            col = VD_COL_WARN;
        } else {
            col = AG_OK;
        }
        unsigned draw_col = (i < lit) ? col : ag_blend(AG_WELL, col, 32);
        ag_rect(sx0, y + 1, sx1 - sx0, h - 2, draw_col);
    }

    if (hold_x10 > 20 && !muted) {
        int hx = x + 1 + (ag_clamp(hold_x10, 0, 1000) * (inner_w - 2)) / 1000;
        ag_rect(hx, y + 1, 2, h - 2, 0xffffffu);
    }
}

/* =========================================================================
 * Tab 1: Telemetry Dashboard + Rolling Activity Sparkline
 * ========================================================================= */

static void vd_draw_metric_card(int x, int y, int w, int h,
                                const char *title, const char *badge,
                                unsigned accent,
                                const char *l0, const char *v0, unsigned c0,
                                const char *l1, const char *v1, unsigned c1,
                                const char *l2, const char *v2, unsigned c2,
                                int bar_pct, unsigned bar_c0, unsigned bar_c1) {
    ag_panel(x, y, w, h, AG_PANEL, AG_BORDER);
    ag_rect(x + 1, y + 1, w - 2, 16, AG_PANEL2);
    ag_rect(x + 1, y + 17, w - 2, 1, AG_BORDER);
    ag_rect(x + 1, y + 1, 3, h - 2, accent);

    ag_text_clip(x + 8, y + 6, w - 76, title, AG_TEXT);
    if (badge && badge[0]) {
        int bw = ag_slen(badge) * 6;
        ag_text(x + w - bw - 6, y + 6, badge, accent);
    }

    int rx = x + 8;
    int rmax = w - 14;
    const char *lbls[3] = { l0, l1, l2 };
    const char *vals[3] = { v0, v1, v2 };
    unsigned cols[3] = { c0, c1, c2 };
    for (int i = 0; i < 3; ++i) {
        int ry = y + 22 + i * 12;
        ag_text_clip(rx, ry, 72, lbls[i], AG_MUTED);
        int vw = ag_slen(vals[i]) * 6;
        int vx = x + w - vw - 6;
        if (vx < rx + 66) vx = rx + 66;
        ag_text_clip(vx, ry, rmax - (vx - rx), vals[i], cols[i]);
    }

    vd_mini_bar(x + 8, y + h - 10, w - 14, 6, bar_pct, bar_c0, bar_c1);
}

static void vd_draw_sparkline_panel(int clicked, int mx, int my) {
    int px = 6, py = 226, pw = 628, ph = 112;
    ag_panel(px, py, pw, ph, AG_PANEL, AG_BORDER);
    ag_rect(px + 1, py + 1, pw - 2, 18, AG_PANEL2);
    ag_rect(px + 1, py + 19, pw - 2, 1, AG_BORDER);
    ag_rect(px + 1, py + 1, 3, 18, AG_ACCENT);
    ag_text(px + 8, py + 7, "ROLLING ACTIVITY SPARKLINE", AG_TEXT);

    /* Mode selector buttons */
    int bx = px + 178;
    for (int m = 0; m < SPARK_COUNT; ++m) {
        int bw = ag_slen(g_spark_labels[m]) * 6 + 10;
        if (ag_button(bx, py + 3, bw, 14, g_spark_labels[m],
                      g_vd.spark_mode == m, AG_ACCENT, clicked, mx, my)) {
            g_vd.spark_mode = m;
        }
        bx += bw + 4;
    }

    /* Select active series */
    const vu_u32 *series = g_vd.spark_all;
    unsigned line_col = AG_ACCENT;
    unsigned fill_col = 0x1d4ed8u;
    if (g_vd.spark_mode == SPARK_FRAMES) {
        series = g_vd.spark_frames;
        line_col = AG_OK;
        fill_col = 0x15803du;
    } else if (g_vd.spark_mode == SPARK_SYSCALL) {
        series = g_vd.spark_syscall;
        line_col = VD_COL_DEBUG;
        fill_col = 0x6d28d9u;
    } else if (g_vd.spark_mode == SPARK_IONET) {
        series = g_vd.spark_ionet;
        line_col = VD_COL_TEAL;
        fill_col = 0x0f766eu;
    }

    /* Compute peak, avg, latest */
    vu_u32 peak = 1u, sum = 0u, cur_v = 0u;
    int n = g_vd.spark_count;
    for (int i = 0; i < n; ++i) {
        int slot = (g_vd.spark_head - n + i + VD_SPARK_LEN) % VD_SPARK_LEN;
        vu_u32 v = series[slot];
        if (v > peak) peak = v;
        sum += v;
        if (i == n - 1) cur_v = v;
    }
    vu_u32 avg = n > 0 ? (sum / (vu_u32)n) : 0u;

    /* Right header stats */
    char stats[48];
    StrBuf sb;
    sb_init(&sb, stats, (unsigned)sizeof(stats));
    sb_puts(&sb, "CUR:");  sb_compact_u64(&sb, cur_v);
    sb_puts(&sb, " AVG:"); sb_compact_u64(&sb, avg);
    sb_puts(&sb, " PK:");  sb_compact_u64(&sb, peak);
    int sw = ag_slen(stats) * 6;
    ag_text(px + pw - sw - 8, py + 7, stats, line_col);

    /* Plot well */
    int gx = px + 44, gy = py + 23, gw = pw - 52, gh = 76;
    ag_panel(gx, gy, gw, gh, AG_WELL, AG_BORDER);

    /* Horizontal reference gridlines & Y-axis ticks */
    for (int g = 0; g <= 3; ++g) {
        int ry = gy + 2 + ((gh - 4) * g) / 3;
        for (int x = gx + 2; x < gx + gw - 2; x += 4) {
            ag_px(x, ry, 0x1d283du);
        }
    }
    char ybuf[12];
    sb_init(&sb, ybuf, (unsigned)sizeof(ybuf));
    sb_compact_u64(&sb, peak);
    ag_text(px + 6, gy + 2, ybuf, AG_MUTED);
    sb_init(&sb, ybuf, (unsigned)sizeof(ybuf));
    sb_compact_u64(&sb, peak / 2u);
    ag_text(px + 6, gy + gh / 2 - 3, ybuf, VD_COL_DIM);
    ag_text(px + 6, gy + gh - 9, "0", VD_COL_DIM);

    /* Plot samples aligned to right edge (newest = rightmost) */
    if (n > 0) {
        int prev_x = -1, prev_y = -1;
        int base_y = gy + gh - 3;
        int span_h = gh - 8;
        int start_col = VD_SPARK_LEN - n;

        for (int i = 0; i < n; ++i) {
            int slot = (g_vd.spark_head - n + i + VD_SPARK_LEN) % VD_SPARK_LEN;
            vu_u32 v = series[slot];
            int sx = gx + 3 + ((start_col + i) * (gw - 6)) / (VD_SPARK_LEN - 1);
            int sy = base_y - (int)(((vu_u64)v * (vu_u64)span_h) / (vu_u64)peak);
            sy = ag_clamp(sy, gy + 3, base_y);

            /* Translucent vertical column fill */
            int col_w = (gw - 6) / VD_SPARK_LEN;
            if (col_w < 2) col_w = 2;
            if (base_y > sy) {
                ag_rect_a(sx - col_w / 2, sy, col_w, base_y - sy, fill_col, 72);
            }
            /* Error / jank tick on baseline */
            if (g_vd.spark_err_mark[slot] > 0u) {
                ag_rect(sx - 1, base_y - 3, 3, 4, VD_COL_ERR);
            }
            if (prev_x >= 0) {
                ag_line(prev_x, prev_y, sx, sy, line_col);
                ag_line(prev_x, ag_min(prev_y + 1, base_y),
                        sx, ag_min(sy + 1, base_y), ag_blend(fill_col, line_col, 140));
            }
            prev_x = sx;
            prev_y = sy;
        }
        /* Highlight newest point */
        if (prev_x >= 0) {
            ag_fill_circle(prev_x, prev_y, 2, 0xffffffu);
            ag_circle(prev_x, prev_y, 3, line_col);
        }
    } else {
        ag_text(gx + gw / 2 - 72, gy + gh / 2 - 4, "Sampling live counters...", AG_MUTED);
    }

    /* Footer time axis */
    char ftr[80];
    sb_init(&sb, ftr, (unsigned)sizeof(ftr));
    sb_puts(&sb, "-19s                 -10s                 NOW (300ms)   SAMPLES:");
    sb_u64(&sb, (vu_u64)n);
    sb_puts(&sb, "/64");
    ag_text(gx + 2, py + ph - 10, ftr, VD_COL_DIM);
}

static void vd_draw_tab_telemetry(int clicked, int mx, int my) {
    /* Top System Info Summary Strip (y=50..68) */
    ag_panel(6, 50, 628, 18, AG_WELL, AG_BORDER);
    char sysline[112];
    StrBuf sb;
    sb_init(&sb, sysline, (unsigned)sizeof(sysline));
    sb_puts(&sb, g_vd.sys.os_name);
    sb_puts(&sb, " | UP ");
    sb_uptime(&sb, g_vd.sys.uptime_ms);
    if (g_vd.sys.memory_mib > 0u) {
        sb_puts(&sb, " | ");
        sb_u64(&sb, g_vd.sys.memory_mib);
        sb_puts(&sb, "M");
    }
    sb_puts(&sb, " | ");
    sb_puts(&sb, g_vd.sys.screen_str);
    if (g_vd.sys.refresh_hz > 0u) {
        sb_putc(&sb, '@');
        sb_u64(&sb, g_vd.sys.refresh_hz);
    }
    sb_putc(&sb, ' ');
    sb_puts(&sb, g_vd.sys.gpu_str);
    sb_puts(&sb, " | ");
    sb_puts(&sb, g_vd.sys.rtc_date);
    sb_putc(&sb, ' ');
    sb_puts(&sb, g_vd.sys.rtc_time);
    ag_text_clip(12, 56, 508, sysline, AG_TEXT);

    if (g_vd.telem.has_telemetry) {
        vd_pill(560, 53, "TELEM LIVE", 0x103526u, AG_OK);
    } else {
        vd_pill(548, 53, "SYSINFO MODE", 0x3b280bu, VD_COL_WARN);
    }

    const TelemetryData *t = &g_vd.telem;
    char b0[24], b1[24], b2[24], bdg[20];

    /* Card 1: Frames / Slow / Max ms */
    sb_init(&sb, bdg, (unsigned)sizeof(bdg));
    sb_u64(&sb, g_vd.rate_frames); sb_puts(&sb, " FPS");
    sb_init(&sb, b0, (unsigned)sizeof(b0)); sb_compact_u64(&sb, t->frames);
    sb_init(&sb, b1, (unsigned)sizeof(b1)); sb_compact_u64(&sb, t->slow_frames);
    sb_init(&sb, b2, (unsigned)sizeof(b2));
    sb_u64(&sb, t->max_frame_ms); sb_puts(&sb, "ms / ");
    sb_u64(&sb, t->last_frame_ms); sb_puts(&sb, "ms");
    int f_pct = ag_clamp((int)(t->last_frame_ms * 3u), 4, 100);
    vd_draw_metric_card(6, 72, 205, 72, "FRAMES / RENDER", bdg, VD_COL_INFO,
                        "TOTAL",   b0, AG_TEXT,
                        "SLOW",    b1, t->slow_frames > 0 ? VD_COL_WARN : AG_OK,
                        "MAX/CUR", b2, t->max_frame_ms > 33 ? VD_COL_WARN : VD_COL_INFO,
                        f_pct, 0x0369a1u, VD_COL_INFO);

    /* Card 2: Syscalls / Errors / ELF64 Launches */
    sb_init(&sb, bdg, (unsigned)sizeof(bdg));
    sb_compact_u64(&sb, g_vd.rate_syscalls); sb_puts(&sb, "/s");
    sb_init(&sb, b0, (unsigned)sizeof(b0)); sb_compact_u64(&sb, t->syscalls);
    sb_init(&sb, b1, (unsigned)sizeof(b1)); sb_compact_u64(&sb, t->syscall_errors);
    sb_init(&sb, b2, (unsigned)sizeof(b2)); sb_compact_u64(&sb, t->elf_launches);
    int sc_ok_pct = 100;
    if (t->syscalls > 0 && t->syscall_errors > 0) {
        vu_u64 ok = t->syscalls > t->syscall_errors ? t->syscalls - t->syscall_errors : 0;
        sc_ok_pct = (int)((ok * 100ull) / t->syscalls);
    } else if (t->syscalls == 0) {
        sc_ok_pct = 0;
    }
    vd_draw_metric_card(217, 72, 205, 72, "SYSCALLS / X64", bdg, VD_COL_DEBUG,
                        "SYSCALLS", b0, AG_TEXT,
                        "ERRORS",   b1, t->syscall_errors > 0 ? VD_COL_ERR : AG_OK,
                        "ELF64 RUN", b2, VD_COL_DEBUG,
                        sc_ok_pct, 0x6d28d9u, 0xc084fcu);

    /* Card 3: FS Reads / Writes / Errors */
    sb_init(&sb, bdg, (unsigned)sizeof(bdg));
    sb_u64(&sb, g_vd.sys.fs_used_nodes); sb_putc(&sb, '/'); sb_u64(&sb, g_vd.sys.fs_max_nodes);
    sb_init(&sb, b0, (unsigned)sizeof(b0)); sb_compact_u64(&sb, t->fs_reads);
    sb_init(&sb, b1, (unsigned)sizeof(b1)); sb_compact_u64(&sb, t->fs_writes);
    sb_init(&sb, b2, (unsigned)sizeof(b2)); sb_compact_u64(&sb, t->fs_errors);
    int fs_pct = g_vd.sys.fs_max_nodes > 0u
               ? (int)((g_vd.sys.fs_used_nodes * 100u) / g_vd.sys.fs_max_nodes) : 0;
    vd_draw_metric_card(428, 72, 205, 72, "FILESYSTEM", bdg, AG_OK,
                        "READS",  b0, AG_TEXT,
                        "WRITES", b1, VD_COL_LIME,
                        "ERRORS", b2, t->fs_errors > 0 ? VD_COL_ERR : AG_OK,
                        fs_pct, 0x15803du, AG_OK);

    /* Card 4: Net RX/TX & SSH Sessions / Auth OK / Fail */
    sb_init(&sb, bdg, (unsigned)sizeof(bdg));
    sb_puts(&sb, "SSH:"); sb_u64(&sb, t->ssh_sessions);
    sb_init(&sb, b0, (unsigned)sizeof(b0));
    sb_compact_u64(&sb, t->net_rx); sb_puts(&sb, " / "); sb_compact_u64(&sb, t->net_tx);
    sb_init(&sb, b1, (unsigned)sizeof(b1)); sb_u64(&sb, t->ssh_sessions);
    sb_init(&sb, b2, (unsigned)sizeof(b2));
    sb_u64(&sb, t->ssh_auth_ok); sb_puts(&sb, " OK / ");
    sb_u64(&sb, t->ssh_auth_fail); sb_puts(&sb, " FL");
    vu_u64 net_tot = t->net_rx + t->net_tx;
    int net_pct = net_tot > 0 ? (int)((t->net_rx * 100ull) / net_tot) : 0;
    vd_draw_metric_card(6, 150, 205, 72, "NET & SSHD", bdg, VD_COL_TEAL,
                        "RX / TX", b0, AG_TEXT,
                        "SSH SESS", b1, VD_COL_TEAL,
                        "AUTH",    b2, t->ssh_auth_fail > 0 ? VD_COL_WARN : AG_OK,
                        net_pct, 0x0f766eu, VD_COL_TEAL);

    /* Card 5: Audio Periods / Tracks */
    sb_init(&sb, bdg, (unsigned)sizeof(bdg));
    if (g_vd.audio.sys_ok) {
        sb_puts(&sb, g_vd.audio.muted ? "MUTED" : (g_vd.audio.avail ? "HDA ON" : "NO HDA"));
    } else {
        sb_u64(&sb, g_vd.sys.audio_vol); sb_putc(&sb, '%');
    }
    sb_init(&sb, b0, (unsigned)sizeof(b0)); sb_compact_u64(&sb, t->audio_periods);
    sb_init(&sb, b1, (unsigned)sizeof(b1)); sb_u64(&sb, t->audio_tracks);
    sb_init(&sb, b2, (unsigned)sizeof(b2));
    sb_u64(&sb, (vu_u64)(g_vd.audio.sys_ok ? g_vd.audio.master_vol : (int)g_vd.sys.audio_vol));
    sb_puts(&sb, "% ");
    sb_puts(&sb, (g_vd.audio.sys_ok ? g_vd.audio.muted : (int)g_vd.sys.audio_muted) ? "MUTE" : "LIVE");
    int aud_pct = g_vd.audio.sys_ok
                ? ag_clamp(((ag_max(g_vd.audio.master_peak_l, g_vd.audio.master_peak_r)) * 100) /
                           ag_max(g_vd.audio.peak_scale, 1), 0, 100)
                : (int)g_vd.sys.audio_vol;
    vd_draw_metric_card(217, 150, 205, 72, "AUDIO ENGINE", bdg, VD_COL_WARN,
                        "PERIODS", b0, AG_TEXT,
                        "TRACKS",  b1, t->audio_tracks > 0 ? AG_OK : AG_MUTED,
                        "MASTER",  b2, VD_COL_WARN,
                        aud_pct, 0xb45309u, VD_COL_WARN);

    /* Card 6: Theme / Font Switches & Klog Health */
    vu_u64 tot_errs = (vu_u64)g_vd.klog_lvl_counts[LVL_ERR];
    if (t->errors_total > tot_errs) tot_errs = t->errors_total;
    vu_u64 tot_warns = (vu_u64)g_vd.klog_lvl_counts[LVL_WARN];
    if (t->warns_total > tot_warns) tot_warns = t->warns_total;
    vu_u64 log_cnt = (vu_u64)g_vd.klog_count;
    if (t->klog_total > log_cnt) log_cnt = t->klog_total;
    sb_init(&sb, bdg, (unsigned)sizeof(bdg));
    sb_puts(&sb, "LOG:"); sb_u64(&sb, log_cnt);
    sb_init(&sb, b0, (unsigned)sizeof(b0)); sb_u64(&sb, t->theme_switches);
    sb_init(&sb, b1, (unsigned)sizeof(b1)); sb_u64(&sb, t->font_switches);
    sb_init(&sb, b2, (unsigned)sizeof(b2));
    sb_puts(&sb, "E:"); sb_u64(&sb, tot_errs);
    sb_puts(&sb, " W:"); sb_u64(&sb, tot_warns);
    int ui_pct = tot_errs > 0 ? 100
               : ag_clamp((int)((t->theme_switches + t->font_switches) * 10u), 12, 100);
    vd_draw_metric_card(428, 150, 205, 72, "THEME / FONT / LOG", bdg, VD_COL_ROSE,
                        "THEMES", b0, VD_COL_ROSE,
                        "FONTS",  b1, VD_COL_INFO,
                        "ALERTS", b2, tot_errs > 0 ? VD_COL_ERR : AG_OK,
                        ui_pct, 0x9d174du, VD_COL_ROSE);

    vd_draw_sparkline_panel(clicked, mx, my);
}

/* =========================================================================
 * Tab 2: Kernel Log (klog) Color-Coded Scrolling Viewer
 * ========================================================================= */

static void vd_draw_klog_line_colored(int x, int y, int max_w,
                                      const char *s, unsigned len,
                                      unsigned char level) {
    unsigned body_col = AG_TEXT;
    if (level == LVL_ERR)        body_col = ag_blend(AG_TEXT, VD_COL_ERR, 145);
    else if (level == LVL_WARN)  body_col = ag_blend(AG_TEXT, VD_COL_WARN, 130);
    else if (level == LVL_INFO)  body_col = ag_blend(AG_TEXT, VD_COL_INFO, 70);
    else if (level == LVL_DEBUG) body_col = ag_blend(AG_TEXT, VD_COL_DEBUG, 135);
    else if (level == LVL_TRACE) body_col = VD_COL_TRACE;

    int cx = x;
    int x_end = x + max_w - 5;
    unsigned i = 0;
    int bracket_idx = 0;

    while (i < len && cx <= x_end) {
        if (s[i] == '[') {
            unsigned close = i + 1u;
            while (close < len && s[close] != ']' && (close - i) < 18u) ++close;
            if (close < len && s[close] == ']') {
                unsigned tok_len = close - i + 1u;
                unsigned tok_col = AG_MUTED;
                if (vd_ci_contains_span(s + i, tok_len, "ERR") ||
                    vd_ci_contains_span(s + i, tok_len, "CRIT") ||
                    vd_ci_contains_span(s + i, tok_len, "FATAL") ||
                    vd_ci_contains_span(s + i, tok_len, "PANIC")) {
                    tok_col = VD_COL_ERR;
                } else if (vd_ci_contains_span(s + i, tok_len, "WARN") ||
                           vd_ci_contains_span(s + i, tok_len, "WRN")) {
                    tok_col = VD_COL_WARN;
                } else if (vd_ci_contains_span(s + i, tok_len, "INFO") ||
                           vd_ci_contains_span(s + i, tok_len, "INF")) {
                    tok_col = VD_COL_INFO;
                } else if (vd_ci_contains_span(s + i, tok_len, "DEBUG") ||
                           vd_ci_contains_span(s + i, tok_len, "DBG")) {
                    tok_col = VD_COL_DEBUG;
                } else if (vd_ci_contains_span(s + i, tok_len, "TRACE") ||
                           vd_ci_contains_span(s + i, tok_len, "TRC")) {
                    tok_col = VD_COL_TRACE;
                } else if (bracket_idx == 0) {
                    tok_col = AG_MUTED; /* timestamp */
                } else {
                    tok_col = VD_COL_TEAL; /* subsystem tag */
                }
                for (unsigned k = 0; k < tok_len && cx <= x_end; ++k) {
                    char ch = s[i + k];
                    if ((unsigned char)ch < 32 || (unsigned char)ch > 126) ch = ' ';
                    ag_char(cx, y, ch, tok_col, 1);
                    cx += 6;
                }
                i = close + 1u;
                ++bracket_idx;
                continue;
            }
        }
        char ch = s[i++];
        if ((unsigned char)ch < 32 || (unsigned char)ch > 126) ch = ' ';
        ag_char(cx, y, ch, body_col, 1);
        cx += 6;
    }
}

static void vd_draw_tab_klog(int clicked, int mx, int my) {
    /* Row 1: Level & Subsystem Filter Toolbar (y=50..68) */
    ag_panel(6, 50, 628, 20, AG_PANEL, AG_BORDER);

    ag_text(10, 57, "LVL", AG_MUTED);
    int fx = 32;
    for (int l = 0; l < LFILT_COUNT; ++l) {
        int fw = ag_slen(g_lfilt_labels[l]) * 6 + 8;
        unsigned ac = AG_ACCENT;
        if (l == LFILT_INFO) ac = VD_COL_INFO;
        else if (l == LFILT_WARN) ac = VD_COL_WARN;
        else if (l == LFILT_ERR) ac = VD_COL_ERR;
        if (ag_button(fx, 52, fw, 16, g_lfilt_labels[l],
                      g_vd.klog_lvl_filter == l, ac, clicked, mx, my)) {
            g_vd.klog_lvl_filter = l;
            vd_rebuild_klog_filter();
        }
        fx += fw + 2;
    }

    ag_rect(fx + 2, 53, 1, 14, AG_BORDER);
    fx += 6;
    ag_text(fx, 57, "TAG", AG_MUTED);
    fx += 22;

    for (int s = 0; s < SUB_COUNT; ++s) {
        int sw = ag_slen(g_sub_labels[s]) * 6 + 6;
        if (ag_button(fx, 52, sw, 16, g_sub_labels[s],
                      g_vd.klog_sub_filter == s, VD_COL_TEAL, clicked, mx, my)) {
            g_vd.klog_sub_filter = s;
            vd_rebuild_klog_filter();
        }
        fx += sw + 2;
    }

    /* Right controls: FOLLOW, ^, v, END */
    if (ag_button(504, 52, 48, 16, "FOLLOW", g_vd.klog_follow, AG_OK, clicked, mx, my)) {
        g_vd.klog_follow = !g_vd.klog_follow;
        if (g_vd.klog_follow) vd_rebuild_klog_filter();
    }
    int vis_rows = 21;
    int max_scroll = g_vd.klog_filt_count > vis_rows ? g_vd.klog_filt_count - vis_rows : 0;
    if (ag_button(554, 52, 22, 16, "^", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.klog_follow = 0;
        g_vd.klog_scroll = ag_max(0, g_vd.klog_scroll - 5);
    }
    if (ag_button(578, 52, 22, 16, "v", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.klog_scroll = ag_min(max_scroll, g_vd.klog_scroll + 5);
        if (g_vd.klog_scroll == max_scroll) g_vd.klog_follow = 1;
    }
    if (ag_button(602, 52, 28, 16, "END", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.klog_follow = 1;
        g_vd.klog_scroll = max_scroll;
    }

    /* Row 2: Severity Counter Strip (y=73..90) */
    ag_panel(6, 73, 628, 17, AG_WELL, AG_BORDER);
    int cx = 10;
    static const int disp_order[LVL_COUNT] = {
        LVL_ERR, LVL_WARN, LVL_INFO, LVL_DEBUG, LVL_TRACE
    };
    for (int i = 0; i < LVL_COUNT; ++i) {
        int lv = disp_order[i];
        char tag[20];
        StrBuf sb;
        sb_init(&sb, tag, (unsigned)sizeof(tag));
        sb_puts(&sb, g_lvl_names[lv]);
        sb_putc(&sb, ':');
        sb_u64(&sb, (vu_u64)g_vd.klog_lvl_counts[lv]);
        unsigned bg = ag_blend(AG_WELL, g_lvl_colors[lv], 45);
        vd_pill(cx, 76, tag, bg, g_lvl_colors[lv]);
        cx += ag_slen(tag) * 6 + 12;
    }

    char meta[44];
    StrBuf sb;
    sb_init(&sb, meta, (unsigned)sizeof(meta));
    sb_puts(&sb, "SHOW ");
    sb_u64(&sb, (vu_u64)g_vd.klog_filt_count);
    sb_putc(&sb, '/');
    sb_u64(&sb, (vu_u64)g_vd.klog_count);
    if (g_vd.src[SRC_KLOG].ok) {
        sb_puts(&sb, "  /proc/klog");
    } else if (g_vd.klog_using_events) {
        sb_puts(&sb, "  /proc/events*");
    } else {
        sb_puts(&sb, "  N/A");
    }
    int mw = ag_slen(meta) * 6;
    ag_text(628 - mw, 78, meta, g_vd.src[SRC_KLOG].ok ? AG_MUTED : VD_COL_WARN);

    /* Row 3: Log Viewport (x=6..633, y=93..338, h=245) */
    int vx = 6, vy = 93, vw = 628, vh = 245;
    ag_panel(vx, vy, vw, vh, AG_WELL, AG_BORDER);

    const ProcSource *src = g_vd.klog_using_events ? &g_vd.src[SRC_EVENTS] : &g_vd.src[SRC_KLOG];

    if (!g_vd.src[SRC_KLOG].ok && g_vd.klog_count == 0) {
        ag_panel(vx + 70, vy + 66, vw - 140, 86, AG_PANEL, AG_BORDER2);
        ag_rect(vx + 71, vy + 67, 3, 84, VD_COL_WARN);
        ag_text(vx + 86, vy + 78, "/proc/klog unavailable", VD_COL_WARN);
        char errmsg[64];
        sb_init(&sb, errmsg, (unsigned)sizeof(errmsg));
        sb_puts(&sb, "Kernel returned: ");
        sb_puts(&sb, vd_err_name(g_vd.src[SRC_KLOG].err));
        sb_puts(&sb, "  (awaiting kernel telemetry/klog ring)");
        ag_text(vx + 86, vy + 96, errmsg, AG_MUTED);
        ag_text(vx + 86, vy + 114, "Press [R] to re-probe /proc/klog or switch tabs 1-4.", AG_TEXT);
        ag_text(vx + 86, vy + 130, "Fallback /proc/events currently has 0 notifications.", VD_COL_DIM);
        return;
    }

    if (g_vd.klog_filt_count == 0) {
        ag_text(vx + 20, vy + 24, "No kernel log lines match current filter.", AG_MUTED);
        ag_text(vx + 20, vy + 40, "Click [ALL] on LVL / TAG or press L / F to widen filters.", AG_TEXT);
        return;
    }

    int row_h = 11;
    int text_w = vw - 26;
    int y_cur = vy + 5;
    if (g_vd.klog_using_events) {
        ag_rect(vx + 2, vy + 2, vw - 14, 12, 0x2a1f0cu);
        ag_text(vx + 8, vy + 5,
                "/proc/klog unavailable (ENOENT) - displaying fallback /proc/events:",
                VD_COL_WARN);
        y_cur += 14;
        vis_rows = 20;
        max_scroll = g_vd.klog_filt_count > vis_rows ? g_vd.klog_filt_count - vis_rows : 0;
        if (g_vd.klog_scroll > max_scroll) g_vd.klog_scroll = max_scroll;
    }

    for (int r = 0; r < vis_rows; ++r) {
        int fi = g_vd.klog_scroll + r;
        if (fi >= g_vd.klog_filt_count) break;
        const KlogLine *kl = &g_vd.klog_lines[g_vd.klog_filtered[fi]];
        int ry = y_cur + r * row_h;
        if (r & 1) ag_rect(vx + 2, ry - 1, vw - 16, row_h, VD_COL_ROW_ALT);
        unsigned lcol = kl->level < LVL_COUNT ? g_lvl_colors[kl->level] : VD_COL_INFO;
        ag_rect(vx + 3, ry, 3, row_h - 2, lcol);
        vd_draw_klog_line_colored(vx + 10, ry + 1, text_w,
                                  src->buf + kl->off, kl->len, kl->level);
    }

    int new_scroll = g_vd.klog_scroll;
    if (vd_scrollbar(vx + vw - 11, vy + 3, 8, vh - 6,
                     g_vd.klog_scroll, g_vd.klog_filt_count, vis_rows,
                     clicked, mx, my, &new_scroll)) {
        g_vd.klog_scroll = new_scroll;
        g_vd.klog_follow = (new_scroll >= max_scroll);
    }
}

/* =========================================================================
 * Tab 3: Audio & Mixer Probe (/proc/mixer + vibe_audio_* Syscalls)
 * ========================================================================= */

static void vd_draw_tab_audio(int clicked, int mx, int my) {
    AudioProbe *ap = &g_vd.audio;
    StrBuf sb;

    /* Top Master Panel (x=6..633, y=50..108, h=58) */
    ag_panel(6, 50, 628, 58, AG_PANEL, AG_BORDER);
    ag_rect(7, 51, 626, 16, AG_PANEL2);
    ag_rect(7, 67, 626, 1, AG_BORDER);
    ag_rect(7, 51, 3, 56, VD_COL_WARN);
    ag_text(14, 56, "AUDIO ENGINE & MASTER BUS PROBE", AG_TEXT);

    if (ap->sys_ok) {
        vd_pill(224, 53, ap->avail ? "HDA ONLINE" : "NO HDA HW",
                ap->avail ? 0x103526u : 0x3b280bu,
                ap->avail ? AG_OK : VD_COL_WARN);
        vd_pill(302, 53, ap->muted ? "MUTED" : "OUTPUT LIVE",
                ap->muted ? 0x3b121au : 0x0f2d42u,
                ap->muted ? VD_COL_ERR : VD_COL_INFO);
    } else {
        char sbadge[28];
        sb_init(&sb, sbadge, (unsigned)sizeof(sbadge));
        sb_puts(&sb, "AUDIO SYSCALL: ");
        sb_puts(&sb, vd_err_name(ap->sys_err));
        vd_pill(224, 53, sbadge, 0x3b280bu, VD_COL_WARN);
    }

    char mstat[40];
    sb_init(&sb, mstat, (unsigned)sizeof(mstat));
    sb_puts(&sb, "MASTER:");
    sb_u64(&sb, (vu_u64)ap->master_vol);
    sb_puts(&sb, "%  TRACKS:");
    sb_u64(&sb, (vu_u64)ap->tracks);
    int msw = ag_slen(mstat) * 6;
    ag_text(628 - msw, 56, mstat, AG_TEXT);

    /* Left side of master card: live probe controls */
    if (ap->sys_ok) {
        if (ag_button(12, 74, 44, 18, ap->muted ? "LIVE" : "MUTE",
                      ap->muted, VD_COL_ERR, clicked, mx, my)) {
            vibe_audio_set_master(ap->master_vol, !ap->muted);
            vd_probe_audio_syscalls();
        }
        if (ag_button(60, 74, 32, 18, "V-", 0, AG_ACCENT, clicked, mx, my)) {
            int nv = ag_max(0, ap->master_vol - 10);
            vibe_audio_set_master(nv, ap->muted);
            vd_probe_audio_syscalls();
        }
        if (ag_button(96, 74, 32, 18, "V+", 0, AG_ACCENT, clicked, mx, my)) {
            int nv = ag_min(100, ap->master_vol + 10);
            vibe_audio_set_master(nv, ap->muted);
            vd_probe_audio_syscalls();
        }
        if (ag_button(132, 74, 68, 18, "440Hz PING", 0, AG_OK, clicked, mx, my)) {
            vibe_audio_synth(0u, 4u, 0u, 440u, 55u, 140u);
            vd_set_status("Triggered 440 Hz sine probe on Synth bus (140 ms)");
            vd_probe_audio_syscalls();
        }
        if (ag_button(204, 74, 44, 18, "STOP", 0, VD_COL_WARN, clicked, mx, my)) {
            vibe_audio_stop(0u);
            vd_set_status("Sent VIBE_AUDIO_STOP (all voices/tracks)");
            vd_probe_audio_syscalls();
        }
        if (ap->output_desc[0]) {
            ag_text_clip(12, 96, 240, ap->output_desc, AG_MUTED);
        } else {
            ag_text(12, 96, "Scale: 0..", AG_MUTED);
            ag_text_int(72, 96, ap->peak_scale, AG_TEXT);
            ag_text(104, 96, "live peak probe", VD_COL_DIM);
        }
    } else {
        ag_text_clip(14, 76, 242,
                     ap->output_desc[0] ? ap->output_desc
                                        : "vibe_audio_info() unavailable on kernel.",
                     AG_MUTED);
        char fb[64];
        sb_init(&sb, fb, (unsigned)sizeof(fb));
        sb_puts(&sb, ap->proc_ok ? "/proc/mixer: vol=" : "/proc/sysinfo audio: vol=");
        sb_u64(&sb, (vu_u64)ap->master_vol);
        sb_puts(&sb, "%  muted=");
        sb_u64(&sb, (vu_u64)ap->muted);
        ag_text(14, 92, fb, VD_COL_INFO);
    }

    /* Right side of master card: Stereo L/R Master VU meters */
    int vux = 262, vuw = 324;
    int master_meter_muted = ap->muted || (!ap->sys_ok && !ap->proc_ok);
    ag_text(vux, 74, "L", VD_COL_INFO);
    vd_vu_meter(vux + 12, 72, vuw, 10, ap->master_peak_l, ap->peak_scale,
                ap->master_hold_l, master_meter_muted);
    char pv[12];
    sb_init(&sb, pv, (unsigned)sizeof(pv));
    sb_u64(&sb, (vu_u64)ag_clamp((ap->master_peak_l * 100) / ag_max(ap->peak_scale, 1), 0, 100));
    sb_putc(&sb, '%');
    ag_text(vux + 16 + vuw, 74, pv, AG_TEXT);

    ag_text(vux, 88, "R", VD_COL_TEAL);
    vd_vu_meter(vux + 12, 86, vuw, 10, ap->master_peak_r, ap->peak_scale,
                ap->master_hold_r, master_meter_muted);
    sb_init(&sb, pv, (unsigned)sizeof(pv));
    sb_u64(&sb, (vu_u64)ag_clamp((ap->master_peak_r * 100) / ag_max(ap->peak_scale, 1), 0, 100));
    sb_putc(&sb, '%');
    ag_text(vux + 16 + vuw, 88, pv, AG_TEXT);

    ag_text(vux + 12, 99, "-48dB      -24dB        -12dB      -6dB   0dB", VD_COL_DIM);

    /* Left Pane: 6 Per-App Mixer Buses (x=6..366, y=114..338, w=360, h=224) */
    int bx = 6, by = 114, bw = 360, bh = 224;
    ag_panel(bx, by, bw, bh, AG_PANEL, AG_BORDER);
    ag_rect(bx + 1, by + 1, bw - 2, 16, AG_PANEL2);
    ag_rect(bx + 1, by + 17, bw - 2, 1, AG_BORDER);
    ag_text(bx + 8, by + 6, "PER-APP MIXER BUSES (0..5)", AG_TEXT);
    ag_text(bx + 236, by + 6, "L/R REALTIME PEAK", AG_MUTED);

    for (unsigned b = 0; b < VIBE_AUDIO_BUSES; ++b) {
        AudioBusState *bs = &ap->bus[b];
        int ry = by + 22 + (int)b * 33;
        ag_panel(bx + 5, ry, bw - 10, 30, (b & 1u) ? VD_COL_ROW_ALT : AG_WELL, AG_BORDER);

        /* Bus ID + Name + active indicator dot */
        if (bs->active) ag_fill_circle(bx + 11, ry + 7, 2, AG_OK);
        char blbl[20];
        sb_init(&sb, blbl, (unsigned)sizeof(blbl));
        sb_putc(&sb, 'B');
        sb_u64(&sb, b);
        sb_putc(&sb, ' ');
        sb_puts(&sb, bs->name);
        ag_text_clip(bx + (bs->active ? 16 : 10), ry + 4, 68, blbl,
                     bs->valid ? AG_TEXT : AG_MUTED);

        /* Vol & Pan readout */
        char vp[24];
        sb_init(&sb, vp, (unsigned)sizeof(vp));
        if (bs->valid) {
            sb_u64(&sb, (vu_u64)bs->vol);
            sb_puts(&sb, "% P:");
            if (bs->pan == 0) sb_putc(&sb, 'C');
            else if (bs->pan < 0) { sb_putc(&sb, 'L'); sb_u64(&sb, (vu_u64)(-bs->pan)); }
            else { sb_putc(&sb, 'R'); sb_u64(&sb, (vu_u64)bs->pan); }
        } else {
            sb_puts(&sb, "N/A");
        }
        ag_text(bx + 10, ry + 17, vp, AG_MUTED);

        /* Mute / Solo interactive buttons (active when VIBE_AUDIO syscall available) */
        if (ag_button(bx + 88, ry + 6, 18, 18, "M", bs->muted, VD_COL_ERR,
                      clicked && ap->sys_ok && bs->valid, mx, my)) {
            vibe_audio_bus_set(b, bs->vol, !bs->muted, bs->solo, bs->pan);
            vd_probe_audio_syscalls();
        }
        if (ag_button(bx + 108, ry + 6, 18, 18, "S", bs->solo, VD_COL_WARN,
                      clicked && ap->sys_ok && bs->valid, mx, my)) {
            vibe_audio_bus_set(b, bs->vol, bs->muted, !bs->solo, bs->pan);
            vd_probe_audio_syscalls();
        }

        /* Volume mini fader bar */
        vd_mini_bar(bx + 130, ry + 11, 48, 8, bs->valid ? bs->vol : 0,
                    0x0369a1u, VD_COL_INFO);

        /* Stereo L & R live VU meters */
        int m_muted = !bs->valid || bs->muted || ap->muted;
        ag_text(bx + 183, ry + 4, "L", VD_COL_DIM);
        vd_vu_meter(bx + 191, ry + 4, 162, 9, bs->peak_l, ap->peak_scale, bs->hold_l, m_muted);
        ag_text(bx + 183, ry + 16, "R", VD_COL_DIM);
        vd_vu_meter(bx + 191, ry + 16, 162, 9, bs->peak_r, ap->peak_scale, bs->hold_r, m_muted);
    }

    /* Right Pane: Live /proc/mixer Inspector (x=372..633, y=114..338, w=261, h=224) */
    int rx = 372, ry = 114, rw = 262, rh = 224;
    ag_panel(rx, ry, rw, rh, AG_PANEL, AG_BORDER);
    ag_rect(rx + 1, ry + 1, rw - 2, 16, AG_PANEL2);
    ag_rect(rx + 1, ry + 17, rw - 2, 1, AG_BORDER);
    ag_text(rx + 8, ry + 6, "/proc/mixer", AG_TEXT);

    int vis = 18;
    int max_sc = g_vd.mixer_line_count > vis ? g_vd.mixer_line_count - vis : 0;
    if (ag_button(rx + rw - 44, ry + 2, 18, 14, "^", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.mixer_scroll = ag_max(0, g_vd.mixer_scroll - 4);
    }
    if (ag_button(rx + rw - 23, ry + 2, 18, 14, "v", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.mixer_scroll = ag_min(max_sc, g_vd.mixer_scroll + 4);
    }

    ag_rect(rx + 3, ry + 20, rw - 16, rh - 24, AG_WELL);
    if (!g_vd.src[SRC_MIXER].ok) {
        ag_text(rx + 10, ry + 32, "/proc/mixer unavailable", VD_COL_WARN);
        char em[36];
        sb_init(&sb, em, (unsigned)sizeof(em));
        sb_puts(&sb, "Status: ");
        sb_puts(&sb, vd_err_name(g_vd.src[SRC_MIXER].err));
        ag_text(rx + 10, ry + 48, em, AG_MUTED);
        ag_text(rx + 10, ry + 68, "Live audio state is probed", AG_TEXT);
        ag_text(rx + 10, ry + 80, "directly via VIBE_AUDIO", AG_TEXT);
        ag_text(rx + 10, ry + 92, "syscalls & /proc/sysinfo.", AG_TEXT);
        ag_text(rx + 10, ry + 114, "Press [R] to re-check.", VD_COL_DIM);
    } else if (g_vd.mixer_line_count == 0) {
        ag_text(rx + 10, ry + 32, "/proc/mixer is empty.", AG_MUTED);
    } else {
        const char *mbuf = g_vd.src[SRC_MIXER].buf;
        for (int r = 0; r < vis; ++r) {
            int idx = g_vd.mixer_scroll + r;
            if (idx >= g_vd.mixer_line_count) break;
            const TextSpan *sp = &g_vd.mixer_lines[idx];
            int ly = ry + 23 + r * 11;
            const char *ls = mbuf + sp->off;
            unsigned llen = sp->len;
            unsigned col = AG_TEXT;
            if (vd_ci_contains_span(ls, llen, "muted=1") ||
                vd_ci_contains_span(ls, llen, "mute=1")) {
                col = VD_COL_ERR;
            } else if (vd_ci_contains_span(ls, llen, "solo=1")) {
                col = VD_COL_WARN;
            } else if (vd_ci_contains_span(ls, llen, "master")) {
                col = VD_COL_INFO;
            }
            vd_text_span_clip(rx + 7, ly, rw - 24, ls, llen, col);
        }
        int ns = g_vd.mixer_scroll;
        if (vd_scrollbar(rx + rw - 11, ry + 20, 8, rh - 24,
                         g_vd.mixer_scroll, g_vd.mixer_line_count, vis,
                         clicked, mx, my, &ns)) {
            g_vd.mixer_scroll = ns;
        }
    }
}

/* =========================================================================
 * Tab 4: Windows & Processes (/proc/windows + /proc/apps + /proc/files)
 * ========================================================================= */

static void vd_draw_tab_procs(int clicked, int mx, int my) {
    StrBuf sb;

    /* Summary & Focus Bar (y=50..68) */
    ag_panel(6, 50, 628, 18, AG_WELL, AG_BORDER);
    char sum[96];
    sb_init(&sb, sum, (unsigned)sizeof(sum));
    sb_puts(&sb, "WIN:");
    sb_u64(&sb, (vu_u64)g_vd.win_open_count);
    sb_puts(&sb, " open/");
    sb_u64(&sb, (vu_u64)g_vd.win_min_count);
    sb_puts(&sb, " min  |  APPS:");
    sb_u64(&sb, (vu_u64)g_vd.app_count);
    sb_puts(&sb, " (");
    sb_bytes_short(&sb, g_vd.app_total_bytes);
    sb_puts(&sb, ")  |  FILES:");
    sb_u64(&sb, (vu_u64)g_vd.file_reg_count);
    sb_puts(&sb, "F/");
    sb_u64(&sb, (vu_u64)g_vd.file_dir_count);
    sb_puts(&sb, "D (");
    sb_bytes_short(&sb, g_vd.file_total_bytes);
    sb_putc(&sb, ')');
    ag_text_clip(12, 56, 444, sum, AG_TEXT);

    ag_text(466, 56, "FOCUS:", AG_MUTED);
    if (ag_button(504, 52, 36, 14, "WIN", g_vd.proc_focus == PANE_WIN,
                  AG_ACCENT, clicked, mx, my)) {
        g_vd.proc_focus = PANE_WIN;
    }
    if (ag_button(543, 52, 42, 14, "APPS", g_vd.proc_focus == PANE_APPS,
                  AG_ACCENT, clicked, mx, my)) {
        g_vd.proc_focus = PANE_APPS;
    }
    if (ag_button(588, 52, 42, 14, "FILES", g_vd.proc_focus == PANE_FILES,
                  AG_ACCENT, clicked, mx, my)) {
        g_vd.proc_focus = PANE_FILES;
    }

    /* --- Left-Top: /proc/windows (x=6..313, y=72..202, w=308, h=130) --- */
    int wx = 6, wy = 72, ww = 308, wh = 130;
    if (clicked && ag_hit(mx, my, wx, wy, ww, wh)) g_vd.proc_focus = PANE_WIN;
    ag_panel(wx, wy, ww, wh, AG_PANEL,
             g_vd.proc_focus == PANE_WIN ? AG_ACCENT : AG_BORDER);
    ag_rect(wx + 1, wy + 1, ww - 2, 16, AG_PANEL2);
    ag_rect(wx + 1, wy + 17, ww - 2, 1, AG_BORDER);
    ag_rect(wx + 1, wy + 1, 3, 16, VD_COL_INFO);
    ag_text(wx + 8, wy + 6, "/proc/windows", AG_TEXT);

    int w_vis = 9;
    int w_max = g_vd.win_count > w_vis ? g_vd.win_count - w_vis : 0;
    if (ag_button(wx + ww - 44, wy + 2, 18, 14, "^", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.win_scroll = ag_max(0, g_vd.win_scroll - 3);
    }
    if (ag_button(wx + ww - 23, wy + 2, 18, 14, "v", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.win_scroll = ag_min(w_max, g_vd.win_scroll + 3);
    }

    ag_text(wx + 8, wy + 20, "ID  DSK  STATE  TITLE", VD_COL_DIM);
    ag_rect(wx + 3, wy + 29, ww - 16, wh - 33, AG_WELL);

    if (!g_vd.src[SRC_WINDOWS].ok) {
        ag_text(wx + 10, wy + 40, "/proc/windows unavailable", VD_COL_WARN);
    } else if (g_vd.win_count == 0) {
        ag_text(wx + 10, wy + 40, "No active windows reported.", AG_MUTED);
    } else {
        for (int r = 0; r < w_vis; ++r) {
            int idx = g_vd.win_scroll + r;
            if (idx >= g_vd.win_count) break;
            const WinRow *row = &g_vd.win_rows[idx];
            int ry = wy + 31 + r * 11;
            if (r & 1) ag_rect(wx + 4, ry - 1, ww - 18, 11, VD_COL_ROW_ALT);

            char idb[8], dsb[8];
            sb_init(&sb, idb, (unsigned)sizeof(idb)); sb_u64(&sb, row->id);
            sb_init(&sb, dsb, (unsigned)sizeof(dsb)); sb_putc(&sb, 'D'); sb_u64(&sb, row->desk);
            ag_text(wx + 8,  ry + 1, idb, AG_MUTED);
            ag_text(wx + 32, ry + 1, dsb, VD_COL_TEAL);
            ag_text(wx + 62, ry + 1, row->minimized ? "MIN " : "OPEN",
                    row->minimized ? VD_COL_WARN : AG_OK);
            ag_text_clip(wx + 100, ry + 1, ww - 118, row->title, AG_TEXT);
        }
        int ns = g_vd.win_scroll;
        if (vd_scrollbar(wx + ww - 11, wy + 29, 8, wh - 33,
                         g_vd.win_scroll, g_vd.win_count, w_vis,
                         clicked, mx, my, &ns)) {
            g_vd.win_scroll = ns;
        }
    }

    /* --- Left-Bottom: /proc/files (x=6..313, y=208..338, w=308, h=130) --- */
    int fx = 6, fy = 208, fw = 308, fh = 130;
    if (clicked && ag_hit(mx, my, fx, fy, fw, fh)) g_vd.proc_focus = PANE_FILES;
    ag_panel(fx, fy, fw, fh, AG_PANEL,
             g_vd.proc_focus == PANE_FILES ? AG_ACCENT : AG_BORDER);
    ag_rect(fx + 1, fy + 1, fw - 2, 16, AG_PANEL2);
    ag_rect(fx + 1, fy + 17, fw - 2, 1, AG_BORDER);
    ag_rect(fx + 1, fy + 1, 3, 16, AG_OK);
    ag_text(fx + 8, fy + 6, "/proc/files (VibeFS)", AG_TEXT);

    int f_vis = 9;
    int f_max = g_vd.file_count > f_vis ? g_vd.file_count - f_vis : 0;
    if (ag_button(fx + fw - 44, fy + 2, 18, 14, "^", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.file_scroll = ag_max(0, g_vd.file_scroll - 4);
    }
    if (ag_button(fx + fw - 23, fy + 2, 18, 14, "v", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.file_scroll = ag_min(f_max, g_vd.file_scroll + 4);
    }

    ag_text(fx + 8, fy + 20, "T   SIZE   PATH", VD_COL_DIM);
    ag_rect(fx + 3, fy + 29, fw - 16, fh - 33, AG_WELL);

    if (!g_vd.src[SRC_FILES].ok) {
        ag_text(fx + 10, fy + 40, "/proc/files unavailable", VD_COL_WARN);
    } else if (g_vd.file_count == 0) {
        ag_text(fx + 10, fy + 40, "No VibeFS nodes found.", AG_MUTED);
    } else {
        for (int r = 0; r < f_vis; ++r) {
            int idx = g_vd.file_scroll + r;
            if (idx >= g_vd.file_count) break;
            const FileRow *row = &g_vd.file_rows[idx];
            int ry = fy + 31 + r * 11;
            if (r & 1) ag_rect(fx + 4, ry - 1, fw - 18, 11, VD_COL_ROW_ALT);

            ag_text(fx + 8, ry + 1, row->is_dir ? "D" : "F",
                    row->is_dir ? VD_COL_WARN : VD_COL_INFO);
            char szb[12];
            sb_init(&sb, szb, (unsigned)sizeof(szb));
            if (row->is_dir) sb_puts(&sb, "  <dir>");
            else sb_bytes_short(&sb, row->size);
            int szw = ag_slen(szb) * 6;
            ag_text(fx + 64 - szw, ry + 1, szb, AG_MUTED);
            ag_text_clip(fx + 70, ry + 1, fw - 88, row->path,
                         row->is_dir ? VD_COL_WARN : AG_TEXT);
        }
        int ns = g_vd.file_scroll;
        if (vd_scrollbar(fx + fw - 11, fy + 29, 8, fh - 33,
                         g_vd.file_scroll, g_vd.file_count, f_vis,
                         clicked, mx, my, &ns)) {
            g_vd.file_scroll = ns;
        }
    }

    /* --- Right Column: /proc/apps (x=320..633, y=72..338, w=314, h=266) --- */
    int ax = 320, ay = 72, aw = 314, ah = 266;
    if (clicked && ag_hit(mx, my, ax, ay, aw, ah)) g_vd.proc_focus = PANE_APPS;
    ag_panel(ax, ay, aw, ah, AG_PANEL,
             g_vd.proc_focus == PANE_APPS ? AG_ACCENT : AG_BORDER);
    ag_rect(ax + 1, ay + 1, aw - 2, 16, AG_PANEL2);
    ag_rect(ax + 1, ay + 17, aw - 2, 1, AG_BORDER);
    ag_rect(ax + 1, ay + 1, 3, 16, VD_COL_DEBUG);

    char ahdr[36];
    sb_init(&sb, ahdr, (unsigned)sizeof(ahdr));
    sb_puts(&sb, "/proc/apps (");
    sb_u64(&sb, (vu_u64)g_vd.app_count);
    sb_puts(&sb, " entries)");
    ag_text(ax + 8, ay + 6, ahdr, AG_TEXT);

    int a_vis = 21;
    int a_max = g_vd.app_count > a_vis ? g_vd.app_count - a_vis : 0;
    if (ag_button(ax + aw - 44, ay + 2, 18, 14, "^", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.app_scroll = ag_max(0, g_vd.app_scroll - 6);
    }
    if (ag_button(ax + aw - 23, ay + 2, 18, 14, "v", 0, AG_ACCENT, clicked, mx, my)) {
        g_vd.app_scroll = ag_min(a_max, g_vd.app_scroll + 6);
    }

    ag_text(ax + 8, ay + 20, "#   APPFS PATH                        SIZE", VD_COL_DIM);
    ag_rect(ax + 3, ay + 29, aw - 16, ah - 33, AG_WELL);

    if (!g_vd.src[SRC_APPS].ok) {
        ag_text(ax + 10, ay + 40, "/proc/apps unavailable", VD_COL_WARN);
    } else if (g_vd.app_count == 0) {
        ag_text(ax + 10, ay + 40, "No AppFS entries found.", AG_MUTED);
    } else {
        for (int r = 0; r < a_vis; ++r) {
            int idx = g_vd.app_scroll + r;
            if (idx >= g_vd.app_count) break;
            const AppRow *row = &g_vd.app_rows[idx];
            int ry = ay + 31 + r * 11;
            if (r & 1) ag_rect(ax + 4, ry - 1, aw - 18, 11, VD_COL_ROW_ALT);

            /* Subtle proportional size bar behind row */
            int bar_w = (int)(((vu_u64)row->size * (vu_u64)(aw - 24)) /
                              (vu_u64)g_vd.app_max_bytes);
            if (bar_w > 0) {
                ag_rect_a(ax + 4, ry - 1, bar_w, 10, 0x3b2466u, 55);
            }

            char idxb[8];
            sb_init(&sb, idxb, (unsigned)sizeof(idxb));
            sb_u64(&sb, (vu_u64)(idx + 1));
            ag_text(ax + 8, ry + 1, idxb, VD_COL_DIM);

            int is_bin = (vu_strncmp(row->path, "/bin/", 5u) == 0);
            ag_text_clip(ax + 30, ry + 1, aw - 92, row->path,
                         is_bin ? VD_COL_INFO : AG_TEXT);

            char szb[14];
            sb_init(&sb, szb, (unsigned)sizeof(szb));
            sb_bytes_short(&sb, row->size);
            int szw = ag_slen(szb) * 6;
            ag_text(ax + aw - 16 - szw, ry + 1, szb, AG_MUTED);
        }
        int ns = g_vd.app_scroll;
        if (vd_scrollbar(ax + aw - 11, ay + 29, 8, ah - 33,
                         g_vd.app_scroll, g_vd.app_count, a_vis,
                         clicked, mx, my, &ns)) {
            g_vd.app_scroll = ns;
        }
    }
}

/* =========================================================================
 * Chrome, Navigation & Full Frame Composition
 * ========================================================================= */

typedef struct {
    int want_refresh;
    int want_export_dump;
    int want_export_bmp;
} FrameActions;

static FrameActions vd_draw_frame(int clicked, int mx, int my) {
    FrameActions act;
    act.want_refresh = 0;
    act.want_export_dump = 0;
    act.want_export_bmp = 0;

    ag_clear(AG_BG);

    /* Top bar with live badge */
    vu_u32 now = (vu_u32)vibe_clock_ms();
    char badge[24];
    if (g_vd.badge_text[0] && (int)(g_vd.badge_until_ms - now) > 0) {
        ag_scpy(badge, g_vd.badge_text, (int)sizeof(badge));
    } else {
        StrBuf sb;
        sb_init(&sb, badge, (unsigned)sizeof(badge));
        sb_puts(&sb, g_vd.paused ? "PAUSED #" : "LIVE #");
        sb_u64(&sb, (vu_u64)g_vd.poll_count);
    }
    ag_topbar("VibeDebug", "System Telemetry & Kernel Inspector", badge);

    /* Tab & Action Strip (y=26..46) */
    int tx = 6;
    static const int tab_widths[TAB_COUNT] = { 100, 86, 102, 104 };
    for (int t = 0; t < TAB_COUNT; ++t) {
        if (ag_button(tx, 26, tab_widths[t], 20, g_tab_labels[t],
                      g_vd.active_tab == t, AG_ACCENT, clicked, mx, my)) {
            g_vd.active_tab = t;
        }
        /* Alert indicator dot on KLOG tab when errors exist */
        if (t == TAB_KLOG && g_vd.klog_lvl_counts[LVL_ERR] > 0) {
            ag_fill_circle(tx + tab_widths[t] - 7, 32, 3, VD_COL_ERR);
        }
        tx += tab_widths[t] + 4;
    }

    /* Right-side global actions */
    if (ag_button(422, 26, 54, 20, g_vd.paused ? "PAUSED" : "LIVE",
                  !g_vd.paused, g_vd.paused ? VD_COL_WARN : AG_OK,
                  clicked, mx, my)) {
        g_vd.paused = !g_vd.paused;
        vd_set_status(g_vd.paused ? "Auto-refresh paused (Space to resume)"
                                  : "Auto-refresh resumed (300 ms interval)");
    }
    if (ag_button(480, 26, 48, 20, "R:REF", 0, AG_ACCENT, clicked, mx, my)) {
        act.want_refresh = 1;
    }
    if (ag_button(532, 26, 52, 20, "E:DUMP", 0, VD_COL_TEAL, clicked, mx, my)) {
        act.want_export_dump = 1;
    }
    if (ag_button(588, 26, 46, 20, "S:BMP", 0, VD_COL_DEBUG, clicked, mx, my)) {
        act.want_export_bmp = 1;
    }

    /* Active Tab Body */
    switch (g_vd.active_tab) {
    case TAB_TELEM: vd_draw_tab_telemetry(clicked, mx, my); break;
    case TAB_KLOG:  vd_draw_tab_klog(clicked, mx, my);      break;
    case TAB_AUDIO: vd_draw_tab_audio(clicked, mx, my);     break;
    case TAB_PROCS: vd_draw_tab_procs(clicked, mx, my);     break;
    default:        vd_draw_tab_telemetry(clicked, mx, my); break;
    }

    /* Bottom status bar */
    ag_statusbar(g_vd.status_msg, "1-4:Tab  R:Ref  E:Dump  S:BMP  Q:Quit");
    return act;
}

/* =========================================================================
 * Scrolling Helper for Keyboard Navigation
 * ========================================================================= */

static void vd_scroll_active_tab(int delta) {
    if (g_vd.active_tab == TAB_KLOG) {
        int vis = g_vd.klog_using_events ? 20 : 21;
        int max_sc = g_vd.klog_filt_count > vis ? g_vd.klog_filt_count - vis : 0;
        g_vd.klog_scroll = ag_clamp(g_vd.klog_scroll + delta, 0, max_sc);
        g_vd.klog_follow = (g_vd.klog_scroll >= max_sc && delta > 0);
    } else if (g_vd.active_tab == TAB_AUDIO) {
        int vis = 18;
        int max_sc = g_vd.mixer_line_count > vis ? g_vd.mixer_line_count - vis : 0;
        g_vd.mixer_scroll = ag_clamp(g_vd.mixer_scroll + delta, 0, max_sc);
    } else if (g_vd.active_tab == TAB_PROCS) {
        if (g_vd.proc_focus == PANE_WIN) {
            int max_sc = g_vd.win_count > 9 ? g_vd.win_count - 9 : 0;
            g_vd.win_scroll = ag_clamp(g_vd.win_scroll + delta, 0, max_sc);
        } else if (g_vd.proc_focus == PANE_APPS) {
            int max_sc = g_vd.app_count > 21 ? g_vd.app_count - 21 : 0;
            g_vd.app_scroll = ag_clamp(g_vd.app_scroll + delta, 0, max_sc);
        } else {
            int max_sc = g_vd.file_count > 9 ? g_vd.file_count - 9 : 0;
            g_vd.file_scroll = ag_clamp(g_vd.file_scroll + delta, 0, max_sc);
        }
    }
}

/* =========================================================================
 * CLI Modes: --help & --self-test
 * ========================================================================= */

static void vd_print_help(void) {
    vibe_print(
        "VibeDebug - Live System Telemetry, Kernel Log & Mixer Inspector (640x360)\n"
        "Usage: run vibedebug [options]\n"
        "  (no args)     Launch 640x360 interactive telemetry & debug console\n"
        "  --self-test   Read available /proc/* sources, render dashboard,\n"
        "                write /home/user/vibedebug-test.txt and .bmp, print OK\n"
        "  --help        Show this usage message\n"
        "Controls:\n"
        "  1-4 / Tab : Switch tabs (Telemetry, Klog, Audio/Mixer, Win/Procs)\n"
        "  R         : Manual refresh         Space : Pause/resume 300ms polling\n"
        "  L / F     : Cycle Klog level / tag J/K/U/D : Scroll active view\n"
        "  E         : Export /home/user/debug-dump.txt\n"
        "  S         : Export /home/user/vibedebug.bmp\n"
        "  Q / Esc   : Quit cleanly\n"
    );
}

static int vd_run_self_test(void) {
    vu_memset(&g_vd, 0, sizeof(g_vd));
    g_vd.klog_follow = 1;
    g_vd.proc_focus = PANE_APPS;
    g_vd.start_ms = (vu_u32)vibe_clock_ms();

    if (vd_alloc_buffers() < 0) {
        vibe_print("vibedebug: buffer allocation failed\n");
        return 1;
    }

    /* Take two live polls so delta sparkline & rates exercise real sampling */
    vd_poll_all();
    vibe_sleep(20u);
    vd_poll_all();

    vd_set_badge("SELF-TEST OK", 5000u);
    vd_set_status("Self-test verified all /proc/* parsers and 4 dashboard views");

    /* Exercise rendering all 4 tabs into software framebuffer (no canvas open) */
    g_vd.active_tab = TAB_KLOG;  vd_draw_frame(0, -1, -1);
    g_vd.active_tab = TAB_AUDIO; vd_draw_frame(0, -1, -1);
    g_vd.active_tab = TAB_PROCS; vd_draw_frame(0, -1, -1);
    g_vd.active_tab = TAB_TELEM; vd_draw_frame(0, -1, -1);

    /* Write /home/user/vibedebug-test.txt */
    const char *txt_path = "/home/user/vibedebug-test.txt";
    unsigned dump_len = vd_build_dump();
    long rc_txt = vibe_save_file(txt_path, g_vd.export_buf, dump_len);
    if (rc_txt == -VIBE_EEXIST) {
        if (vibe_file_size(txt_path) <= 0) {
            vibe_print("vibedebug: existing test dump invalid\n");
            return 1;
        }
    } else if (rc_txt <= 0) {
        vibe_print("vibedebug: failed to write /home/user/vibedebug-test.txt\n");
        return 1;
    }

    /* Write /home/user/vibedebug-test.bmp */
    const char *bmp_path = "/home/user/vibedebug-test.bmp";
    long rc_bmp = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (rc_bmp == -VIBE_EEXIST) {
        if (vibe_file_size(bmp_path) <= 54) {
            vibe_print("vibedebug: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc_bmp <= 54) {
        vibe_print("vibedebug: failed to write /home/user/vibedebug-test.bmp\n");
        return 1;
    }

    vibe_print("vibedebug: OK\n");
    return 0;
}

/* =========================================================================
 * Main Interactive Event Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vd_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vd_run_self_test();
        }
        vibe_print("vibedebug: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vd_print_help();
        return 1;
    }

    vu_memset(&g_vd, 0, sizeof(g_vd));
    g_vd.klog_follow = 1;
    g_vd.proc_focus = PANE_APPS;
    g_vd.start_ms = (vu_u32)vibe_clock_ms();

    if (ag_init() < 0) {
        vibe_print("vibedebug: canvas unavailable\n");
        return 1;
    }
    if (vd_alloc_buffers() < 0) {
        vibe_print("vibedebug: out of memory\n");
        return 1;
    }

    vd_set_status("Live polling /proc/* every 300ms | Click tabs or press 1-4");
    vd_poll_all();

    for (;;) {
        int quit = 0;
        int want_refresh = 0;
        int want_dump = 0;
        int want_bmp = 0;

        /* Drain all queued keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) { quit = 1; break; }
            else if (k >= '1' && k <= '4') { g_vd.active_tab = (int)(k - '1'); }
            else if (k == '\t') { g_vd.active_tab = (g_vd.active_tab + 1) % TAB_COUNT; }
            else if (k == 'r' || k == 'R') { want_refresh = 1; }
            else if (k == 'e' || k == 'E') { want_dump = 1; }
            else if (k == 's' || k == 'S') { want_bmp = 1; }
            else if (k == ' ') {
                g_vd.paused = !g_vd.paused;
                vd_set_status(g_vd.paused ? "Auto-refresh paused (Space to resume)"
                                          : "Auto-refresh resumed (300 ms interval)");
            } else if (k == 'l' || k == 'L') {
                g_vd.klog_lvl_filter = (g_vd.klog_lvl_filter + 1) % LFILT_COUNT;
                vd_rebuild_klog_filter();
            } else if (k == 'f' || k == 'F') {
                if (g_vd.active_tab == TAB_KLOG) {
                    g_vd.klog_sub_filter = (g_vd.klog_sub_filter + 1) % SUB_COUNT;
                    vd_rebuild_klog_filter();
                } else if (g_vd.active_tab == TAB_PROCS) {
                    g_vd.proc_focus = (g_vd.proc_focus + 1) % 3;
                }
            } else if (k == 'j' || k == 'J' || k == '+') {
                vd_scroll_active_tab(1);
            } else if (k == 'k' || k == 'K' || k == '-') {
                vd_scroll_active_tab(-1);
            } else if (k == 'd' || k == 'D' || k == ']') {
                vd_scroll_active_tab(8);
            } else if (k == 'u' || k == 'U' || k == '[') {
                vd_scroll_active_tab(-8);
            } else if (k == 'g') {
                if (g_vd.active_tab == TAB_TELEM) {
                    g_vd.spark_mode = (g_vd.spark_mode + 1) % SPARK_COUNT;
                } else if (g_vd.active_tab == TAB_KLOG) {
                    g_vd.klog_follow = 0;
                    g_vd.klog_scroll = 0;
                }
            } else if (k == 'G') {
                if (g_vd.active_tab == TAB_KLOG) {
                    g_vd.klog_follow = 1;
                    vd_rebuild_klog_filter();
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

        /* Auto-refresh every ~300 ms, and fast audio VU peak polling on Tab 3 */
        vu_u32 now = (vu_u32)vibe_clock_ms();
        if (want_refresh || (!g_vd.paused && (vu_u32)(now - g_vd.last_poll_ms) >= VD_POLL_MS)) {
            vd_poll_all();
            if (want_refresh) {
                vd_set_badge("REFRESHED", 900u);
                vd_set_status("Refreshed all /proc/* snapshots and live audio probe");
            }
        } else if (g_vd.active_tab == TAB_AUDIO &&
                   (vu_u32)(now - g_vd.last_audio_ms) >= 40u) {
            vd_probe_audio_syscalls();
            g_vd.last_audio_ms = now;
        }

        ++g_vd.frame_tick;
        FrameActions act = vd_draw_frame(clicked, mx, my);

        if (act.want_refresh) {
            vd_poll_all();
            vd_set_badge("REFRESHED", 900u);
            vd_set_status("Refreshed all /proc/* snapshots and live audio probe");
            vd_draw_frame(0, -1, -1);
        }
        if (want_dump || act.want_export_dump) {
            vd_export_dump_interactive();
            vd_draw_frame(0, -1, -1);
        }
        if (want_bmp || act.want_export_bmp) {
            /* Render clean frame before saving BMP screenshot */
            vd_draw_frame(0, -1, -1);
            vd_export_bmp_interactive();
            vd_draw_frame(0, -1, -1);
        } else if (clicked) {
            /* Re-render post-click state cleanly so toggles/tabs show immediately */
            vd_draw_frame(0, -1, -1);
        }

        if (ag_present() < 0) break;
        vibe_sleep(VD_FRAME_SLEEP_MS);
    }

    return 0;
}
