/* Standalone end-to-end test harness for VibeOS SSH-2 Server (kernel/net/sshd.c).
 * Compiles the EXACT kernel/net/sshd.c protocol engine against third_party/bearssl
 * over loopback POSIX TCP sockets and tests it with the REAL host /usr/bin/ssh client.
 */

#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#include "sshd.h"
#include "bearssl_block.h"
#include "bearssl_ec.h"
#include "bearssl_hash.h"

#define TEST_USER "vibeuser"
#define TEST_PASS "vibe-secret-42"

static volatile int g_stop_server = 0;
static char g_askpass_path[128];

static void cleanup_askpass(void)
{
    if (g_askpass_path[0]) unlink(g_askpass_path);
}

static void fail(const char *msg)
{
    fprintf(stderr, "FAIL: %s\n", msg);
    exit(1);
}

/* ========================================================================= */
/* Mock VibeOS auth & shell callbacks for host testing                       */
/* ========================================================================= */

static int test_auth_cb(const char *user, const char *pass, void *ctx)
{
    (void)ctx;
    return strcmp(user, TEST_USER) == 0 && strcmp(pass, TEST_PASS) == 0;
}

static int test_exec_cb(const char *user, const char *cmd,
                        sshd_emit_fn emit, void *emit_ctx, void *ctx)
{
    (void)ctx;
    if (strcmp(cmd, "uname") == 0) {
        const char *s = "VibeOS 1.0 (sshd host test)\n";
        emit(emit_ctx, s, strlen(s));
        return 0;
    }
    if (strcmp(cmd, "whoami") == 0) {
        char buf[64];
        int n = snprintf(buf, sizeof(buf), "%s\n", user);
        if (n > 0) emit(emit_ctx, buf, (size_t)n);
        return 0;
    }
    if (strncmp(cmd, "echo ", 5) == 0) {
        emit(emit_ctx, cmd + 5, strlen(cmd + 5));
        emit(emit_ctx, "\n", 1);
        return 0;
    }
    if (strncmp(cmd, "slowecho ", 9) == 0) {
        struct timespec ts = { 0, 60000000L }; /* 60 ms to ensure real overlap */
        nanosleep(&ts, NULL);
        emit(emit_ctx, cmd + 9, strlen(cmd + 9));
        emit(emit_ctx, "\n", 1);
        return 0;
    }
    if (strcmp(cmd, "bigoutput") == 0) {
        for (int i = 0; i < 256; i++) {
            char line[64];
            int n = snprintf(line, sizeof(line), "line-%03d: 0123456789abcdef0123456789abcdef\n", i);
            emit(emit_ctx, line, (size_t)n);
        }
        return 0;
    }
    if (strcmp(cmd, "failcmd") == 0) {
        const char *s = "intentional error\n";
        emit(emit_ctx, s, strlen(s));
        return 42;
    }
    char buf[192];
    int n = snprintf(buf, sizeof(buf), "UNKNOWN COMMAND: %s\n", cmd);
    if (n > 0) emit(emit_ctx, buf, (size_t)n);
    return 0;
}

static void *server_thread_fn(void *arg)
{
    (void)arg;
    while (!g_stop_server) {
        (void)sshd_host_poll_once(15);
    }
    return NULL;
}

/* ========================================================================= */
/* Crypto unit tests (AES-128-CTR carry + RFC 6979 ECDSA-P256 vs BearSSL)    */
/* ========================================================================= */

