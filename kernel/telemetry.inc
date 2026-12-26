/* VibeOS Structured Kernel Logging, Live Subsystem Telemetry & Interactive Debugger.
 *
 * Design invariants:
 *   - Bounded static storage (~9.4 KiB total, strictly <= 12 KiB BSS budget).
 *   - Zero libc dependencies and zero 64-bit integer division/modulo.
 *   - Integrates cleanly alongside kernel/diag.inc (dmesg) with zero duplicate symbols.
 *   - Safe truncation and NUL-termination for /proc/klog, /proc/telemetry, and save files.
 *   - Re-entrancy guard prevents serial mirroring recursion.
 */

#ifndef VIBE_KLOG_ENUMS_DEFINED
#define VIBE_KLOG_ENUMS_DEFINED 1
enum KlogLevel {
    KLOG_TRACE = 0,
    KLOG_DEBUG = 1,
    KLOG_INFO  = 2,
    KLOG_WARN  = 3,
    KLOG_ERROR = 4
};
#define KLOG_LEVEL_COUNT 5

enum KlogTag {
    KLOG_BOOT  = 0,
    KLOG_WM    = 1,
    KLOG_FS    = 2,
    KLOG_NET   = 3,
    KLOG_SSH   = 4,
    KLOG_AUDIO = 5,
    KLOG_GPU   = 6,
    KLOG_X64   = 7,
    KLOG_UI    = 8,
    KLOG_THEME = 9,
    KLOG_SEC   = 10
};
#define KLOG_TAG_COUNT    11
#define KLOG_TAG_ALL_MASK ((1u << KLOG_TAG_COUNT) - 1u)
#endif

#define KLOG_CAP     96
#define KLOG_MSG_MAX 80

struct KlogEntry {
    u32 seq;
    u32 ms;
    int level;
    int tag;
    char msg[KLOG_MSG_MAX];
};
_Static_assert(sizeof(struct KlogEntry) == 96, "KlogEntry must be 96 bytes");

struct VibeTelemetry {
    /* Frame / GPU */
    u32 frames_total;
    u32 frames_slow;
    u32 last_frame_ms;
    u32 max_frame_ms;
    u32 min_frame_ms;

    /* ELF64 / Syscalls / Canvas / UI */
    u32 syscalls_total;
    u32 syscall_errors;
    u32 x64_launches;
    u32 x64_faults;
    u32 canvas_blits;
    u32 ui_frames;

    /* Storage / VibeFS */
    u32 fs_reads;
    u32 fs_writes;
    u32 fs_errors;

    /* Network / HTTP / SSH */
    u32 net_rx_packets;
    u32 net_tx_packets;
    u32 http_requests;
    u32 ssh_connects;
    u32 ssh_auth_ok;
    u32 ssh_auth_fail;
    u32 ssh_commands;

    /* Audio / Mixer */
    u32 audio_periods;
    u32 audio_underruns;
    u32 audio_tracks_started;

    /* UI / Themes / Events / Log Totals */
    u32 theme_switches;
    u32 font_switches;
    u32 wm_clicks;
    u32 wm_keys;
    u32 notify_posted;
    u32 errors_total;
    u32 warns_total;

    /* Internal 32-bit saturating frame-time average & reset timestamp */
    u32 frame_ms_sum;
    u32 frame_ms_samples;
    u32 reset_ms;
};

static struct KlogEntry klog_ring[KLOG_CAP];
static int klog_head;
static int klog_stored;
static u32 klog_seq;
static u32 klog_trace_mask;
static int klog_in_serial;
static int klog_serial_level = KLOG_INFO;

static struct VibeTelemetry vibe_telem;

_Static_assert(sizeof(klog_ring) + sizeof(vibe_telem) + 64u <= 12288u,
               "Telemetry static state must stay within 12 KiB BSS budget");

static const char *const klog_level_names[KLOG_LEVEL_COUNT] = {
    "TRACE", "DEBUG", "INFO", "WARN", "ERROR"
};

static const char *const klog_tag_names[KLOG_TAG_COUNT] = {
    "BOOT", "WM", "FS", "NET", "SSH", "AUDIO", "GPU", "X64", "UI", "THEME", "SEC"
};

/* ------------------------------------------------------------------------- */
/* Bounded O(N) formatting & parsing helpers (zero libc, zero 64-bit divmod) */
/* ------------------------------------------------------------------------- */

static __attribute__((noinline)) void telem_buf_putc(char *buf, int cap, int *pos, char c)
{
    if (!buf || cap <= 1 || !pos) return;
    if (*pos < 0) *pos = 0;
    if (*pos >= cap - 1) return;
    buf[*pos] = c;
    (*pos)++;
    buf[*pos] = 0;
}

static __attribute__((noinline)) void telem_buf_puts(char *buf, int cap, int *pos, const char *s)
{
    if (!buf || cap <= 1 || !pos || !s) return;
    if (*pos < 0) *pos = 0;
    while (*s && *pos < cap - 1) {
        buf[*pos] = *s++;
        (*pos)++;
    }
    if (*pos < cap) buf[*pos] = 0;
}

static __attribute__((noinline)) void telem_buf_put_u32(char *buf, int cap, int *pos, u32 value)
{
    char digits[12];
    int n = 0;
    if (value == 0u) {
        telem_buf_putc(buf, cap, pos, '0');
        return;
    }
    while (value && n < 11) {
        digits[n++] = (char)('0' + (value % 10u));
        value /= 10u;
    }
    while (n > 0) {
        telem_buf_putc(buf, cap, pos, digits[--n]);
    }
}

static __attribute__((noinline)) void telem_buf_put_i32(char *buf, int cap, int *pos, int value)
{
    u32 mag;
    if (value < 0) {
        telem_buf_putc(buf, cap, pos, '-');
        mag = (u32)(-(value + 1)) + 1u;
    } else {
        mag = (u32)value;
    }
    telem_buf_put_u32(buf, cap, pos, mag);
}

static __attribute__((noinline)) void telem_buf_put_hex32(char *buf, int cap, int *pos, u32 value)
{
    static const char hex[] = "0123456789ABCDEF";
    telem_buf_puts(buf, cap, pos, "0x");
    for (int shift = 28; shift >= 0; shift -= 4) {
        telem_buf_putc(buf, cap, pos, hex[(value >> (unsigned)shift) & 0x0fu]);
    }
}

static __attribute__((noinline)) void telem_buf_put_kv_u32(char *buf, int cap, int *pos,
                                 const char *key, u32 value)
{
    telem_buf_puts(buf, cap, pos, key);
    telem_buf_putc(buf, cap, pos, '=');
    telem_buf_put_u32(buf, cap, pos, value);
    telem_buf_putc(buf, cap, pos, '\n');
}

static __attribute__((noinline)) void telem_buf_put_kv_str(char *buf, int cap, int *pos,
                                 const char *key, const char *val)
{
    telem_buf_puts(buf, cap, pos, key);
    telem_buf_putc(buf, cap, pos, '=');
    telem_buf_puts(buf, cap, pos, val ? val : "");
    telem_buf_putc(buf, cap, pos, '\n');
}

static int telem_parse_u32(const char *s, u32 *out)
{
    u32 acc = 0;
    if (!s || !*s || !out) return 0;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        u32 digit = (u32)(*s - '0');
        if (acc > (0xffffffffu - digit) / 10u) return 0;
        acc = acc * 10u + digit;
        s++;
    }
    *out = acc;
    return 1;
}

static int telem_str_contains(const char *hay, const char *needle)
{
    if (!hay || !needle) return 0;
    if (!*needle) return 1;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] == needle[j]) j++;
        if (!needle[j]) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Level & Tag Name Mapping                                                  */
/* ------------------------------------------------------------------------- */

static const char *klog_level_name(int level)
{
    if (level < 0 || level >= KLOG_LEVEL_COUNT) return "UNKNOWN";
    return klog_level_names[level];
}

static const char *klog_tag_name(int tag)
{
    if (tag < 0 || tag >= KLOG_TAG_COUNT) return "UNKNOWN";
    return klog_tag_names[tag];
}

