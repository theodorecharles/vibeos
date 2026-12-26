/* RFC 4253 / 4252 / 4254 / 5656 / 8731 SSH-2 Server for VibeOS.
 *
 * Algorithms:
 *   KEX:         curve25519-sha256, curve25519-sha256@libssh.org
 *                (+ kex-strict-s-v00@openssh.com on initial KEX)
 *   Host key:    ecdsa-sha2-nistp256 (RFC 5656, RFC 6979 deterministic ECDSA)
 *   Cipher:      aes128-ctr (RFC 4344, full 128-bit BE counter)
 *   MAC:         hmac-sha2-256 (RFC 6668)
 *   Compression: none
 *   Auth:        password (RFC 4252)
 *   Channels:    session (pty-req, window-change, env, shell, exec)
 */

#ifdef SSHD_HOST_TEST
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif

#include "sshd.h"

#include "bearssl_block.h"
#include "bearssl_ec.h"
#include "bearssl_hash.h"
#include "bearssl_hmac.h"
#include "bearssl_rand.h"

#ifdef SSHD_HOST_TEST
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#else
#include "lwip/tcp.h"
#include "runtime.h"
extern unsigned int platform_ticks_ms(void);
extern unsigned int net_random(void);
#endif

/* ========================================================================= */
/* Protocol & buffer constants (total static BSS <= 24 KiB)                  */
/* ========================================================================= */

#define SSHD_BANNER_STR         "SSH-2.0-VibeOS_1.0"
#define SSHD_BANNER_WIRE        "SSH-2.0-VibeOS_1.0\r\n"

#define SSHD_RX_BUF_SIZE        3584u
#define SSHD_TX_BUF_SIZE        4608u
#define SSHD_PKT_SCRATCH_SIZE   2304u
#define SSHD_CTRL_RESERVE       384u
#define SSHD_MAX_CHAN_CHUNK      1024u
#define SSHD_LOCAL_WINDOW_INIT  32768u
#define SSHD_LOCAL_MAX_PKT      2048u
#define SSHD_LINE_MAX           128u
#define SSHD_USER_MAX           32u
#define SSHD_PASS_MAX           128u
#define SSHD_MAX_AUTH_FAILS     5u
#define SSHD_MAX_AUTH_REQUESTS  24u
#define SSHD_MAX_PREAMBLE_LINES 16u

#define SSHD_AUTH_TIMEOUT_MS    30000u
#define SSHD_CLOSE_LINGER_MS    5000u
#define SSHD_IDLE_TIMEOUT_MS    600000u

/* SSH message numbers (RFC 4251/4252/4253/4254/5656/8308) */
#define SSH_MSG_DISCONNECT                1
#define SSH_MSG_IGNORE                    2
#define SSH_MSG_UNIMPLEMENTED             3
#define SSH_MSG_DEBUG                     4
#define SSH_MSG_SERVICE_REQUEST           5
#define SSH_MSG_SERVICE_ACCEPT            6
#define SSH_MSG_EXT_INFO                  7
#define SSH_MSG_KEXINIT                   20
#define SSH_MSG_NEWKEYS                   21
#define SSH_MSG_KEX_ECDH_INIT             30
#define SSH_MSG_KEX_ECDH_REPLY            31
#define SSH_MSG_USERAUTH_REQUEST          50
#define SSH_MSG_USERAUTH_FAILURE          51
#define SSH_MSG_USERAUTH_SUCCESS          52
#define SSH_MSG_GLOBAL_REQUEST            80
#define SSH_MSG_REQUEST_SUCCESS           81
#define SSH_MSG_REQUEST_FAILURE           82
#define SSH_MSG_CHANNEL_OPEN              90
#define SSH_MSG_CHANNEL_OPEN_CONFIRMATION 91
#define SSH_MSG_CHANNEL_OPEN_FAILURE      92
#define SSH_MSG_CHANNEL_WINDOW_ADJUST     93
#define SSH_MSG_CHANNEL_DATA              94
#define SSH_MSG_CHANNEL_EOF               96
#define SSH_MSG_CHANNEL_CLOSE             97
#define SSH_MSG_CHANNEL_REQUEST           98
#define SSH_MSG_CHANNEL_SUCCESS           99
#define SSH_MSG_CHANNEL_FAILURE           100

/* Disconnect reason codes */
#define SSH_DISCONNECT_PROTOCOL_ERROR                 2u
#define SSH_DISCONNECT_KEY_EXCHANGE_FAILED            3u
#define SSH_DISCONNECT_MAC_ERROR                      5u
#define SSH_DISCONNECT_SERVICE_NOT_AVAILABLE          7u
#define SSH_DISCONNECT_PROTOCOL_VERSION_NOT_SUPPORTED 8u
#define SSH_DISCONNECT_BY_APPLICATION                 11u
#define SSH_DISCONNECT_NO_MORE_AUTH_METHODS_AVAILABLE 14u

/* Channel open failure codes */
#define SSH_OPEN_UNKNOWN_CHANNEL_TYPE 3u
#define SSH_OPEN_RESOURCE_SHORTAGE    4u

/* ========================================================================= */
/* Small utilities (zero libc/printf/div64 dependencies)                     */
/* ========================================================================= */

static void ssh_wipe(void *ptr, size_t len)
{
    volatile uint8_t *p = (volatile uint8_t *)ptr;
    while (len--) *p++ = 0;
}

static int ssh_ct_eq(const uint8_t *a, const uint8_t *b, size_t len)
{
    uint32_t diff = 0;
    for (size_t i = 0; i < len; i++) diff |= (uint32_t)(a[i] ^ b[i]);
    return diff == 0;
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8)  | (uint32_t)p[3];
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static size_t ssh_strlen(const char *s)
{
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

static int ssh_streq_mem(const uint8_t *buf, size_t len, const char *lit)
{
    size_t llen = ssh_strlen(lit);
    return len == llen && memcmp(buf, lit, llen) == 0;
}

static int ssh_streq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
        if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
        if (ca != cb) return 0;
    }
    return *a == 0 && *b == 0;
}

static uint32_t sshd_now_ms(void)
{
#ifdef SSHD_HOST_TEST
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)((uint32_t)ts.tv_sec * 1000u + (uint32_t)(ts.tv_nsec / 1000000L));
#else
    return (uint32_t)platform_ticks_ms();
#endif
}

/* ========================================================================= */
/* SSH binary buffer writer / reader                                         */
/* ========================================================================= */

struct SshBuf {
    uint8_t *data;
    size_t   len;
    size_t   cap;
    int      err;
};

static void sbuf_init(struct SshBuf *b, uint8_t *storage, size_t cap)
{
    b->data = storage;
    b->len = 0;
    b->cap = cap;
    b->err = 0;
}

static void sbuf_put_u8(struct SshBuf *b, uint8_t v)
{
    if (b->err || b->len + 1u > b->cap) { b->err = 1; return; }
    b->data[b->len++] = v;
}

static void sbuf_put_u32(struct SshBuf *b, uint32_t v)
{
    if (b->err || b->len + 4u > b->cap) { b->err = 1; return; }
    put_be32(b->data + b->len, v);
    b->len += 4u;
}

static void sbuf_put_bytes(struct SshBuf *b, const void *src, size_t n)
{
    if (b->err || n > b->cap - b->len) { b->err = 1; return; }
    if (n > 0) memcpy(b->data + b->len, src, n);
    b->len += n;
}

static void sbuf_put_str(struct SshBuf *b, const void *src, size_t n)
{
    sbuf_put_u32(b, (uint32_t)n);
    sbuf_put_bytes(b, src, n);
}

static void sbuf_put_cstr(struct SshBuf *b, const char *s)
{
    sbuf_put_str(b, s, ssh_strlen(s));
}

/* RFC 4251 Section 5 mpint encoding for unsigned big-endian bytes. */
static void sbuf_put_mpint(struct SshBuf *b, const uint8_t *be, size_t len)
{
    while (len > 0 && *be == 0) { be++; len--; }
    if (len == 0) {
        sbuf_put_u32(b, 0);
        return;
    }
    int pad0 = (be[0] & 0x80u) != 0;
    sbuf_put_u32(b, (uint32_t)(len + (size_t)pad0));
    if (pad0) sbuf_put_u8(b, 0);
    sbuf_put_bytes(b, be, len);
}

struct SshRd {
    const uint8_t *p;
    size_t         left;
};

static void srd_init(struct SshRd *r, const uint8_t *data, size_t len)
{
    r->p = data;
    r->left = len;
}

static int srd_u8(struct SshRd *r, uint8_t *out)
{
    if (r->left < 1u) return 0;
    *out = *r->p++;
    r->left--;
    return 1;
}

static int srd_u32(struct SshRd *r, uint32_t *out)
{
    if (r->left < 4u) return 0;
    *out = get_be32(r->p);
    r->p += 4u;
    r->left -= 4u;
    return 1;
}

static int srd_bytes(struct SshRd *r, const uint8_t **out, size_t n)
{
    if (n > r->left) return 0;
    *out = r->p;
    r->p += n;
    r->left -= n;
    return 1;
}

static int srd_str(struct SshRd *r, const uint8_t **out, size_t *out_len)
{
    uint32_t n;
    if (!srd_u32(r, &n)) return 0;
    if ((size_t)n > r->left) return 0;
    *out = r->p;
    *out_len = (size_t)n;
    r->p += n;
    r->left -= (size_t)n;
    return 1;
}

static int namelist_contains(const uint8_t *list, size_t len, const char *target)
{
    size_t tlen = ssh_strlen(target);
    size_t i = 0;
    while (i <= len) {
        size_t start = i;
        while (i < len && list[i] != ',') i++;
        size_t tok_len = i - start;
        if (tok_len == tlen && memcmp(list + start, target, tlen) == 0) return 1;
        if (i >= len) break;
        i++;
    }
    return 0;
}

static int namelist_first_eq(const uint8_t *list, size_t len, const char *target)
{
    size_t tlen = ssh_strlen(target);
    size_t i = 0;
    while (i < len && list[i] != ',') i++;
    return i == tlen && memcmp(list, target, tlen) == 0;
}

/* ========================================================================= */
/* SHA-256 SSH encoding helpers                                              */
/* ========================================================================= */

static void sha256_u32(br_sha256_context *h, uint32_t v)
{
    uint8_t b[4];
    put_be32(b, v);
    br_sha256_update(h, b, 4);
}

static void sha256_ssh_str(br_sha256_context *h, const void *data, size_t len)
{
    sha256_u32(h, (uint32_t)len);
    if (len > 0) br_sha256_update(h, data, len);
}

static void sha256_ssh_mpint(br_sha256_context *h, const uint8_t *be, size_t len)
{
    while (len > 0 && *be == 0) { be++; len--; }
    if (len == 0) {
        sha256_u32(h, 0);
        return;
    }
    uint8_t z = 0;
    int pad0 = (be[0] & 0x80u) != 0;
    sha256_u32(h, (uint32_t)(len + (size_t)pad0));
    if (pad0) br_sha256_update(h, &z, 1);
    br_sha256_update(h, be, len);
}

/* ========================================================================= */
/* AES-128-CTR with exact RFC 4344 128-bit big-endian counter carry          */
/* ========================================================================= */