static void test_aes_ctr_carry(void)
{
    uint8_t key[16];
    for (int i = 0; i < 16; i++) key[i] = (uint8_t)(0x10 + i);

    uint8_t ctr_init[16] = {
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
        0x88, 0x99, 0xAA, 0x01, 0xFF, 0xFF, 0xFF, 0xFE
    };
    uint8_t plain[64], ct[64], ref[64];
    for (int i = 0; i < 64; i++) plain[i] = (uint8_t)(i * 7 + 3);
    memcpy(ct, plain, 64);
    memcpy(ref, plain, 64);

    uint8_t ctr[16];
    memcpy(ctr, ctr_init, 16);
    sshd_test_aes128_ctr(key, ctr, ct, 64);

    /* Verify 128-bit counter incremented across 32-bit boundary to ...02 00000002. */
    uint8_t expected_ctr[16] = {
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
        0x88, 0x99, 0xAA, 0x02, 0x00, 0x00, 0x00, 0x02
    };
    if (memcmp(ctr, expected_ctr, 16) != 0) fail("AES-128-CTR 128-bit carry counter mismatch");

    /* Verify block-by-block against BearSSL direct calls with exact carried IVs. */
    br_aes_ct_ctr_keys ctx;
    br_aes_ct_ctr_init(&ctx, key, 16);
    uint8_t iv1[12], iv2[12];
    memcpy(iv1, ctr_init, 12);
    memcpy(iv2, expected_ctr, 12);
    br_aes_ct_ctr_run(&ctx, iv1, 0xFFFFFFFEu, ref + 0,  16);
    br_aes_ct_ctr_run(&ctx, iv1, 0xFFFFFFFFu, ref + 16, 16);
    br_aes_ct_ctr_run(&ctx, iv2, 0x00000000u, ref + 32, 16);
    br_aes_ct_ctr_run(&ctx, iv2, 0x00000001u, ref + 48, 16);
    if (memcmp(ct, ref, 64) != 0) fail("AES-128-CTR carry ciphertext mismatch");

    /* Verify decryption roundtrip. */
    memcpy(ctr, ctr_init, 16);
    sshd_test_aes128_ctr(key, ctr, ct, 64);
    if (memcmp(ct, plain, 64) != 0) fail("AES-128-CTR roundtrip mismatch");

    printf("[PASS] AES-128-CTR 128-bit BE counter carry across 0xFFFFFFFF\n");
}

static void test_ecdsa_p256_sign_verify(void)
{
    uint8_t priv[32];
    if (!sshd_generate_host_key(priv)) fail("sshd_generate_host_key failed");

    uint8_t pub[65];
    size_t qlen = br_ec_p256_m31.mulgen(pub, priv, 32, BR_EC_secp256r1);
    if (qlen != 65 || pub[0] != 0x04) fail("P-256 public key derivation failed");

    br_ec_public_key pk;
    pk.curve = BR_EC_secp256r1;
    pk.q = pub;
    pk.qlen = 65;

    const char *msgs[] = {
        "sample",
        "VibeOS SSH-2 RFC 6979 test vector",
        "",
        "0123456789abcdef0123456789abcdef0123456789abcdef",
        "edge-case-1",
        "edge-case-2"
    };
    for (size_t i = 0; i < sizeof(msgs) / sizeof(msgs[0]); i++) {
        br_sha256_context h;
        uint8_t digest[32], sig1[64], sig2[64];
        br_sha256_init(&h);
        br_sha256_update(&h, msgs[i], strlen(msgs[i]));
        br_sha256_out(&h, digest);

        if (!sshd_test_ecdsa_sign(priv, digest, sig1)) fail("ecdsa sign failed");
        if (!sshd_test_ecdsa_sign(priv, digest, sig2)) fail("ecdsa sign #2 failed");
        if (memcmp(sig1, sig2, 64) != 0) fail("RFC 6979 ECDSA not deterministic");

        if (br_ecdsa_i31_vrfy_raw(&br_ec_p256_m31, digest, 32, &pk, sig1, 64) != 1) {
            fail("BearSSL rejected our ECDSA-P256 signature");
        }
        sig1[63] ^= 0x01;
        if (br_ecdsa_i31_vrfy_raw(&br_ec_p256_m31, digest, 32, &pk, sig1, 64) != 0) {
            fail("BearSSL accepted corrupted ECDSA-P256 signature");
        }
    }

    /* Also test boundary hashes: 1 (minimal non-zero) and all-0xFF (> n). */
    uint8_t edge[2][32];
    memset(edge[0], 0x00, 32);
    edge[0][31] = 0x01;
    memset(edge[1], 0xFF, 32);
    for (int i = 0; i < 2; i++) {
        uint8_t sig[64];
        if (!sshd_test_ecdsa_sign(priv, edge[i], sig)) fail("edge hash sign failed");
        if (br_ecdsa_i31_vrfy_raw(&br_ec_p256_m31, edge[i], 32, &pk, sig, 64) != 1) {
            fail("BearSSL rejected edge hash ECDSA signature");
        }
    }

    char fp[64];
    if (!sshd_host_key_fingerprint(fp, sizeof(fp)) ||
        strncmp(fp, "SHA256:", 7) != 0 || strlen(fp) != 50) {
        fail("invalid host key fingerprint");
    }
    printf("[PASS] ECDSA-P256 RFC 6979 signing verified by BearSSL (%s)\n", fp);
}