static int klog_parse_level(const char *s)
{
    if (!s || !*s) return -1;
    if (str_eq_ci(s, "trace")) return KLOG_TRACE;
    if (str_eq_ci(s, "debug")) return KLOG_DEBUG;
    if (str_eq_ci(s, "info"))  return KLOG_INFO;
    if (str_eq_ci(s, "warn") || str_eq_ci(s, "warning")) return KLOG_WARN;
    if (str_eq_ci(s, "error") || str_eq_ci(s, "err"))    return KLOG_ERROR;
    return -1;
}

static int klog_parse_tag(const char *s)
{
    if (!s || !*s) return -1;
    for (int i = 0; i < KLOG_TAG_COUNT; i++) {
        if (str_eq_ci(s, klog_tag_names[i])) return i;
    }
    return -1;
}

/* ------------------------------------------------------------------------- */
/* Structured Tagged Ring-Buffer Logger API                                  */
/* ------------------------------------------------------------------------- */

static void klog_set_serial_level(int level)
{
    if (level < KLOG_TRACE) level = KLOG_TRACE;
    if (level > KLOG_ERROR) level = KLOG_ERROR;
    klog_serial_level = level;
}

static inline int klog_get_serial_level(void)
{
    return klog_serial_level;
}

static void klog_set_trace(int tag, int enable)
{
    if (tag < 0) {
        klog_trace_mask = enable ? KLOG_TAG_ALL_MASK : 0u;
        return;
    }
    if (tag >= KLOG_TAG_COUNT) return;
    if (enable) klog_trace_mask |= (1u << (unsigned)tag);
    else klog_trace_mask &= ~(1u << (unsigned)tag);
}

static inline int klog_trace_enabled(int tag)
{
    if (tag < 0 || tag >= KLOG_TAG_COUNT) return 0;
    return (klog_trace_mask & (1u << (unsigned)tag)) ? 1 : 0;
}

static void klog_format_entry(const struct KlogEntry *e, char *out, int cap)
{
    int pos = 0;
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (!e || cap == 1) return;
    telem_buf_putc(out, cap, &pos, '[');
    telem_buf_put_u32(out, cap, &pos, e->ms);
    telem_buf_puts(out, cap, &pos, "ms][");
    telem_buf_puts(out, cap, &pos, klog_level_name(e->level));
    telem_buf_puts(out, cap, &pos, "][");
    telem_buf_puts(out, cap, &pos, klog_tag_name(e->tag));
    telem_buf_puts(out, cap, &pos, "] ");
    telem_buf_puts(out, cap, &pos, e->msg);
}

static void klog_emit(int level, int tag, const char *msg)
{
    char clean[KLOG_MSG_MAX];
    int n = 0;
    if (!msg || !*msg) return;
    if (level < KLOG_TRACE || level > KLOG_ERROR) level = KLOG_INFO;
    if (tag < 0 || tag >= KLOG_TAG_COUNT) tag = KLOG_BOOT;

    while (msg[n] && n < KLOG_MSG_MAX - 1) {
        unsigned char c = (unsigned char)msg[n];
        if (c < 32u || c > 126u) clean[n] = ' ';
        else clean[n] = (char)c;
        n++;
    }
    while (n > 0 && clean[n - 1] == ' ') n--;
    clean[n] = 0;
    if (n == 0) return;

    if (level == KLOG_WARN) vibe_telem.warns_total++;
    else if (level == KLOG_ERROR) vibe_telem.errors_total++;

    u32 now = platform_ticks_ms();
    u32 seq = ++klog_seq;
    int slot = klog_head;
    klog_ring[slot].seq = seq;
    klog_ring[slot].ms = now;
    klog_ring[slot].level = level;
    klog_ring[slot].tag = tag;
    str_copy(klog_ring[slot].msg, clean, KLOG_MSG_MAX);

    klog_head = (klog_head + 1) % KLOG_CAP;
    if (klog_stored < KLOG_CAP) klog_stored++;

    int traced = (klog_trace_mask & (1u << (unsigned)tag)) != 0u;
    int mirror = (level >= klog_serial_level) || traced;
    if (mirror && !klog_in_serial) {
        struct KlogEntry snap = klog_ring[slot];
        char line[128];
        klog_in_serial = 1;
        klog_format_entry(&snap, line, (int)sizeof(line));
        serial_puts(line);
        serial_puts("\n");
        klog_in_serial = 0;
    }
}

static void klog_emit_u32(int level, int tag, const char *prefix, unsigned val)
{
    char msg[KLOG_MSG_MAX];
    int pos = 0;
    msg[0] = 0;
    if (prefix && *prefix) {
        telem_buf_puts(msg, (int)sizeof(msg), &pos, prefix);
    }
    telem_buf_put_u32(msg, (int)sizeof(msg), &pos, (u32)val);
    klog_emit(level, tag, msg);
}

static void klog_clear(void)
{
    k_memset(klog_ring, 0, sizeof(klog_ring));
    klog_head = 0;
    klog_stored = 0;
}

static int klog_count(void)
{
    return klog_stored;
}

static int klog_get(int idx, struct KlogEntry *out)
{
    if (idx < 0 || idx >= klog_stored || !out) return 0;
    int oldest = (klog_stored < KLOG_CAP) ? 0 : klog_head;
    int slot = (oldest + idx) % KLOG_CAP;
    *out = klog_ring[slot];
    return 1;
}

static int klog_format_proc(char *buf, int cap, int min_level, int tag_filter)
{
    int pos = 0;
    if (!buf || cap <= 0) return 0;
    buf[0] = 0;
    if (cap == 1) return 0;

    if (min_level < KLOG_TRACE) min_level = KLOG_TRACE;
    if (min_level > KLOG_ERROR) min_level = KLOG_ERROR;

    int total = klog_count();
    for (int i = 0; i < total && pos < cap - 1; i++) {
        struct KlogEntry e;
        if (!klog_get(i, &e)) break;
        if (e.level < min_level) continue;
        if (tag_filter >= 0 && e.tag != tag_filter) continue;
        char line[128];
        klog_format_entry(&e, line, (int)sizeof(line));
        telem_buf_puts(buf, cap, &pos, line);
        telem_buf_putc(buf, cap, &pos, '\n');
    }
    return pos;
}

/* ------------------------------------------------------------------------- */
/* Live Kernel & Subsystem Telemetry Counters API                            */
/* ------------------------------------------------------------------------- */

static inline void telem_inc_frames_slow(void)    { vibe_telem.frames_slow++; }
static inline void telem_inc_syscall(void)        { vibe_telem.syscalls_total++; }
static inline void telem_inc_syscall_err(void)    { vibe_telem.syscall_errors++; }
static inline void telem_inc_x64_launch(void)     { vibe_telem.x64_launches++; }
static inline void telem_inc_x64_fault(void)      { vibe_telem.x64_faults++; }
static inline void telem_inc_canvas_blit(void)    { vibe_telem.canvas_blits++; }
static inline void telem_inc_ui_frame(void)       { vibe_telem.ui_frames++; }
static inline void telem_inc_fs_read(void)        { vibe_telem.fs_reads++; }
static inline void telem_inc_fs_write(void)       { vibe_telem.fs_writes++; }
static inline void telem_inc_fs_error(void)       { vibe_telem.fs_errors++; }
static inline void telem_inc_net_rx(void)         { vibe_telem.net_rx_packets++; }
static inline void telem_inc_net_tx(void)         { vibe_telem.net_tx_packets++; }
static inline void telem_inc_http_req(void)       { vibe_telem.http_requests++; }
static inline void telem_inc_ssh_connect(void)    { vibe_telem.ssh_connects++; }
static inline void telem_inc_ssh_auth_ok(void)    { vibe_telem.ssh_auth_ok++; }
static inline void telem_inc_ssh_auth_fail(void)  { vibe_telem.ssh_auth_fail++; }
static inline void telem_inc_ssh_cmd(void)        { vibe_telem.ssh_commands++; }
static inline void telem_inc_audio_period(void)   { vibe_telem.audio_periods++; }
static inline void telem_inc_audio_underrun(void) { vibe_telem.audio_underruns++; }
static inline void telem_inc_audio_track(void)    { vibe_telem.audio_tracks_started++; }
static inline void telem_inc_theme_switch(void)   { vibe_telem.theme_switches++; }
static inline void telem_inc_font_switch(void)    { vibe_telem.font_switches++; }
static inline void telem_inc_wm_click(void)       { vibe_telem.wm_clicks++; }
static inline void telem_inc_wm_key(void)         { vibe_telem.wm_keys++; }
static inline void telem_inc_notify(void)         { vibe_telem.notify_posted++; }
static inline void telem_inc_error(void)          { vibe_telem.errors_total++; }
static inline void telem_inc_warn(void)           { vibe_telem.warns_total++; }