static void ssh_aes128_ctr_run(const br_aes_ct_ctr_keys *ctx, uint8_t ctr[16],
                               uint8_t *data, size_t len)
{
    while (len > 0) {
        uint32_t cc = get_be32(ctr + 12);
        size_t chunk = len;
        if (cc != 0) {
            uint32_t avail_blocks = (0xFFFFFFFFu - cc) + 1u;
            if (avail_blocks < 0x10000000u) {
                size_t max_bytes = (size_t)avail_blocks << 4;
                if (chunk > max_bytes) chunk = max_bytes;
            }
        }
        uint32_t new_cc = br_aes_ct_ctr_run(ctx, ctr, cc, data, chunk);
        put_be32(ctr + 12, new_cc);
        if (new_cc <= cc) {
            for (int i = 11; i >= 0; i--) {
                if (++ctr[i] != 0) break;
            }
        }
        data += chunk;
        len -= chunk;
    }
}

/* ========================================================================= */
/* NIST P-256 scalar modular arithmetic (mod n) & RFC 6979 ECDSA signing     */
/* ========================================================================= */

/* P-256 subgroup order n (little-endian 32-bit limbs):
 * 0xFFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551 */
static const uint32_t P256_N[8] = {
    0xFC632551u, 0xF3B9CAC2u, 0xA7179E84u, 0xBCE6FAADu,
    0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0xFFFFFFFFu
};

static const uint32_t P256_N_MINUS_2[8] = {
    0xFC63254Fu, 0xF3B9CAC2u, 0xA7179E84u, 0xBCE6FAADu,
    0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0xFFFFFFFFu
};

static void u256_from_be(uint32_t dst[8], const uint8_t src[32])
{
    for (int i = 0; i < 8; i++) dst[7 - i] = get_be32(src + (size_t)i * 4u);
}

static void u256_to_be(uint8_t dst[32], const uint32_t src[8])
{
    for (int i = 0; i < 8; i++) put_be32(dst + (size_t)i * 4u, src[7 - i]);
}

static int u256_is_zero(const uint32_t a[8])
{
    uint32_t acc = 0;
    for (int i = 0; i < 8; i++) acc |= a[i];
    return acc == 0;
}

static int u256_gte_n(const uint32_t a[8])
{
    uint32_t borrow = 0;
    for (int i = 0; i < 8; i++) {
        uint64_t diff = (uint64_t)a[i] - (uint64_t)P256_N[i] - (uint64_t)borrow;
        borrow = (uint32_t)(diff >> 63);
    }
    return borrow == 0;
}

/* Reduce any 256-bit unsigned integer into [0, n - 1] (since 2^256 < 2*n). */
static void u256_reduce_n(uint32_t a[8])
{
    uint32_t t[8];
    uint32_t borrow = 0;
    for (int i = 0; i < 8; i++) {
        uint64_t diff = (uint64_t)a[i] - (uint64_t)P256_N[i] - (uint64_t)borrow;
        t[i] = (uint32_t)diff;
        borrow = (uint32_t)(diff >> 63);
    }
    uint32_t mask = -(borrow ^ 1u);
    for (int i = 0; i < 8; i++) a[i] = (a[i] & ~mask) | (t[i] & mask);
}

static void u256_add_mod_n(uint32_t dst[8], const uint32_t a[8], const uint32_t b[8])
{
    uint32_t s[8], t[8];
    uint32_t carry = 0;
    for (int i = 0; i < 8; i++) {
        uint64_t sum = (uint64_t)a[i] + (uint64_t)b[i] + (uint64_t)carry;
        s[i] = (uint32_t)sum;
        carry = (uint32_t)(sum >> 32);
    }
    uint32_t borrow = 0;
    for (int i = 0; i < 8; i++) {
        uint64_t diff = (uint64_t)s[i] - (uint64_t)P256_N[i] - (uint64_t)borrow;
        t[i] = (uint32_t)diff;
        borrow = (uint32_t)(diff >> 63);
    }
    uint32_t mask = -(carry | (borrow ^ 1u));
    for (int i = 0; i < 8; i++) dst[i] = (s[i] & ~mask) | (t[i] & mask);
}

static void u256_mul_mod_n(uint32_t dst[8], const uint32_t a[8], const uint32_t b[8])
{
    uint32_t acc[8], sum[8], aa[8], bb[8];
    memset(acc, 0, sizeof(acc));
    memcpy(aa, a, sizeof(aa));
    memcpy(bb, b, sizeof(bb));
    for (int bit = 255; bit >= 0; bit--) {
        u256_add_mod_n(acc, acc, acc);
        u256_add_mod_n(sum, acc, aa);
        uint32_t bbit = (bb[bit >> 5] >> (bit & 31)) & 1u;
        uint32_t mask = -bbit;
        for (int i = 0; i < 8; i++) acc[i] = (acc[i] & ~mask) | (sum[i] & mask);
    }
    memcpy(dst, acc, sizeof(acc));
}

static void u256_inv_mod_n(uint32_t dst[8], const uint32_t a[8])
{
    uint32_t res[8], base[8];
    memset(res, 0, sizeof(res));
    res[0] = 1u;
    memcpy(base, a, sizeof(base));
    for (int bit = 255; bit >= 0; bit--) {
        u256_mul_mod_n(res, res, res);
        if ((P256_N_MINUS_2[bit >> 5] >> (bit & 31)) & 1u) {
            u256_mul_mod_n(res, res, base);
        }
    }
    memcpy(dst, res, sizeof(res));
}

/* RFC 6979 deterministic ECDSA-P256 signature over 32-byte digest `hash32`. */
static int ecdsa_p256_sign_raw(const uint8_t priv32[32], const uint8_t hash32[32],
                               uint8_t r_out[32], uint8_t s_out[32])
{
    uint32_t d[8], z[8], k[8], r[8], s[8], rd[8], zrd[8], kinv[8];
    uint8_t seed64[64], k_be[32], r_pt[65];
    br_hmac_drbg_context drbg;
    int ok = 0;

    u256_from_be(d, priv32);
    if (u256_is_zero(d) || u256_gte_n(d)) goto out;

    u256_from_be(z, hash32);
    u256_reduce_n(z);

    /* RFC 6979 Section 3.2: HMAC-SHA256 DRBG seeded with int2octets(d) || bits2octets(h). */
    memcpy(seed64, priv32, 32);
    u256_to_be(seed64 + 32, z);
    br_hmac_drbg_init(&drbg, &br_sha256_vtable, seed64, sizeof(seed64));

    for (int tries = 0; tries < 64; tries++) {
        br_hmac_drbg_generate(&drbg, k_be, sizeof(k_be));
        u256_from_be(k, k_be);
        if (u256_is_zero(k) || u256_gte_n(k)) continue;

        size_t qlen = br_ec_p256_m31.mulgen(r_pt, k_be, sizeof(k_be), BR_EC_secp256r1);
        if (qlen != 65u || r_pt[0] != 0x04u) continue;

        u256_from_be(r, r_pt + 1);
        u256_reduce_n(r);
        if (u256_is_zero(r)) continue;

        u256_mul_mod_n(rd, r, d);
        u256_add_mod_n(zrd, z, rd);
        u256_inv_mod_n(kinv, k);
        u256_mul_mod_n(s, kinv, zrd);
        if (u256_is_zero(s)) continue;

        u256_to_be(r_out, r);
        u256_to_be(s_out, s);
        ok = 1;
        break;
    }

out:
    ssh_wipe(d, sizeof(d));
    ssh_wipe(k, sizeof(k));
    ssh_wipe(rd, sizeof(rd));
    ssh_wipe(zrd, sizeof(zrd));
    ssh_wipe(kinv, sizeof(kinv));
    ssh_wipe(seed64, sizeof(seed64));
    ssh_wipe(k_be, sizeof(k_be));
    ssh_wipe(r_pt, sizeof(r_pt));
    ssh_wipe(&drbg, sizeof(drbg));
    return ok;
}

/* ========================================================================= */
/* Global daemon state & per-connection state                                */
/* ========================================================================= */

enum SshState {
    SSH_ST_BANNER = 0,
    SSH_ST_KEXINIT,
    SSH_ST_KEX_DH,
    SSH_ST_NEWKEYS,
    SSH_ST_SERVICE,
    SSH_ST_USERAUTH,
    SSH_ST_READY
};

struct SshConn {
    uint8_t used;
    uint8_t state;
    uint8_t closing;
    uint8_t kex_done_once;
    uint8_t strict_kex;
    uint8_t rekeying;
    uint8_t pre_rekey_state;
    uint8_t has_session_id;
    uint8_t ignore_next_kex;
    uint8_t rx_encrypted;
    uint8_t tx_encrypted;
    uint8_t rx_hdr_decrypted;
    uint8_t authenticated;
    uint8_t chan_open;
    uint8_t pty_active;
    uint8_t shell_active;
    uint8_t chan_close_sent;
    uint8_t pending_close;
    uint8_t last_was_cr;
    uint8_t esc_state;       /* 0=normal, 1=saw ESC, 2=saw ESC [ */
    uint8_t preamble_lines;
    uint8_t auth_failures;
    uint8_t auth_requests;

    int32_t  pending_exit_code;
    uint32_t rx_seq;
    uint32_t tx_seq;
    uint32_t local_chan;
    uint32_t remote_chan;
    uint32_t remote_window;
    uint32_t remote_max_pkt;
    uint32_t local_window;
    uint32_t pty_cols;
    uint32_t pty_rows;
    uint32_t last_activity_ms;
    uint32_t close_sent_ms;

#ifdef SSHD_HOST_TEST
    int fd;
#else
    struct tcp_pcb *pcb;
#endif

    size_t rx_len;
    size_t tx_len;
    uint8_t rx_buf[SSHD_RX_BUF_SIZE];
    uint8_t tx_buf[SSHD_TX_BUF_SIZE];

    br_aes_ct_ctr_keys  rx_aes;
    br_aes_ct_ctr_keys  tx_aes;
    uint8_t             rx_ctr[16];
    uint8_t             tx_ctr[16];
    br_hmac_key_context rx_mac_key;
    br_hmac_key_context tx_mac_key;

    br_sha256_context   kex_hash;
    br_sha256_context   kex_hash_base;
    uint8_t             session_id[32];
    uint8_t             kex_cookie[16];

    uint8_t new_rx_iv[16];
    uint8_t new_tx_iv[16];
    uint8_t new_rx_enc[16];
    uint8_t new_tx_enc[16];
    uint8_t new_rx_mac[32];
    uint8_t new_tx_mac[32];

    char   username[SSHD_USER_MAX];
    char   line_buf[SSHD_LINE_MAX];
    size_t line_len;
};

struct SshDaemon {
    int                   running;
    uint16_t              port;
    int                   in_exec;
    int                   drbg_ready;
    br_hmac_drbg_context  drbg;
    int                   has_host_key;
    uint8_t               host_priv[32];
    uint8_t               host_pub[65];
    struct sshd_callbacks cb;
    uint32_t              total_conns;
    uint32_t              auth_ok;
    uint32_t              auth_fail;
#ifdef SSHD_HOST_TEST
    int                   listen_fd;
    uint16_t              bound_port;
#else
    struct tcp_pcb       *listen_pcb;
#endif
    struct SshConn        conns[SSHD_MAX_CONNS];
};

static struct SshDaemon g_sshd;
static uint8_t g_pkt_scratch[SSHD_PKT_SCRATCH_SIZE];

static void sshd_log(const char *msg)
{
    if (g_sshd.cb.log) g_sshd.cb.log(msg, g_sshd.cb.cb_ctx);
}

/* ========================================================================= */
/* Entropy & DRBG                                                            */
/* ========================================================================= */

