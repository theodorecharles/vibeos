/* Host C unit test suite for VibeOS Structured Kernel Logging,
 * Live Subsystem Telemetry & Interactive Debugger (kernel/telemetry.inc).
 *
 * Covers:
 *   - Struct layout, BSS budget (<= 12 KiB), level/tag name round-tripping
 *   - 96-entry circular ring wraparound (>200 entries), monotonic seq, clear
 *   - Message sanitization, empty/NULL handling, truncation, klog_emit_u32
 *   - Live serial filter level, per-subsystem trace bitmask, recursion guard
 *   - All 31 telemetry counters, telem_frame min/max/avg/slow @ 60 & 120 Hz
 *   - /proc/klog & /proc/telemetry formatting and canary-checked truncation
 *   - Interactive shell commands: log, telemetry, debug (all subcommands + errors)
 *
 * Build & run:
 *   gcc -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
 *       tests/test-telemetry.c -o build/antigravity/test-telemetry
 *   ./build/antigravity/test-telemetry
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;

#define MAX_WINDOWS       8
#define APP_TERMINAL      1
#define APP_FILES         2
#define APP_EDITOR        3
#define APP_SETTINGS      4
#define APP_SYSTEM        5
#define APP_ABOUT         6
#define APP_BROWSER       7
#define APP_DOOM          8
#define BACKBUFFER_ADDR   0x00800000u
#define SHADOWBUFFER_ADDR 0x01000000u
#define DOOM_HEAP_START   0x02000000u
#define DOOM_HEAP_SIZE    0x04000000u
#define X64_ARENA         0x08000000u
#define X64_END           0x0c000000u
#define X64_SLOT_STRIDE   0x05000000u
#define LAUNCH_BASE       0x07e00000u
#define LAUNCH_CAPACITY   0x00010000u
#define FS_MAX_NODES      64
#define FS_TYPE_FILE      1
#define FS_TYPE_DIR       2
#define AUDIO_CHANNELS    16
#define DMESG_MAX         32

struct FsEntry {
    u8 used;
    u8 type;
    u16 parent;
    char name[28];
    u32 size;
    u32 start_lba;
    u8 reserved[24];
};

struct Window {
    u8 used, app, minimized, maximized, closed, snapped, workspace;
    int x, y, w, h;
    int restore_x, restore_y, restore_w, restore_h;
    int min_w, min_h, z;
    char title[24];
};

struct X64Services {
    int dummy;
};

struct NativeTask {
    const struct X64Services *services;
    void (*finish)(int ok);
    u32 started, ticks, calls, wake;
    int sleeping;
    char name[64];
};

/* ------------------------------------------------------------------------- */
/* Mock Kernel Environment                                                   */
/* ------------------------------------------------------------------------- */

static struct FsEntry fs_dir[FS_MAX_NODES];
static struct Window windows[MAX_WINDOWS];
static struct NativeTask processes[2];
static struct X64Services mock_svc_term = { 1 };
static struct X64Services mock_svc_web  = { 2 };

static int active_window = 0;
static int current_workspace = 0;
static int native_ready = 1;
static int native_web_slot = 1;
static u32 memory_bytes = 512u * 1048576u;
static int doom_memory_ready = 1;
static int gpu_staging_ready = 1;
static u32 frame_count = 1200u;
static u32 frame_time_ms = 5u;
static u32 slow_frames = 3u;
static u32 mock_ticks_ms = 1000u;
static u32 mock_pacing_hz = 60u;
static u32 mock_doom_heap_used = 8u * 1024u * 1024u;
static int mock_dmesg_entries = 7;

static int mock_audio_avail = 1;
static const char *mock_audio_name = "Intel HD Audio";
static int mock_audio_vol = 75;
static int mock_audio_mute = 0;
static int mock_audio_wav = 1;
static int mock_audio_midi = 0;
static int mock_audio_sfx[AUDIO_CHANNELS];

static char serial_cap[32768];
static size_t serial_cap_len;
static int serial_lines;
static int serial_reenter_armed;
static void (*serial_reenter_hook)(void);

static char term_cap[32768];
static size_t term_cap_len;

static int mock_fs_write_fail;
static char mock_saved_path[128];
static char mock_saved_data[16384];
static u32 mock_saved_len;

static void reset_serial_cap(void)
{
    serial_cap[0] = 0;
    serial_cap_len = 0;
    serial_lines = 0;
}

static void reset_term_cap(void)
{
    term_cap[0] = 0;
    term_cap_len = 0;
}

static void k_memset(void *dst, u8 value, u32 count)
{
    memset(dst, value, count);
}

static int str_eq_ci(const char *a, const char *b)
{
    return strcasecmp(a, b) == 0;
}