static inline void telem_frame(unsigned ms)
{
    u32 m = (u32)ms;
    vibe_telem.frames_total++;
    vibe_telem.last_frame_ms = m;
    if (vibe_telem.frames_total == 1u) {
        vibe_telem.min_frame_ms = m;
        vibe_telem.max_frame_ms = m;
    } else {
        if (m < vibe_telem.min_frame_ms) vibe_telem.min_frame_ms = m;
        if (m > vibe_telem.max_frame_ms) vibe_telem.max_frame_ms = m;
    }
    u32 rate = pacing_rate();
    u32 budget = rate ? (1000u / rate) : 16u;
    if (m > budget) vibe_telem.frames_slow++;
    if (vibe_telem.frame_ms_sum <= 0xffffffffu - m &&
        vibe_telem.frame_ms_samples < 0xffffffffu) {
        vibe_telem.frame_ms_sum += m;
        vibe_telem.frame_ms_samples++;
    }
}

static inline u32 telem_avg_frame_ms(void)
{
    return vibe_telem.frame_ms_samples
               ? (vibe_telem.frame_ms_sum / vibe_telem.frame_ms_samples)
               : 0u;
}

static void telem_reset(void)
{
    k_memset(&vibe_telem, 0, sizeof(vibe_telem));
    vibe_telem.reset_ms = platform_ticks_ms();
}

static int telem_format_proc(char *buf, int cap)
{
    int pos = 0;
    if (!buf || cap <= 0) return 0;
    buf[0] = 0;
    if (cap == 1) return 0;

    u32 now = platform_ticks_ms();
    u32 avg = telem_avg_frame_ms();

    telem_buf_puts(buf, cap, &pos, "# VibeOS Live Telemetry\n");
    telem_buf_put_kv_u32(buf, cap, &pos, "uptime_ms", now);
    telem_buf_put_kv_u32(buf, cap, &pos, "reset_ms", vibe_telem.reset_ms);

    telem_buf_put_kv_u32(buf, cap, &pos, "frames_total", vibe_telem.frames_total);
    telem_buf_put_kv_u32(buf, cap, &pos, "frames_slow", vibe_telem.frames_slow);
    telem_buf_put_kv_u32(buf, cap, &pos, "last_frame_ms", vibe_telem.last_frame_ms);
    telem_buf_put_kv_u32(buf, cap, &pos, "min_frame_ms", vibe_telem.min_frame_ms);
    telem_buf_put_kv_u32(buf, cap, &pos, "max_frame_ms", vibe_telem.max_frame_ms);
    telem_buf_put_kv_u32(buf, cap, &pos, "avg_frame_ms", avg);

    telem_buf_put_kv_u32(buf, cap, &pos, "syscalls_total", vibe_telem.syscalls_total);
    telem_buf_put_kv_u32(buf, cap, &pos, "syscall_errors", vibe_telem.syscall_errors);
    telem_buf_put_kv_u32(buf, cap, &pos, "x64_launches", vibe_telem.x64_launches);
    telem_buf_put_kv_u32(buf, cap, &pos, "x64_faults", vibe_telem.x64_faults);
    telem_buf_put_kv_u32(buf, cap, &pos, "canvas_blits", vibe_telem.canvas_blits);
    telem_buf_put_kv_u32(buf, cap, &pos, "ui_frames", vibe_telem.ui_frames);

    telem_buf_put_kv_u32(buf, cap, &pos, "fs_reads", vibe_telem.fs_reads);
    telem_buf_put_kv_u32(buf, cap, &pos, "fs_writes", vibe_telem.fs_writes);
    telem_buf_put_kv_u32(buf, cap, &pos, "fs_errors", vibe_telem.fs_errors);

    telem_buf_put_kv_u32(buf, cap, &pos, "net_rx_packets", vibe_telem.net_rx_packets);
    telem_buf_put_kv_u32(buf, cap, &pos, "net_tx_packets", vibe_telem.net_tx_packets);
    telem_buf_put_kv_u32(buf, cap, &pos, "http_requests", vibe_telem.http_requests);
#if defined(VIBEOS_SSHD_H) && !defined(TELEMETRY_HOST_TEST)
    {
        struct sshd_stats st;
        sshd_get_stats(&st);
        if (st.total_conns > vibe_telem.ssh_connects) vibe_telem.ssh_connects = st.total_conns;
        if (st.auth_ok > vibe_telem.ssh_auth_ok) vibe_telem.ssh_auth_ok = st.auth_ok;
        if (st.auth_fail > vibe_telem.ssh_auth_fail) vibe_telem.ssh_auth_fail = st.auth_fail;
    }
#endif
    telem_buf_put_kv_u32(buf, cap, &pos, "ssh_connects", vibe_telem.ssh_connects);
    telem_buf_put_kv_u32(buf, cap, &pos, "ssh_auth_ok", vibe_telem.ssh_auth_ok);
    telem_buf_put_kv_u32(buf, cap, &pos, "ssh_auth_fail", vibe_telem.ssh_auth_fail);
    telem_buf_put_kv_u32(buf, cap, &pos, "ssh_commands", vibe_telem.ssh_commands);

    telem_buf_put_kv_u32(buf, cap, &pos, "audio_periods", vibe_telem.audio_periods);
    telem_buf_put_kv_u32(buf, cap, &pos, "audio_underruns", vibe_telem.audio_underruns);
    telem_buf_put_kv_u32(buf, cap, &pos, "audio_tracks_started", vibe_telem.audio_tracks_started);

    telem_buf_put_kv_u32(buf, cap, &pos, "theme_switches", vibe_telem.theme_switches);
    telem_buf_put_kv_u32(buf, cap, &pos, "font_switches", vibe_telem.font_switches);
    telem_buf_put_kv_u32(buf, cap, &pos, "wm_clicks", vibe_telem.wm_clicks);
    telem_buf_put_kv_u32(buf, cap, &pos, "wm_keys", vibe_telem.wm_keys);
    telem_buf_put_kv_u32(buf, cap, &pos, "notify_posted", vibe_telem.notify_posted);
    telem_buf_put_kv_u32(buf, cap, &pos, "warns_total", vibe_telem.warns_total);
    telem_buf_put_kv_u32(buf, cap, &pos, "errors_total", vibe_telem.errors_total);

    telem_buf_put_kv_u32(buf, cap, &pos, "klog_stored", (u32)klog_stored);
    telem_buf_put_kv_u32(buf, cap, &pos, "klog_capacity", (u32)KLOG_CAP);
    telem_buf_put_kv_str(buf, cap, &pos, "klog_serial_level",
                         klog_level_name(klog_serial_level));
    telem_buf_put_kv_u32(buf, cap, &pos, "klog_trace_mask", klog_trace_mask);

    /* Concise human-readable summary trailer */
    telem_buf_puts(buf, cap, &pos, "# Summary: frames=");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.frames_total);
    telem_buf_puts(buf, cap, &pos, " (slow=");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.frames_slow);
    telem_buf_puts(buf, cap, &pos, ", ");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.min_frame_ms);
    telem_buf_puts(buf, cap, &pos, "..");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.max_frame_ms);
    telem_buf_puts(buf, cap, &pos, "ms) x64=");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.x64_launches);
    telem_buf_puts(buf, cap, &pos, " (sys=");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.syscalls_total);
    telem_buf_puts(buf, cap, &pos, ", err=");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.syscall_errors);
    telem_buf_puts(buf, cap, &pos, ") fs=");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.fs_reads);
    telem_buf_puts(buf, cap, &pos, "r/");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.fs_writes);
    telem_buf_puts(buf, cap, &pos, "w/");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.fs_errors);
    telem_buf_puts(buf, cap, &pos, "e net=");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.net_rx_packets);
    telem_buf_puts(buf, cap, &pos, "rx/");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.net_tx_packets);
    telem_buf_puts(buf, cap, &pos, "tx ssh=");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.ssh_connects);
    telem_buf_puts(buf, cap, &pos, "c/");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.ssh_commands);
    telem_buf_puts(buf, cap, &pos, "cmd audio=");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.audio_periods);
    telem_buf_puts(buf, cap, &pos, "p/");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.audio_underruns);
    telem_buf_puts(buf, cap, &pos, "u logs=");
    telem_buf_put_u32(buf, cap, &pos, (u32)klog_stored);
    telem_buf_puts(buf, cap, &pos, "/");
    telem_buf_put_u32(buf, cap, &pos, (u32)KLOG_CAP);
    telem_buf_puts(buf, cap, &pos, " (");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.warns_total);
    telem_buf_puts(buf, cap, &pos, "w/");
    telem_buf_put_u32(buf, cap, &pos, vibe_telem.errors_total);
    telem_buf_puts(buf, cap, &pos, "e)\n");

    return pos;
}