static void sshd_collect_platform_entropy(uint8_t out[48])
{
    memset(out, 0, 48);
#ifdef SSHD_HOST_TEST
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        size_t got = 0;
        while (got < 48u) {
            ssize_t r = read(fd, out + got, 48u - got);
            if (r <= 0) break;
            got += (size_t)r;
        }
        close(fd);
    }
    uint32_t t = sshd_now_ms();
    out[0] ^= (uint8_t)t;
    out[1] ^= (uint8_t)(t >> 8);
    out[2] ^= (uint8_t)(t >> 16);
    out[3] ^= (uint8_t)(t >> 24);
#else
    uint32_t words[12];
    uint32_t eax = 1, ebx = 0, ecx = 0, edx = 0;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    int has_rdrand = (ecx & (1u << 30)) != 0;
    for (int i = 0; i < 8; i++) {
        uint32_t w = 0;
        if (has_rdrand) {
            unsigned char valid = 0;
            for (int tries = 0; tries < 10; tries++) {
                __asm__ volatile ("rdrand %0; setc %1" : "=r"(w), "=qm"(valid) : : "cc");
                if (valid) break;
            }
        }
        uint32_t lo, hi;
        __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
        words[i] = w ^ lo ^ (hi << 13) ^ net_random();
    }
    words[8] = platform_ticks_ms();
    words[9] = net_random();
    {
        uint32_t lo, hi;
        __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
        words[10] = lo;
        words[11] = hi;
    }
    memcpy(out, words, 48);
    ssh_wipe(words, sizeof(words));
#endif
}

static void sshd_ensure_drbg(void)
{
    if (g_sshd.drbg_ready) return;
    uint8_t seed[48];
    sshd_collect_platform_entropy(seed);
    br_hmac_drbg_init(&g_sshd.drbg, &br_sha256_vtable, seed, sizeof(seed));
    ssh_wipe(seed, sizeof(seed));
    g_sshd.drbg_ready = 1;
}

void sshd_seed_entropy(const void *data, size_t len)
{
    if (!g_sshd.drbg_ready) {
        sshd_ensure_drbg();
    }
    if (data && len > 0) {
        br_hmac_drbg_update(&g_sshd.drbg, data, len);
    }
}

static void sshd_rand_bytes(void *out, size_t len)
{
    sshd_ensure_drbg();
    br_hmac_drbg_generate(&g_sshd.drbg, out, len);
}

/* ========================================================================= */
/* Host key management & OpenSSH SHA256 fingerprint                          */
/* ========================================================================= */

static size_t build_host_key_blob(uint8_t out[104])
{
    struct SshBuf b;
    sbuf_init(&b, out, 104);
    sbuf_put_cstr(&b, "ecdsa-sha2-nistp256");
    sbuf_put_cstr(&b, "nistp256");
    sbuf_put_str(&b, g_sshd.host_pub, 65);
    return b.err ? 0u : b.len;
}

int sshd_set_host_key(const uint8_t priv32[32])
{
    if (!priv32) return 0;
    uint32_t d[8];
    u256_from_be(d, priv32);
    int valid = !u256_is_zero(d) && !u256_gte_n(d);
    ssh_wipe(d, sizeof(d));
    if (!valid) return 0;

    uint8_t pub[65];
    size_t qlen = br_ec_p256_m31.mulgen(pub, priv32, 32, BR_EC_secp256r1);
    if (qlen != 65u || pub[0] != 0x04u) return 0;

    memcpy(g_sshd.host_priv, priv32, 32);
    memcpy(g_sshd.host_pub, pub, 65);
    g_sshd.has_host_key = 1;
    return 1;
}

int sshd_generate_host_key(uint8_t priv32_out[32])
{
    uint8_t cand[32];
    for (int tries = 0; tries < 64; tries++) {
        sshd_rand_bytes(cand, sizeof(cand));
        if (sshd_set_host_key(cand)) {
            if (priv32_out) memcpy(priv32_out, cand, 32);
            ssh_wipe(cand, sizeof(cand));
            return 1;
        }
    }
    ssh_wipe(cand, sizeof(cand));
    return 0;
}

int sshd_host_key_fingerprint(char *out, size_t cap)
{
    static const char b64[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    if (!g_sshd.has_host_key || !out || cap < 51u) return 0;

    uint8_t ks[104];
    size_t ks_len = build_host_key_blob(ks);
    if (ks_len != 104u) return 0;

    br_sha256_context h;
    uint8_t digest[32];
    br_sha256_init(&h);
    br_sha256_update(&h, ks, ks_len);
    br_sha256_out(&h, digest);

    memcpy(out, "SHA256:", 7);
    size_t pos = 7;
    size_t i = 0;
    while (i + 3u <= 32u) {
        uint32_t v = ((uint32_t)digest[i] << 16) |
                     ((uint32_t)digest[i + 1u] << 8) |
                     (uint32_t)digest[i + 2u];
        out[pos++] = b64[(v >> 18) & 63u];
        out[pos++] = b64[(v >> 12) & 63u];
        out[pos++] = b64[(v >> 6)  & 63u];
        out[pos++] = b64[v & 63u];
        i += 3u;
    }
    /* Remaining 2 bytes (32 % 3 == 2) -> 3 base64 chars, no '=' padding (OpenSSH format). */
    {
        uint32_t v = ((uint32_t)digest[30] << 16) | ((uint32_t)digest[31] << 8);
        out[pos++] = b64[(v >> 18) & 63u];
        out[pos++] = b64[(v >> 12) & 63u];
        out[pos++] = b64[(v >> 6)  & 63u];
    }
    out[pos] = '\0';
    return 1;
}

void sshd_set_callbacks(const struct sshd_callbacks *cb)
{
    if (cb) g_sshd.cb = *cb;
    else memset(&g_sshd.cb, 0, sizeof(g_sshd.cb));
}

void sshd_get_stats(struct sshd_stats *out)
{
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->running = g_sshd.running;
    out->port = g_sshd.port;
    out->total_conns = g_sshd.total_conns;
    out->auth_ok = g_sshd.auth_ok;
    out->auth_fail = g_sshd.auth_fail;
    out->has_host_key = g_sshd.has_host_key;
    for (int i = 0; i < SSHD_MAX_CONNS; i++) {
        if (g_sshd.conns[i].used) out->active_conns++;
    }
}

/* ========================================================================= */
/* Transport abstraction (lwIP raw TCP on VibeOS, POSIX sockets on host)     */
/* ========================================================================= */

static void conn_flush_tx(struct SshConn *c)
{
    while (c->tx_len > 0) {
#ifdef SSHD_HOST_TEST
        if (c->fd < 0) { c->tx_len = 0; break; }
        ssize_t n = send(c->fd, c->tx_buf, c->tx_len, MSG_NOSIGNAL);
        if (n > 0) {
            size_t sent = (size_t)n;
            if (sent < c->tx_len) {
                memmove(c->tx_buf, c->tx_buf + sent, c->tx_len - sent);
            }
            c->tx_len -= sent;
        } else if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            break;
        } else {
            c->tx_len = 0;
            c->closing = 1;
            break;
        }
#else
        if (!c->pcb) { c->tx_len = 0; break; }
        u16_t avail = tcp_sndbuf(c->pcb);
        if (avail == 0) break;
        u16_t chunk = (u16_t)(c->tx_len < (size_t)avail ? c->tx_len : (size_t)avail);
        err_t e = tcp_write(c->pcb, c->tx_buf, chunk, TCP_WRITE_FLAG_COPY);
        if (e != ERR_OK) break;
        if ((size_t)chunk < c->tx_len) {
            memmove(c->tx_buf, c->tx_buf + chunk, c->tx_len - (size_t)chunk);
        }
        c->tx_len -= (size_t)chunk;
        tcp_output(c->pcb);
#endif
    }
}

static void conn_wipe_and_free(struct SshConn *c)
{
    ssh_wipe(c, sizeof(*c));
#ifdef SSHD_HOST_TEST
    c->fd = -1;
#endif
}

/* Close underlying transport and release slot.
 * Returns 1 if lwIP tcp_abort() was invoked (caller must return ERR_ABRT). */
static int conn_close_now(struct SshConn *c)
{
    int aborted = 0;
#ifdef SSHD_HOST_TEST
    if (c->fd >= 0) {
        close(c->fd);
        c->fd = -1;
    }
#else
    if (c->pcb) {
        struct tcp_pcb *pcb = c->pcb;
        c->pcb = NULL;
        tcp_arg(pcb, NULL);
        tcp_recv(pcb, NULL);
        tcp_sent(pcb, NULL);
        tcp_err(pcb, NULL);
        if (tcp_close(pcb) != ERR_OK) {
            tcp_abort(pcb);
            aborted = 1;
        }
    }
#endif
    conn_wipe_and_free(c);
    return aborted;
}

static int conn_queue_raw(struct SshConn *c, const uint8_t *data, size_t len)
{
    conn_flush_tx(c);
    if (len > SSHD_TX_BUF_SIZE - c->tx_len) return 0;
    memcpy(c->tx_buf + c->tx_len, data, len);
    c->tx_len += len;
    conn_flush_tx(c);
    return 1;
}

/* ========================================================================= */
/* SSH Binary Packet TX framing (RFC 4253 Section 6)                         */
/* ========================================================================= */

static int conn_send_packet_ex(struct SshConn *c, const uint8_t *payload,
                               size_t payload_len, size_t reserve_tail)
{
    size_t align = c->tx_encrypted ? 16u : 8u;
    size_t mac_len = c->tx_encrypted ? 32u : 0u;
    size_t unpadded = 5u + payload_len;
    size_t pad = align - (unpadded % align);
    if (pad < 4u) pad += align;
    size_t body_len = unpadded + pad;      /* 4 + packet_length */
    size_t wire_len = body_len + mac_len;

    conn_flush_tx(c);
#ifdef SSHD_HOST_TEST
    /* On host loopback, briefly wait for socket writability if streaming huge output. */
    if (wire_len + reserve_tail > SSHD_TX_BUF_SIZE - c->tx_len && c->fd >= 0) {
        for (int tries = 0; tries < 50 && wire_len + reserve_tail > SSHD_TX_BUF_SIZE - c->tx_len; tries++) {
            struct pollfd pfd;
            pfd.fd = c->fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            if (poll(&pfd, 1, 20) <= 0) break;
            conn_flush_tx(c);
        }
    }
#endif
    if (wire_len + reserve_tail > SSHD_TX_BUF_SIZE - c->tx_len) return 0;

    uint8_t *pkt = c->tx_buf + c->tx_len;
    put_be32(pkt, (uint32_t)(body_len - 4u));
    pkt[4] = (uint8_t)pad;
    if (payload_len > 0) memcpy(pkt + 5u, payload, payload_len);
    sshd_rand_bytes(pkt + 5u + payload_len, pad);

    if (c->tx_encrypted) {
        /* RFC 4253 + RFC 6668 (encrypt-and-MAC): MAC over seq || plaintext packet. */
        uint8_t seq_be[4];
        br_hmac_context hc;
        put_be32(seq_be, c->tx_seq);
        br_hmac_init(&hc, &c->tx_mac_key, 32);
        br_hmac_update(&hc, seq_be, 4);
        br_hmac_update(&hc, pkt, body_len);
        br_hmac_out(&hc, pkt + body_len);
        ssh_wipe(&hc, sizeof(hc));

        ssh_aes128_ctr_run(&c->tx_aes, c->tx_ctr, pkt, body_len);
    }

    c->tx_len += wire_len;
    c->tx_seq++;
    conn_flush_tx(c);
    return 1;
}

