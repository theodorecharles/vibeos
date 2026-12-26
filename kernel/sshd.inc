/* Kernel integration for the VibeOS SSH-2 server (kernel/net/sshd.c).
 * Hooks SSH authentication into VibeOS accounts (kernel/accounts.inc),
 * captures VibeOS shell command output via shell_captures[], persists the
 * ECDSA P-256 host key in /etc/ssh_host_ecdsa_key, and provides the
 * `sshd [start|stop|status|port N|keygen]` shell command. */

#include "net/sshd.h"

#define SSHD_HOSTKEY_PATH "/etc/ssh_host_ecdsa_key"
#define SSHD_HOSTKEY_LEN  36u

static u16 sshd_cfg_port = (u16)SSHD_DEFAULT_PORT;
static int sshd_want_running = 1;
static int sshd_inited;
static int sshd_in_exec;

static void sshd_seed_kernel_entropy(void)
{
    u32 sample[8];
    const u8 regs[] = { 0, 2, 4, 7, 8, 9 };
    for (int i = 0; i < 6; i++) {
        u32 lo, hi;
        __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
        sample[i] = ((u32)rtc_read(regs[i]) << 24) ^ lo ^ (hi << 7) ^ platform_ticks_ms();
    }
    sample[6] = platform_ticks_ms();
    sample[7] = (u32)(account_total + 1);
    sshd_seed_entropy(sample, sizeof(sample));
    account_wipe(sample, sizeof(sample));
}

static int sshd_save_host_key_file(const u8 priv32[32])
{
    u8 blob[SSHD_HOSTKEY_LEN];
    blob[0] = 'V';
    blob[1] = 'S';
    blob[2] = 'H';
    blob[3] = '1';
    k_memcpy(blob + 4, priv32, 32);
    int ok = fs_write_file(SSHD_HOSTKEY_PATH, blob, SSHD_HOSTKEY_LEN);
    account_wipe(blob, sizeof(blob));
    return ok;
}

static int sshd_load_or_create_host_key(void)
{
    u8 blob[SSHD_HOSTKEY_LEN];
    u32 size = 0;
    if (fs_read_file(SSHD_HOSTKEY_PATH, blob, sizeof(blob), &size) &&
        size == SSHD_HOSTKEY_LEN &&
        blob[0] == 'V' && blob[1] == 'S' && blob[2] == 'H' && blob[3] == '1') {
        int ok = sshd_set_host_key(blob + 4);
        account_wipe(blob, sizeof(blob));
        if (ok) return 1;
    }
    account_wipe(blob, sizeof(blob));

    u8 priv[32];
    if (!sshd_generate_host_key(priv)) return 0;
    (void)sshd_save_host_key_file(priv);
    account_wipe(priv, sizeof(priv));
    return 1;
}

static void sshd_kernel_log(const char *msg, void *ctx)
{
    (void)ctx;
    serial_puts("sshd: ");
    serial_puts(msg ? msg : "");
    serial_puts("\n");
#ifdef VIBE_KLOG_ENUMS_DEFINED
    if (msg && *msg) klog_emit(KLOG_INFO, KLOG_SSH, msg);
#endif
}

/* Authenticate against real VibeOS accounts stored in accounts.inc.
 * Preserves VibeOS's single-mounted-home-volume isolation by matching the
 * currently mounted account (whether desktop is active or locked). */
static int sshd_kernel_auth(const char *username, const char *password, void *ctx)
{
    (void)ctx;
    if (!username || !password || account_total <= 0) return 0;

    int active = account_current() >= 0 ? account_current() : account_locked_user;
    int idx = -1;
    for (int i = 0; i < account_total; i++) {
        if (str_eq_ci(account_records[i].name, username)) {
            idx = i;
            break;
        }
    }
    if (idx < 0) return 0;
    if (active < 0 || idx != active) return 0;

    u32 misses = account_failures[idx];
    if (misses && platform_ticks_ms() - account_failed_at[idx] < (1000u << (misses - 1u))) {
        return 0;
    }

    const struct AccountRecord *r = &account_records[idx];
    int len = account_password_length(password);
    int match = 0;
    if (len >= ACCOUNT_PASSWORD_MIN) {
        u8 digest[32];
        account_derive(password, (u32)len, r->salt, r->rounds, digest);
        volatile u32 different = 0;
        for (u32 i = 0; i < sizeof(digest); i++) different |= digest[i] ^ r->verifier[i];
        match = (different == 0);
        account_wipe(digest, sizeof(digest));
    }

    if (!match) {
        account_failed_at[idx] = platform_ticks_ms();
        if (misses < 6u) account_failures[idx]++;
#ifdef VIBE_KLOG_ENUMS_DEFINED
        telem_inc_ssh_auth_fail();
#endif
        return 0;
    }
    account_failures[idx] = 0;
#ifdef VIBE_KLOG_ENUMS_DEFINED
    telem_inc_ssh_auth_ok();
#endif
    return 1;
}