/* ------------------------------------------------------------------------- */
/* Self-Test Helper (non-destructive to live telemetry counters)             */
/* ------------------------------------------------------------------------- */

static int telem_selftest(int verbose)
{
    int passed = 0;
    const int total = 6;
    char line[144];

    /* 1. Entry layout & BSS budget */
    {
        int ok = (sizeof(struct KlogEntry) == 96u) &&
                 (sizeof(klog_ring) + sizeof(vibe_telem) + 64u <= 12288u);
        if (ok) passed++;
        if (verbose) {
            int p = 0;
            line[0] = 0;
            telem_buf_puts(line, (int)sizeof(line), &p, ok ? "[PASS] " : "[FAIL] ");
            telem_buf_puts(line, (int)sizeof(line), &p, "BSS & layout: KlogEntry=");
            telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)sizeof(struct KlogEntry));
            telem_buf_puts(line, (int)sizeof(line), &p, "B, ring+telem=");
            telem_buf_put_u32(line, (int)sizeof(line), &p,
                              (u32)(sizeof(klog_ring) + sizeof(vibe_telem)));
            telem_buf_puts(line, (int)sizeof(line), &p, "B <= 12288B");
            term_println(line);
        }
    }

    /* 2. Severity & tag name round-trip */
    {
        int ok = 1;
        for (int l = 0; l < KLOG_LEVEL_COUNT; l++) {
            if (klog_parse_level(klog_level_name(l)) != l) ok = 0;
        }
        for (int t = 0; t < KLOG_TAG_COUNT; t++) {
            if (klog_parse_tag(klog_tag_name(t)) != t) ok = 0;
        }
        if (klog_parse_level("bogus") != -1 || klog_parse_tag("bogus") != -1) ok = 0;
        if (ok) passed++;
        if (verbose) {
            term_println(ok ? "[PASS] Levels (5) & subsystem tags (11) round-trip"
                            : "[FAIL] Levels/tags round-trip failed");
        }
    }

    /* 3. Ring emit, retrieval & metadata */
    {
        u32 expect_seq = klog_seq + 1u;
        klog_emit_u32(KLOG_DEBUG, KLOG_BOOT, "selftest_ok=", expect_seq);
        struct KlogEntry latest;
        int ok = (klog_count() > 0) &&
                 klog_get(klog_count() - 1, &latest) &&
                 (latest.seq == expect_seq) &&
                 (latest.level == KLOG_DEBUG) &&
                 (latest.tag == KLOG_BOOT) &&
                 telem_str_contains(latest.msg, "selftest_ok=");
        if (ok) passed++;
        if (verbose) {
            term_println(ok ? "[PASS] Ring emit & retrieval verified"
                            : "[FAIL] Ring emit & retrieval failed");
        }
    }

    /* 4. /proc/klog formatting & truncation safety */
    {
        char tiny[16];
        char norm[256];
        int n_tiny = klog_format_proc(tiny, (int)sizeof(tiny), KLOG_TRACE, KLOG_BOOT);
        int n_norm = klog_format_proc(norm, (int)sizeof(norm), KLOG_TRACE, KLOG_BOOT);
        int ok = (n_tiny > 0 && n_tiny < (int)sizeof(tiny) && tiny[n_tiny] == 0) &&
                 (n_norm > 0 && n_norm < (int)sizeof(norm) && norm[n_norm] == 0) &&
                 telem_str_contains(norm, "[DEBUG][BOOT] selftest_ok=") &&
                 (klog_format_proc(NULL, 16, KLOG_TRACE, -1) == 0) &&
                 (klog_format_proc(tiny, 0, KLOG_TRACE, -1) == 0);
        if (ok) passed++;
        if (verbose) {
            term_println(ok ? "[PASS] /proc/klog formatting & truncation bounds"
                            : "[FAIL] /proc/klog formatting/truncation failed");
        }
    }

    /* 5. /proc/telemetry formatting & truncation safety */
    {
        char tiny[24];
        char full[1536];
        int n_tiny = telem_format_proc(tiny, (int)sizeof(tiny));
        int n_full = telem_format_proc(full, (int)sizeof(full));
        int ok = (n_tiny > 0 && n_tiny < (int)sizeof(tiny) && tiny[n_tiny] == 0) &&
                 (n_full > 0 && n_full < (int)sizeof(full) && full[n_full] == 0) &&
                 telem_str_contains(full, "frames_total=") &&
                 telem_str_contains(full, "ssh_commands=") &&
                 telem_str_contains(full, "# Summary:") &&
                 (telem_format_proc(NULL, 32) == 0);
        if (ok) passed++;
        if (verbose) {
            term_println(ok ? "[PASS] /proc/telemetry formatting & truncation bounds"
                            : "[FAIL] /proc/telemetry formatting/truncation failed");
        }
    }

    /* 6. Telemetry frame min/max/slow math (isolated from live counters) */
    {
        struct VibeTelemetry saved = vibe_telem;
        telem_reset();
        telem_frame(12u);
        telem_frame(4u);
        telem_frame(25u);
        int ok = (vibe_telem.frames_total == 3u) &&
                 (vibe_telem.last_frame_ms == 25u) &&
                 (vibe_telem.min_frame_ms == 4u) &&
                 (vibe_telem.max_frame_ms == 25u) &&
                 (vibe_telem.frames_slow >= 1u);
        vibe_telem = saved;
        if (ok) passed++;
        if (verbose) {
            term_println(ok ? "[PASS] Telemetry frame min/max/slow accounting"
                            : "[FAIL] Telemetry frame accounting failed");
        }
    }

    if (verbose) {
        int p = 0;
        line[0] = 0;
        telem_buf_puts(line, (int)sizeof(line), &p, "DEBUG SELFTEST: ");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)passed);
        telem_buf_puts(line, (int)sizeof(line), &p, "/");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)total);
        telem_buf_puts(line, (int)sizeof(line), &p,
                       passed == total ? " PASS" : " FAIL");
        term_println(line);
    }
    return passed == total ? 1 : 0;
}

/* ------------------------------------------------------------------------- */
/* Interactive Shell Command: log                                            */
/* ------------------------------------------------------------------------- */