static int conn_send_packet(struct SshConn *c, const uint8_t *payload, size_t payload_len)
{
    return conn_send_packet_ex(c, payload, payload_len, 0u);
}

static void conn_disconnect(struct SshConn *c, uint32_t reason, const char *desc)
{
    if (!c->closing) {
        struct SshBuf b;
        sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
        sbuf_put_u8(&b, SSH_MSG_DISCONNECT);
        sbuf_put_u32(&b, reason);
        sbuf_put_cstr(&b, desc ? desc : "");
        sbuf_put_cstr(&b, "");
        if (!b.err) (void)conn_send_packet(c, b.data, b.len);
        c->closing = 1;
    }
}

/* ========================================================================= */
/* KEXINIT construction & key derivation (RFC 4253 Section 7)                */
/* ========================================================================= */

static size_t build_kexinit_payload(uint8_t *out, size_t cap,
                                    const uint8_t cookie[16], int initial_kex)
{
    struct SshBuf b;
    sbuf_init(&b, out, cap);
    sbuf_put_u8(&b, SSH_MSG_KEXINIT);
    sbuf_put_bytes(&b, cookie, 16);
    sbuf_put_cstr(&b, initial_kex
        ? "curve25519-sha256,curve25519-sha256@libssh.org,kex-strict-s-v00@openssh.com"
        : "curve25519-sha256,curve25519-sha256@libssh.org");
    sbuf_put_cstr(&b, "ecdsa-sha2-nistp256");
    sbuf_put_cstr(&b, "aes128-ctr");
    sbuf_put_cstr(&b, "aes128-ctr");
    sbuf_put_cstr(&b, "hmac-sha2-256");
    sbuf_put_cstr(&b, "hmac-sha2-256");
    sbuf_put_cstr(&b, "none");
    sbuf_put_cstr(&b, "none");
    sbuf_put_cstr(&b, "");
    sbuf_put_cstr(&b, "");
    sbuf_put_u8(&b, 0);    /* first_kex_packet_follows = FALSE */
    sbuf_put_u32(&b, 0u);  /* reserved */
    return b.err ? 0u : b.len;
}

static void derive_key(uint8_t *out, size_t out_len,
                       const uint8_t shared[32], const uint8_t H[32],
                       uint8_t letter, const uint8_t session_id[32])
{
    br_sha256_context h;
    uint8_t k1[32];
    br_sha256_init(&h);
    sha256_ssh_mpint(&h, shared, 32);
    br_sha256_update(&h, H, 32);
    br_sha256_update(&h, &letter, 1);
    br_sha256_update(&h, session_id, 32);
    br_sha256_out(&h, k1);
    memcpy(out, k1, out_len);
    ssh_wipe(k1, sizeof(k1));
    ssh_wipe(&h, sizeof(h));
}

/* ========================================================================= */
/* Channel helpers (RFC 4254)                                                */
/* ========================================================================= */

static void conn_send_channel_data_raw(struct SshConn *c, const char *data, size_t len)
{
    if (!c->chan_open || c->chan_close_sent || c->closing) return;
    size_t off = 0;
    while (off < len && c->remote_window > 0 && !c->closing) {
        size_t chunk = len - off;
        if (chunk > SSHD_MAX_CHAN_CHUNK) chunk = SSHD_MAX_CHAN_CHUNK;
        if (c->remote_max_pkt > 16u && chunk > (size_t)c->remote_max_pkt - 16u) {
            chunk = (size_t)c->remote_max_pkt - 16u;
        }
        if (chunk > (size_t)c->remote_window) chunk = (size_t)c->remote_window;
        if (chunk == 0) break;

        struct SshBuf b;
        sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
        sbuf_put_u8(&b, SSH_MSG_CHANNEL_DATA);
        sbuf_put_u32(&b, c->remote_chan);
        sbuf_put_str(&b, data + off, chunk);
        if (b.err) break;
        if (!conn_send_packet_ex(c, b.data, b.len, SSHD_CTRL_RESERVE)) break;

        c->remote_window -= (uint32_t)chunk;
        off += chunk;
    }
}

static void conn_emit_cb(void *emit_ctx, const char *data, size_t len)
{
    struct SshConn *c = (struct SshConn *)emit_ctx;
    if (!c || !data || len == 0) return;

    if (!c->pty_active) {
        conn_send_channel_data_raw(c, data, len);
        return;
    }

    /* Translate bare LF -> CRLF when interactive PTY is active. */
    char out[256];
    size_t o = 0;
    char prev = 0;
    for (size_t i = 0; i < len; i++) {
        char ch = data[i];
        if (ch == '\n' && prev != '\r') {
            if (o + 2u > sizeof(out)) {
                conn_send_channel_data_raw(c, out, o);
                o = 0;
            }
            out[o++] = '\r';
            out[o++] = '\n';
        } else {
            if (o + 1u > sizeof(out)) {
                conn_send_channel_data_raw(c, out, o);
                o = 0;
            }
            out[o++] = ch;
        }
        prev = ch;
    }
    if (o > 0) conn_send_channel_data_raw(c, out, o);
}

static void conn_send_cstr(struct SshConn *c, const char *s)
{
    conn_send_channel_data_raw(c, s, ssh_strlen(s));
}

static void conn_send_prompt(struct SshConn *c)
{
    if (!c->pty_active || !c->shell_active || c->chan_close_sent) return;
    char prompt[SSHD_USER_MAX + 16u];
    size_t n = 0;
    const char *u = c->username[0] ? c->username : "user";
    while (*u && n < SSHD_USER_MAX - 1u) prompt[n++] = *u++;
    const char *suf = "@vibeos> ";
    while (*suf && n < sizeof(prompt) - 1u) prompt[n++] = *suf++;
    prompt[n] = '\0';
    conn_send_channel_data_raw(c, prompt, n);
}

static int conn_try_finish_channel(struct SshConn *c, int32_t exit_code)
{
    if (!c->chan_open || c->chan_close_sent) return 1;

    /* Check TX room for exit-status + EOF + CLOSE (~192 bytes total with MAC). */
    conn_flush_tx(c);
    if (SSHD_TX_BUF_SIZE - c->tx_len < 256u) {
        c->pending_close = 1;
        c->pending_exit_code = exit_code;
        return 0;
    }

    struct SshBuf b;
    sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
    sbuf_put_u8(&b, SSH_MSG_CHANNEL_REQUEST);
    sbuf_put_u32(&b, c->remote_chan);
    sbuf_put_cstr(&b, "exit-status");
    sbuf_put_u8(&b, 0);
    sbuf_put_u32(&b, (uint32_t)exit_code);
    if (!b.err) (void)conn_send_packet(c, b.data, b.len);

    sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
    sbuf_put_u8(&b, SSH_MSG_CHANNEL_EOF);
    sbuf_put_u32(&b, c->remote_chan);
    if (!b.err) (void)conn_send_packet(c, b.data, b.len);

    sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
    sbuf_put_u8(&b, SSH_MSG_CHANNEL_CLOSE);
    sbuf_put_u32(&b, c->remote_chan);
    if (!b.err) (void)conn_send_packet(c, b.data, b.len);

    c->chan_close_sent = 1;
    c->pending_close = 0;
    c->shell_active = 0;
    c->close_sent_ms = sshd_now_ms();
    return 1;
}

static void conn_send_chan_reply(struct SshConn *c, uint8_t msg_type)
{
    struct SshBuf b;
    sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
    sbuf_put_u8(&b, msg_type);
    sbuf_put_u32(&b, c->remote_chan);
    if (!b.err) (void)conn_send_packet(c, b.data, b.len);
}

static void conn_exec_shell_line(struct SshConn *c)
{
    c->line_buf[c->line_len] = '\0';

    /* Trim leading/trailing whitespace for built-in exit/logout detection. */
    char *s = c->line_buf;
    while (*s == ' ' || *s == '\t') s++;
    size_t len = ssh_strlen(s);
    while (len > 0 && (s[len - 1u] == ' ' || s[len - 1u] == '\t')) len--;

    if (len == 0) {
        c->line_len = 0;
        return;
    }

    char trimmed[SSHD_LINE_MAX];
    memcpy(trimmed, s, len);
    trimmed[len] = '\0';
    c->line_len = 0;

    if (ssh_streq_ci(trimmed, "exit") || ssh_streq_ci(trimmed, "logout")) {
        if (c->pty_active) conn_send_cstr(c, "logout\r\n");
        (void)conn_try_finish_channel(c, 0);
        return;
    }

    if (g_sshd.cb.exec) {
        g_sshd.in_exec = 1;
        (void)g_sshd.cb.exec(c->username, trimmed, conn_emit_cb, c, g_sshd.cb.cb_ctx);
        g_sshd.in_exec = 0;
    } else {
        conn_emit_cb(c, "No shell handler registered\n", 28u);
    }
}

static void conn_handle_shell_input(struct SshConn *c, const uint8_t *data, size_t len)
{
    for (size_t i = 0; i < len && c->shell_active && !c->chan_close_sent; i++) {
        uint8_t ch = data[i];

        /* Swallow ANSI CSI escape sequences (arrow keys, etc.) cleanly. */
        if (c->esc_state == 1u) {
            if (ch == '[') { c->esc_state = 2u; continue; }
            c->esc_state = 0u;
            continue;
        }
        if (c->esc_state == 2u) {
            if (ch >= 0x40u && ch <= 0x7Eu) c->esc_state = 0u;
            continue;
        }
        if (ch == 0x1Bu) {
            c->esc_state = 1u;
            continue;
        }

        /* Ignore LF immediately following CR (CRLF pair). */
        if (ch == '\n' && c->last_was_cr) {
            c->last_was_cr = 0u;
            continue;
        }
        c->last_was_cr = 0u;

        if (ch == 0x03u) { /* Ctrl+C */
            c->line_len = 0;
            if (c->pty_active) conn_send_cstr(c, "^C\r\n");
            conn_send_prompt(c);
        } else if (ch == 0x04u) { /* Ctrl+D */
            if (c->line_len == 0) {
                if (c->pty_active) conn_send_cstr(c, "logout\r\n");
                (void)conn_try_finish_channel(c, 0);
            }
        } else if (ch == 0x08u || ch == 0x7Fu) { /* Backspace / DEL */
            if (c->line_len > 0) {
                c->line_len--;
                if (c->pty_active) conn_send_cstr(c, "\b \b");
            }
        } else if (ch == 0x15u) { /* Ctrl+U: clear line */
            while (c->line_len > 0) {
                c->line_len--;
                if (c->pty_active) conn_send_cstr(c, "\b \b");
            }
        } else if (ch == 0x0Cu) { /* Ctrl+L: clear screen */
            if (c->pty_active) {
                conn_send_cstr(c, "\x1b[2J\x1b[H");
                conn_send_prompt(c);
                if (c->line_len > 0) {
                    conn_send_channel_data_raw(c, c->line_buf, c->line_len);
                }
            }
        } else if (ch == '\r' || ch == '\n') {
            if (ch == '\r') c->last_was_cr = 1u;
            if (c->pty_active) conn_send_cstr(c, "\r\n");
            conn_exec_shell_line(c);
            if (c->shell_active && !c->chan_close_sent) {
                conn_send_prompt(c);
            }
        } else if (ch >= 0x20u && ch <= 0x7Eu) {
            if (c->line_len + 1u < SSHD_LINE_MAX) {
                c->line_buf[c->line_len++] = (char)ch;
                if (c->pty_active) {
                    char echo = (char)ch;
                    conn_send_channel_data_raw(c, &echo, 1u);
                }
            }
        }
    }
}