/* ========================================================================= */
/* Subprocess runner for real /usr/bin/ssh                                   */
/* ========================================================================= */

static void create_askpass_helper(void)
{
    snprintf(g_askpass_path, sizeof(g_askpass_path),
             "/tmp/vibeos-sshd-askpass-%ld.sh", (long)getpid());
    int fd = open(g_askpass_path, O_WRONLY | O_CREAT | O_TRUNC, 0700);
    if (fd < 0) fail("failed to create askpass script");
    const char *script = "#!/bin/sh\nprintf '%s\\n' \"$TEST_SSHD_PW\"\n";
    if (write(fd, script, strlen(script)) != (ssize_t)strlen(script)) {
        close(fd);
        fail("failed to write askpass script");
    }
    close(fd);
    atexit(cleanup_askpass);
}

static size_t read_all_fd(int fd, char *buf, size_t cap)
{
    size_t got = 0;
    while (got + 1 < cap) {
        ssize_t n = read(fd, buf + got, cap - 1 - got);
        if (n > 0) got += (size_t)n;
        else if (n == 0) break;
        else if (errno != EINTR) break;
    }
    buf[got] = '\0';
    return got;
}

static int run_ssh_cmd(uint16_t port, const char *password, int verbose,
                       int disable_tty, const char *stdin_data, const char *remote_cmd,
                       char *stdout_buf, size_t stdout_cap,
                       char *stderr_buf, size_t stderr_cap)
{
    int in_pipe[2] = {-1, -1}, out_pipe[2] = {-1, -1}, err_pipe[2] = {-1, -1};
    if (pipe(in_pipe) < 0 || pipe(out_pipe) < 0 || pipe(err_pipe) < 0) fail("pipe failed");

    pid_t pid = fork();
    if (pid < 0) fail("fork failed");
    if (pid == 0) {
        dup2(in_pipe[0], STDIN_FILENO);
        dup2(out_pipe[1], STDOUT_FILENO);
        dup2(err_pipe[1], STDERR_FILENO);
        close(in_pipe[0]); close(in_pipe[1]);
        close(out_pipe[0]); close(out_pipe[1]);
        close(err_pipe[0]); close(err_pipe[1]);

        setenv("SSH_ASKPASS", g_askpass_path, 1);
        setenv("SSH_ASKPASS_REQUIRE", "force", 1);
        setenv("DISPLAY", "none", 1);
        setenv("TEST_SSHD_PW", password, 1);

        char port_str[16];
        snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);
        char target[64];
        snprintf(target, sizeof(target), "%s@127.0.0.1", TEST_USER);

        const char *argv[32];
        int ac = 0;
        argv[ac++] = "/usr/bin/ssh";
        if (verbose) argv[ac++] = "-v";
        if (disable_tty) argv[ac++] = "-T";
        argv[ac++] = "-p";
        argv[ac++] = port_str;
        argv[ac++] = "-F";
        argv[ac++] = "/dev/null";
        argv[ac++] = "-o"; argv[ac++] = "StrictHostKeyChecking=no";
        argv[ac++] = "-o"; argv[ac++] = "UserKnownHostsFile=/dev/null";
        argv[ac++] = "-o"; argv[ac++] = "PubkeyAuthentication=no";
        argv[ac++] = "-o"; argv[ac++] = "PreferredAuthentications=password";
        argv[ac++] = "-o"; argv[ac++] = "NumberOfPasswordPrompts=1";
        argv[ac++] = "-o"; argv[ac++] = "ConnectTimeout=5";
        argv[ac++] = target;
        if (remote_cmd) argv[ac++] = remote_cmd;
        argv[ac] = NULL;

        execv("/usr/bin/ssh", (char *const *)argv);
        _exit(127);
    }

    close(in_pipe[0]);
    close(out_pipe[1]);
    close(err_pipe[1]);

    if (stdin_data) {
        size_t len = strlen(stdin_data), off = 0;
        while (off < len) {
            ssize_t w = write(in_pipe[1], stdin_data + off, len - off);
            if (w <= 0) break;
            off += (size_t)w;
        }
    }
    close(in_pipe[1]);

    /* Drain stdout and stderr concurrently using poll() so neither pipe blocks. */
    size_t out_len = 0, err_len = 0;
    int out_open = 1, err_open = 1;
    if (stdout_buf && stdout_cap) stdout_buf[0] = '\0';
    if (stderr_buf && stderr_cap) stderr_buf[0] = '\0';

    while (out_open || err_open) {
        struct pollfd pfds[2];
        nfds_t n = 0;
        int out_idx = -1, err_idx = -1;
        if (out_open) { out_idx = (int)n; pfds[n].fd = out_pipe[0]; pfds[n].events = POLLIN; pfds[n].revents = 0; n++; }
        if (err_open) { err_idx = (int)n; pfds[n].fd = err_pipe[0]; pfds[n].events = POLLIN; pfds[n].revents = 0; n++; }
        if (poll(pfds, n, 10000) <= 0) break;
        if (out_idx >= 0 && pfds[out_idx].revents) {
            char tmp[1024];
            ssize_t r = read(out_pipe[0], tmp, sizeof(tmp));
            if (r > 0) {
                if (stdout_buf && out_len + 1 < stdout_cap) {
                    size_t take = (size_t)r;
                    if (take > stdout_cap - 1 - out_len) take = stdout_cap - 1 - out_len;
                    memcpy(stdout_buf + out_len, tmp, take);
                    out_len += take;
                    stdout_buf[out_len] = '\0';
                }
            } else out_open = 0;
        }
        if (err_idx >= 0 && pfds[err_idx].revents) {
            char tmp[1024];
            ssize_t r = read(err_pipe[0], tmp, sizeof(tmp));
            if (r > 0) {
                if (stderr_buf && err_len + 1 < stderr_cap) {
                    size_t take = (size_t)r;
                    if (take > stderr_cap - 1 - err_len) take = stderr_cap - 1 - err_len;
                    memcpy(stderr_buf + err_len, tmp, take);
                    err_len += take;
                    stderr_buf[err_len] = '\0';
                }
            } else err_open = 0;
        }
    }
    close(out_pipe[0]);
    close(err_pipe[0]);

    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -2;
}

