/* VibeOS Hardware & OS Diagnostics Suite and Kernel Boot/Event Log (dmesg).
 * All diagnostics inspect live kernel/hardware state with bounded static BSS
 * (~4.1 KiB total) and zero libc dependencies. */

#define DMESG_MAX 32
static struct {
    u32 ms;
    char text[92];
} dmesg_ring[DMESG_MAX];
static int dmesg_head, dmesg_total;

#define DIAG_CHECK_COUNT 10
struct DiagResult {
    char name[28];
    char detail[84];
    int passed;
};
static struct DiagResult diag_results[DIAG_CHECK_COUNT];
static int diag_ran;

static void diag_append_u32_pad(char *dst, int cap, u32 value, int width, char pad)
{
    char digits[12];
    int len = 0;
    if (!dst || cap <= 0) return;
    if (value == 0u) {
        digits[len++] = '0';
    } else {
        while (value && len < 11) {
            digits[len++] = (char)('0' + (value % 10u));
            value /= 10u;
        }
    }
    char pad_str[2];
    pad_str[0] = pad;
    pad_str[1] = 0;
    for (int i = len; i < width; i++) {
        append_str(dst, cap, pad_str);
    }
    while (len > 0) {
        char ch[2];
        ch[0] = digits[--len];
        ch[1] = 0;
        append_str(dst, cap, ch);
    }
}

static void dmesg_log(const char *msg)
{
    if (!msg || !*msg) return;
    int slot = dmesg_head;
    int lim = (int)sizeof(dmesg_ring[slot].text) - 1;
    int n = 0;
    while (msg[n] && n < lim) {
        char c = msg[n];
        if (c == '\r' || c == '\n') c = ' ';
        dmesg_ring[slot].text[n++] = c;
    }
    while (n > 0 && dmesg_ring[slot].text[n - 1] == ' ') n--;
    dmesg_ring[slot].text[n] = 0;
    if (!n) return;
    dmesg_ring[slot].ms = platform_ticks_ms();
    dmesg_head = (dmesg_head + 1) % DMESG_MAX;
    if (dmesg_total < 0x7fffffff) dmesg_total++;
    serial_puts("[dmesg] ");
    serial_puts(dmesg_ring[slot].text);
    serial_puts("\n");
}

static int dmesg_count(void)
{
    return dmesg_total < DMESG_MAX ? dmesg_total : DMESG_MAX;
}

static void dmesg_format(int idx, char *out, int cap)
{
    if (!out || cap <= 0) return;
    out[0] = 0;
    int count = dmesg_count();
    if (idx < 0 || idx >= count) return;
    int oldest = dmesg_total < DMESG_MAX ? 0 : dmesg_head;
    int slot = (oldest + idx) % DMESG_MAX;
    str_copy(out, "[", cap);
    diag_append_u32_pad(out, cap, dmesg_ring[slot].ms, 6, ' ');
    append_str(out, cap, "ms] ");
    append_str(out, cap, dmesg_ring[slot].text);
}

static void diag_format_event(int idx, char *out, int cap)
{
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (idx < 0 || idx >= event_count) return;
    int oldest = (event_head + SYSTEM_EVENT_COUNT - event_count) % SYSTEM_EVENT_COUNT;
    int slot = (oldest + idx) % SYSTEM_EVENT_COUNT;
    str_copy(out, "[", cap);
    diag_append_u32_pad(out, cap, system_events[slot].at, 4, ' ');
    append_str(out, cap, "s] ");
    append_str(out, cap, system_events[slot].text);
}

static void diag_set_check(int idx, const char *name)
{
    struct DiagResult *r = &diag_results[idx];
    str_copy(r->name, name, (int)sizeof(r->name));
    r->detail[0] = 0;
    r->passed = 0;
}

static int diag_pass_count(void)
{
    if (!diag_ran) return 0;
    int pass = 0;
    for (int i = 0; i < DIAG_CHECK_COUNT; i++) {
        if (diag_results[i].passed) pass++;
    }
    return pass;
}