/* ========================================================================= */
/* SSH-2 Packet Dispatch                                                     */
/* ========================================================================= */

static void handle_kexinit(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    const uint8_t *cookie, *kex, *hkey, *ec2s, *es2c, *mc2s, *ms2c, *cc2s, *cs2c, *lc2s, *ls2c;
    size_t kex_len, hkey_len, ec2s_len, es2c_len, mc2s_len, ms2c_len, cc2s_len, cs2c_len, lc2s_len, ls2c_len;
    uint8_t first_follows;
    uint32_t reserved;

    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_bytes(&rd, &cookie, 16u) ||
        !srd_str(&rd, &kex, &kex_len) ||
        !srd_str(&rd, &hkey, &hkey_len) ||
        !srd_str(&rd, &ec2s, &ec2s_len) ||
        !srd_str(&rd, &es2c, &es2c_len) ||
        !srd_str(&rd, &mc2s, &mc2s_len) ||
        !srd_str(&rd, &ms2c, &ms2c_len) ||
        !srd_str(&rd, &cc2s, &cc2s_len) ||
        !srd_str(&rd, &cs2c, &cs2c_len) ||
        !srd_str(&rd, &lc2s, &lc2s_len) ||
        !srd_str(&rd, &ls2c, &ls2c_len) ||
        !srd_u8(&rd, &first_follows) ||
        !srd_u32(&rd, &reserved)) {
        conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Malformed KEXINIT");
        return;
    }
    (void)cookie; (void)lc2s; (void)ls2c; (void)lc2s_len; (void)ls2c_len; (void)reserved;

    int initial_kex = !c->kex_done_once;
    if (initial_kex && namelist_contains(kex, kex_len, "kex-strict-c-v00@openssh.com")) {
        c->strict_kex = 1u;
        /* In strict KEX, client KEXINIT MUST be packet sequence 0 (rx_seq is now 1). */
        if (c->rx_seq != 1u) {
            conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Strict KEX violation");
            return;
        }
    }

    int kex_ok = namelist_contains(kex, kex_len, "curve25519-sha256") ||
                 namelist_contains(kex, kex_len, "curve25519-sha256@libssh.org");
    int hkey_ok = namelist_contains(hkey, hkey_len, "ecdsa-sha2-nistp256");
    int enc_ok = namelist_contains(ec2s, ec2s_len, "aes128-ctr") &&
                 namelist_contains(es2c, es2c_len, "aes128-ctr");
    int mac_ok = namelist_contains(mc2s, mc2s_len, "hmac-sha2-256") &&
                 namelist_contains(ms2c, ms2c_len, "hmac-sha2-256");
    int comp_ok = namelist_contains(cc2s, cc2s_len, "none") &&
                  namelist_contains(cs2c, cs2c_len, "none");

    if (!kex_ok || !hkey_ok || !enc_ok || !mac_ok || !comp_ok) {
        conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "No matching algorithms");
        return;
    }

    /* RFC 4253 Section 7.1: discard client's guessed KEX packet if guess mismatches. */
    c->ignore_next_kex = 0u;
    if (first_follows) {
        int guess_kex = namelist_first_eq(kex, kex_len, "curve25519-sha256") ||
                        namelist_first_eq(kex, kex_len, "curve25519-sha256@libssh.org");
        int guess_hkey = namelist_first_eq(hkey, hkey_len, "ecdsa-sha2-nistp256");
        if (!guess_kex || !guess_hkey) c->ignore_next_kex = 1u;
    }

    /* If this is a client-initiated rekey after initial KEX, send our new KEXINIT now. */
    if (!initial_kex) {
        c->pre_rekey_state = c->state;
        c->rekeying = 1u;
        sshd_rand_bytes(c->kex_cookie, 16u);
        size_t is_len = build_kexinit_payload(g_pkt_scratch, sizeof(g_pkt_scratch),
                                              c->kex_cookie, 0);
        if (is_len == 0 || !conn_send_packet(c, g_pkt_scratch, is_len)) {
            conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Rekey KEXINIT failed");
            return;
        }
        memcpy(&c->kex_hash, &c->kex_hash_base, sizeof(c->kex_hash));
    }

    /* Hash I_C (client's KEXINIT) then I_S (server's KEXINIT) into exchange hash H. */
    sha256_ssh_str(&c->kex_hash, payload, len);
    {
        uint8_t is_buf[256];
        size_t is_len = build_kexinit_payload(is_buf, sizeof(is_buf), c->kex_cookie, initial_kex);
        if (is_len == 0) {
            conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Internal KEXINIT error");
            return;
        }
        sha256_ssh_str(&c->kex_hash, is_buf, is_len);
    }

    c->state = SSH_ST_KEX_DH;
}

static void handle_kex_ecdh_init(struct SshConn *c, const uint8_t *payload, size_t len)
{
    if (c->ignore_next_kex) {
        c->ignore_next_kex = 0u;
        return;
    }

    struct SshRd rd;
    const uint8_t *qc;
    size_t qc_len;
    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_str(&rd, &qc, &qc_len) || qc_len != 32u || rd.left != 0u) {
        conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Invalid Curve25519 Q_C");
        return;
    }

    uint8_t eph_priv[32], qs[32], shared[32];
    sshd_rand_bytes(eph_priv, sizeof(eph_priv));
    if (br_ec_c25519_m31.mulgen(qs, eph_priv, sizeof(eph_priv), BR_EC_curve25519) != 32u) {
        ssh_wipe(eph_priv, sizeof(eph_priv));
        conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Curve25519 keygen failed");
        return;
    }
    memcpy(shared, qc, 32u);
    uint32_t mul_ok = br_ec_c25519_m31.mul(shared, 32u, eph_priv, sizeof(eph_priv), BR_EC_curve25519);
    ssh_wipe(eph_priv, sizeof(eph_priv));

    /* RFC 8731 Section 3.1: reject all-zero shared secret. */
    uint8_t or_acc = 0;
    for (int i = 0; i < 32; i++) or_acc |= shared[i];
    if (!mul_ok || or_acc == 0) {
        ssh_wipe(shared, sizeof(shared));
        conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Invalid Curve25519 shared secret");
        return;
    }

    uint8_t ks[104];
    size_t ks_len = build_host_key_blob(ks);
    if (ks_len != 104u) {
        ssh_wipe(shared, sizeof(shared));
        conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Host key missing");
        return;
    }

    /* Finalize exchange hash H = SHA256(V_C||V_S||I_C||I_S||K_S||Q_C||Q_S||mpint K). */
    uint8_t H[32];
    sha256_ssh_str(&c->kex_hash, ks, ks_len);
    sha256_ssh_str(&c->kex_hash, qc, 32u);
    sha256_ssh_str(&c->kex_hash, qs, 32u);
    sha256_ssh_mpint(&c->kex_hash, shared, 32u);
    br_sha256_out(&c->kex_hash, H);

    if (!c->has_session_id) {
        memcpy(c->session_id, H, 32u);
        c->has_session_id = 1u;
    }

    /* RFC 5656: ecdsa-sha2-nistp256 signs SHA256(H). */
    uint8_t h_digest[32], sig_r[32], sig_s[32];
    {
        br_sha256_context sh;
        br_sha256_init(&sh);
        br_sha256_update(&sh, H, 32u);
        br_sha256_out(&sh, h_digest);
    }
    if (!ecdsa_p256_sign_raw(g_sshd.host_priv, h_digest, sig_r, sig_s)) {
        ssh_wipe(shared, sizeof(shared));
        conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Host key sign failed");
        return;
    }

    /* Encode RFC 5656 signature blob: string "ecdsa-sha2-nistp256" || string (mpint r || mpint s). */
    uint8_t rs_buf[80], sig_blob[120];
    struct SshBuf rs_b, sig_b;
    sbuf_init(&rs_b, rs_buf, sizeof(rs_buf));
    sbuf_put_mpint(&rs_b, sig_r, 32u);
    sbuf_put_mpint(&rs_b, sig_s, 32u);

    sbuf_init(&sig_b, sig_blob, sizeof(sig_blob));
    sbuf_put_cstr(&sig_b, "ecdsa-sha2-nistp256");
    sbuf_put_str(&sig_b, rs_b.data, rs_b.len);
    if (rs_b.err || sig_b.err) {
        ssh_wipe(shared, sizeof(shared));
        conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Signature encode error");
        return;
    }

    /* RFC 4253 Section 7.2 key derivation (A..F). */
    derive_key(c->new_rx_iv,  16u, shared, H, 'A', c->session_id);
    derive_key(c->new_tx_iv,  16u, shared, H, 'B', c->session_id);
    derive_key(c->new_rx_enc, 16u, shared, H, 'C', c->session_id);
    derive_key(c->new_tx_enc, 16u, shared, H, 'D', c->session_id);
    derive_key(c->new_rx_mac, 32u, shared, H, 'E', c->session_id);
    derive_key(c->new_tx_mac, 32u, shared, H, 'F', c->session_id);
    ssh_wipe(shared, sizeof(shared));

    /* Send SSH_MSG_KEX_ECDH_REPLY (31). */
    struct SshBuf reply;
    sbuf_init(&reply, g_pkt_scratch, sizeof(g_pkt_scratch));
    sbuf_put_u8(&reply, SSH_MSG_KEX_ECDH_REPLY);
    sbuf_put_str(&reply, ks, ks_len);
    sbuf_put_str(&reply, qs, 32u);
    sbuf_put_str(&reply, sig_b.data, sig_b.len);
    if (reply.err || !conn_send_packet(c, reply.data, reply.len)) {
        conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Send KEX_ECDH_REPLY failed");
        return;
    }

    /* Send SSH_MSG_NEWKEYS (21) under current TX cipher, then activate new TX keys. */
    uint8_t nk = SSH_MSG_NEWKEYS;
    if (!conn_send_packet(c, &nk, 1u)) {
        conn_disconnect(c, SSH_DISCONNECT_KEY_EXCHANGE_FAILED, "Send NEWKEYS failed");
        return;
    }

    br_aes_ct_ctr_init(&c->tx_aes, c->new_tx_enc, 16u);
    memcpy(c->tx_ctr, c->new_tx_iv, 16u);
    br_hmac_key_init(&c->tx_mac_key, &br_sha256_vtable, c->new_tx_mac, 32u);
    c->tx_encrypted = 1u;
    ssh_wipe(c->new_tx_enc, sizeof(c->new_tx_enc));
    ssh_wipe(c->new_tx_iv, sizeof(c->new_tx_iv));
    ssh_wipe(c->new_tx_mac, sizeof(c->new_tx_mac));
    if (c->strict_kex && !c->kex_done_once) {
        c->tx_seq = 0u;
    }

    c->state = SSH_ST_NEWKEYS;
}