static int sshd_kernel_exec(const char *username, const char *command,
                            sshd_emit_fn emit, void *emit_ctx, void *cb_ctx)
{
    (void)username;
    (void)cb_ctx;
    if (!command || !*command) return 0;
    if (shell_capture_depth >= SHELL_SCRIPT_MAX + 1) {
        emit(emit_ctx, "ERROR: SHELL CAPTURE BUSY\n", 26u);
        return 1;
    }

    char line[INPUT_MAX];
    str_copy(line, command, (int)sizeof(line));

    char *saved_capture = shell_output_capture;
    u32 saved_size = shell_output_size;
    int saved_overflow = shell_output_overflow;
    char *capture = shell_captures[shell_capture_depth++];

    shell_output_capture = capture;
    shell_output_size = 0;
    shell_output_overflow = 0;
#ifdef VIBE_KLOG_ENUMS_DEFINED
    telem_inc_ssh_cmd();
#endif
    sshd_in_exec = 1;
    shell_execute(line);
    sshd_in_exec = 0;

    u32 size = shell_output_size;
    int overflow = shell_output_overflow;

    shell_output_capture = saved_capture;
    shell_output_size = saved_size;
    shell_output_overflow = saved_overflow;
    shell_capture_depth--;

    if (size > 0) emit(emit_ctx, capture, (size_t)size);
    if (overflow) emit(emit_ctx, "\n[output truncated]\n", 20u);
    return 0;
}

static void sshd_log_listening(void)
{
    char line[128], fp[64];
    str_copy(line, "SSHD listening on port ", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), sshd_cfg_port);
    if (sshd_host_key_fingerprint(fp, sizeof(fp))) {
        append_str(line, (int)sizeof(line), " (");
        append_str(line, (int)sizeof(line), fp);
        append_str(line, (int)sizeof(line), ")");
    }
    serial_puts(line);
    serial_puts("\n");
    activity_note(line);
}

static void sshd_kernel_init(void)
{
    if (sshd_inited) return;
    sshd_seed_kernel_entropy();

    struct sshd_callbacks cb;
    cb.auth = sshd_kernel_auth;
    cb.exec = sshd_kernel_exec;
    cb.log = sshd_kernel_log;
    cb.cb_ctx = NULL;
    sshd_set_callbacks(&cb);

    (void)sshd_load_or_create_host_key();
    sshd_inited = 1;
    sshd_want_running = 1;

    if (net_ready() && sshd_start(sshd_cfg_port) == 0) {
        sshd_log_listening();
    }
}

static void sshd_poll(void)
{
    if (!sshd_inited || sshd_in_exec) return;
    if (sshd_want_running) {
        struct sshd_stats st;
        sshd_get_stats(&st);
        if (!st.running && net_ready()) {
            if (sshd_start(sshd_cfg_port) == 0) {
                sshd_log_listening();
            }
        }
    }
    sshd_service();
}

static int sshd_parse_port(const char *s, u16 *out)
{
    if (!s || !*s) return 0;
    u32 v = 0;
    for (const char *p = s; *p; p++) {
        if (*p < '0' || *p > '9') return 0;
        v = v * 10u + (u32)(*p - '0');
        if (v > 65535u) return 0;
    }
    if (v == 0) return 0;
    *out = (u16)v;
    return 1;
}

static void cmd_sshd_status(void)
{
    struct sshd_stats st;
    sshd_get_stats(&st);

    char line[128], fp[64];
    str_copy(line, "SSHD: ", (int)sizeof(line));
    if (st.running) {
        append_str(line, (int)sizeof(line), "RUNNING on port ");
        append_u32(line, (int)sizeof(line), st.port);
    } else if (sshd_want_running && net_acquiring_address()) {
        append_str(line, (int)sizeof(line), "WAITING FOR NETWORK (port ");
        append_u32(line, (int)sizeof(line), sshd_cfg_port);
        append_str(line, (int)sizeof(line), ")");
    } else {
        append_str(line, (int)sizeof(line), "STOPPED (port ");
        append_u32(line, (int)sizeof(line), sshd_cfg_port);
        append_str(line, (int)sizeof(line), ")");
    }
    term_println(line);

    str_copy(line, "CONNECTIONS: active ", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), st.active_conns);
    append_str(line, (int)sizeof(line), "  total ");
    append_u32(line, (int)sizeof(line), st.total_conns);
    append_str(line, (int)sizeof(line), "  auth ok ");
    append_u32(line, (int)sizeof(line), st.auth_ok);
    append_str(line, (int)sizeof(line), "  fail ");
    append_u32(line, (int)sizeof(line), st.auth_fail);
    term_println(line);

    if (sshd_host_key_fingerprint(fp, sizeof(fp))) {
        str_copy(line, "HOST KEY (ecdsa-sha2-nistp256): ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), fp);
        term_println(line);
    } else {
        term_println("HOST KEY: not generated");
    }
}