static void diag_run_all(void)
{
    struct DiagResult *r;

    /* 0. E820 Memory */
    diag_set_check(0, "E820 Memory");
    r = &diag_results[0];
    {
        u32 mib = memory_bytes / 1048576u;
        int wp_ready = memory_usable(0x06800000u, 0x07000000u);
        r->passed = (memory_bytes >= 64u * 1048576u) ? 1 : 0;
        append_u32(r->detail, (int)sizeof(r->detail), mib);
        append_str(r->detail, (int)sizeof(r->detail), " MiB usable (DOOM:");
        append_str(r->detail, (int)sizeof(r->detail), doom_memory_ready ? "ok" : "no");
        append_str(r->detail, (int)sizeof(r->detail), ", WP:");
        append_str(r->detail, (int)sizeof(r->detail), wp_ready ? "ok" : "no");
        append_str(r->detail, (int)sizeof(r->detail), ", GPU-stage:");
        append_str(r->detail, (int)sizeof(r->detail), gpu_staging_ready ? "ok)" : "no)");
    }

    /* 1. PIT 1000 Hz Clock */
    diag_set_check(1, "PIT 1000 Hz Clock");
    r = &diag_results[1];
    {
        u32 ticks = platform_ticks_ms();
        if (ticks == 0u) {
            for (volatile u32 spin = 0; spin < 200000u && ticks == 0u; spin++) {
                ticks = platform_ticks_ms();
            }
        }
        r->passed = (ticks > 0u) ? 1 : 0;
        if (r->passed) {
            append_u32(r->detail, (int)sizeof(r->detail), ticks);
            append_str(r->detail, (int)sizeof(r->detail), " ms uptime, ");
            append_u32(r->detail, (int)sizeof(r->detail), frame_count);
            append_str(r->detail, (int)sizeof(r->detail),
                       frame_count == 1u ? " frame (last " : " frames (last ");
            append_u32(r->detail, (int)sizeof(r->detail), frame_time_ms);
            append_str(r->detail, (int)sizeof(r->detail), " ms)");
        } else {
            str_copy(r->detail, "0 ms uptime (PIT tick not advancing)",
                     (int)sizeof(r->detail));
        }
    }

    /* 2. CMOS RTC */
    diag_set_check(2, "CMOS RTC");
    r = &diag_results[2];
    {
        rtc_refresh();
        for (int attempt = 0; !rtc_now.valid && attempt < 64; attempt++) {
            rtc_refresh();
        }
        if (rtc_now.valid) {
            r->passed = 1;
            rtc_format_iso(r->detail, (int)sizeof(r->detail));
            if (!r->detail[0]) {
                str_copy(r->detail, "RTC valid", (int)sizeof(r->detail));
            }
        } else {
            r->passed = 0;
            str_copy(r->detail, "RTC unavailable or invalid reading",
                     (int)sizeof(r->detail));
        }
    }

    /* 3. VibeFS2 Storage */
    diag_set_check(3, "VibeFS2 Storage");
    r = &diag_results[3];
    {
        struct FsckReport rep;
        k_memset(&rep, 0, sizeof(rep));
        fs_run_fsck(0, &rep, 0);
        r->passed = (rep.super_ok && rep.dir_ok && rep.errors == 0) ? 1 : 0;
        u32 used = rep.nodes_used > 0 ? (u32)rep.nodes_used : 0u;
        u32 errs = rep.errors > 0 ? (u32)rep.errors : 0u;
        if (!rep.super_ok || !rep.dir_ok) {
            append_str(r->detail, (int)sizeof(r->detail),
                       rep.super_ok ? "super:ok " : "super:BAD ");
            append_str(r->detail, (int)sizeof(r->detail),
                       rep.dir_ok ? "dir:ok, " : "dir:BAD, ");
            append_u32(r->detail, (int)sizeof(r->detail), used);
            append_str(r->detail, (int)sizeof(r->detail), "/");
            append_u32(r->detail, (int)sizeof(r->detail), (u32)FS_MAX_NODES);
            append_str(r->detail, (int)sizeof(r->detail), " nodes, ");
            append_u32(r->detail, (int)sizeof(r->detail), errs);
            append_str(r->detail, (int)sizeof(r->detail),
                       errs == 1u ? " error" : " errors");
        } else {
            u32 files = rep.files_used > 0 ? (u32)rep.files_used : 0u;
            u32 dirs = rep.dirs_used > 0 ? (u32)rep.dirs_used : 0u;
            append_u32(r->detail, (int)sizeof(r->detail), used);
            append_str(r->detail, (int)sizeof(r->detail), "/");
            append_u32(r->detail, (int)sizeof(r->detail), (u32)FS_MAX_NODES);
            append_str(r->detail, (int)sizeof(r->detail), " nodes (");
            append_u32(r->detail, (int)sizeof(r->detail), files);
            append_str(r->detail, (int)sizeof(r->detail), " files, ");
            append_u32(r->detail, (int)sizeof(r->detail), dirs);
            append_str(r->detail, (int)sizeof(r->detail), " dirs), ");
            append_u32(r->detail, (int)sizeof(r->detail), errs);
            append_str(r->detail, (int)sizeof(r->detail),
                       errs == 1u ? " error" : " errors");
        }
    }

    /* 4. AppFS Volume */
    diag_set_check(4, "AppFS Volume");
    r = &diag_results[4];
    {
        unsigned count = appfs_count();
        AppFile app;
        if (count > 0u && (appfs_open("/bin/probe", &app) || appfs_entry(0u, &app))) {
            r->passed = 1;
            append_u32(r->detail, (int)sizeof(r->detail), count);
            append_str(r->detail, (int)sizeof(r->detail),
                       count == 1u ? " file (" : " files (");
            append_str(r->detail, (int)sizeof(r->detail), app.path);
            append_str(r->detail, (int)sizeof(r->detail), " ");
            append_u32(r->detail, (int)sizeof(r->detail), app.size);
            append_str(r->detail, (int)sizeof(r->detail), "B ok)");
        } else if (count > 0u) {
            r->passed = 0;
            str_copy(r->detail, "Index verify failed (", (int)sizeof(r->detail));
            append_u32(r->detail, (int)sizeof(r->detail), count);
            append_str(r->detail, (int)sizeof(r->detail), " files)");
        } else {
            r->passed = 0;
            str_copy(r->detail, "Volume not mounted (0 files)",
                     (int)sizeof(r->detail));
        }
    }

    /* 5. ELF64 Userland */
    diag_set_check(5, "ELF64 Userland");
    r = &diag_results[5];
    {
        if (native_ready) {
            r->passed = 1;
            str_copy(r->detail,
                     native_web_slot ? "Ready (2 slots)" : "Ready (1 slot)",
                     (int)sizeof(r->detail));
        } else if (!x64_available()) {
            r->passed = 1;
            str_copy(r->detail, "Inactive (32-bit CPU)",
                     (int)sizeof(r->detail));
        } else if (!memory_usable(X64_ARENA, X64_END + NATIVE_MAX_IMAGE)) {
            r->passed = 1;
            str_copy(r->detail, "Inactive (<256 MiB RAM)",
                     (int)sizeof(r->detail));
        } else {
            r->passed = 0;
            str_copy(r->detail, "Unavailable (init incomplete)",
                     (int)sizeof(r->detail));
        }
    }

    /* 6. Ring-3 Jobs */
    diag_set_check(6, "Ring-3 Jobs");
    r = &diag_results[6];
    if (job_supported) {
        r->passed = 1;
        str_copy(r->detail,
                 job_state == JOB_RUNNING ? "Active (i386 ring-3, running)"
                                          : "Active (i386 ring-3)",
                 (int)sizeof(r->detail));
    } else {
        r->passed = 0;
        str_copy(r->detail, "Unavailable", (int)sizeof(r->detail));
    }

    /* 7. Display & GPU */
    diag_set_check(7, "Display & GPU");
    r = &diag_results[7];
    {
        r->passed = (screen_w >= 320u && screen_h >= 200u) ? 1 : 0;
        append_u32(r->detail, (int)sizeof(r->detail), screen_w);
        append_str(r->detail, (int)sizeof(r->detail), "x");
        append_u32(r->detail, (int)sizeof(r->detail), screen_h);
        append_str(r->detail, (int)sizeof(r->detail), "x");
        append_u32(r->detail, (int)sizeof(r->detail), screen_bpp);
        append_str(r->detail, (int)sizeof(r->detail), " ");
        if (desktop_gpu) {
            append_str(r->detail, (int)sizeof(r->detail),
                       gpu_layered ? "VirGL 3D (layered)" : "VirGL 3D");
        } else if (display_device == DISPLAY_VMWARE) {
            append_str(r->detail, (int)sizeof(r->detail), "VMware SVGA");
        } else if (display_device == DISPLAY_BOCHS) {
            append_str(r->detail, (int)sizeof(r->detail), "Bochs VGA");
        } else {
            append_str(r->detail, (int)sizeof(r->detail), "BIOS VBE");
        }
        append_str(r->detail, (int)sizeof(r->detail), " @ ");
        append_u32(r->detail, (int)sizeof(r->detail), pacing_rate());
        append_str(r->detail, (int)sizeof(r->detail), " Hz");
    }

    /* 8. Input Devices */
    diag_set_check(8, "Input Devices");
    r = &diag_results[8];
    {
        u8 kbc = inb(0x64);
        int ps2_ok = (kbc != 0xffu);
        r->passed = (ps2_ok || vmmouse_present) ? 1 : 0;
        if (vmmouse_present) {
            str_copy(r->detail,
                     mouse_has_wheel ? "VMMouse absolute+wheel" : "VMMouse absolute",
                     (int)sizeof(r->detail));
        } else if (mouse_has_wheel) {
            str_copy(r->detail, "PS/2 wheel mouse", (int)sizeof(r->detail));
        } else if (ps2_ok) {
            str_copy(r->detail, "PS/2 mouse", (int)sizeof(r->detail));
        } else {
            str_copy(r->detail, "No pointer", (int)sizeof(r->detail));
        }
        append_str(r->detail, (int)sizeof(r->detail),
                   ps2_ok ? ", PS/2 keyboard" : ", no PS/2 controller");
    }

    /* 9. Audio & Network */
    diag_set_check(9, "Audio & Network");
    r = &diag_results[9];
    {
        const char *aud = audio_output();
        const char *net = net_status();
        r->passed = (aud && aud[0] && net && net[0]) ? 1 : 0;
        str_copy(r->detail, aud && aud[0] ? aud : "Audio unavailable",
                 (int)sizeof(r->detail));
        append_str(r->detail, (int)sizeof(r->detail), " | ");
        append_str(r->detail, (int)sizeof(r->detail),
                   net && net[0] ? net : "Network unavailable");
    }

    diag_ran = 1;

    char summary[64];
    str_copy(summary, "Diagnostics run: ", (int)sizeof(summary));
    append_u32(summary, (int)sizeof(summary), (u32)diag_pass_count());
    append_str(summary, (int)sizeof(summary), "/");
    append_u32(summary, (int)sizeof(summary), (u32)DIAG_CHECK_COUNT);
    append_str(summary, (int)sizeof(summary), " PASS");
    dmesg_log(summary);
}