/* ========================================================================= */
/* Interactive PTY shell test using real /usr/bin/ssh -tt                    */
/* ========================================================================= */

static int pty_wait_for(int master_fd, const char *needle, char *accum,
                        size_t *accum_len, size_t cap, int timeout_ms)
{
    struct timespec start, now;
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (;;) {
        if (strstr(accum, needle) != NULL) return 1;
        clock_gettime(CLOCK_MONOTONIC, &now);
        int elapsed = (int)((now.tv_sec - start.tv_sec) * 1000 +
                            (now.tv_nsec - start.tv_nsec) / 1000000);
        if (elapsed >= timeout_ms) return 0;

        struct pollfd pfd = { master_fd, POLLIN, 0 };
        int rc = poll(&pfd, 1, timeout_ms - elapsed);
        if (rc <= 0) continue;
        if (pfd.revents & POLLIN) {
            char tmp[512];
            ssize_t r = read(master_fd, tmp, sizeof(tmp));
            if (r > 0 && *accum_len + 1 < cap) {
                size_t take = (size_t)r;
                if (take > cap - 1 - *accum_len) take = cap - 1 - *accum_len;
                memcpy(accum + *accum_len, tmp, take);
                *accum_len += take;
                accum[*accum_len] = '\0';
            } else if (r <= 0) {
                return strstr(accum, needle) != NULL;
            }
        }
        if (pfd.revents & POLLHUP) {
            return strstr(accum, needle) != NULL;
        }
    }
}

static void pty_write_all(int fd, const char *s)
{
    size_t len = strlen(s), off = 0;
    while (off < len) {
        ssize_t w = write(fd, s + off, len - off);
        if (w <= 0) fail("PTY write failed");
        off += (size_t)w;
    }
}