static void handle_newkeys(struct SshConn *c, size_t len)
{
    if (len != 1u) {
        conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Invalid NEWKEYS");
        return;
    }
    br_aes_ct_ctr_init(&c->rx_aes, c->new_rx_enc, 16u);
    memcpy(c->rx_ctr, c->new_rx_iv, 16u);
    br_hmac_key_init(&c->rx_mac_key, &br_sha256_vtable, c->new_rx_mac, 32u);
    c->rx_encrypted = 1u;
    c->rx_hdr_decrypted = 0u;
    ssh_wipe(c->new_rx_enc, sizeof(c->new_rx_enc));
    ssh_wipe(c->new_rx_iv, sizeof(c->new_rx_iv));
    ssh_wipe(c->new_rx_mac, sizeof(c->new_rx_mac));
    if (c->strict_kex && !c->kex_done_once) {
        c->rx_seq = 0u;
    }
    c->kex_done_once = 1u;
    uint8_t next_state = c->rekeying ? c->pre_rekey_state : (uint8_t)SSH_ST_SERVICE;
    c->rekeying = 0u;
    c->state = next_state;
}

static void handle_service_request(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    const uint8_t *svc;
    size_t svc_len;
    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_str(&rd, &svc, &svc_len) || rd.left != 0u) {
        conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Malformed SERVICE_REQUEST");
        return;
    }
    if (!ssh_streq_mem(svc, svc_len, "ssh-userauth")) {
        conn_disconnect(c, SSH_DISCONNECT_SERVICE_NOT_AVAILABLE, "Unsupported service");
        return;
    }
    struct SshBuf b;
    sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
    sbuf_put_u8(&b, SSH_MSG_SERVICE_ACCEPT);
    sbuf_put_cstr(&b, "ssh-userauth");
    if (!b.err) (void)conn_send_packet(c, b.data, b.len);
    c->state = SSH_ST_USERAUTH;
}

static void send_userauth_failure(struct SshConn *c)
{
    struct SshBuf b;
    sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
    sbuf_put_u8(&b, SSH_MSG_USERAUTH_FAILURE);
    sbuf_put_cstr(&b, "password");
    sbuf_put_u8(&b, 0); /* partial success = FALSE */
    if (!b.err) (void)conn_send_packet(c, b.data, b.len);
}

static void handle_userauth_request(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    const uint8_t *user, *svc, *method;
    size_t user_len, svc_len, method_len;

    if (++c->auth_requests > SSHD_MAX_AUTH_REQUESTS) {
        conn_disconnect(c, SSH_DISCONNECT_NO_MORE_AUTH_METHODS_AVAILABLE, "Too many auth requests");
        return;
    }

    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_str(&rd, &user, &user_len) ||
        !srd_str(&rd, &svc, &svc_len) ||
        !srd_str(&rd, &method, &method_len)) {
        conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Malformed USERAUTH_REQUEST");
        return;
    }

    if (!ssh_streq_mem(svc, svc_len, "ssh-connection")) {
        conn_disconnect(c, SSH_DISCONNECT_SERVICE_NOT_AVAILABLE, "Unsupported auth service");
        return;
    }

    if (ssh_streq_mem(method, method_len, "password")) {
        uint8_t change_pw;
        const uint8_t *pass;
        size_t pass_len;
        if (!srd_u8(&rd, &change_pw) || !srd_str(&rd, &pass, &pass_len)) {
            conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Malformed password request");
            return;
        }
        int authed = 0;
        int has_nul = 0;
        for (size_t i = 0; i < user_len; i++) if (user[i] == 0) has_nul = 1;
        for (size_t i = 0; i < pass_len; i++) if (pass[i] == 0) has_nul = 1;
        if (!has_nul && change_pw == 0 && user_len > 0 && user_len < SSHD_USER_MAX &&
            pass_len < SSHD_PASS_MAX && g_sshd.cb.auth) {
            char ubuf[SSHD_USER_MAX];
            char pbuf[SSHD_PASS_MAX];
            memcpy(ubuf, user, user_len);
            ubuf[user_len] = '\0';
            memcpy(pbuf, pass, pass_len);
            pbuf[pass_len] = '\0';
            authed = g_sshd.cb.auth(ubuf, pbuf, g_sshd.cb.cb_ctx) ? 1 : 0;
            ssh_wipe(pbuf, sizeof(pbuf));
            if (authed) {
                memcpy(c->username, ubuf, user_len + 1u);
            }
        }
        if (authed) {
            g_sshd.auth_ok++;
            c->authenticated = 1u;
            c->state = SSH_ST_READY;
            uint8_t ok = SSH_MSG_USERAUTH_SUCCESS;
            (void)conn_send_packet(c, &ok, 1u);
            sshd_log("session authenticated");
        } else {
            g_sshd.auth_fail++;
            c->auth_failures++;
            sshd_log("password authentication failed");
            if (c->auth_failures >= SSHD_MAX_AUTH_FAILS) {
                conn_disconnect(c, SSH_DISCONNECT_NO_MORE_AUTH_METHODS_AVAILABLE,
                                "Too many authentication failures");
            } else {
                send_userauth_failure(c);
            }
        }
        return;
    }

    /* "none", "publickey", "keyboard-interactive", etc. -> advertise "password". */
    send_userauth_failure(c);
}

static void handle_global_request(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    const uint8_t *name;
    size_t name_len;
    uint8_t want_reply;
    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_str(&rd, &name, &name_len) || !srd_u8(&rd, &want_reply)) return;
    if (want_reply) {
        uint8_t reply = ssh_streq_mem(name, name_len, "keepalive@openssh.com")
            ? SSH_MSG_REQUEST_SUCCESS : SSH_MSG_REQUEST_FAILURE;
        (void)conn_send_packet(c, &reply, 1u);
    }
}

static void handle_channel_open(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    const uint8_t *ctype;
    size_t ctype_len;
    uint32_t sender_chan, init_win, max_pkt;

    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_str(&rd, &ctype, &ctype_len) ||
        !srd_u32(&rd, &sender_chan) ||
        !srd_u32(&rd, &init_win) ||
        !srd_u32(&rd, &max_pkt)) {
        conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Malformed CHANNEL_OPEN");
        return;
    }

    if (!ssh_streq_mem(ctype, ctype_len, "session") || c->chan_open) {
        struct SshBuf b;
        sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
        sbuf_put_u8(&b, SSH_MSG_CHANNEL_OPEN_FAILURE);
        sbuf_put_u32(&b, sender_chan);
        sbuf_put_u32(&b, c->chan_open ? SSH_OPEN_RESOURCE_SHORTAGE : SSH_OPEN_UNKNOWN_CHANNEL_TYPE);
        sbuf_put_cstr(&b, c->chan_open ? "Single session per connection" : "Unsupported channel type");
        sbuf_put_cstr(&b, "");
        if (!b.err) (void)conn_send_packet(c, b.data, b.len);
        return;
    }

    c->chan_open = 1u;
    c->local_chan = 0u;
    c->remote_chan = sender_chan;
    c->remote_window = init_win;
    c->remote_max_pkt = max_pkt < 256u ? 256u : (max_pkt > 32768u ? 32768u : max_pkt);
    c->local_window = SSHD_LOCAL_WINDOW_INIT;
    c->pty_active = 0u;
    c->shell_active = 0u;
    c->chan_close_sent = 0u;
    c->pending_close = 0u;
    c->pty_cols = 80u;
    c->pty_rows = 24u;
    c->line_len = 0u;

    struct SshBuf b;
    sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
    sbuf_put_u8(&b, SSH_MSG_CHANNEL_OPEN_CONFIRMATION);
    sbuf_put_u32(&b, c->remote_chan);
    sbuf_put_u32(&b, c->local_chan);
    sbuf_put_u32(&b, c->local_window);
    sbuf_put_u32(&b, SSHD_LOCAL_MAX_PKT);
    if (!b.err) (void)conn_send_packet(c, b.data, b.len);
}

static void handle_channel_window_adjust(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    uint32_t recip, add;
    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_u32(&rd, &recip) || !srd_u32(&rd, &add)) return;
    if (!c->chan_open || recip != c->local_chan) return;
    if (0xFFFFFFFFu - c->remote_window < add) c->remote_window = 0xFFFFFFFFu;
    else c->remote_window += add;
}

static void handle_channel_request(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    uint32_t recip;
    const uint8_t *rtype;
    size_t rtype_len;
    uint8_t want_reply;

    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_u32(&rd, &recip) ||
        !srd_str(&rd, &rtype, &rtype_len) ||
        !srd_u8(&rd, &want_reply)) {
        conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Malformed CHANNEL_REQUEST");
        return;
    }

    if (!c->chan_open || recip != c->local_chan) {
        if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_FAILURE);
        return;
    }

    if (ssh_streq_mem(rtype, rtype_len, "pty-req")) {
        const uint8_t *term, *modes;
        size_t term_len, modes_len;
        uint32_t cols, rows, pxw, pxh;
        if (!srd_str(&rd, &term, &term_len) ||
            !srd_u32(&rd, &cols) || !srd_u32(&rd, &rows) ||
            !srd_u32(&rd, &pxw)  || !srd_u32(&rd, &pxh) ||
            !srd_str(&rd, &modes, &modes_len)) {
            if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_FAILURE);
            return;
        }
        (void)term; (void)term_len; (void)pxw; (void)pxh; (void)modes; (void)modes_len;
        c->pty_active = 1u;
        c->pty_cols = cols ? cols : 80u;
        c->pty_rows = rows ? rows : 24u;
        if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_SUCCESS);
    } else if (ssh_streq_mem(rtype, rtype_len, "window-change")) {
        uint32_t cols, rows, pxw, pxh;
        if (srd_u32(&rd, &cols) && srd_u32(&rd, &rows) &&
            srd_u32(&rd, &pxw) && srd_u32(&rd, &pxh)) {
            if (cols) c->pty_cols = cols;
            if (rows) c->pty_rows = rows;
        }
        if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_SUCCESS);
    } else if (ssh_streq_mem(rtype, rtype_len, "env")) {
        if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_SUCCESS);
    } else if (ssh_streq_mem(rtype, rtype_len, "shell")) {
        if (c->shell_active || c->chan_close_sent) {
            if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_FAILURE);
            return;
        }
        c->shell_active = 1u;
        c->line_len = 0u;
        if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_SUCCESS);
        if (c->pty_active) {
            conn_send_cstr(c, "VibeOS SSH-2 Shell (type 'help' for commands, 'exit' to disconnect)\r\n");
            conn_send_prompt(c);
        }
    } else if (ssh_streq_mem(rtype, rtype_len, "exec")) {
        const uint8_t *cmd;
        size_t cmd_len;
        if (c->shell_active || c->chan_close_sent || !srd_str(&rd, &cmd, &cmd_len)) {
            if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_FAILURE);
            return;
        }
        if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_SUCCESS);
        int rc = 0;
        if (cmd_len >= 256u) {
            conn_emit_cb(c, "ERROR: COMMAND TOO LONG\n", 24u);
            rc = 1;
        } else {
            char cmd_buf[256];
            memcpy(cmd_buf, cmd, cmd_len);
            cmd_buf[cmd_len] = '\0';
            if (g_sshd.cb.exec) {
                g_sshd.in_exec = 1;
                rc = g_sshd.cb.exec(c->username, cmd_buf, conn_emit_cb, c, g_sshd.cb.cb_ctx);
                g_sshd.in_exec = 0;
            } else {
                conn_emit_cb(c, "No shell handler registered\n", 28u);
                rc = 127;
            }
        }
        (void)conn_try_finish_channel(c, (int32_t)rc);
    } else {
        if (want_reply) conn_send_chan_reply(c, SSH_MSG_CHANNEL_FAILURE);
    }
}