static void diag_format_row(int idx, char *out, int cap, int *passed_out)
{
    if (out && cap > 0) out[0] = 0;
    if (passed_out) *passed_out = 0;
    if (idx < 0 || idx >= DIAG_CHECK_COUNT || !diag_ran) return;
    const struct DiagResult *r = &diag_results[idx];
    if (passed_out) *passed_out = r->passed;
    if (!out || cap <= 0) return;
    str_copy(out, r->passed ? "[PASS] " : "[FAIL] ", cap);
    append_str(out, cap, r->name);
    append_str(out, cap, ": ");
    append_str(out, cap, r->detail);
}

static int diag_export_report(const char *path)
{
    if (!path || !*path) return 0;
    if (!diag_ran) diag_run_all();

    char *buf = (char *)file_buf;
    char line[160];
    int cap = 4096;
    buf[0] = 0;

    append_str(buf, cap, "VibeOS Hardware & OS Diagnostics Report\n");
    append_str(buf, cap, "Build: ");
    build_label(line, (int)sizeof(line));
    append_str(buf, cap, line);
    append_str(buf, cap, "\nTime: ");
    if (rtc_now.valid) {
        rtc_format_iso(line, (int)sizeof(line));
        append_str(buf, cap, line[0] ? line : "unavailable");
    } else {
        append_str(buf, cap, "unavailable");
    }
    append_str(buf, cap, " (uptime ");
    append_u32(buf, cap, platform_ticks_ms());
    append_str(buf, cap, " ms)\nSummary: ");
    append_u32(buf, cap, (u32)diag_pass_count());
    append_str(buf, cap, "/");
    append_u32(buf, cap, (u32)DIAG_CHECK_COUNT);
    append_str(buf, cap, " PASS\n\nChecks:\n");

    for (int i = 0; i < DIAG_CHECK_COUNT; i++) {
        diag_format_row(i, line, (int)sizeof(line), NULL);
        append_str(buf, cap, line);
        append_str(buf, cap, "\n");
    }

    net_details(line, sizeof(line));
    append_str(buf, cap, "\nNetwork: ");
    append_str(buf, cap, line);
    append_str(buf, cap, "\n\nKernel Log (dmesg):\n");

    int n = dmesg_count();
    if (n > 0) {
        for (int i = 0; i < n; i++) {
            dmesg_format(i, line, (int)sizeof(line));
            append_str(buf, cap, line);
            append_str(buf, cap, "\n");
        }
    } else if (event_count > 0) {
        for (int i = 0; i < event_count; i++) {
            diag_format_event(i, line, (int)sizeof(line));
            append_str(buf, cap, line);
            append_str(buf, cap, "\n");
        }
    } else {
        append_str(buf, cap, "(no entries)\n");
    }

    return fs_write_file(path, (const u8 *)buf, (u32)k_strlen(buf)) ? 1 : 0;
}