static void test_interactive_pty_shell(uint16_t port)
{
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) < 0 || unlockpt(master) < 0) fail("openpt failed");
    const char *slave_name = ptsname(master);
    if (!slave_name) fail("ptsname failed");

    pid_t pid = fork();
    if (pid < 0) fail("fork failed for PTY test");
    if (pid == 0) {
        close(master);
        setsid();
        int slave = open(slave_name, O_RDWR);
        if (slave < 0) _exit(126);
        (void)ioctl(slave, TIOCSCTTY, 0);
        dup2(slave, STDIN_FILENO);
        dup2(slave, STDOUT_FILENO);
        dup2(slave, STDERR_FILENO);
        if (slave > 2) close(slave);

        unsetenv("SSH_ASKPASS");
        unsetenv("SSH_ASKPASS_REQUIRE");
        unsetenv("DISPLAY");

        char port_str[16], target[64];
        snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);
        snprintf(target, sizeof(target), "%s@127.0.0.1", TEST_USER);

        char *const argv[] = {
            "/usr/bin/ssh", "-tt", "-p", port_str,
            "-F", "/dev/null",
            "-o", "StrictHostKeyChecking=no",
            "-o", "UserKnownHostsFile=/dev/null",
            "-o", "PubkeyAuthentication=no",
            "-o", "PreferredAuthentications=password",
            "-o", "NumberOfPasswordPrompts=1",
            "-o", "ConnectTimeout=5",
            target, NULL
        };
        execv("/usr/bin/ssh", argv);
        _exit(127);
    }

    char log[8192];
    size_t log_len = 0;
    log[0] = '\0';

    if (!pty_wait_for(master, "password:", log, &log_len, sizeof(log), 5000)) {
        fprintf(stderr, "PTY output so far:\n%s\n", log);
        fail("PTY: did not receive OpenSSH password prompt");
    }
    pty_write_all(master, TEST_PASS "\n");

    if (!pty_wait_for(master, TEST_USER "@vibeos> ", log, &log_len, sizeof(log), 5000)) {
        fprintf(stderr, "PTY output so far:\n%s\n", log);
        fail("PTY: did not receive VibeOS shell banner/prompt");
    }

    /* 1. Run `uname` */
    pty_write_all(master, "uname\r");
    if (!pty_wait_for(master, "VibeOS 1.0 (sshd host test)", log, &log_len, sizeof(log), 5000)) {
        fprintf(stderr, "PTY output so far:\n%s\n", log);
        fail("PTY: uname output missing");
    }

    /* 2. Test Backspace line editing */
    pty_write_all(master, "echx\x7fo pty-edit-ok\r");
    if (!pty_wait_for(master, "pty-edit-ok", log, &log_len, sizeof(log), 5000)) {
        fprintf(stderr, "PTY output so far:\n%s\n", log);
        fail("PTY: backspace editing failed");
    }

    /* 3. Test Ctrl+C line cancel */
    pty_write_all(master, "abortline\x03");
    if (!pty_wait_for(master, "^C", log, &log_len, sizeof(log), 5000)) {
        fprintf(stderr, "PTY output so far:\n%s\n", log);
        fail("PTY: Ctrl+C cancel failed");
    }

    /* 4. Exit cleanly */
    pty_write_all(master, "exit\r");
    if (!pty_wait_for(master, "logout", log, &log_len, sizeof(log), 5000)) {
        fprintf(stderr, "PTY output so far:\n%s\n", log);
        fail("PTY: logout message missing");
    }

    /* Drain remainder until EOF */
    char drain[512];
    while (read(master, drain, sizeof(drain)) > 0) {}
    close(master);

    int status = 0;
    if (waitpid(pid, &status, 0) < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        fprintf(stderr, "PTY exit status=%d, log:\n%s\n", status, log);
        fail("PTY: ssh exited with non-zero status");
    }
    printf("[PASS] Interactive PTY shell via real /usr/bin/ssh -tt (prompt, uname, backspace, Ctrl+C, exit)\n");
}

/* ========================================================================= */
/* Concurrent connections test                                               */
/* ========================================================================= */