static void handle_channel_data(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    uint32_t recip;
    const uint8_t *data;
    size_t dlen;
    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_u32(&rd, &recip) || !srd_str(&rd, &data, &dlen)) return;
    if (!c->chan_open || recip != c->local_chan) return;

    if (dlen < (size_t)c->local_window) c->local_window -= (uint32_t)dlen;
    else c->local_window = 0u;
    if (c->local_window < SSHD_LOCAL_WINDOW_INIT / 2u) {
        uint32_t inc = SSHD_LOCAL_WINDOW_INIT - c->local_window;
        struct SshBuf b;
        sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
        sbuf_put_u8(&b, SSH_MSG_CHANNEL_WINDOW_ADJUST);
        sbuf_put_u32(&b, c->remote_chan);
        sbuf_put_u32(&b, inc);
        if (!b.err && conn_send_packet(c, b.data, b.len))
            c->local_window += inc;
    }

    if (c->shell_active && dlen > 0) {
        conn_handle_shell_input(c, data, dlen);
    }
}

static void handle_channel_eof(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    uint32_t recip;
    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_u32(&rd, &recip)) return;
    if (!c->chan_open || recip != c->local_chan) return;

    if (c->shell_active && !c->chan_close_sent) {
        if (c->line_len > 0) conn_exec_shell_line(c);
        if (!c->chan_close_sent) (void)conn_try_finish_channel(c, 0);
    }
}

static void handle_channel_close(struct SshConn *c, const uint8_t *payload, size_t len)
{
    struct SshRd rd;
    uint32_t recip;
    srd_init(&rd, payload + 1u, len - 1u);
    if (!srd_u32(&rd, &recip)) return;
    if (!c->chan_open || recip != c->local_chan) return;

    if (!c->chan_close_sent) {
        struct SshBuf b;
        sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
        sbuf_put_u8(&b, SSH_MSG_CHANNEL_CLOSE);
        sbuf_put_u32(&b, c->remote_chan);
        if (!b.err) (void)conn_send_packet(c, b.data, b.len);
        c->chan_close_sent = 1u;
    }
    c->chan_open = 0u;
    c->shell_active = 0u;
}

static void conn_dispatch_packet(struct SshConn *c, const uint8_t *payload, size_t len)
{
    if (len == 0) {
        conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Empty packet");
        return;
    }

    uint8_t msg = payload[0];
    if (msg == SSH_MSG_DISCONNECT) {
        c->closing = 1u;
        return;
    }

    if (msg == SSH_MSG_IGNORE || msg == SSH_MSG_DEBUG || msg == SSH_MSG_EXT_INFO) {
        if (!c->kex_done_once && c->strict_kex) {
            conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Unexpected message in strict KEX");
        }
        return;
    }
    if (msg == SSH_MSG_UNIMPLEMENTED) {
        if (!c->kex_done_once && c->strict_kex) {
            conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "UNIMPLEMENTED in strict KEX");
        }
        return;
    }

    switch (c->state) {
    case SSH_ST_KEXINIT:
        if (msg == SSH_MSG_KEXINIT) handle_kexinit(c, payload, len);
        else conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Expected KEXINIT");
        break;
    case SSH_ST_KEX_DH:
        if (msg == SSH_MSG_KEX_ECDH_INIT) handle_kex_ecdh_init(c, payload, len);
        else conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Expected KEX_ECDH_INIT");
        break;
    case SSH_ST_NEWKEYS:
        if (msg == SSH_MSG_NEWKEYS) handle_newkeys(c, len);
        else conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Expected NEWKEYS");
        break;
    case SSH_ST_SERVICE:
        if (msg == SSH_MSG_SERVICE_REQUEST) handle_service_request(c, payload, len);
        else if (msg == SSH_MSG_KEXINIT) handle_kexinit(c, payload, len);
        else conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Expected SERVICE_REQUEST");
        break;
    case SSH_ST_USERAUTH:
        if (msg == SSH_MSG_USERAUTH_REQUEST) handle_userauth_request(c, payload, len);
        else if (msg == SSH_MSG_KEXINIT) handle_kexinit(c, payload, len);
        else conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Expected USERAUTH_REQUEST");
        break;
    case SSH_ST_READY:
        switch (msg) {
        case SSH_MSG_KEXINIT:               handle_kexinit(c, payload, len); break;
        case SSH_MSG_GLOBAL_REQUEST:        handle_global_request(c, payload, len); break;
        case SSH_MSG_CHANNEL_OPEN:          handle_channel_open(c, payload, len); break;
        case SSH_MSG_CHANNEL_WINDOW_ADJUST: handle_channel_window_adjust(c, payload, len); break;
        case SSH_MSG_CHANNEL_REQUEST:       handle_channel_request(c, payload, len); break;
        case SSH_MSG_CHANNEL_DATA:          handle_channel_data(c, payload, len); break;
        case SSH_MSG_CHANNEL_EOF:           handle_channel_eof(c, payload, len); break;
        case SSH_MSG_CHANNEL_CLOSE:         handle_channel_close(c, payload, len); break;
        default: {
            struct SshBuf b;
            sbuf_init(&b, g_pkt_scratch, sizeof(g_pkt_scratch));
            sbuf_put_u8(&b, SSH_MSG_UNIMPLEMENTED);
            sbuf_put_u32(&b, c->rx_seq - 1u);
            if (!b.err) (void)conn_send_packet(c, b.data, b.len);
            break;
        }
        }
        break;
    default:
        conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Invalid state");
        break;
    }
}

/* ========================================================================= */
/* RX Stream Framing (Banner + Encrypted/Plaintext Binary Packets)           */
/* ========================================================================= */

static void conn_process_rx(struct SshConn *c)
{
    while (!c->closing && c->rx_len > 0) {
        if (c->state == SSH_ST_BANNER) {
            size_t nl = 0;
            int found = 0;
            size_t limit = c->rx_len < 256u ? c->rx_len : 256u;
            for (nl = 0; nl < limit; nl++) {
                if (c->rx_buf[nl] == '\n') { found = 1; break; }
            }
            if (!found) {
                if (c->rx_len >= 255u) {
                    conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_VERSION_NOT_SUPPORTED,
                                    "Version string too long");
                }
                return;
            }
            size_t line_len = nl;
            if (line_len > 0 && c->rx_buf[line_len - 1u] == '\r') line_len--;
            size_t consume = nl + 1u;

            if (line_len >= 4u && memcmp(c->rx_buf, "SSH-", 4u) == 0) {
                if ((line_len < 8u || memcmp(c->rx_buf, "SSH-2.0-", 8u) != 0) &&
                    (line_len < 9u || memcmp(c->rx_buf, "SSH-1.99-", 9u) != 0)) {
                    conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_VERSION_NOT_SUPPORTED,
                                    "SSH-2.0 required");
                    return;
                }
                br_sha256_init(&c->kex_hash_base);
                sha256_ssh_str(&c->kex_hash_base, c->rx_buf, line_len);
                sha256_ssh_str(&c->kex_hash_base, SSHD_BANNER_STR, ssh_strlen(SSHD_BANNER_STR));
                memcpy(&c->kex_hash, &c->kex_hash_base, sizeof(c->kex_hash));
                c->state = SSH_ST_KEXINIT;
            } else {
                if (++c->preamble_lines > SSHD_MAX_PREAMBLE_LINES) {
                    conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Too many preamble lines");
                    return;
                }
            }

            if (consume < c->rx_len) {
                memmove(c->rx_buf, c->rx_buf + consume, c->rx_len - consume);
            }
            c->rx_len -= consume;
            continue;
        }

        size_t block_size = c->rx_encrypted ? 16u : 8u;
        size_t mac_len = c->rx_encrypted ? 32u : 0u;
        if (c->rx_len < block_size) return;

        if (c->rx_encrypted && !c->rx_hdr_decrypted) {
            ssh_aes128_ctr_run(&c->rx_aes, c->rx_ctr, c->rx_buf, 16u);
            c->rx_hdr_decrypted = 1u;
        }

        uint32_t pkt_len = get_be32(c->rx_buf);
        if (pkt_len < 12u || pkt_len > SSHD_RX_BUF_SIZE - 4u - mac_len) {
            conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Invalid packet length");
            return;
        }
        size_t body_len = 4u + (size_t)pkt_len;
        if ((body_len % block_size) != 0u) {
            conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Unaligned packet length");
            return;
        }
        size_t total_len = body_len + mac_len;
        if (c->rx_len < total_len) return;

        if (c->rx_encrypted) {
            if (body_len > 16u) {
                ssh_aes128_ctr_run(&c->rx_aes, c->rx_ctr, c->rx_buf + 16u, body_len - 16u);
            }
            uint8_t seq_be[4], expected_mac[32];
            br_hmac_context hc;
            put_be32(seq_be, c->rx_seq);
            br_hmac_init(&hc, &c->rx_mac_key, 32u);
            br_hmac_update(&hc, seq_be, 4u);
            br_hmac_update(&hc, c->rx_buf, body_len);
            br_hmac_out(&hc, expected_mac);
            ssh_wipe(&hc, sizeof(hc));

            int mac_ok = ssh_ct_eq(expected_mac, c->rx_buf + body_len, 32u);
            ssh_wipe(expected_mac, sizeof(expected_mac));
            if (!mac_ok) {
                conn_disconnect(c, SSH_DISCONNECT_MAC_ERROR, "MAC verification failed");
                return;
            }
        }

        uint8_t pad_len = c->rx_buf[4];
        if (pad_len < 4u || (uint32_t)pad_len + 1u > pkt_len) {
            conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "Invalid padding length");
            return;
        }
        size_t payload_len = (size_t)pkt_len - 1u - (size_t)pad_len;
        uint8_t msg_type = payload_len > 0 ? c->rx_buf[5] : 0u;

        c->rx_seq++;
        c->rx_hdr_decrypted = 0u;

        conn_dispatch_packet(c, c->rx_buf + 5u, payload_len);

        /* Wipe sensitive USERAUTH packets immediately before shifting buffer. */
        if (msg_type == SSH_MSG_USERAUTH_REQUEST) {
            ssh_wipe(c->rx_buf, total_len);
        }
        if (total_len < c->rx_len) {
            memmove(c->rx_buf, c->rx_buf + total_len, c->rx_len - total_len);
        }
        c->rx_len -= total_len;
    }
}

static void conn_on_open(struct SshConn *c)
{
    c->state = SSH_ST_BANNER;
    c->last_activity_ms = sshd_now_ms();
    g_sshd.total_conns++;

    /* Mix fresh timing entropy on every new connection. */
    uint32_t now = c->last_activity_ms;
    sshd_seed_entropy(&now, sizeof(now));

    /* Send server banner followed immediately by initial SSH_MSG_KEXINIT. */
    if (!conn_queue_raw(c, (const uint8_t *)SSHD_BANNER_WIRE, ssh_strlen(SSHD_BANNER_WIRE))) {
        c->closing = 1u;
        return;
    }
    sshd_rand_bytes(c->kex_cookie, sizeof(c->kex_cookie));
    size_t is_len = build_kexinit_payload(g_pkt_scratch, sizeof(g_pkt_scratch), c->kex_cookie, 1);
    if (is_len == 0 || !conn_send_packet(c, g_pkt_scratch, is_len)) {
        c->closing = 1u;
    }
}

static struct SshConn *alloc_conn_slot(void)
{
    for (int i = 0; i < SSHD_MAX_CONNS; i++) {
        if (!g_sshd.conns[i].used) {
            struct SshConn *c = &g_sshd.conns[i];
            conn_wipe_and_free(c);
            c->used = 1u;
            return c;
        }
    }
    return NULL;
}