static void cmd_diag(int argc, char **argv)
{
    if (argc >= 2 && str_eq_ci(argv[1], "save")) {
        if (argc > 3) {
            term_println("Usage: diag [save [PATH]]");
            return;
        }
        const char *path = (argc == 3 && argv[2] && argv[2][0])
                               ? argv[2]
                               : "/home/user/diag.txt";
        diag_run_all();
        int pass = diag_pass_count();
        char summary[64];
        str_copy(summary, "DIAGNOSTICS: ", (int)sizeof(summary));
        append_u32(summary, (int)sizeof(summary), (u32)pass);
        append_str(summary, (int)sizeof(summary), "/");
        append_u32(summary, (int)sizeof(summary), (u32)DIAG_CHECK_COUNT);
        append_str(summary, (int)sizeof(summary), " PASS");
        term_println(summary);

        char msg[144];
        if (diag_export_report(path)) {
            str_copy(msg, "Diagnostics saved to ", (int)sizeof(msg));
            append_str(msg, (int)sizeof(msg), path);
            term_println(msg);
            activity_note(msg);
            notify_post("Diagnostics", msg,
                        pass == DIAG_CHECK_COUNT ? NOTIFY_OK : NOTIFY_WARN);
        } else {
            str_copy(msg, "Failed to save diagnostics to ", (int)sizeof(msg));
            append_str(msg, (int)sizeof(msg), path);
            term_println(msg);
            notify_post("Diagnostics", msg, NOTIFY_ALERT);
        }
        return;
    }
    if (argc > 1) {
        term_println("Usage: diag [save [PATH]]");
        return;
    }

    diag_run_all();
    char line[144];
    for (int i = 0; i < DIAG_CHECK_COUNT; i++) {
        diag_format_row(i, line, (int)sizeof(line), NULL);
        term_println(line);
    }
    str_copy(line, "DIAGNOSTICS: ", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), (u32)diag_pass_count());
    append_str(line, (int)sizeof(line), "/");
    append_u32(line, (int)sizeof(line), (u32)DIAG_CHECK_COUNT);
    append_str(line, (int)sizeof(line), " PASS");
    term_println(line);
}

static void cmd_dmesg(void)
{
    int n = dmesg_count();
    if (n > 0) {
        for (int i = 0; i < n; i++) {
            char line[128];
            dmesg_format(i, line, (int)sizeof(line));
            term_println(line);
        }
        return;
    }
    if (event_count > 0) {
        for (int i = 0; i < event_count; i++) {
            char line[144];
            diag_format_event(i, line, (int)sizeof(line));
            term_println(line);
        }
        return;
    }
    term_println("Kernel log is empty.");
}