static void test_concurrent_connections(uint16_t port)
{
    int p1[2], p2[2];
    if (pipe(p1) < 0 || pipe(p2) < 0) fail("pipe failed");

    pid_t pids[2];
    const char *cmds[2] = { "slowecho concurrent-alpha", "slowecho concurrent-beta" };
    int *pipes[2] = { p1, p2 };

    for (int i = 0; i < 2; i++) {
        pids[i] = fork();
        if (pids[i] < 0) fail("fork failed");
        if (pids[i] == 0) {
            close(pipes[i][0]);
            dup2(pipes[i][1], STDOUT_FILENO);
            close(pipes[i][1]);
            int devnull = open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDERR_FILENO);
                if (devnull > 2) close(devnull);
            }
            setenv("SSH_ASKPASS", g_askpass_path, 1);
            setenv("SSH_ASKPASS_REQUIRE", "force", 1);
            setenv("DISPLAY", "none", 1);
            setenv("TEST_SSHD_PW", TEST_PASS, 1);
            char port_str[16], target[64];
            snprintf(port_str, sizeof(port_str), "%u", (unsigned)port);
            snprintf(target, sizeof(target), "%s@127.0.0.1", TEST_USER);
            char *const argv[] = {
                "/usr/bin/ssh", "-p", port_str,
                "-F", "/dev/null",
                "-o", "StrictHostKeyChecking=no",
                "-o", "UserKnownHostsFile=/dev/null",
                "-o", "PubkeyAuthentication=no",
                "-o", "PreferredAuthentications=password",
                "-o", "NumberOfPasswordPrompts=1",
                "-o", "ConnectTimeout=5",
                target, (char *)cmds[i], NULL
            };
            execv("/usr/bin/ssh", argv);
            _exit(127);
        }
        close(pipes[i][1]);
    }

    char out1[256], out2[256];
    read_all_fd(p1[0], out1, sizeof(out1));
    read_all_fd(p2[0], out2, sizeof(out2));
    close(p1[0]);
    close(p2[0]);

    for (int i = 0; i < 2; i++) {
        int st = 0;
        if (waitpid(pids[i], &st, 0) < 0 || !WIFEXITED(st) || WEXITSTATUS(st) != 0) {
            fail("concurrent ssh client exited non-zero");
        }
    }
    if (strcmp(out1, "concurrent-alpha\n") != 0 || strcmp(out2, "concurrent-beta\n") != 0) {
        fprintf(stderr, "out1='%s' out2='%s'\n", out1, out2);
        fail("concurrent ssh output mismatch");
    }
    printf("[PASS] 2 concurrent real OpenSSH sessions completed simultaneously\n");
}