static void cmd_sshd(int argc, char **argv)
{
    if (!sshd_inited) sshd_kernel_init();

    if (argc == 1 || (argc == 2 && str_eq_ci(argv[1], "status"))) {
        cmd_sshd_status();
        return;
    }

    if (argc == 2 && str_eq_ci(argv[1], "start")) {
        if (!net_ready() && !net_acquiring_address()) {
            term_println(net_status());
            return;
        }
        sshd_want_running = 1;
        if (net_ready()) {
            struct sshd_stats st;
            sshd_get_stats(&st);
            if (st.running) {
                term_println("SSHD ALREADY RUNNING");
            } else if (sshd_start(sshd_cfg_port) == 0) {
                sshd_log_listening();
                cmd_sshd_status();
            } else {
                term_println("ERROR: FAILED TO START SSHD");
            }
        } else {
            char line[80];
            str_copy(line, "SSHD ARMED ON PORT ", (int)sizeof(line));
            append_u32(line, (int)sizeof(line), sshd_cfg_port);
            append_str(line, (int)sizeof(line), "; WAITING FOR NETWORK");
            term_println(line);
        }
        return;
    }

    if (argc == 2 && str_eq_ci(argv[1], "stop")) {
#if !__STDC_HOSTED__
        if (account_count() > 0 && account_current() != 0) {
            term_println("sshd: administrator sign-in required.");
            return;
        }
#endif
        if (sshd_in_exec) {
            term_println("Cannot stop sshd from inside an active SSH session.");
            return;
        }
        sshd_want_running = 0;
        sshd_stop();
        term_println("SSHD STOPPED");
        return;
    }

    if (argc == 3 && str_eq_ci(argv[1], "port")) {
#if !__STDC_HOSTED__
        if (account_count() > 0 && account_current() != 0) {
            term_println("sshd: administrator sign-in required.");
            return;
        }
#endif
        u16 new_port = 0;
        if (!sshd_parse_port(argv[2], &new_port)) {
            term_println("USAGE: SSHD PORT 1-65535");
            return;
        }
        if (sshd_in_exec) {
            term_println("Cannot change sshd port from inside an active SSH session.");
            return;
        }
        sshd_cfg_port = new_port;
        struct sshd_stats st;
        sshd_get_stats(&st);
        if (st.running) {
            if (sshd_start(sshd_cfg_port) == 0) {
                sshd_log_listening();
                cmd_sshd_status();
            } else {
                term_println("ERROR: FAILED TO BIND NEW PORT");
            }
        } else {
            char line[64];
            str_copy(line, "SSHD PORT SET TO ", (int)sizeof(line));
            append_u32(line, (int)sizeof(line), sshd_cfg_port);
            term_println(line);
        }
        return;
    }

    if (argc == 2 && str_eq_ci(argv[1], "keygen")) {
#if !__STDC_HOSTED__
        if (account_count() > 0 && account_current() != 0) {
            term_println("sshd: administrator sign-in required.");
            return;
        }
#endif
        sshd_seed_kernel_entropy();
        u8 priv[32];
        if (!sshd_generate_host_key(priv)) {
            term_println("ERROR: KEY GENERATION FAILED");
            return;
        }
        int saved = sshd_save_host_key_file(priv);
        account_wipe(priv, sizeof(priv));
        char line[128], fp[64];
        if (sshd_host_key_fingerprint(fp, sizeof(fp))) {
            str_copy(line, "NEW HOST KEY: ", (int)sizeof(line));
            append_str(line, (int)sizeof(line), fp);
            term_println(line);
        }
        term_println(saved ? "HOST KEY SAVED TO /etc/ssh_host_ecdsa_key"
                           : "HOST KEY ACTIVE FOR THIS SESSION; SAVE FAILED");
        return;
    }

    term_println("Usage: sshd [start|stop|status|port N|keygen]");
}