static void klog_print_filtered(int min_level, int tag_filter, int tail_limit)
{
    int total = klog_count();
    int matched = 0;
    char line[144];

    if (tail_limit > 0) {
        int start = total > tail_limit ? total - tail_limit : 0;
        for (int i = start; i < total; i++) {
            struct KlogEntry e;
            if (!klog_get(i, &e)) continue;
            klog_format_entry(&e, line, (int)sizeof(line));
            term_println(line);
            matched++;
        }
    } else {
        for (int i = 0; i < total; i++) {
            struct KlogEntry e;
            if (!klog_get(i, &e)) continue;
            if (e.level < min_level) continue;
            if (tag_filter >= 0 && e.tag != tag_filter) continue;
            klog_format_entry(&e, line, (int)sizeof(line));
            term_println(line);
            matched++;
        }
    }

    int p = 0;
    line[0] = 0;
    if (matched == 0) {
        telem_buf_puts(line, (int)sizeof(line), &p, "No matching log entries (stored ");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)total);
        telem_buf_puts(line, (int)sizeof(line), &p, "/");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)KLOG_CAP);
        telem_buf_puts(line, (int)sizeof(line), &p, ").");
    } else {
        telem_buf_puts(line, (int)sizeof(line), &p, "-- ");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)matched);
        telem_buf_puts(line, (int)sizeof(line), &p, matched == 1 ? " entry (stored " : " entries (stored ");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)total);
        telem_buf_puts(line, (int)sizeof(line), &p, "/");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)KLOG_CAP);
        telem_buf_puts(line, (int)sizeof(line), &p, ", serial>=");
        telem_buf_puts(line, (int)sizeof(line), &p, klog_level_name(klog_serial_level));
        telem_buf_puts(line, (int)sizeof(line), &p, ") --");
    }
    term_println(line);
}

static void klog_print_valid_tags(void)
{
    char line[128];
    int p = 0;
    line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "Valid tags:");
    for (int i = 0; i < KLOG_TAG_COUNT; i++) {
        telem_buf_putc(line, (int)sizeof(line), &p, ' ');
        telem_buf_puts(line, (int)sizeof(line), &p, klog_tag_names[i]);
    }
    term_println(line);
}

static void klog_shell_cmd(int argc, char **argv)
{
    if (argc <= 1) {
        klog_print_filtered(KLOG_INFO, -1, 0);
        return;
    }

    const char *sub = argv[1];
    if (str_eq_ci(sub, "all") && argc == 2) {
        klog_print_filtered(KLOG_TRACE, -1, 0);
        return;
    }
    if (str_eq_ci(sub, "trace") && argc == 2) {
        klog_print_filtered(KLOG_TRACE, -1, 0);
        return;
    }
    if (str_eq_ci(sub, "debug") && argc == 2) {
        klog_print_filtered(KLOG_DEBUG, -1, 0);
        return;
    }
    if (str_eq_ci(sub, "info") && argc == 2) {
        klog_print_filtered(KLOG_INFO, -1, 0);
        return;
    }
    if ((str_eq_ci(sub, "warn") || str_eq_ci(sub, "warning")) && argc == 2) {
        klog_print_filtered(KLOG_WARN, -1, 0);
        return;
    }
    if ((str_eq_ci(sub, "error") || str_eq_ci(sub, "err")) && argc == 2) {
        klog_print_filtered(KLOG_ERROR, -1, 0);
        return;
    }
    if (str_eq_ci(sub, "tail")) {
        u32 n = 16u;
        if (argc == 3) {
            if (!telem_parse_u32(argv[2], &n) || n == 0u) {
                term_println("Usage: log tail [N]  (N must be a positive integer)");
                return;
            }
            if (n > (u32)KLOG_CAP) n = (u32)KLOG_CAP;
        } else if (argc > 3) {
            term_println("Usage: log tail [N]");
            return;
        }
        klog_print_filtered(KLOG_TRACE, -1, (int)n);
        return;
    }
    if (str_eq_ci(sub, "tag")) {
        if (argc != 3) {
            term_println("Usage: log tag <NAME>");
            klog_print_valid_tags();
            return;
        }
        int tag = klog_parse_tag(argv[2]);
        if (tag < 0) {
            term_print("Unknown log tag: ");
            term_println(argv[2]);
            klog_print_valid_tags();
            return;
        }
        klog_print_filtered(KLOG_TRACE, tag, 0);
        return;
    }
    if (str_eq_ci(sub, "clear") && argc == 2) {
        klog_clear();
        term_println("Kernel log cleared.");
        return;
    }
    if (str_eq_ci(sub, "save")) {
        if (argc > 3) {
            term_println("Usage: log save [PATH]");
            return;
        }
        const char *path = (argc == 3 && argv[2] && argv[2][0])
                               ? argv[2]
                               : "/home/user/klog.txt";
#if defined(FS_FILE_MAX) && !defined(TELEMETRY_HOST_TEST)
        char *buf = (char *)file_buf;
        int buf_cap = FS_FILE_MAX < 10240 ? FS_FILE_MAX : 10240;
#else
        static char buf[10240];
        int buf_cap = (int)sizeof(buf);
#endif
        int len = klog_format_proc(buf, buf_cap, KLOG_TRACE, -1);
        char msg[144];
        int p = 0;
        msg[0] = 0;
        if (fs_write_file(path, (const u8 *)buf, (u32)len)) {
            telem_buf_puts(msg, (int)sizeof(msg), &p, "Log saved to ");
            telem_buf_puts(msg, (int)sizeof(msg), &p, path);
            telem_buf_puts(msg, (int)sizeof(msg), &p, " (");
            telem_buf_put_u32(msg, (int)sizeof(msg), &p, (u32)len);
            telem_buf_puts(msg, (int)sizeof(msg), &p, " bytes)");
        } else {
            telem_buf_puts(msg, (int)sizeof(msg), &p, "Failed to save log to ");
            telem_buf_puts(msg, (int)sizeof(msg), &p, path);
        }
        term_println(msg);
        return;
    }

    term_println("Usage: log [all|trace|debug|info|warn|error|tail [N]|tag <NAME>|clear|save [PATH]]");
}

/* ------------------------------------------------------------------------- */
/* Interactive Shell Command: telemetry                                      */
/* ------------------------------------------------------------------------- */