/* ========================================================================= */
/* Main                                                                      */
/* ========================================================================= */

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    create_askpass_helper();

    /* 1. Crypto self-tests */
    test_aes_ctr_carry();
    test_ecdsa_p256_sign_verify();

    /* 2. Start real sshd.c loopback listener on ephemeral port */
    struct sshd_callbacks cb = { test_auth_cb, test_exec_cb, NULL, NULL };
    sshd_set_callbacks(&cb);
    if (sshd_host_start_loopback(0) != 0) fail("sshd_host_start_loopback failed");
    uint16_t port = sshd_host_bound_port();
    char expected_fp[64];
    if (!sshd_host_key_fingerprint(expected_fp, sizeof(expected_fp))) {
        fail("sshd_host_key_fingerprint failed");
    }

    pthread_t srv;
    if (pthread_create(&srv, NULL, server_thread_fn, NULL) != 0) fail("pthread_create failed");

    /* 3. Real OpenSSH exec + verbose handshake inspection + fingerprint match */
    char out[16384], err[16384];
    int rc = run_ssh_cmd(port, TEST_PASS, 1, 0, NULL, "echo hello from vibeos",
                         out, sizeof(out), err, sizeof(err));
    if (rc != 0 || strcmp(out, "hello from vibeos\n") != 0) {
        fprintf(stderr, "rc=%d\nstdout=%s\nstderr=%s\n", rc, out, err);
        fail("OpenSSH exec test failed");
    }
    if (strstr(err, expected_fp) == NULL) {
        fprintf(stderr, "expected fp: %s\nstderr:\n%s\n", expected_fp, err);
        fail("OpenSSH host key fingerprint did not match sshd_host_key_fingerprint()");
    }
    printf("[PASS] Real /usr/bin/ssh exec (default OpenSSH algos, verified %s)\n", expected_fp);
    /* Print key negotiated algorithm lines from OpenSSH -v output. */
    for (char *line = err; line && *line; ) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        if (strstr(line, "Remote protocol version") ||
            strstr(line, "kex: algorithm:") ||
            strstr(line, "kex: host key algorithm:") ||
            strstr(line, "kex: server->client cipher:") ||
            strstr(line, "kex: client->server cipher:") ||
            strstr(line, "Server host key:") ||
            strstr(line, "Authenticated to")) {
            printf("       %s\n", line);
        }
        line = nl ? nl + 1 : NULL;
    }

    /* 4. Non-zero exit-status propagation */
    rc = run_ssh_cmd(port, TEST_PASS, 0, 0, NULL, "failcmd",
                     out, sizeof(out), err, sizeof(err));
    if (rc != 42 || strcmp(out, "intentional error\n") != 0) {
        fprintf(stderr, "rc=%d out='%s' err='%s'\n", rc, out, err);
        fail("OpenSSH exit-status propagation failed");
    }
    printf("[PASS] Real /usr/bin/ssh exec exit-status=42 propagation\n");

    /* 5. Large multi-packet streaming output (> 8 KiB) */
    rc = run_ssh_cmd(port, TEST_PASS, 0, 0, NULL, "bigoutput",
                     out, sizeof(out), err, sizeof(err));
    if (rc != 0) {
        fprintf(stderr, "bigoutput rc=%d err=%s\n", rc, err);
        fail("bigoutput failed");
    }
    char expected_big[16384];
    size_t eoff = 0;
    for (int i = 0; i < 256; i++) {
        eoff += (size_t)snprintf(expected_big + eoff, sizeof(expected_big) - eoff,
                                 "line-%03d: 0123456789abcdef0123456789abcdef\n", i);
    }
    if (strlen(out) != eoff || memcmp(out, expected_big, eoff) != 0) {
        fprintf(stderr, "bigoutput len=%zu expected=%zu\n", strlen(out), eoff);
        fail("bigoutput content mismatch");
    }
    printf("[PASS] Large multi-packet encrypted streaming (%zu bytes exact)\n", eoff);

    /* 6. Wrong password rejection */
    rc = run_ssh_cmd(port, "totally-wrong-password", 0, 0, NULL, "uname",
                     out, sizeof(out), err, sizeof(err));
    if (rc == 0) fail("OpenSSH unexpectedly succeeded with wrong password");
    struct sshd_stats st;
    sshd_get_stats(&st);
    if (st.auth_fail < 1) fail("auth_fail counter did not increment");
    printf("[PASS] Wrong password rejected (exit=%d, auth_fail=%u)\n", rc, st.auth_fail);

    /* 7. Non-PTY piped shell (`ssh -T`) */
    rc = run_ssh_cmd(port, TEST_PASS, 0, 1, "uname\nwhoami\n", NULL,
                     out, sizeof(out), err, sizeof(err));
    if (rc != 0 || strcmp(out, "VibeOS 1.0 (sshd host test)\nvibeuser\n") != 0) {
        fprintf(stderr, "ssh -T rc=%d out='%s' err='%s'\n", rc, out, err);
        fail("Non-PTY piped shell test failed");
    }
    printf("[PASS] Non-PTY piped shell via real /usr/bin/ssh -T\n");

    /* 8. Interactive PTY shell (`ssh -tt`) */
    test_interactive_pty_shell(port);

    /* 9. Two concurrent OpenSSH connections */
    test_concurrent_connections(port);

    g_stop_server = 1;
    pthread_join(srv, NULL);
    sshd_get_stats(&st);
    sshd_stop();

    printf("\nALL SSH-2 SERVER TESTS PASSED! (total_conns=%u auth_ok=%u auth_fail=%u)\n",
           st.total_conns, st.auth_ok, st.auth_fail);
    return 0;
}
