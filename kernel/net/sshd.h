#ifndef VIBEOS_SSHD_H
#define VIBEOS_SSHD_H

#include <stddef.h>
#include <stdint.h>

#define SSHD_DEFAULT_PORT 22u
#define SSHD_MAX_CONNS    2

/* Output emitter passed into the exec callback. */
typedef void (*sshd_emit_fn)(void *emit_ctx, const char *data, size_t len);

/* Verify username + password. Return 1 if accepted, 0 if rejected. */
typedef int (*sshd_auth_fn)(const char *username, const char *password, void *cb_ctx);

/* Execute a shell command line and stream output via emit().
 * Returns process exit status (0 on success). */
typedef int (*sshd_exec_fn)(const char *username, const char *command,
                            sshd_emit_fn emit, void *emit_ctx, void *cb_ctx);

/* Optional diagnostic logger (may be NULL). */
typedef void (*sshd_log_fn)(const char *message, void *cb_ctx);

struct sshd_callbacks {
    sshd_auth_fn auth;
    sshd_exec_fn exec;
    sshd_log_fn  log;
    void        *cb_ctx;
};

struct sshd_stats {
    int      running;
    uint16_t port;
    uint32_t active_conns;
    uint32_t total_conns;
    uint32_t auth_ok;
    uint32_t auth_fail;
    int      has_host_key;
};

/* Mix entropy into the SSHD HMAC-SHA256 DRBG. */
void sshd_seed_entropy(const void *data, size_t len);

/* Register authentication, command execution, and optional logging callbacks. */
void sshd_set_callbacks(const struct sshd_callbacks *cb);

/* Load a 32-byte NIST P-256 private scalar (big-endian, 1 <= d < n).
 * Returns 1 on success, 0 if invalid. */
int sshd_set_host_key(const uint8_t priv32[32]);

/* Generate a fresh NIST P-256 host key using the internal DRBG and activate it.
 * If priv32_out != NULL, writes the 32-byte private scalar there.
 * Returns 1 on success, 0 on error. */
int sshd_generate_host_key(uint8_t priv32_out[32]);

/* Format the OpenSSH SHA256:<base64> host key fingerprint into out (needs >= 51 bytes).
 * Returns 1 on success, 0 if no host key is loaded or cap is too small. */
int sshd_host_key_fingerprint(char *out, size_t cap);

/* Start listening on TCP port (pass 0 for SSHD_DEFAULT_PORT).
 * Auto-generates a host key if none has been loaded yet.
 * Returns 0 on success, negative error code on failure. */
int sshd_start(uint16_t port);

/* Stop listening and cleanly disconnect all active SSH sessions. */
void sshd_stop(void);

/* Periodic service pump (call from kernel main loop after net_poll()). */
void sshd_service(void);

/* Query current daemon status and counters. */
void sshd_get_stats(struct sshd_stats *out);

#ifdef SSHD_HOST_TEST
/* Host-mode helpers used by tests/test-sshd.c to drive the exact protocol
 * engine over loopback POSIX TCP sockets and test crypto primitives. */
int      sshd_host_start_loopback(uint16_t port);
uint16_t sshd_host_bound_port(void);
int      sshd_host_poll_once(int timeout_ms);
int      sshd_test_ecdsa_sign(const uint8_t priv32[32], const uint8_t hash32[32],
                              uint8_t sig64_out[64]);
void     sshd_test_aes128_ctr(const uint8_t key16[16], uint8_t ctr16[16],
                              uint8_t *data, size_t len);
#endif

#endif /* VIBEOS_SSHD_H */