static void str_copy(char *dst, const char *src, int max)
{
    int i = 0;
    if (max <= 0) return;
    while (i < max - 1 && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static unsigned int platform_ticks_ms(void) { return mock_ticks_ms; }

static void serial_puts(const char *s)
{
    if (!s) return;
    while (*s) {
        if (*s == '\n') serial_lines++;
        if (serial_cap_len + 1 < sizeof(serial_cap)) {
            serial_cap[serial_cap_len++] = *s;
            serial_cap[serial_cap_len] = 0;
        }
        s++;
    }
    if (serial_reenter_armed && serial_reenter_hook) {
        serial_reenter_armed = 0;
        serial_reenter_hook();
    }
}

static void term_print(const char *s)
{
    if (!s) return;
    while (*s) {
        if (term_cap_len + 1 < sizeof(term_cap)) {
            term_cap[term_cap_len++] = *s;
            term_cap[term_cap_len] = 0;
        }
        s++;
    }
}

static void term_println(const char *s)
{
    term_print(s);
    term_print("\n");
}

static int fs_write_file(const char *path, const u8 *data, u32 size)
{
    if (mock_fs_write_fail || !path || !*path) return 0;
    if (size >= sizeof(mock_saved_data)) return 0;
    str_copy(mock_saved_path, path, (int)sizeof(mock_saved_path));
    if (size > 0 && data) memcpy(mock_saved_data, data, size);
    mock_saved_data[size] = 0;
    mock_saved_len = size;
    return 1;
}

static int fs_is_file(int node)
{
    return node > 0 && node < FS_MAX_NODES && fs_dir[node].used &&
           fs_dir[node].type == FS_TYPE_FILE;
}

static int fs_is_dir(int node)
{
    return node >= 0 && node < FS_MAX_NODES && fs_dir[node].used &&
           fs_dir[node].type == FS_TYPE_DIR;
}

static int memory_usable(u32 lo, u32 hi)
{
    return lo < hi && hi <= memory_bytes;
}

static unsigned doom_heap_used(void) { return mock_doom_heap_used; }
static u32 pacing_rate(void) { return mock_pacing_hz; }
static int audio_available(void) { return mock_audio_avail; }
static const char *audio_output(void) { return mock_audio_name; }
static int audio_volume(void) { return mock_audio_vol; }
static int audio_muted(void) { return mock_audio_mute; }
static int audio_wav_active(void) { return mock_audio_wav; }
static int audio_sample_active(int ch)
{
    return (ch >= 0 && ch < AUDIO_CHANNELS) ? mock_audio_sfx[ch] : 0;
}
static int desktop_midi_active(void) { return mock_audio_midi; }
static int dmesg_count(void) { return mock_dmesg_entries; }

#include "../kernel/telemetry.inc"

/* ------------------------------------------------------------------------- */
/* Test Harness Macros                                                       */
/* ------------------------------------------------------------------------- */

static unsigned checks_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
    checks_passed++; \
} while (0)

static void reenter_emit_callback(void)
{
    klog_emit(KLOG_ERROR, KLOG_SEC, "nested_reentrant_log");
}

static void invoke_log(int argc, char **argv)
{
    reset_term_cap();
    klog_shell_cmd(argc, argv);
}

static void invoke_telem(int argc, char **argv)
{
    reset_term_cap();
    telemetry_shell_cmd(argc, argv);
}

static void invoke_debug(int argc, char **argv)
{
    reset_term_cap();
    debug_shell_cmd(argc, argv);
}

/* ------------------------------------------------------------------------- */
/* Test 1: Layout, BSS Budget, Severity & Tag Names                          */
/* ------------------------------------------------------------------------- */

static int test_layout_and_names(void)
{
    CHECK(sizeof(struct KlogEntry) == 96u);
    CHECK(KLOG_CAP == 96);
    CHECK(KLOG_LEVEL_COUNT == 5);
    CHECK(KLOG_TAG_COUNT == 11);
    CHECK(sizeof(klog_ring) == 9216u);
    CHECK(sizeof(klog_ring) + sizeof(vibe_telem) + 64u <= 12288u);

    const char *levels[5] = { "TRACE", "DEBUG", "INFO", "WARN", "ERROR" };
    for (int i = 0; i < KLOG_LEVEL_COUNT; i++) {
        CHECK(strcmp(klog_level_name(i), levels[i]) == 0);
        CHECK(klog_parse_level(levels[i]) == i);
    }
    CHECK(klog_parse_level("trace") == KLOG_TRACE);
    CHECK(klog_parse_level("Debug") == KLOG_DEBUG);
    CHECK(klog_parse_level("info") == KLOG_INFO);
    CHECK(klog_parse_level("warning") == KLOG_WARN);
    CHECK(klog_parse_level("err") == KLOG_ERROR);
    CHECK(klog_parse_level("invalid") == -1);
    CHECK(klog_parse_level("") == -1);
    CHECK(klog_parse_level(NULL) == -1);
    CHECK(strcmp(klog_level_name(-1), "UNKNOWN") == 0);
    CHECK(strcmp(klog_level_name(99), "UNKNOWN") == 0);

    const char *tags[11] = {
        "BOOT", "WM", "FS", "NET", "SSH", "AUDIO",
        "GPU", "X64", "UI", "THEME", "SEC"
    };
    for (int i = 0; i < KLOG_TAG_COUNT; i++) {
        CHECK(strcmp(klog_tag_name(i), tags[i]) == 0);
        CHECK(klog_parse_tag(tags[i]) == i);
    }
    CHECK(klog_parse_tag("ssh") == KLOG_SSH);
    CHECK(klog_parse_tag("Theme") == KLOG_THEME);
    CHECK(klog_parse_tag("x64") == KLOG_X64);
    CHECK(klog_parse_tag("nope") == -1);
    CHECK(klog_parse_tag(NULL) == -1);
    CHECK(strcmp(klog_tag_name(-1), "UNKNOWN") == 0);
    CHECK(strcmp(klog_tag_name(11), "UNKNOWN") == 0);

    return 0;
}

/* ------------------------------------------------------------------------- */
/* Test 2: Ring Wraparound (>200 entries), Ordering & Clear                  */
/* ------------------------------------------------------------------------- */

static int test_ring_wraparound(void)
{
    klog_clear();
    telem_reset();
    klog_set_serial_level(KLOG_ERROR);
    klog_set_trace(-1, 0);
    reset_serial_cap();

    CHECK(klog_count() == 0);
    struct KlogEntry e;
    CHECK(!klog_get(0, &e));
    CHECK(!klog_get(-1, &e));

    const u32 seq_base = klog_seq;
    const int total_emits = 250;
    for (int i = 0; i < total_emits; i++) {
        mock_ticks_ms = 1000u + (u32)i * 17u;
        int lvl = i % KLOG_LEVEL_COUNT;
        int tag = i % KLOG_TAG_COUNT;
        klog_emit_u32(lvl, tag, "event#", (unsigned)(i + 1));
    }

    CHECK(klog_count() == KLOG_CAP);
    CHECK(!klog_get(-1, &e));
    CHECK(!klog_get(KLOG_CAP, &e));
    CHECK(!klog_get(0, NULL));

    /* Oldest retained is emit index (250 - 96) = 154 (1-based event#155). */
    const int first_kept = total_emits - KLOG_CAP;
    for (int idx = 0; idx < KLOG_CAP; idx++) {
        int emit_i = first_kept + idx;
        CHECK(klog_get(idx, &e));
        CHECK(e.seq == seq_base + (u32)emit_i + 1u);
        CHECK(e.ms == 1000u + (u32)emit_i * 17u);
        CHECK(e.level == emit_i % KLOG_LEVEL_COUNT);
        CHECK(e.tag == emit_i % KLOG_TAG_COUNT);

        char expect_msg[32];
        snprintf(expect_msg, sizeof(expect_msg), "event#%d", emit_i + 1);
        CHECK(strcmp(e.msg, expect_msg) == 0);
    }

    /* Warn/error totals match exact counts across all 250 emits (50 each). */
    CHECK(vibe_telem.warns_total == 50u);
    CHECK(vibe_telem.errors_total == 50u);
    /* Only KLOG_ERROR (50 entries) mirrored while serial_level == KLOG_ERROR. */
    CHECK(serial_lines == 50);

    klog_clear();
    CHECK(klog_count() == 0);
    CHECK(!klog_get(0, &e));

    mock_ticks_ms = 9999u;
    klog_emit(KLOG_INFO, KLOG_BOOT, "post-clear");
    CHECK(klog_count() == 1);
    CHECK(klog_get(0, &e));
    CHECK(e.seq == seq_base + (u32)total_emits + 1u);
    CHECK(e.ms == 9999u);
    CHECK(strcmp(e.msg, "post-clear") == 0);

    return 0;
}

/* ------------------------------------------------------------------------- */
/* Test 3: Sanitization, Truncation, Invalid Arguments & klog_emit_u32       */
/* ------------------------------------------------------------------------- */

static int test_sanitization_and_bounds(void)
{
    klog_clear();
    klog_set_serial_level(KLOG_INFO);
    klog_set_trace(-1, 0);
    reset_serial_cap();

    klog_emit(KLOG_INFO, KLOG_BOOT, NULL);
    klog_emit(KLOG_INFO, KLOG_BOOT, "");
    klog_emit(KLOG_INFO, KLOG_BOOT, "   \r\n\t   ");
    CHECK(klog_count() == 0);

    /* Control chars normalized & trailing spaces stripped. */
    klog_emit(KLOG_INFO, KLOG_UI, "hello\tworld\r\n\x01  ");
    struct KlogEntry e;
    CHECK(klog_count() == 1 && klog_get(0, &e));
    CHECK(strcmp(e.msg, "hello world") == 0);

    /* Long message safely truncated to KLOG_MSG_MAX - 1 (79 chars). */
    char big[140];
    memset(big, 'A', sizeof(big) - 1);
    big[sizeof(big) - 1] = 0;
    klog_emit(KLOG_INFO, KLOG_FS, big);
    CHECK(klog_get(1, &e));
    CHECK(strlen(e.msg) == KLOG_MSG_MAX - 1);
    CHECK(e.msg[0] == 'A' && e.msg[KLOG_MSG_MAX - 2] == 'A');

    /* Out-of-range level & tag clamp safely. */
    klog_emit(-7, 99, "clamped");
    CHECK(klog_get(2, &e));
    CHECK(e.level == KLOG_INFO);
    CHECK(e.tag == KLOG_BOOT);

    /* klog_emit_u32 edge values (0, UINT32_MAX, NULL prefix). */
    klog_emit_u32(KLOG_INFO, KLOG_X64, "zero=", 0u);
    CHECK(klog_get(3, &e) && strcmp(e.msg, "zero=0") == 0);

    klog_emit_u32(KLOG_INFO, KLOG_X64, NULL, 0xffffffffu);
    CHECK(klog_get(4, &e) && strcmp(e.msg, "4294967295") == 0);

    return 0;
}

/* ------------------------------------------------------------------------- */
/* Test 4: Serial Mirroring, Filtering, Per-Tag Trace & Recursion Guard      */
/* ------------------------------------------------------------------------- */

static int test_serial_and_recursion(void)
{
    klog_clear();
    klog_set_serial_level(KLOG_INFO);
    klog_set_trace(-1, 0);
    reset_serial_cap();

    mock_ticks_ms = 12345u;
    klog_emit(KLOG_TRACE, KLOG_SSH, "trace suppressed");
    klog_emit(KLOG_DEBUG, KLOG_SSH, "debug suppressed");
    CHECK(serial_cap_len == 0 && serial_lines == 0);
    CHECK(klog_count() == 2);

    klog_emit(KLOG_INFO, KLOG_SSH, "session opened");
    CHECK(serial_lines == 1);
    CHECK(strcmp(serial_cap, "[12345ms][INFO][SSH] session opened\n") == 0);

    /* Raise serial level to WARN -> INFO suppressed, WARN mirrored. */
    klog_set_serial_level(KLOG_WARN);
    reset_serial_cap();
    klog_emit(KLOG_INFO, KLOG_NET, "link up");
    CHECK(serial_lines == 0);
    klog_emit(KLOG_WARN, KLOG_NET, "rx drop");
    CHECK(serial_lines == 1);
    CHECK(strcmp(serial_cap, "[12345ms][WARN][NET] rx drop\n") == 0);

    /* Clamping serial level bounds. */
    klog_set_serial_level(-10);
    CHECK(klog_get_serial_level() == KLOG_TRACE);
    klog_set_serial_level(42);
    CHECK(klog_get_serial_level() == KLOG_ERROR);

    /* Per-subsystem trace overrides serial filter for that tag only. */
    klog_set_trace(KLOG_SSH, 1);
    CHECK(klog_trace_enabled(KLOG_SSH) == 1);
    CHECK(klog_trace_enabled(KLOG_NET) == 0);
    CHECK(klog_trace_enabled(-1) == 0);
    CHECK(klog_trace_enabled(99) == 0);
    reset_serial_cap();

    klog_emit(KLOG_TRACE, KLOG_SSH, "pkt handshake");
    klog_emit(KLOG_WARN, KLOG_NET, "suppressed warn");
    CHECK(serial_lines == 1);
    CHECK(strcmp(serial_cap, "[12345ms][TRACE][SSH] pkt handshake\n") == 0);

    /* Trace all on / off. */
    klog_set_trace(-1, 1);
    for (int t = 0; t < KLOG_TAG_COUNT; t++) CHECK(klog_trace_enabled(t) == 1);
    klog_set_trace(-1, 0);
    for (int t = 0; t < KLOG_TAG_COUNT; t++) CHECK(klog_trace_enabled(t) == 0);

    /* Recursion guard: serial_puts re-enters klog_emit without infinite loop. */
    klog_clear();
    klog_set_serial_level(KLOG_INFO);
    reset_serial_cap();
    serial_reenter_hook = reenter_emit_callback;
    serial_reenter_armed = 1;

    klog_emit(KLOG_INFO, KLOG_SEC, "outer_log");
    serial_reenter_hook = NULL;

    /* Both outer and inner recorded in ring, only outer emitted to serial. */
    CHECK(klog_count() == 2);
    struct KlogEntry e0, e1;
    CHECK(klog_get(0, &e0) && strcmp(e0.msg, "outer_log") == 0);
    CHECK(klog_get(1, &e1) && strcmp(e1.msg, "nested_reentrant_log") == 0);
    CHECK(serial_lines == 1);
    CHECK(strstr(serial_cap, "outer_log") != NULL);
    CHECK(strstr(serial_cap, "nested_reentrant_log") == NULL);

    /* Guard properly cleared after outer returns. */
    reset_serial_cap();
    klog_emit(KLOG_INFO, KLOG_SEC, "after_guard");
    CHECK(serial_lines == 1);
    CHECK(strstr(serial_cap, "after_guard") != NULL);

    return 0;
}

/* ------------------------------------------------------------------------- */
/* Test 5: Live Subsystem Telemetry Counters                                 */
/* ------------------------------------------------------------------------- */

static int test_telemetry_counters(void)
{
    mock_ticks_ms = 5000u;
    telem_reset();
    CHECK(vibe_telem.reset_ms == 5000u);
    CHECK(vibe_telem.frames_total == 0u);
    CHECK(vibe_telem.min_frame_ms == 0u);
    CHECK(vibe_telem.max_frame_ms == 0u);
    CHECK(telem_avg_frame_ms() == 0u);

    /* Frame accounting at 60 Hz (budget = 16ms: 16 is OK, 17 is slow). */
    mock_pacing_hz = 60u;
    telem_frame(16u);
    CHECK(vibe_telem.frames_total == 1u);
    CHECK(vibe_telem.frames_slow == 0u);
    CHECK(vibe_telem.min_frame_ms == 16u);
    CHECK(vibe_telem.max_frame_ms == 16u);
    CHECK(vibe_telem.last_frame_ms == 16u);

    telem_frame(4u);
    telem_frame(22u);
    CHECK(vibe_telem.frames_total == 3u);
    CHECK(vibe_telem.frames_slow == 1u);
    CHECK(vibe_telem.min_frame_ms == 4u);
    CHECK(vibe_telem.max_frame_ms == 22u);
    CHECK(vibe_telem.last_frame_ms == 22u);
    CHECK(telem_avg_frame_ms() == (16u + 4u + 22u) / 3u);

    /* Frame accounting at 120 Hz (budget = 8ms: 8 is OK, 9 is slow). */
    mock_pacing_hz = 120u;
    telem_frame(8u);
    CHECK(vibe_telem.frames_slow == 1u);
    telem_frame(9u);
    CHECK(vibe_telem.frames_slow == 2u);
    mock_pacing_hz = 60u;

    /* Overflow-safe frame_ms_sum test (no UBSan wrap). */
    telem_frame(0xffffffffu);
    CHECK(vibe_telem.max_frame_ms == 0xffffffffu);
    CHECK(vibe_telem.frames_slow == 3u);

    /* Exercise every single increment helper with distinct counts. */
    telem_reset();
    telem_inc_frames_slow();
    for (int i = 0; i < 2;  i++) telem_inc_syscall();
    for (int i = 0; i < 3;  i++) telem_inc_syscall_err();
    for (int i = 0; i < 4;  i++) telem_inc_x64_launch();
    for (int i = 0; i < 5;  i++) telem_inc_x64_fault();
    for (int i = 0; i < 6;  i++) telem_inc_canvas_blit();
    for (int i = 0; i < 7;  i++) telem_inc_ui_frame();
    for (int i = 0; i < 8;  i++) telem_inc_fs_read();
    for (int i = 0; i < 9;  i++) telem_inc_fs_write();
    for (int i = 0; i < 10; i++) telem_inc_fs_error();
    for (int i = 0; i < 11; i++) telem_inc_net_rx();
    for (int i = 0; i < 12; i++) telem_inc_net_tx();
    for (int i = 0; i < 13; i++) telem_inc_http_req();
    for (int i = 0; i < 14; i++) telem_inc_ssh_connect();
    for (int i = 0; i < 15; i++) telem_inc_ssh_auth_ok();
    for (int i = 0; i < 16; i++) telem_inc_ssh_auth_fail();
    for (int i = 0; i < 17; i++) telem_inc_ssh_cmd();
    for (int i = 0; i < 18; i++) telem_inc_audio_period();
    for (int i = 0; i < 19; i++) telem_inc_audio_underrun();
    for (int i = 0; i < 20; i++) telem_inc_audio_track();
    for (int i = 0; i < 21; i++) telem_inc_theme_switch();
    for (int i = 0; i < 22; i++) telem_inc_font_switch();
    for (int i = 0; i < 23; i++) telem_inc_wm_click();
    for (int i = 0; i < 24; i++) telem_inc_wm_key();
    for (int i = 0; i < 25; i++) telem_inc_notify();
    for (int i = 0; i < 26; i++) telem_inc_warn();
    for (int i = 0; i < 27; i++) telem_inc_error();

    CHECK(vibe_telem.frames_slow == 1u);
    CHECK(vibe_telem.syscalls_total == 2u);
    CHECK(vibe_telem.syscall_errors == 3u);
    CHECK(vibe_telem.x64_launches == 4u);
    CHECK(vibe_telem.x64_faults == 5u);
    CHECK(vibe_telem.canvas_blits == 6u);
    CHECK(vibe_telem.ui_frames == 7u);
    CHECK(vibe_telem.fs_reads == 8u);
    CHECK(vibe_telem.fs_writes == 9u);
    CHECK(vibe_telem.fs_errors == 10u);
    CHECK(vibe_telem.net_rx_packets == 11u);
    CHECK(vibe_telem.net_tx_packets == 12u);
    CHECK(vibe_telem.http_requests == 13u);
    CHECK(vibe_telem.ssh_connects == 14u);
    CHECK(vibe_telem.ssh_auth_ok == 15u);
    CHECK(vibe_telem.ssh_auth_fail == 16u);
    CHECK(vibe_telem.ssh_commands == 17u);
    CHECK(vibe_telem.audio_periods == 18u);
    CHECK(vibe_telem.audio_underruns == 19u);
    CHECK(vibe_telem.audio_tracks_started == 20u);
    CHECK(vibe_telem.theme_switches == 21u);
    CHECK(vibe_telem.font_switches == 22u);
    CHECK(vibe_telem.wm_clicks == 23u);
    CHECK(vibe_telem.wm_keys == 24u);
    CHECK(vibe_telem.notify_posted == 25u);
    CHECK(vibe_telem.warns_total == 26u);
    CHECK(vibe_telem.errors_total == 27u);

    return 0;
}

/* ------------------------------------------------------------------------- */
/* Test 6: /proc/klog & /proc/telemetry Formatting & Truncation Canaries     */
/* ------------------------------------------------------------------------- */

static int test_proc_formatting_and_truncation(void)
{
    klog_clear();
    klog_set_serial_level(KLOG_INFO);
    klog_set_trace(-1, 0);
    mock_ticks_ms = 2222u;
    klog_emit(KLOG_TRACE, KLOG_SSH, "ssh trace");
    klog_emit(KLOG_DEBUG, KLOG_GPU, "gpu debug");
    klog_emit(KLOG_INFO,  KLOG_SSH, "ssh info");
    klog_emit(KLOG_WARN,  KLOG_FS,  "fs warn");
    klog_emit(KLOG_ERROR, KLOG_X64, "x64 error");

    char full[4096];
    int len = klog_format_proc(full, (int)sizeof(full), KLOG_TRACE, -1);
    CHECK(len > 0 && (size_t)len == strlen(full));
    CHECK(strstr(full, "[2222ms][TRACE][SSH] ssh trace\n") != NULL);
    CHECK(strstr(full, "[2222ms][DEBUG][GPU] gpu debug\n") != NULL);
    CHECK(strstr(full, "[2222ms][INFO][SSH] ssh info\n") != NULL);
    CHECK(strstr(full, "[2222ms][WARN][FS] fs warn\n") != NULL);
    CHECK(strstr(full, "[2222ms][ERROR][X64] x64 error\n") != NULL);

    /* Level filter */
    len = klog_format_proc(full, (int)sizeof(full), KLOG_WARN, -1);
    CHECK(strstr(full, "ssh info") == NULL);
    CHECK(strstr(full, "fs warn") != NULL);
    CHECK(strstr(full, "x64 error") != NULL);

    /* Tag filter */
    len = klog_format_proc(full, (int)sizeof(full), KLOG_TRACE, KLOG_SSH);
    CHECK(strstr(full, "ssh trace") != NULL);
    CHECK(strstr(full, "ssh info") != NULL);
    CHECK(strstr(full, "gpu debug") == NULL);
    CHECK(strstr(full, "x64 error") == NULL);

    /* Invalid positive tag filter yields empty string */
    len = klog_format_proc(full, (int)sizeof(full), KLOG_TRACE, 99);
    CHECK(len == 0 && full[0] == 0);

    /* NULL / zero-cap safety */
    CHECK(klog_format_proc(NULL, 64, KLOG_TRACE, -1) == 0);
    CHECK(klog_format_proc(full, 0, KLOG_TRACE, -1) == 0);
    CHECK(klog_format_proc(full, -5, KLOG_TRACE, -1) == 0);

    /* Canary truncation sweep for klog_format_proc */
    const int caps[] = { 1, 2, 5, 11, 16, 31, 32, 64, 128, 512 };
    for (size_t ci = 0; ci < sizeof(caps) / sizeof(caps[0]); ci++) {
        int cap = caps[ci];
        char *buf = malloc((size_t)cap + 16u);
        CHECK(buf != NULL);
        memset(buf, 0x5A, (size_t)cap + 16u);
        int n = klog_format_proc(buf, cap, KLOG_TRACE, -1);
        CHECK(n >= 0 && n < cap);
        CHECK(buf[n] == 0);
        CHECK((int)strlen(buf) == n);
        for (int g = cap; g < cap + 16; g++) CHECK((unsigned char)buf[g] == 0x5Au);
        free(buf);
    }

    /* /proc/telemetry full verification */
    telem_reset();
    telem_frame(5u);
    telem_frame(21u);
    telem_inc_ssh_cmd();
    telem_inc_ssh_cmd();
    telem_inc_http_req();
    telem_inc_canvas_blit();
    telem_inc_theme_switch();
    telem_inc_audio_period();

    len = telem_format_proc(full, (int)sizeof(full));
    CHECK(len > 0 && (size_t)len == strlen(full));
    const char *must_have[] = {
        "uptime_ms=", "frames_total=2\n", "frames_slow=1\n",
        "last_frame_ms=21\n", "min_frame_ms=5\n", "max_frame_ms=21\n",
        "syscalls_total=", "syscall_errors=", "x64_launches=", "x64_faults=",
        "canvas_blits=1\n", "ui_frames=", "fs_reads=", "fs_writes=", "fs_errors=",
        "net_rx_packets=", "net_tx_packets=", "http_requests=1\n",
        "ssh_connects=", "ssh_auth_ok=", "ssh_auth_fail=", "ssh_commands=2\n",
        "audio_periods=1\n", "audio_underruns=", "audio_tracks_started=",
        "theme_switches=1\n", "font_switches=", "wm_clicks=", "wm_keys=",
        "notify_posted=", "warns_total=", "errors_total=",
        "klog_stored=5\n", "klog_capacity=96\n", "klog_serial_level=INFO\n",
        "# Summary: frames=2"
    };
    for (size_t i = 0; i < sizeof(must_have) / sizeof(must_have[0]); i++) {
        CHECK(strstr(full, must_have[i]) != NULL);
    }

    /* Canary truncation sweep for telem_format_proc */
    CHECK(telem_format_proc(NULL, 128) == 0);
    CHECK(telem_format_proc(full, 0) == 0);
    const int tcaps[] = { 1, 2, 8, 24, 64, 150, 400, 1024 };
    for (size_t ci = 0; ci < sizeof(tcaps) / sizeof(tcaps[0]); ci++) {
        int cap = tcaps[ci];
        char *buf = malloc((size_t)cap + 16u);
        CHECK(buf != NULL);
        memset(buf, 0xA5, (size_t)cap + 16u);
        int n = telem_format_proc(buf, cap);
        CHECK(n >= 0 && n < cap);
        CHECK(buf[n] == 0);
        CHECK((int)strlen(buf) == n);
        for (int g = cap; g < cap + 16; g++) CHECK((unsigned char)buf[g] == 0xA5u);
        free(buf);
    }

    return 0;
}

/* ------------------------------------------------------------------------- */
/* Test 7: Interactive Shell Commands (log, telemetry, debug)                */
/* ------------------------------------------------------------------------- */

static void setup_mock_kernel_state(void)
{
    memset(windows, 0, sizeof(windows));
    windows[0] = (struct Window){
        .used = 1, .app = APP_TERMINAL, .workspace = 0,
        .x = 40, .y = 50, .w = 640, .h = 420, .z = 3, .title = "Terminal"
    };
    windows[1] = (struct Window){
        .used = 1, .app = APP_BROWSER, .minimized = 1, .workspace = 0,
        .x = 120, .y = 60, .w = 800, .h = 540, .z = 2, .title = "Browser"
    };
    windows[2] = (struct Window){
        .used = 1, .app = APP_EDITOR, .maximized = 1, .workspace = 1,
        .x = 0, .y = 38, .w = 1280, .h = 720, .z = 1, .title = "Editor"
    };
    windows[3] = (struct Window){
        .used = 1, .app = APP_DOOM, .closed = 1, .workspace = 0,
        .x = 100, .y = 80, .w = 650, .h = 450, .z = 0, .title = "DOOM"
    };
    active_window = 0;
    current_workspace = 0;

    memset(processes, 0, sizeof(processes));
    processes[0].services = &mock_svc_term;
    processes[0].started = 2000u;
    processes[0].ticks = 42u;
    processes[0].calls = 1200u;
    processes[0].sleeping = 0;
    str_copy(processes[0].name, "/bin/bench64", (int)sizeof(processes[0].name));

    processes[1].services = &mock_svc_web;
    processes[1].started = 2100u;
    processes[1].ticks = 9u;
    processes[1].calls = 310u;
    processes[1].sleeping = 1;
    str_copy(processes[1].name, "/bin/lady", (int)sizeof(processes[1].name));

    memset(fs_dir, 0, sizeof(fs_dir));
    fs_dir[0].used = 1; fs_dir[0].type = FS_TYPE_DIR;
    fs_dir[1].used = 1; fs_dir[1].type = FS_TYPE_DIR; str_copy(fs_dir[1].name, "home", 28);
    fs_dir[2].used = 1; fs_dir[2].type = FS_TYPE_FILE; fs_dir[2].size = 1024u;
    str_copy(fs_dir[2].name, "notes.txt", 28);
    fs_dir[3].used = 1; fs_dir[3].type = FS_TYPE_FILE; fs_dir[3].size = 2048u;
    str_copy(fs_dir[3].name, "readme.txt", 28);

    memset(mock_audio_sfx, 0, sizeof(mock_audio_sfx));
    mock_audio_sfx[0] = 1;
    mock_audio_sfx[4] = 1;
    mock_audio_sfx[9] = 1;
    mock_audio_avail = 1;
    mock_audio_vol = 75;
    mock_audio_mute = 0;
    mock_audio_wav = 1;
    mock_audio_midi = 0;
    mock_ticks_ms = 3500u;
}

static int test_shell_commands(void)
{
    setup_mock_kernel_state();
    klog_clear();
    telem_reset();
    klog_set_serial_level(KLOG_INFO);
    klog_set_trace(-1, 0);

    klog_emit(KLOG_TRACE, KLOG_BOOT, "boot trace");
    klog_emit(KLOG_DEBUG, KLOG_WM,   "wm debug");
    klog_emit(KLOG_INFO,  KLOG_SSH,  "ssh connected");
    klog_emit(KLOG_WARN,  KLOG_AUDIO,"audio underrun");
    klog_emit(KLOG_ERROR, KLOG_FS,   "fs io error");

    /* --- log commands --- */
    {
        char *a[] = { "log" };
        invoke_log(1, a);
        CHECK(strstr(term_cap, "ssh connected") != NULL);
        CHECK(strstr(term_cap, "audio underrun") != NULL);
        CHECK(strstr(term_cap, "fs io error") != NULL);
        CHECK(strstr(term_cap, "wm debug") == NULL);
        CHECK(strstr(term_cap, "3 entries") != NULL);
    }
    {
        char *a[] = { "log", "all" };
        invoke_log(2, a);
        CHECK(strstr(term_cap, "boot trace") != NULL);
        CHECK(strstr(term_cap, "wm debug") != NULL);
        CHECK(strstr(term_cap, "5 entries") != NULL);
    }
    {
        char *a[] = { "log", "debug" };
        invoke_log(2, a);
        CHECK(strstr(term_cap, "boot trace") == NULL);
        CHECK(strstr(term_cap, "wm debug") != NULL);
        CHECK(strstr(term_cap, "4 entries") != NULL);
    }
    {
        char *a[] = { "log", "warn" };
        invoke_log(2, a);
        CHECK(strstr(term_cap, "ssh connected") == NULL);
        CHECK(strstr(term_cap, "audio underrun") != NULL);
        CHECK(strstr(term_cap, "fs io error") != NULL);
        CHECK(strstr(term_cap, "2 entries") != NULL);
    }
    {
        char *a[] = { "log", "error" };
        invoke_log(2, a);
        CHECK(strstr(term_cap, "audio underrun") == NULL);
        CHECK(strstr(term_cap, "fs io error") != NULL);
        CHECK(strstr(term_cap, "1 entry") != NULL);
    }
    {
        char *a[] = { "log", "tail", "2" };
        invoke_log(3, a);
        CHECK(strstr(term_cap, "ssh connected") == NULL);
        CHECK(strstr(term_cap, "audio underrun") != NULL);
        CHECK(strstr(term_cap, "fs io error") != NULL);
    }
    {
        char *a[] = { "log", "tail", "0" };
        invoke_log(3, a);
        CHECK(strstr(term_cap, "Usage:") != NULL);
    }
    {
        char *a[] = { "log", "tail", "xyz" };
        invoke_log(3, a);
        CHECK(strstr(term_cap, "Usage:") != NULL);
    }
    {
        char *a[] = { "log", "tag", "ssh" };
        invoke_log(3, a);
        CHECK(strstr(term_cap, "ssh connected") != NULL);
        CHECK(strstr(term_cap, "fs io error") == NULL);
    }
    {
        char *a[] = { "log", "tag", "bogus" };
        invoke_log(3, a);
        CHECK(strstr(term_cap, "Unknown log tag") != NULL);
        CHECK(strstr(term_cap, "Valid tags:") != NULL);
    }
    {
        mock_fs_write_fail = 0;
        char *a[] = { "log", "save", "/home/user/test.log" };
        invoke_log(3, a);
        CHECK(strstr(term_cap, "Log saved to /home/user/test.log") != NULL);
        CHECK(strcmp(mock_saved_path, "/home/user/test.log") == 0);
        CHECK(strstr(mock_saved_data, "[INFO][SSH] ssh connected") != NULL);

        mock_fs_write_fail = 1;
        invoke_log(3, a);
        CHECK(strstr(term_cap, "Failed to save log") != NULL);
        mock_fs_write_fail = 0;
    }
    {
        char *a[] = { "log", "clear" };
        invoke_log(2, a);
        CHECK(klog_count() == 0);
        CHECK(strstr(term_cap, "Kernel log cleared") != NULL);

        char *b[] = { "log" };
        invoke_log(1, b);
        CHECK(strstr(term_cap, "No matching log entries") != NULL);
    }
    {
        char *a[] = { "log", "bogus_sub" };
        invoke_log(2, a);
        CHECK(strstr(term_cap, "Usage: log") != NULL);
    }

    /* --- telemetry commands --- */
    telem_frame(6u);
    telem_frame(19u);
    telem_inc_x64_launch();
    telem_inc_syscall();
    telem_inc_fs_read();
    telem_inc_ssh_connect();
    telem_inc_audio_track();
    telem_inc_wm_key();
    {
        char *a[] = { "telemetry" };
        invoke_telem(1, a);
        CHECK(strstr(term_cap, "Frame/GPU:") != NULL);
        CHECK(strstr(term_cap, "ELF64/Syscalls:") != NULL);
        CHECK(strstr(term_cap, "Storage/FS:") != NULL);
        CHECK(strstr(term_cap, "Net/SSH:") != NULL);
        CHECK(strstr(term_cap, "Audio/Mixer:") != NULL);
        CHECK(strstr(term_cap, "UI/Themes/Events:") != NULL);
        CHECK(strstr(term_cap, "frames=2 slow=1") != NULL);
    }
    {
        char *a[] = { "telemetry", "save", "/home/user/telem.txt" };
        invoke_telem(3, a);
        CHECK(strstr(term_cap, "Telemetry saved to /home/user/telem.txt") != NULL);
        CHECK(strstr(mock_saved_data, "frames_total=2\n") != NULL);
        CHECK(strstr(mock_saved_data, "# Summary:") != NULL);
    }
    {
        char *a[] = { "telemetry", "reset" };
        invoke_telem(2, a);
        CHECK(strstr(term_cap, "Telemetry counters reset") != NULL);
        CHECK(vibe_telem.frames_total == 0u && vibe_telem.ssh_connects == 0u);
    }
    {
        char *a[] = { "telemetry", "nope" };
        invoke_telem(2, a);
        CHECK(strstr(term_cap, "Usage: telemetry") != NULL);
    }

    /* --- debug commands --- */
    {
        char *a[] = { "debug", "status" };
        invoke_debug(2, a);
        CHECK(strstr(term_cap, "Logger:") != NULL);
        CHECK(strstr(term_cap, "ELF64 Slots: 2 ready") != NULL);
        CHECK(strstr(term_cap, "/bin/bench64") != NULL);
        CHECK(strstr(term_cap, "/bin/lady") != NULL);
        CHECK(strstr(term_cap, "SLEEP") != NULL);
        CHECK(strstr(term_cap, "Intel HD Audio") != NULL);
        CHECK(strstr(term_cap, "sfx=3/16") != NULL);
        CHECK(strstr(term_cap, "wav=on") != NULL);
    }
    {
        char *a[] = { "debug", "level", "warn" };
        invoke_debug(3, a);
        CHECK(klog_get_serial_level() == KLOG_WARN);
        CHECK(strstr(term_cap, "Serial log level set to WARN") != NULL);

        char *b[] = { "debug", "level", "nope" };
        invoke_debug(3, b);
        CHECK(klog_get_serial_level() == KLOG_WARN);
        CHECK(strstr(term_cap, "Invalid level") != NULL);
    }
    {
        char *a1[] = { "debug", "verbose", "on" };
        invoke_debug(3, a1);
        CHECK(klog_get_serial_level() == KLOG_DEBUG);

        char *a2[] = { "debug", "verbose", "trace" };
        invoke_debug(3, a2);
        CHECK(klog_get_serial_level() == KLOG_TRACE);

        char *a3[] = { "debug", "verbose", "off" };
        invoke_debug(3, a3);
        CHECK(klog_get_serial_level() == KLOG_INFO);
    }
    {
        char *a1[] = { "debug", "trace", "ssh", "on" };
        invoke_debug(4, a1);
        CHECK(klog_trace_enabled(KLOG_SSH) == 1);
        CHECK(strstr(term_cap, "Trace SSH: ON") != NULL);

        char *a2[] = { "debug", "trace" };
        invoke_debug(2, a2);
        CHECK(strstr(term_cap, "SSH=ON") != NULL);
        CHECK(strstr(term_cap, "NET=off") != NULL);

        char *a3[] = { "debug", "trace", "ssh", "off" };
        invoke_debug(4, a3);
        CHECK(klog_trace_enabled(KLOG_SSH) == 0);

        char *a4[] = { "debug", "trace", "all", "on" };
        invoke_debug(4, a4);
        CHECK(klog_trace_enabled(KLOG_GPU) == 1 && klog_trace_enabled(KLOG_SEC) == 1);

        char *a5[] = { "debug", "trace", "all", "off" };
        invoke_debug(4, a5);
        CHECK(klog_trace_enabled(KLOG_GPU) == 0 && klog_trace_enabled(KLOG_SEC) == 0);

        char *a6[] = { "debug", "trace", "bogus", "on" };
        invoke_debug(4, a6);
        CHECK(strstr(term_cap, "Unknown trace tag") != NULL);
    }
    {
        char *a[] = { "debug", "mem" };
        invoke_debug(2, a);
        CHECK(strstr(term_cap, "512 MiB") != NULL);
        CHECK(strstr(term_cap, "0x00100000") != NULL);
        CHECK(strstr(term_cap, "0x02000000") != NULL);
        CHECK(strstr(term_cap, "0x08000000") != NULL);
        CHECK(strstr(term_cap, "ELF64 Slot 0") != NULL);
        CHECK(strstr(term_cap, "ELF64 Slot 1") != NULL);
        CHECK(strstr(term_cap, "VibeFS Nodes: 3/63 (2 files, 1 dirs, 3072 B)") != NULL);
    }
    {
        char *a[] = { "debug", "windows" };
        invoke_debug(2, a);
        CHECK(strstr(term_cap, "[0]* TERM OPEN") != NULL);
        CHECK(strstr(term_cap, "[1]  WEB MIN") != NULL);
        CHECK(strstr(term_cap, "[2]  EDIT MAX") != NULL);
        CHECK(strstr(term_cap, "[3]  DOOM CLOSED") != NULL);
    }
    {
        char *a[] = { "debug", "heap" };
        invoke_debug(2, a);
        CHECK(strstr(term_cap, "DOOM Heap:   8192 / 65536 KiB (12%)") != NULL);
        CHECK(strstr(term_cap, "Logger BSS:  klog_ring=9216B") != NULL);
        CHECK(strstr(term_cap, "/bin/bench64") != NULL);
        CHECK(strstr(term_cap, "Audio Bus:") != NULL);
    }
    {
        /* Verify selftest passes 6/6 AND does not alter live vibe_telem. */
        telem_inc_ssh_auth_ok();
        telem_inc_ssh_auth_ok();
        struct VibeTelemetry before = vibe_telem;

        char *a[] = { "debug", "selftest" };
        invoke_debug(2, a);
        CHECK(strstr(term_cap, "DEBUG SELFTEST: 6/6 PASS") != NULL);
        CHECK(memcmp(&before, &vibe_telem, sizeof(before)) == 0);
    }
    {
        char *a[] = { "debug", "unknown" };
        invoke_debug(2, a);
        CHECK(strstr(term_cap, "Usage: debug") != NULL);
    }

    return 0;
}

int main(void)
{
    if (test_layout_and_names()) return 1;
    if (test_ring_wraparound()) return 1;
    if (test_sanitization_and_bounds()) return 1;
    if (test_serial_and_recursion()) return 1;
    if (test_telemetry_counters()) return 1;
    if (test_proc_formatting_and_truncation()) return 1;
    if (test_shell_commands()) return 1;

    printf("PASS test-telemetry (%u checks passed; KlogEntry=%zuB, ring=%zuB, telem=%zuB)\n",
           checks_passed, sizeof(struct KlogEntry), sizeof(klog_ring), sizeof(vibe_telem));
    return 0;
}