static void telemetry_shell_cmd(int argc, char **argv)
{
    if (argc >= 2 && str_eq_ci(argv[1], "reset")) {
        if (argc != 2) {
            term_println("Usage: telemetry [reset|save [PATH]]");
            return;
        }
        telem_reset();
        term_println("Telemetry counters reset.");
        return;
    }

    if (argc >= 2 && str_eq_ci(argv[1], "save")) {
        if (argc > 3) {
            term_println("Usage: telemetry save [PATH]");
            return;
        }
        const char *path = (argc == 3 && argv[2] && argv[2][0])
                               ? argv[2]
                               : "/home/user/telemetry.txt";
#if defined(FS_FILE_MAX) && !defined(TELEMETRY_HOST_TEST)
        char *buf = (char *)file_buf;
        int buf_cap = 4096;
#else
        static char buf[4096];
        int buf_cap = (int)sizeof(buf);
#endif
        int len = telem_format_proc(buf, buf_cap);
        char msg[144];
        int p = 0;
        msg[0] = 0;
        if (fs_write_file(path, (const u8 *)buf, (u32)len)) {
            telem_buf_puts(msg, (int)sizeof(msg), &p, "Telemetry saved to ");
            telem_buf_puts(msg, (int)sizeof(msg), &p, path);
            telem_buf_puts(msg, (int)sizeof(msg), &p, " (");
            telem_buf_put_u32(msg, (int)sizeof(msg), &p, (u32)len);
            telem_buf_puts(msg, (int)sizeof(msg), &p, " bytes)");
        } else {
            telem_buf_puts(msg, (int)sizeof(msg), &p, "Failed to save telemetry to ");
            telem_buf_puts(msg, (int)sizeof(msg), &p, path);
        }
        term_println(msg);
        return;
    }

    if (argc > 1) {
        term_println("Usage: telemetry [reset|save [PATH]]");
        return;
    }

    char line[160];
    int p;
    u32 now = platform_ticks_ms();
    u32 since_reset = now - vibe_telem.reset_ms;

    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "=== VibeOS Live Telemetry (uptime ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, now);
    telem_buf_puts(line, (int)sizeof(line), &p, "ms, window ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, since_reset);
    telem_buf_puts(line, (int)sizeof(line), &p, "ms) ===");
    term_println(line);

    /* Group 1: Frame / GPU */
    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "Frame/GPU:        frames=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.frames_total);
    telem_buf_puts(line, (int)sizeof(line), &p, " slow=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.frames_slow);
    telem_buf_puts(line, (int)sizeof(line), &p, " last=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.last_frame_ms);
    telem_buf_puts(line, (int)sizeof(line), &p, "ms min=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.min_frame_ms);
    telem_buf_puts(line, (int)sizeof(line), &p, "ms max=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.max_frame_ms);
    telem_buf_puts(line, (int)sizeof(line), &p, "ms avg=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, telem_avg_frame_ms());
    telem_buf_puts(line, (int)sizeof(line), &p, "ms (kern=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, frame_count);
    telem_buf_puts(line, (int)sizeof(line), &p, "/slow=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, slow_frames);
    telem_buf_puts(line, (int)sizeof(line), &p, "/last=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, frame_time_ms);
    telem_buf_puts(line, (int)sizeof(line), &p, "ms)");
    term_println(line);

    /* Group 2: ELF64 / Syscalls */
    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "ELF64/Syscalls:   launches=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.x64_launches);
    telem_buf_puts(line, (int)sizeof(line), &p, " faults=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.x64_faults);
    telem_buf_puts(line, (int)sizeof(line), &p, " syscalls=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.syscalls_total);
    telem_buf_puts(line, (int)sizeof(line), &p, " errors=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.syscall_errors);
    telem_buf_puts(line, (int)sizeof(line), &p, " blits=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.canvas_blits);
    telem_buf_puts(line, (int)sizeof(line), &p, " ui_frames=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.ui_frames);
    term_println(line);

    /* Group 3: Storage / FS */
    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "Storage/FS:       reads=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.fs_reads);
    telem_buf_puts(line, (int)sizeof(line), &p, " writes=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.fs_writes);
    telem_buf_puts(line, (int)sizeof(line), &p, " errors=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.fs_errors);
    term_println(line);

    /* Group 4: Net / SSH */
    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "Net/SSH:          rx=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.net_rx_packets);
    telem_buf_puts(line, (int)sizeof(line), &p, " tx=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.net_tx_packets);
    telem_buf_puts(line, (int)sizeof(line), &p, " http=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.http_requests);
    telem_buf_puts(line, (int)sizeof(line), &p, " ssh_conn=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.ssh_connects);
    telem_buf_puts(line, (int)sizeof(line), &p, " auth=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.ssh_auth_ok);
    telem_buf_puts(line, (int)sizeof(line), &p, "ok/");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.ssh_auth_fail);
    telem_buf_puts(line, (int)sizeof(line), &p, "fail cmd=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.ssh_commands);
    term_println(line);

    /* Group 5: Audio / Mixer */
    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "Audio/Mixer:      periods=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.audio_periods);
    telem_buf_puts(line, (int)sizeof(line), &p, " underruns=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.audio_underruns);
    telem_buf_puts(line, (int)sizeof(line), &p, " tracks=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.audio_tracks_started);
    term_println(line);

    /* Group 6: UI / Themes / Events */
    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "UI/Themes/Events: themes=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.theme_switches);
    telem_buf_puts(line, (int)sizeof(line), &p, " fonts=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.font_switches);
    telem_buf_puts(line, (int)sizeof(line), &p, " clicks=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.wm_clicks);
    telem_buf_puts(line, (int)sizeof(line), &p, " keys=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.wm_keys);
    telem_buf_puts(line, (int)sizeof(line), &p, " notify=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.notify_posted);
    telem_buf_puts(line, (int)sizeof(line), &p, " warns=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.warns_total);
    telem_buf_puts(line, (int)sizeof(line), &p, " errs=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.errors_total);
    term_println(line);
}

/* ------------------------------------------------------------------------- */
/* Interactive Shell Command: debug                                          */
/* ------------------------------------------------------------------------- */

static const char *debug_app_name(u8 app)
{
    switch (app) {
    case APP_TERMINAL: return "TERM";
    case APP_FILES:    return "FILES";
    case APP_EDITOR:   return "EDIT";
    case APP_SETTINGS: return "SET";
    case APP_SYSTEM:   return "SYS";
    case APP_ABOUT:    return "ABOUT";
    case APP_BROWSER:  return "WEB";
    case APP_DOOM:     return "DOOM";
    default:           return "APP";
    }
}

static void debug_print_x64_slots(void)
{
    char line[144];
    int p = 0;
    line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "ELF64 Slots: ");
    if (!native_ready) {
        telem_buf_puts(line, (int)sizeof(line), &p, "unavailable");
        term_println(line);
        return;
    }
    int max_slots = native_web_slot ? 2 : 1;
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)max_slots);
    telem_buf_puts(line, (int)sizeof(line), &p, " ready");
    term_println(line);

    u32 now = platform_ticks_ms();
    for (int s = 0; s < max_slots; s++) {
        p = 0; line[0] = 0;
        telem_buf_puts(line, (int)sizeof(line), &p, "  slot[");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)s);
        telem_buf_puts(line, (int)sizeof(line), &p, "] ");
        if (processes[s].services) {
            telem_buf_puts(line, (int)sizeof(line), &p,
                           processes[s].sleeping ? "SLEEP " : "RUN   ");
            telem_buf_puts(line, (int)sizeof(line), &p,
                           processes[s].name[0] ? processes[s].name : "(unnamed)");
            telem_buf_puts(line, (int)sizeof(line), &p, " ticks=");
            telem_buf_put_u32(line, (int)sizeof(line), &p, processes[s].ticks);
            telem_buf_puts(line, (int)sizeof(line), &p, " calls=");
            telem_buf_put_u32(line, (int)sizeof(line), &p, processes[s].calls);
            telem_buf_puts(line, (int)sizeof(line), &p, " age=");
            telem_buf_put_u32(line, (int)sizeof(line), &p, now - processes[s].started);
            telem_buf_puts(line, (int)sizeof(line), &p, "ms");
        } else {
            telem_buf_puts(line, (int)sizeof(line), &p, "IDLE  arena=");
            u32 base = X64_ARENA + (u32)s * X64_SLOT_STRIDE;
            telem_buf_put_hex32(line, (int)sizeof(line), &p, base);
            telem_buf_puts(line, (int)sizeof(line), &p, "..");
            telem_buf_put_hex32(line, (int)sizeof(line), &p, base + (X64_END - X64_ARENA));
        }
        term_println(line);
    }
}

static void debug_print_audio_bus(void)
{
    char line[160];
    int p = 0;
    line[0] = 0;
    u32 active_sfx = 0;
    for (int ch = 0; ch < AUDIO_CHANNELS; ch++) {
        if (audio_sample_active(ch)) active_sfx++;
    }
    const char *out = audio_output();
    telem_buf_puts(line, (int)sizeof(line), &p, "Audio Bus:   ");
    telem_buf_puts(line, (int)sizeof(line), &p, audio_available() ? "ONLINE" : "OFFLINE");
    telem_buf_puts(line, (int)sizeof(line), &p, " (");
    telem_buf_puts(line, (int)sizeof(line), &p, (out && out[0]) ? out : "none");
    telem_buf_puts(line, (int)sizeof(line), &p, ") vol=");
    telem_buf_put_i32(line, (int)sizeof(line), &p, audio_volume());
    telem_buf_puts(line, (int)sizeof(line), &p, "%");
    if (audio_muted()) telem_buf_puts(line, (int)sizeof(line), &p, " MUTED");
    telem_buf_puts(line, (int)sizeof(line), &p, " wav=");
    telem_buf_puts(line, (int)sizeof(line), &p, audio_wav_active() ? "on" : "off");
    telem_buf_puts(line, (int)sizeof(line), &p, " midi=");
    telem_buf_puts(line, (int)sizeof(line), &p, desktop_midi_active() ? "on" : "off");
    telem_buf_puts(line, (int)sizeof(line), &p, " sfx=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, active_sfx);
    telem_buf_puts(line, (int)sizeof(line), &p, "/");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)AUDIO_CHANNELS);
    term_println(line);
}

static void debug_print_mem_row(const char *label, u32 start, u32 end, int ok,
                                const char *note)
{
    char line[144];
    int p = 0;
    line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "  ");
    telem_buf_put_hex32(line, (int)sizeof(line), &p, start);
    telem_buf_puts(line, (int)sizeof(line), &p, "..");
    telem_buf_put_hex32(line, (int)sizeof(line), &p, end);
    telem_buf_puts(line, (int)sizeof(line), &p, ok ? " [OK] " : " [--] ");
    telem_buf_puts(line, (int)sizeof(line), &p, label);
    if (note && *note) {
        telem_buf_puts(line, (int)sizeof(line), &p, " (");
        telem_buf_puts(line, (int)sizeof(line), &p, note);
        telem_buf_puts(line, (int)sizeof(line), &p, ")");
    }
    term_println(line);
}

static __attribute__((noinline)) void debug_cmd_status(void)
{
    char line[160];
    int p = 0;
    line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "=== VibeOS Kernel Debugger Status (uptime ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, platform_ticks_ms());
    telem_buf_puts(line, (int)sizeof(line), &p, "ms) ===");
    term_println(line);

    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "Logger:      serial>=");
    telem_buf_puts(line, (int)sizeof(line), &p, klog_level_name(klog_serial_level));
    telem_buf_puts(line, (int)sizeof(line), &p, " ring=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)klog_count());
    telem_buf_puts(line, (int)sizeof(line), &p, "/");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)KLOG_CAP);
    telem_buf_puts(line, (int)sizeof(line), &p, " seq=#");
    telem_buf_put_u32(line, (int)sizeof(line), &p, klog_seq);
    telem_buf_puts(line, (int)sizeof(line), &p, " dmesg=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)dmesg_count());
    telem_buf_puts(line, (int)sizeof(line), &p, "/");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)DMESG_MAX);
    telem_buf_puts(line, (int)sizeof(line), &p, " warns=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.warns_total);
    telem_buf_puts(line, (int)sizeof(line), &p, " errs=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, vibe_telem.errors_total);
    term_println(line);

    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "Trace Tags:  ");
    if (klog_trace_mask == 0u) {
        telem_buf_puts(line, (int)sizeof(line), &p, "none");
    } else {
        int first = 1;
        for (int i = 0; i < KLOG_TAG_COUNT; i++) {
            if (klog_trace_enabled(i)) {
                if (!first) telem_buf_putc(line, (int)sizeof(line), &p, ' ');
                telem_buf_puts(line, (int)sizeof(line), &p, klog_tag_names[i]);
                first = 0;
            }
        }
    }
    term_println(line);

    /* Window summary */
    u32 w_used = 0, w_open = 0, w_min = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (!windows[i].used) continue;
        w_used++;
        if (!windows[i].closed) {
            w_open++;
            if (windows[i].minimized) w_min++;
        }
    }
    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "Windows:     open=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, w_open);
    telem_buf_puts(line, (int)sizeof(line), &p, "/");
    telem_buf_put_u32(line, (int)sizeof(line), &p, w_used);
    telem_buf_puts(line, (int)sizeof(line), &p, " min=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, w_min);
    telem_buf_puts(line, (int)sizeof(line), &p, " desk=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)(current_workspace + 1));
    telem_buf_puts(line, (int)sizeof(line), &p, " active=");
    if (active_window >= 0 && active_window < MAX_WINDOWS && windows[active_window].used) {
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)active_window);
        telem_buf_puts(line, (int)sizeof(line), &p, "(");
        telem_buf_puts(line, (int)sizeof(line), &p, windows[active_window].title);
        telem_buf_puts(line, (int)sizeof(line), &p, ")");
    } else {
        telem_buf_puts(line, (int)sizeof(line), &p, "none");
    }
    term_println(line);

    debug_print_x64_slots();
    debug_print_audio_bus();
}

static __attribute__((noinline)) void debug_cmd_mem(void)
{
    char line[144];
    int p = 0;
    line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "=== Kernel Physical Memory Map (E820 ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, memory_bytes / 1048576u);
    telem_buf_puts(line, (int)sizeof(line), &p, " MiB / ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, memory_bytes / 1024u);
    telem_buf_puts(line, (int)sizeof(line), &p, " KiB) ===");
    term_println(line);

    debug_print_mem_row("Kernel Image+BSS", 0x00100000u, BACKBUFFER_ADDR, 1, "7 MiB ceiling");
    debug_print_mem_row("Backbuffer", BACKBUFFER_ADDR, SHADOWBUFFER_ADDR, 1, "8 MiB");
    debug_print_mem_row("Shadowbuffer", SHADOWBUFFER_ADDR, DOOM_HEAP_START, 1, "16 MiB");
    debug_print_mem_row("DOOM Heap", DOOM_HEAP_START, DOOM_HEAP_START + DOOM_HEAP_SIZE,
                        doom_memory_ready, "64 MiB");
    debug_print_mem_row("Picture Cache", 0x06000000u, 0x06800000u,
                        memory_usable(0x06000000u, 0x06800000u), "8 MiB");
    debug_print_mem_row("Wallpaper Arena", 0x06800000u, 0x07000000u,
                        memory_usable(0x06800000u, 0x07000000u), "8 MiB");
    debug_print_mem_row("GPU Staging", 0x07000000u, 0x07800000u,
                        gpu_staging_ready, "8 MiB");
    debug_print_mem_row("Canvas Pages", 0x07C00000u, 0x07E00000u,
                        memory_usable(0x07C00000u, 0x07E00000u), "2 MiB");
    debug_print_mem_row("Launch Buffer", LAUNCH_BASE, LAUNCH_BASE + LAUNCH_CAPACITY,
                        memory_usable(LAUNCH_BASE, LAUNCH_BASE + LAUNCH_CAPACITY), "64 KiB");
    debug_print_mem_row("ELF64 Slot 0", X64_ARENA, X64_END, native_ready, "64 MiB");
    debug_print_mem_row("ELF64 Slot 1", X64_ARENA + X64_SLOT_STRIDE,
                        X64_END + X64_SLOT_STRIDE, native_web_slot, "64 MiB");

    u32 fs_nodes = 0, fs_files = 0, fs_dirs = 0, fs_bytes = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used) continue;
        fs_nodes++;
        if (fs_is_file(i)) {
            fs_files++;
            fs_bytes += fs_dir[i].size;
        } else if (fs_is_dir(i)) {
            fs_dirs++;
        }
    }
    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "VibeFS Nodes: ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, fs_nodes);
    telem_buf_puts(line, (int)sizeof(line), &p, "/");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)(FS_MAX_NODES - 1));
    telem_buf_puts(line, (int)sizeof(line), &p, " (");
    telem_buf_put_u32(line, (int)sizeof(line), &p, fs_files);
    telem_buf_puts(line, (int)sizeof(line), &p, " files, ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, fs_dirs);
    telem_buf_puts(line, (int)sizeof(line), &p, " dirs, ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, fs_bytes);
    telem_buf_puts(line, (int)sizeof(line), &p, " B)");
    term_println(line);
}

static __attribute__((noinline)) void debug_cmd_windows(void)
{
    char line[160];
    int p = 0;
    line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "=== Window Table (desk=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)(current_workspace + 1));
    telem_buf_puts(line, (int)sizeof(line), &p, ", active=");
    telem_buf_put_i32(line, (int)sizeof(line), &p, active_window);
    telem_buf_puts(line, (int)sizeof(line), &p, ", slots=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)MAX_WINDOWS);
    telem_buf_puts(line, (int)sizeof(line), &p, ") ===");
    term_println(line);

    int shown = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        const struct Window *w = &windows[i];
        if (!w->used) continue;
        shown++;
        p = 0; line[0] = 0;
        telem_buf_puts(line, (int)sizeof(line), &p, "  [");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)i);
        telem_buf_puts(line, (int)sizeof(line), &p, i == active_window ? "]* " : "]  ");
        telem_buf_puts(line, (int)sizeof(line), &p, debug_app_name(w->app));
        telem_buf_puts(line, (int)sizeof(line), &p, " ");
        if (w->closed) telem_buf_puts(line, (int)sizeof(line), &p, "CLOSED");
        else if (w->minimized) telem_buf_puts(line, (int)sizeof(line), &p, "MIN   ");
        else if (w->maximized) telem_buf_puts(line, (int)sizeof(line), &p, "MAX   ");
        else telem_buf_puts(line, (int)sizeof(line), &p, "OPEN  ");
        telem_buf_puts(line, (int)sizeof(line), &p, " W");
        telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)(w->workspace + 1));
        telem_buf_puts(line, (int)sizeof(line), &p, " z=");
        telem_buf_put_i32(line, (int)sizeof(line), &p, w->z);
        telem_buf_puts(line, (int)sizeof(line), &p, " ");
        telem_buf_put_i32(line, (int)sizeof(line), &p, w->x);
        telem_buf_putc(line, (int)sizeof(line), &p, ',');
        telem_buf_put_i32(line, (int)sizeof(line), &p, w->y);
        telem_buf_putc(line, (int)sizeof(line), &p, ' ');
        telem_buf_put_i32(line, (int)sizeof(line), &p, w->w);
        telem_buf_putc(line, (int)sizeof(line), &p, 'x');
        telem_buf_put_i32(line, (int)sizeof(line), &p, w->h);
        telem_buf_puts(line, (int)sizeof(line), &p, " \"");
        telem_buf_puts(line, (int)sizeof(line), &p, w->title);
        telem_buf_putc(line, (int)sizeof(line), &p, '"');
        term_println(line);
    }
    if (!shown) {
        term_println("  (no allocated window slots)");
    }
}

static __attribute__((noinline)) void debug_cmd_heap(void)
{
    char line[160];
    int p = 0;
    u32 doom_used = doom_heap_used();
    u32 doom_kib = doom_used / 1024u;
    u32 doom_total_kib = DOOM_HEAP_SIZE / 1024u;
    u32 doom_pct = doom_total_kib ? (doom_kib * 100u / doom_total_kib) : 0u;

    term_println("=== Kernel Heaps, Tasks & Subsystem Buffers ===");

    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "DOOM Heap:   ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, doom_kib);
    telem_buf_puts(line, (int)sizeof(line), &p, " / ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, doom_total_kib);
    telem_buf_puts(line, (int)sizeof(line), &p, " KiB (");
    telem_buf_put_u32(line, (int)sizeof(line), &p, doom_pct);
    telem_buf_puts(line, (int)sizeof(line), &p, "%) ready=");
    telem_buf_puts(line, (int)sizeof(line), &p, doom_memory_ready ? "yes" : "no");
    term_println(line);

    p = 0; line[0] = 0;
    telem_buf_puts(line, (int)sizeof(line), &p, "Logger BSS:  klog_ring=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)sizeof(klog_ring));
    telem_buf_puts(line, (int)sizeof(line), &p, "B telem=");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)sizeof(vibe_telem));
    telem_buf_puts(line, (int)sizeof(line), &p, "B (used ");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)klog_count());
    telem_buf_puts(line, (int)sizeof(line), &p, "/");
    telem_buf_put_u32(line, (int)sizeof(line), &p, (u32)KLOG_CAP);
    telem_buf_puts(line, (int)sizeof(line), &p, " slots)");
    term_println(line);

    debug_print_x64_slots();
    debug_print_audio_bus();
}

static void debug_shell_cmd(int argc, char **argv)
{
    if (argc <= 1 || (argc == 2 && str_eq_ci(argv[1], "status"))) {
        debug_cmd_status();
        return;
    }

    const char *sub = argv[1];

    if (str_eq_ci(sub, "level")) {
        char line[96];
        int p = 0;
        line[0] = 0;
        if (argc == 2) {
            telem_buf_puts(line, (int)sizeof(line), &p, "Serial log level: ");
            telem_buf_puts(line, (int)sizeof(line), &p, klog_level_name(klog_serial_level));
            term_println(line);
            return;
        }
        if (argc != 3) {
            term_println("Usage: debug level <trace|debug|info|warn|error>");
            return;
        }
        int lvl = klog_parse_level(argv[2]);
        if (lvl < 0) {
            term_println("Invalid level. Expected: trace, debug, info, warn, error");
            return;
        }
        klog_set_serial_level(lvl);
        telem_buf_puts(line, (int)sizeof(line), &p, "Serial log level set to ");
        telem_buf_puts(line, (int)sizeof(line), &p, klog_level_name(klog_serial_level));
        term_println(line);
        return;
    }

    if (str_eq_ci(sub, "verbose")) {
        if (argc == 2) {
            term_println(klog_serial_level <= KLOG_DEBUG
                             ? "Verbose logging: ON"
                             : "Verbose logging: OFF");
            return;
        }
        if (argc == 3 && str_eq_ci(argv[2], "on")) {
            klog_set_serial_level(KLOG_DEBUG);
            term_println("Verbose logging ON (serial>=DEBUG).");
            return;
        }
        if (argc == 3 && str_eq_ci(argv[2], "trace")) {
            klog_set_serial_level(KLOG_TRACE);
            term_println("Verbose logging TRACE (serial>=TRACE).");
            return;
        }
        if (argc == 3 && str_eq_ci(argv[2], "off")) {
            klog_set_serial_level(KLOG_INFO);
            term_println("Verbose logging OFF (serial>=INFO).");
            return;
        }
        term_println("Usage: debug verbose <on|off|trace>");
        return;
    }

    if (str_eq_ci(sub, "trace")) {
        if (argc == 2) {
            char line[160];
            int p = 0;
            line[0] = 0;
            telem_buf_puts(line, (int)sizeof(line), &p, "Subsystem traces:");
            for (int i = 0; i < KLOG_TAG_COUNT; i++) {
                telem_buf_putc(line, (int)sizeof(line), &p, ' ');
                telem_buf_puts(line, (int)sizeof(line), &p, klog_tag_names[i]);
                telem_buf_puts(line, (int)sizeof(line), &p,
                               klog_trace_enabled(i) ? "=ON" : "=off");
            }
            term_println(line);
            return;
        }
        if (argc != 4) {
            term_println("Usage: debug trace <tag|all> <on|off>");
            klog_print_valid_tags();
            return;
        }
        int enable;
        if (str_eq_ci(argv[3], "on") || str_eq_ci(argv[3], "1")) enable = 1;
        else if (str_eq_ci(argv[3], "off") || str_eq_ci(argv[3], "0")) enable = 0;
        else {
            term_println("Usage: debug trace <tag|all> <on|off>");
            return;
        }
        if (str_eq_ci(argv[2], "all")) {
            klog_set_trace(-1, enable);
            term_println(enable ? "Tracing enabled for ALL subsystems."
                                : "Tracing disabled for ALL subsystems.");
            return;
        }
        int tag = klog_parse_tag(argv[2]);
        if (tag < 0) {
            term_print("Unknown trace tag: ");
            term_println(argv[2]);
            klog_print_valid_tags();
            return;
        }
        klog_set_trace(tag, enable);
        char line[96];
        int p = 0;
        line[0] = 0;
        telem_buf_puts(line, (int)sizeof(line), &p, "Trace ");
        telem_buf_puts(line, (int)sizeof(line), &p, klog_tag_name(tag));
        telem_buf_puts(line, (int)sizeof(line), &p, enable ? ": ON" : ": OFF");
        term_println(line);
        return;
    }

    if (str_eq_ci(sub, "mem") && argc == 2) {
        debug_cmd_mem();
        return;
    }
    if (str_eq_ci(sub, "windows") && argc == 2) {
        debug_cmd_windows();
        return;
    }
    if (str_eq_ci(sub, "heap") && argc == 2) {
        debug_cmd_heap();
        return;
    }
    if (str_eq_ci(sub, "selftest") && argc == 2) {
        telem_selftest(1);
        return;
    }

    term_println("Usage: debug [status|level <trace|debug|info|warn|error>|verbose <on|off|trace>|trace [tag|all] [on|off]|mem|windows|heap|selftest]");
}