/* ========================================================================= */
/* Periodic service & timeout management                                     */
/* ========================================================================= */

void sshd_service(void)
{
    uint32_t now = sshd_now_ms();
    for (int i = 0; i < SSHD_MAX_CONNS; i++) {
        struct SshConn *c = &g_sshd.conns[i];
        if (!c->used) continue;

        if (c->pending_close) {
            (void)conn_try_finish_channel(c, c->pending_exit_code);
        }
        conn_flush_tx(c);

        if (c->closing && c->tx_len == 0) {
            (void)conn_close_now(c);
            continue;
        }
        if (!c->authenticated && (now - c->last_activity_ms) > SSHD_AUTH_TIMEOUT_MS) {
            conn_disconnect(c, SSH_DISCONNECT_BY_APPLICATION, "Handshake timeout");
            if (c->tx_len == 0) (void)conn_close_now(c);
            continue;
        }
        if (c->chan_close_sent && (now - c->close_sent_ms) > SSHD_CLOSE_LINGER_MS) {
            (void)conn_close_now(c);
            continue;
        }
        if ((now - c->last_activity_ms) > SSHD_IDLE_TIMEOUT_MS) {
            conn_disconnect(c, SSH_DISCONNECT_BY_APPLICATION, "Idle timeout");
            if (c->tx_len == 0) (void)conn_close_now(c);
        }
    }
}

/* ========================================================================= */
/* Platform TCP listener & callbacks                                         */
/* ========================================================================= */

#ifndef SSHD_HOST_TEST

static err_t sshd_lwip_sent(void *arg, struct tcp_pcb *pcb, u16_t len)
{
    (void)pcb;
    (void)len;
    struct SshConn *c = (struct SshConn *)arg;
    if (!c || !c->used) return ERR_OK;
    if (c->pending_close) {
        (void)conn_try_finish_channel(c, c->pending_exit_code);
    }
    conn_flush_tx(c);
    if (c->closing && c->tx_len == 0) {
        return conn_close_now(c) ? ERR_ABRT : ERR_OK;
    }
    return ERR_OK;
}

static void sshd_lwip_err(void *arg, err_t err)
{
    (void)err;
    struct SshConn *c = (struct SshConn *)arg;
    if (!c || !c->used) return;
    /* lwIP has already freed the PCB before invoking tcp_err. */
    c->pcb = NULL;
    conn_wipe_and_free(c);
}

static err_t sshd_lwip_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    if (g_sshd.in_exec) return ERR_MEM;
    struct SshConn *c = (struct SshConn *)arg;
    if (!c || !c->used || c->pcb != pcb) {
        if (p) {
            tcp_recved(pcb, p->tot_len);
            pbuf_free(p);
        }
        return ERR_OK;
    }

    if (err != ERR_OK || !p) {
        if (p) pbuf_free(p);
        return conn_close_now(c) ? ERR_ABRT : ERR_OK;
    }

    c->last_activity_ms = sshd_now_ms();
    u16_t tot = p->tot_len;
    for (struct pbuf *q = p; q && !c->closing; q = q->next) {
        const uint8_t *src = (const uint8_t *)q->payload;
        size_t rem = (size_t)q->len;
        while (rem > 0 && !c->closing) {
            size_t avail = SSHD_RX_BUF_SIZE - c->rx_len;
            if (avail == 0) {
                conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "RX buffer overflow");
                break;
            }
            size_t take = rem < avail ? rem : avail;
            memcpy(c->rx_buf + c->rx_len, src, take);
            c->rx_len += take;
            src += take;
            rem -= take;
            conn_process_rx(c);
        }
    }
    tcp_recved(pcb, tot);
    pbuf_free(p);

    conn_flush_tx(c);
    if (c->closing && c->tx_len == 0) {
        return conn_close_now(c) ? ERR_ABRT : ERR_OK;
    }
    return ERR_OK;
}

static err_t sshd_lwip_accept(void *arg, struct tcp_pcb *newpcb, err_t err)
{
    (void)arg;
    if (err != ERR_OK || !newpcb) return ERR_VAL;

    struct SshConn *c = alloc_conn_slot();
    if (!c) {
        tcp_abort(newpcb);
        return ERR_ABRT;
    }
    tcp_accepted(g_sshd.listen_pcb);
    c->pcb = newpcb;
    tcp_arg(newpcb, c);
    tcp_recv(newpcb, sshd_lwip_recv);
    tcp_sent(newpcb, sshd_lwip_sent);
    tcp_err(newpcb, sshd_lwip_err);
    tcp_nagle_disable(newpcb);

    conn_on_open(c);
    if (c->closing && c->tx_len == 0) {
        return conn_close_now(c) ? ERR_ABRT : ERR_OK;
    }
    return ERR_OK;
}

int sshd_start(uint16_t port)
{
    if (port == 0) port = SSHD_DEFAULT_PORT;
    if (g_sshd.running) sshd_stop();
    if (!g_sshd.has_host_key) {
        if (!sshd_generate_host_key(NULL)) return -1;
    }

    struct tcp_pcb *pcb = tcp_new();
    if (!pcb) return -2;
    if (tcp_bind(pcb, IP_ADDR_ANY, port) != ERR_OK) {
        tcp_close(pcb);
        return -3;
    }
    struct tcp_pcb *lpcb = tcp_listen_with_backlog(pcb, SSHD_MAX_CONNS);
    if (!lpcb) {
        tcp_close(pcb);
        return -4;
    }
    tcp_accept(lpcb, sshd_lwip_accept);
    g_sshd.listen_pcb = lpcb;
    g_sshd.running = 1;
    g_sshd.port = port;
    sshd_log("listening");
    return 0;
}

void sshd_stop(void)
{
    if (g_sshd.listen_pcb) {
        tcp_accept(g_sshd.listen_pcb, NULL);
        if (tcp_close(g_sshd.listen_pcb) != ERR_OK) {
            tcp_abort(g_sshd.listen_pcb);
        }
        g_sshd.listen_pcb = NULL;
    }
    for (int i = 0; i < SSHD_MAX_CONNS; i++) {
        if (g_sshd.conns[i].used) {
            (void)conn_close_now(&g_sshd.conns[i]);
        }
    }
    g_sshd.running = 0;
}

#else /* SSHD_HOST_TEST */

static int set_nonblock(int fd)
{
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return -1;
    return fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

int sshd_host_start_loopback(uint16_t port)
{
    if (g_sshd.running) sshd_stop();
    if (!g_sshd.has_host_key) {
        if (!sshd_generate_host_key(NULL)) return -1;
    }

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -2;
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    if (set_nonblock(fd) < 0) { close(fd); return -2; }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -3;
    }
    if (listen(fd, 8) < 0) {
        close(fd);
        return -4;
    }
    socklen_t alen = sizeof(addr);
    if (getsockname(fd, (struct sockaddr *)&addr, &alen) < 0) {
        close(fd);
        return -5;
    }
    g_sshd.listen_fd = fd;
    g_sshd.bound_port = ntohs(addr.sin_port);
    g_sshd.port = g_sshd.bound_port;
    g_sshd.running = 1;
    for (int i = 0; i < SSHD_MAX_CONNS; i++) g_sshd.conns[i].fd = -1;
    return 0;
}

int sshd_start(uint16_t port)
{
    return sshd_host_start_loopback(port ? port : SSHD_DEFAULT_PORT);
}

void sshd_stop(void)
{
    if (g_sshd.running && g_sshd.listen_fd >= 0) {
        close(g_sshd.listen_fd);
        g_sshd.listen_fd = -1;
    }
    for (int i = 0; i < SSHD_MAX_CONNS; i++) {
        if (g_sshd.conns[i].used) {
            (void)conn_close_now(&g_sshd.conns[i]);
        }
    }
    g_sshd.running = 0;
    g_sshd.bound_port = 0;
}

uint16_t sshd_host_bound_port(void)
{
    return g_sshd.bound_port;
}

int sshd_host_poll_once(int timeout_ms)
{
    struct pollfd pfds[1 + SSHD_MAX_CONNS];
    int map[1 + SSHD_MAX_CONNS];
    nfds_t nfds = 0;

    if (g_sshd.running && g_sshd.listen_fd >= 0) {
        pfds[nfds].fd = g_sshd.listen_fd;
        pfds[nfds].events = POLLIN;
        pfds[nfds].revents = 0;
        map[nfds] = -1;
        nfds++;
    }
    for (int i = 0; i < SSHD_MAX_CONNS; i++) {
        struct SshConn *c = &g_sshd.conns[i];
        if (!c->used || c->fd < 0) continue;
        pfds[nfds].fd = c->fd;
        pfds[nfds].events = (short)((c->closing ? 0 : POLLIN) | (c->tx_len > 0 ? POLLOUT : 0));
        pfds[nfds].revents = 0;
        map[nfds] = i;
        nfds++;
    }
    if (nfds == 0) return 0;

    int rc = poll(pfds, nfds, timeout_ms);
    if (rc < 0) return errno == EINTR ? 0 : -1;

    for (nfds_t k = 0; k < nfds; k++) {
        if (pfds[k].revents == 0) continue;
        if (map[k] == -1) {
            for (;;) {
                int cfd = accept(g_sshd.listen_fd, NULL, NULL);
                if (cfd < 0) break;
                struct SshConn *c = alloc_conn_slot();
                if (!c) { close(cfd); break; }
                int one = 1;
                (void)setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
                (void)set_nonblock(cfd);
                c->fd = cfd;
                conn_on_open(c);
                if (c->closing && c->tx_len == 0) (void)conn_close_now(c);
            }
        } else {
            struct SshConn *c = &g_sshd.conns[map[k]];
            if (!c->used) continue;
            if (pfds[k].revents & POLLOUT) {
                conn_flush_tx(c);
            }
            if ((pfds[k].revents & (POLLIN | POLLHUP | POLLERR)) && c->used && !c->closing) {
                for (;;) {
                    size_t avail = SSHD_RX_BUF_SIZE - c->rx_len;
                    if (avail == 0) {
                        conn_disconnect(c, SSH_DISCONNECT_PROTOCOL_ERROR, "RX buffer overflow");
                        break;
                    }
                    ssize_t r = recv(c->fd, c->rx_buf + c->rx_len, avail, 0);
                    if (r > 0) {
                        c->last_activity_ms = sshd_now_ms();
                        c->rx_len += (size_t)r;
                        conn_process_rx(c);
                        if (c->closing) break;
                    } else if (r == 0) {
                        (void)conn_close_now(c);
                        break;
                    } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
                        break;
                    } else {
                        (void)conn_close_now(c);
                        break;
                    }
                }
            }
        }
    }

    sshd_service();
    return rc;
}

int sshd_test_ecdsa_sign(const uint8_t priv32[32], const uint8_t hash32[32],
                         uint8_t sig64_out[64])
{
    return ecdsa_p256_sign_raw(priv32, hash32, sig64_out, sig64_out + 32);
}

void sshd_test_aes128_ctr(const uint8_t key16[16], uint8_t ctr16[16],
                          uint8_t *data, size_t len)
{
    br_aes_ct_ctr_keys ctx;
    br_aes_ct_ctr_init(&ctx, key16, 16u);
    ssh_aes128_ctr_run(&ctx, ctr16, data, len);
}

#endif /* SSHD_HOST_TEST */
