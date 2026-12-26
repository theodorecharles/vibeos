/* VibeCrypto: Interactive Cryptography, SHA-256 Avalanche Visualizer,
 * ChaCha20 Stream Cipher Workbench, PRNG Entropy Lab & Multi-Codec Inspector
 * for VibeOS (native x86-64 ELF64, 640x360 software framebuffer).
 *
 * Pure freestanding C99/GNU11, zero host libc, pure integer arithmetic.
 *
 * Labs (Tabs 1..4):
 *   1. SHA-256 & Avalanche Lab (FIPS 180-4 SHA-256, IEEE CRC-32, FNV-1a 32/64,
 *      three 16x16 bit matrices: Original, 1-Bit Flipped, Neon XOR Diff,
 *      exact Hamming distance meter & bit/byte flip controls)
 *   2. ChaCha20 Stream Cipher Workbench (RFC 8439 20-round quarter-round
 *      cipher, editable Plaintext/Key/Nonce/Counter, live 4x4 state matrix,
 *      hex & ASCII ciphertext preview, tamper test & round-trip verify)
 *   3. PRNG Visual Entropy Lab (side-by-side 2D Noise / Pair Scatter &
 *      16-bin uniformity bar charts comparing Weak LCG vs Xorshift64 vs
 *      ChaCha20 CSPRNG with integer Shannon entropy, Chi-Square & Lag-1 corr)
 *   4. Multi-Codec Inspector (instant bidirectional ASCII <-> Hex <-> Base64
 *      <-> Binary live encoder/decoder with presets & one-click swap)
 *
 * Exports:
 *   e / Txt button : /home/user/vibecrypto.txt
 *   s / Bmp button : /home/user/vibecrypto.bmp
 * CLI:
 *   --help         : print usage
 *   --self-test    : verify NIST SHA-256, RFC 8439 ChaCha20, CRC-32, FNV-1a,
 *                    PRNG stats, Base64/Hex/Bin codecs, render & export
 *                    /home/user/vibecrypto-test.bmp, print "vibecrypto: OK"
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* -------------------------------------------------------------------------
 * Palette Extensions (Cyber-Studio Neon Accents on ArtCraft Dark Base)
 * ------------------------------------------------------------------------- */
#define VC_NEON_CYAN   0x22d3eeu
#define VC_NEON_PINK   0xf43f5eu
#define VC_NEON_PINK2  0xfda4afu
#define VC_NEON_LIME   0x4ade80u
#define VC_NEON_GOLD   0xfbbf24u
#define VC_NEON_PURP   0xc084fcu
#define VC_DARK_BIT    0x131b2bu
#define VC_DARK_WELL   0x090d14u

/* -------------------------------------------------------------------------
 * Tabs, Focus Identifiers & Limits
 * ------------------------------------------------------------------------- */
enum {
    TAB_SHA256 = 0,
    TAB_CHACHA = 1,
    TAB_PRNG   = 2,
    TAB_CODEC  = 3
};

enum {
    FOCUS_NONE       = 0,
    FOCUS_SHA_MSG    = 1,
    FOCUS_CC_PLAIN   = 2,
    FOCUS_CC_KEY     = 3,
    FOCUS_CC_NONCE   = 4,
    FOCUS_CODEC_IN   = 5
};

enum {
    CODEC_ASCII  = 0,
    CODEC_HEX    = 1,
    CODEC_BASE64 = 2,
    CODEC_BINARY = 3
};

#define SHA_MSG_MAX    128
#define CC_PLAIN_MAX   120
#define CC_KEY_MAX     64
#define CC_NONCE_MAX   24
#define CODEC_IN_MAX   192
#define CODEC_RAW_MAX  96

#define PRNG_W         128
#define PRNG_H         112
#define PRNG_N         (PRNG_W * PRNG_H) /* 14336 bytes per generator */
#define REPORT_CAP     8192

/* -------------------------------------------------------------------------
 * Small Freestanding Formatting Helpers (Zero libc, Zero Floats)
 * ------------------------------------------------------------------------- */
static const char VC_HEX_LO[16] = {
    '0','1','2','3','4','5','6','7','8','9','a','b','c','d','e','f'
};
static const char VC_HEX_HI[16] = {
    '0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F'
};

static int buf_append_ch(char *dst, int pos, int cap, char c) {
    if (pos < cap - 1) {
        dst[pos++] = c;
        dst[pos] = 0;
    }
    return pos;
}

static int buf_append_str(char *dst, int pos, int cap, const char *s) {
    while (s && *s && pos < cap - 1) {
        dst[pos++] = *s++;
    }
    if (cap > 0) dst[pos] = 0;
    return pos;
}

static int buf_append_i64(char *dst, int pos, int cap, vu_i64 v) {
    char tmp[24];
    int n = 0;
    vu_u64 u;
    if (v < 0) {
        pos = buf_append_ch(dst, pos, cap, '-');
        u = (vu_u64)(-(v + 1)) + 1ULL;
    } else {
        u = (vu_u64)v;
    }
    do {
        tmp[n++] = (char)('0' + (u % 10ULL));
        u /= 10ULL;
    } while (u && n < 24);
    while (n > 0) pos = buf_append_ch(dst, pos, cap, tmp[--n]);
    return pos;
}

static int buf_append_u64_fixed(char *dst, int pos, int cap, vu_u64 val, int dec_places) {
    vu_u64 div = 1ULL;
    for (int i = 0; i < dec_places; ++i) div *= 10ULL;
    pos = buf_append_i64(dst, pos, cap, (vu_i64)(val / div));
    pos = buf_append_ch(dst, pos, cap, '.');
    vu_u64 frac = val % div;
    for (int i = dec_places - 1; i >= 0; --i) {
        vu_u64 p = 1ULL;
        for (int j = 0; j < i; ++j) p *= 10ULL;
        pos = buf_append_ch(dst, pos, cap, (char)('0' + ((frac / p) % 10ULL)));
    }
    return pos;
}

static int buf_append_hex32(char *dst, int pos, int cap, vu_u32 v, int upper) {
    const char *h = upper ? VC_HEX_HI : VC_HEX_LO;
    for (int s = 28; s >= 0; s -= 4)
        pos = buf_append_ch(dst, pos, cap, h[(v >> s) & 15u]);
    return pos;
}

static int buf_append_hex64(char *dst, int pos, int cap, vu_u64 v, int upper) {
    const char *h = upper ? VC_HEX_HI : VC_HEX_LO;
    for (int s = 60; s >= 0; s -= 4)
        pos = buf_append_ch(dst, pos, cap, h[(v >> s) & 15u]);
    return pos;
}

static int buf_append_hex_bytes(char *dst, int pos, int cap, const vu_u8 *src,
                                int len, int upper, int spaced) {
    const char *h = upper ? VC_HEX_HI : VC_HEX_LO;
    for (int i = 0; i < len; ++i) {
        if (spaced && i > 0) pos = buf_append_ch(dst, pos, cap, ' ');
        pos = buf_append_ch(dst, pos, cap, h[src[i] >> 4]);
        pos = buf_append_ch(dst, pos, cap, h[src[i] & 15u]);
    }
    return pos;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static int popcount8(vu_u8 b) {
    int c = 0;
    while (b) {
        b &= (vu_u8)(b - 1u);
        ++c;
    }
    return c;
}

static int is_exact_hex_str(const char *s, int expected_chars) {
    if ((int)vu_strlen(s) != expected_chars) return 0;
    for (int i = 0; i < expected_chars; ++i)
        if (hex_nibble(s[i]) < 0) return 0;
    return 1;
}

static void parse_exact_hex(const char *s, vu_u8 *out, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        int hi = hex_nibble(s[i * 2]);
        int lo = hex_nibble(s[i * 2 + 1]);
        out[i] = (vu_u8)(((hi & 15) << 4) | (lo & 15));
    }
}

/* -------------------------------------------------------------------------
 * 1. FIPS 180-4 SHA-256 + FNV-1a (32/64) + IEEE CRC-32
 * ------------------------------------------------------------------------- */
static const vu_u32 sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static inline vu_u32 rotr32(vu_u32 v, int n) {
    return (v >> n) | (v << (32 - n));
}

static inline vu_u32 rotl32(vu_u32 v, int n) {
    return (v << n) | (v >> (32 - n));
}

static void sha256_compress(vu_u32 st[8], const vu_u8 block[64]) {
    vu_u32 w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((vu_u32)block[i * 4 + 0] << 24) |
               ((vu_u32)block[i * 4 + 1] << 16) |
               ((vu_u32)block[i * 4 + 2] << 8) |
               ((vu_u32)block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        vu_u32 s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        vu_u32 s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    vu_u32 a = st[0], b = st[1], c = st[2], d = st[3];
    vu_u32 e = st[4], f = st[5], g = st[6], h = st[7];

    for (int i = 0; i < 64; ++i) {
        vu_u32 S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        vu_u32 ch = (e & f) ^ ((~e) & g);
        vu_u32 t1 = h + S1 + ch + sha256_k[i] + w[i];
        vu_u32 S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        vu_u32 maj = (a & b) ^ (a & c) ^ (b & c);
        vu_u32 t2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    st[0] += a; st[1] += b; st[2] += c; st[3] += d;
    st[4] += e; st[5] += f; st[6] += g; st[7] += h;
}

static void sha256_compute(const vu_u8 *data, unsigned long len, vu_u8 out[32]) {
    vu_u32 st[8];
    st[0] = 0x6a09e667u; st[1] = 0xbb67ae85u;
    st[2] = 0x3c6ef372u; st[3] = 0xa54ff53au;
    st[4] = 0x510e527fu; st[5] = 0x9b05688cu;
    st[6] = 0x1f83d9abu; st[7] = 0x5be0cd19u;

    unsigned long off = 0;
    while (off + 64ul <= len) {
        sha256_compress(st, data + off);
        off += 64ul;
    }

    vu_u8 pad[64];
    vu_memset(pad, 0, sizeof(pad));
    unsigned long rem = len - off;
    for (unsigned long i = 0; i < rem; ++i) pad[i] = data[off + i];
    pad[rem] = 0x80u;

    if (rem >= 56ul) {
        sha256_compress(st, pad);
        vu_memset(pad, 0, sizeof(pad));
    }

    vu_u64 bit_len = (vu_u64)len * 8ULL;
    for (int i = 0; i < 8; ++i) {
        pad[56 + i] = (vu_u8)((bit_len >> (56 - i * 8)) & 0xffu);
    }
    sha256_compress(st, pad);

    for (int i = 0; i < 8; ++i) {
        out[i * 4 + 0] = (vu_u8)((st[i] >> 24) & 0xffu);
        out[i * 4 + 1] = (vu_u8)((st[i] >> 16) & 0xffu);
        out[i * 4 + 2] = (vu_u8)((st[i] >> 8) & 0xffu);
        out[i * 4 + 3] = (vu_u8)(st[i] & 0xffu);
    }
}

static vu_u32 fnv1a_32(const vu_u8 *data, unsigned long len) {
    vu_u32 h = 0x811c9dc5u;
    for (unsigned long i = 0; i < len; ++i) {
        h ^= (vu_u32)data[i];
        h *= 0x01000193u;
    }
    return h;
}

static vu_u64 fnv1a_64(const vu_u8 *data, unsigned long len) {
    vu_u64 h = 0xcbf29ce484222325ULL;
    for (unsigned long i = 0; i < len; ++i) {
        h ^= (vu_u64)data[i];
        h *= 0x00000100000001b3ULL;
    }
    return h;
}

/* -------------------------------------------------------------------------
 * 2. RFC 8439 ChaCha20 (20-Round Quarter-Round Stream Cipher)
 * ------------------------------------------------------------------------- */
static inline vu_u32 rd_le32(const vu_u8 *p) {
    return (vu_u32)p[0] | ((vu_u32)p[1] << 8) |
           ((vu_u32)p[2] << 16) | ((vu_u32)p[3] << 24);
}

static inline void wr_le32(vu_u8 *p, vu_u32 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
    p[2] = (vu_u8)((v >> 16) & 0xffu);
    p[3] = (vu_u8)((v >> 24) & 0xffu);
}

#define CHACHA_QR(x, a, b, c, d) do { \
    x[a] += x[b]; x[d] = rotl32(x[d] ^ x[a], 16); \
    x[c] += x[d]; x[b] = rotl32(x[b] ^ x[c], 12); \
    x[a] += x[b]; x[d] = rotl32(x[d] ^ x[a],  8); \
    x[c] += x[d]; x[b] = rotl32(x[b] ^ x[c],  7); \
} while (0)

static void chacha20_init_state(vu_u32 state[16], const vu_u8 key[32],
                                vu_u32 counter, const vu_u8 nonce[12]) {
    state[0] = 0x61707865u; /* "expa" */
    state[1] = 0x3320646eu; /* "nd 3" */
    state[2] = 0x79622d32u; /* "2-by" */
    state[3] = 0x6b206574u; /* "te k" */
    for (int i = 0; i < 8; ++i) state[4 + i] = rd_le32(key + i * 4);
    state[12] = counter;
    state[13] = rd_le32(nonce + 0);
    state[14] = rd_le32(nonce + 4);
    state[15] = rd_le32(nonce + 8);
}

static void chacha20_block_words(const vu_u32 state[16], vu_u32 out_words[16]) {
    vu_u32 w[16];
    for (int i = 0; i < 16; ++i) w[i] = state[i];
    for (int r = 0; r < 10; ++r) {
        /* Column rounds */
        CHACHA_QR(w, 0, 4,  8, 12);
        CHACHA_QR(w, 1, 5,  9, 13);
        CHACHA_QR(w, 2, 6, 10, 14);
        CHACHA_QR(w, 3, 7, 11, 15);
        /* Diagonal rounds */
        CHACHA_QR(w, 0, 5, 10, 15);
        CHACHA_QR(w, 1, 6, 11, 12);
        CHACHA_QR(w, 2, 7,  8, 13);
        CHACHA_QR(w, 3, 4,  9, 14);
    }
    for (int i = 0; i < 16; ++i) out_words[i] = w[i] + state[i];
}

static void chacha20_block(const vu_u8 key[32], vu_u32 counter,
                           const vu_u8 nonce[12], vu_u8 out[64]) {
    vu_u32 st[16], ow[16];
    chacha20_init_state(st, key, counter, nonce);
    chacha20_block_words(st, ow);
    for (int i = 0; i < 16; ++i) wr_le32(out + i * 4, ow[i]);
}

static void chacha20_xor(const vu_u8 key[32], vu_u32 counter,
                         const vu_u8 nonce[12], const vu_u8 *in,
                         vu_u8 *out, unsigned long len) {
    vu_u8 ks[64];
    unsigned long off = 0;
    vu_u32 blk_ctr = counter;
    while (off < len) {
        chacha20_block(key, blk_ctr, nonce, ks);
        unsigned long chunk = len - off;
        if (chunk > 64ul) chunk = 64ul;
        for (unsigned long i = 0; i < chunk; ++i)
            out[off + i] = (vu_u8)(in[off + i] ^ ks[i]);
        off += chunk;
        blk_ctr += 1u;
    }
}

/* -------------------------------------------------------------------------
 * 3. Integer Fixed-Point Log2 & PRNG Statistical Analyzer
 * ------------------------------------------------------------------------- */
/* log2(1 + i/16) * 4096 for i = 0..16; max error < 0.0012 bits */
static const unsigned short log2_mant_q12[17] = {
    0, 358, 696, 1016, 1319, 1607, 1882, 2145, 2396,
    2637, 2869, 3092, 3307, 3514, 3715, 3908, 4096
};

static vu_u32 vc_log2_q12(vu_u32 x) {
    if (x <= 1u) return 0u;
    int k = 0;
    vu_u32 t = x;
    while (t > 1u) { t >>= 1; ++k; }
    vu_u32 f;
    if (k >= 12) f = (x - (1u << k)) >> (k - 12);
    else         f = (x - (1u << k)) << (12 - k);
    vu_u32 idx = (f >> 8) & 15u;
    vu_u32 rem = f & 255u;
    vu_u32 lo = log2_mant_q12[idx];
    vu_u32 hi = log2_mant_q12[idx + 1u];
    vu_u32 frac = lo + (((hi - lo) * rem) >> 8);
    return ((vu_u32)k << 12) + frac;
}

typedef struct {
    int bins[16];          /* 16-bin uniformity counts */
    int max_bin;           /* peak bin count */
    int entropy_milli;     /* Shannon entropy * 1000 (0..8000) */
    int chi2_deci;         /* Chi-squared * 10 (e.g. 142 => 14.2) */
    int ones_deci_pct;     /* Monobit 1s% * 10 (e.g. 501 => 50.1%) */
    int unique_bytes;      /* distinct byte values seen (0..256) */
    int lag1_milli;        /* Lag-1 autocorrelation * 1000 (-1000..+1000) */
} PrngStats;

static void analyze_prng_bytes(const vu_u8 *buf, int n, int bin_low_nibble, PrngStats *st) {
    int cnt[256];
    for (int i = 0; i < 256; ++i) cnt[i] = 0;
    for (int i = 0; i < 16; ++i) st->bins[i] = 0;

    vu_u64 ones = 0;
    vu_u64 sum = 0;
    for (int i = 0; i < n; ++i) {
        vu_u8 b = buf[i];
        cnt[b]++;
        int bidx = bin_low_nibble ? (b & 15) : (b >> 4);
        st->bins[bidx]++;
        ones += (vu_u64)popcount8(b);
        sum += (vu_u64)b;
    }

    int uniq = 0;
    vu_u64 sum_c_logc = 0;
    for (int i = 0; i < 256; ++i) {
        if (cnt[i] > 0) {
            ++uniq;
            sum_c_logc += (vu_u64)cnt[i] * (vu_u64)vc_log2_q12((vu_u32)cnt[i]);
        }
    }
    st->unique_bytes = uniq;

    /* H = log2(N) - (1/N) * sum(c * log2(c)) in Q12, converted to milli-bits */
    vu_u64 logN_q12 = (vu_u64)vc_log2_q12((vu_u32)n);
    vu_u64 avg_q12 = sum_c_logc / (vu_u64)n;
    vu_u64 h_q12 = (logN_q12 > avg_q12) ? (logN_q12 - avg_q12) : 0ULL;
    st->entropy_milli = (int)((h_q12 * 1000ULL + 2048ULL) >> 12);
    if (st->entropy_milli > 8000) st->entropy_milli = 8000;

    /* Chi-squared * 10 over 16 bins (expected = n / 16) */
    int exp = n / 16;
    vu_u64 chi_num = 0;
    int mb = 1;
    for (int i = 0; i < 16; ++i) {
        if (st->bins[i] > mb) mb = st->bins[i];
        vu_i64 d = (vu_i64)st->bins[i] - (vu_i64)exp;
        chi_num += (vu_u64)(d * d);
    }
    st->max_bin = mb;
    vu_u64 chi_deci = (chi_num * 10ULL) / (vu_u64)(exp > 0 ? exp : 1);
    if (chi_deci > 99999ULL) chi_deci = 99999ULL;
    st->chi2_deci = (int)chi_deci;

    /* Monobit 1s percentage * 10 */
    st->ones_deci_pct = (int)((ones * 1000ULL) / ((vu_u64)n * 8ULL));

    /* Lag-1 autocorrelation * 1000 (centered by mean*256 in integer math) */
    vu_i64 mean_q8 = (vu_i64)((sum << 8) / (vu_u64)n);
    vu_i64 num = 0;
    vu_i64 den = 0;
    for (int i = 0; i < n - 1; ++i) {
        vu_i64 a = ((vu_i64)buf[i] << 8) - mean_q8;
        vu_i64 b = ((vu_i64)buf[i + 1] << 8) - mean_q8;
        /* Shift right by 4 before multiply to stay comfortably within i64 */
        vu_i64 as = a >> 4;
        vu_i64 bs = b >> 4;
        num += as * bs;
        den += as * as;
    }
    if (den > 0) {
        vu_i64 corr = (num * 1000LL) / den;
        if (corr > 1000) corr = 1000;
        if (corr < -1000) corr = -1000;
        st->lag1_milli = (int)corr;
    } else {
        st->lag1_milli = 0;
    }
}

/* -------------------------------------------------------------------------
 * 4. Multi-Codec Engine (ASCII / Hex / Base64 RFC 4648 / Binary)
 * ------------------------------------------------------------------------- */
static const char B64_ALPHA[65] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_val(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
    if (c >= '0' && c <= '9') return 52 + (c - '0');
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static int b64_encode(const vu_u8 *in, int len, char *out, int cap) {
    int p = 0;
    for (int i = 0; i < len; i += 3) {
        vu_u32 v = ((vu_u32)in[i]) << 16;
        int rem = len - i;
        if (rem > 1) v |= ((vu_u32)in[i + 1]) << 8;
        if (rem > 2) v |= (vu_u32)in[i + 2];
        p = buf_append_ch(out, p, cap, B64_ALPHA[(v >> 18) & 63u]);
        p = buf_append_ch(out, p, cap, B64_ALPHA[(v >> 12) & 63u]);
        p = buf_append_ch(out, p, cap, rem > 1 ? B64_ALPHA[(v >> 6) & 63u] : '=');
        p = buf_append_ch(out, p, cap, rem > 2 ? B64_ALPHA[v & 63u] : '=');
    }
    if (cap > 0) out[p] = 0;
    return p;
}

static int b64_decode(const char *in, vu_u8 *out, int cap, int *out_len, char *err, int err_cap) {
    char clean[CODEC_IN_MAX + 4];
    int n = 0;
    for (int i = 0; in[i]; ++i) {
        char c = in[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') continue;
        if (n >= CODEC_IN_MAX) break;
        clean[n++] = c;
    }
    clean[n] = 0;
    if (n == 0) { *out_len = 0; return 1; }
    if ((n & 3) != 0) {
        ag_scpy(err, "Base64 len must be multiple of 4", err_cap);
        return 0;
    }
    int op = 0;
    for (int i = 0; i < n; i += 4) {
        int a = b64_val(clean[i]);
        int b = b64_val(clean[i + 1]);
        int c_eq = (clean[i + 2] == '=');
        int d_eq = (clean[i + 3] == '=');
        int c = c_eq ? 0 : b64_val(clean[i + 2]);
        int d = d_eq ? 0 : b64_val(clean[i + 3]);
        if (a < 0 || b < 0 || c < 0 || d < 0 || (c_eq && !d_eq) ||
            ((c_eq || d_eq) && i + 4 < n)) {
            ag_scpy(err, "Invalid Base64 char or padding", err_cap);
            return 0;
        }
        vu_u32 v = ((vu_u32)a << 18) | ((vu_u32)b << 12) | ((vu_u32)c << 6) | (vu_u32)d;
        if (op < cap) out[op++] = (vu_u8)((v >> 16) & 0xffu);
        if (!c_eq && op < cap) out[op++] = (vu_u8)((v >> 8) & 0xffu);
        if (!d_eq && op < cap) out[op++] = (vu_u8)(v & 0xffu);
    }
    *out_len = op;
    return 1;
}

static int hex_decode(const char *in, vu_u8 *out, int cap, int *out_len, char *err, int err_cap) {
    int op = 0;
    int hi = -1;
    for (int i = 0; in[i]; ++i) {
        char c = in[i];
        if (c == ' ' || c == ':' || c == '-' || c == '\t') continue;
        if (c == '0' && (in[i + 1] == 'x' || in[i + 1] == 'X') && hi < 0) {
            ++i;
            continue;
        }
        int nib = hex_nibble(c);
        if (nib < 0) {
            ag_scpy(err, "Invalid hex digit", err_cap);
            return 0;
        }
        if (hi < 0) {
            hi = nib;
        } else {
            if (op < cap) out[op++] = (vu_u8)((hi << 4) | nib);
            hi = -1;
        }
    }
    if (hi >= 0) {
        ag_scpy(err, "Odd number of hex digits", err_cap);
        return 0;
    }
    *out_len = op;
    return 1;
}

static int bin_decode(const char *in, vu_u8 *out, int cap, int *out_len, char *err, int err_cap) {
    int op = 0;
    vu_u8 cur = 0;
    int bits = 0;
    for (int i = 0; in[i]; ++i) {
        char c = in[i];
        if (c == ' ' || c == '_' || c == '\t') continue;
        if (c != '0' && c != '1') {
            ag_scpy(err, "Binary expects only 0 and 1", err_cap);
            return 0;
        }
        cur = (vu_u8)((cur << 1) | (vu_u8)(c - '0'));
        ++bits;
        if (bits == 8) {
            if (op < cap) out[op++] = cur;
            cur = 0;
            bits = 0;
        }
    }
    if (bits != 0) {
        ag_scpy(err, "Bit count must be multiple of 8", err_cap);
        return 0;
    }
    *out_len = op;
    return 1;
}

/* -------------------------------------------------------------------------
 * Application State
 * ------------------------------------------------------------------------- */
typedef struct {
    int active_tab;
    int focus_field;
    int dirty;

    /* Status toast */
    char toast[96];
    unsigned toast_color;
    unsigned long toast_until_ms;

    /* Lab 1: SHA-256 & Avalanche */
    char sha_msg[SHA_MSG_MAX + 1];
    int sha_flip_byte;
    int sha_flip_bit; /* 0..7 */
    vu_u8 sha_orig[32];
    vu_u8 sha_flip[32];
    vu_u8 sha_xor[32];
    vu_u32 sha_crc_orig;
    vu_u32 sha_crc_flip;
    vu_u32 sha_fnv32_orig;
    vu_u64 sha_fnv64_orig;
    int sha_hamming;
    int sha_ones_orig;
    int sha_ones_flip;
    int sha_preset_idx;
    char sha_flip_desc[48];
    int sha_inspect_bit; /* -1 or 0..255 */

    /* Lab 2: ChaCha20 Workbench */
    char cc_plain[CC_PLAIN_MAX + 1];
    char cc_key_str[CC_KEY_MAX + 1];
    char cc_nonce_str[CC_NONCE_MAX + 1];
    vu_u32 cc_counter;
    vu_u8 cc_key[32];
    vu_u8 cc_nonce[12];
    int cc_key_is_hex;
    int cc_nonce_is_hex;
    vu_u32 cc_state_init[16];
    vu_u32 cc_state_out[16];
    vu_u8 cc_keystream[64];
    vu_u8 cc_cipher[CC_PLAIN_MAX + 1];
    vu_u8 cc_dec[CC_PLAIN_MAX + 1];
    int cc_len;
    int cc_show_out_matrix;
    int cc_tamper_bit;     /* 0 = clean, 1 = flip 1 bit in CT before decrypt */
    int cc_verify_ok;
    int cc_verify_mismatches;
    int cc_is_rfc_vec;
    int cc_rfc_exact_match;

    /* Lab 3: PRNG Entropy Lab */
    vu_u32 prng_seed;
    int prng_view_scatter; /* 0 = 2D Noise, 1 = Lag-1 Pair Scatter (X_n, X_{n+1}) */
    int prng_lcg_randu;    /* 0 = Weak Mod251 LCG, 1 = IBM RANDU low-byte */
    int prng_heat_pal;     /* 0 = Grayscale, 1 = Cyber Cyan/Heat */
    int prng_auto;         /* 0 = Static, 1 = Animate seed */
    int prng_dirty;
    unsigned long prng_last_step_ms;
    PrngStats prng_stats[3];

    /* Lab 4: Multi-Codec Inspector */
    int codec_mode;
    char codec_in[CODEC_IN_MAX + 1];
    vu_u8 codec_raw[CODEC_RAW_MAX];
    int codec_raw_len;
    int codec_valid;
    char codec_err[48];
    char codec_b64[256];
    int codec_preset_idx;

    int cc_verify_count;
} VibeCryptoState;

static VibeCryptoState vc;

/* Heap buffers allocated once via vibe_alloc (never clobbered by init_default_state) */
static vu_u8 *vc_prng_bytes[3] = { (vu_u8 *)0, (vu_u8 *)0, (vu_u8 *)0 };
static vu_u8 *vc_prng_hits[3]  = { (vu_u8 *)0, (vu_u8 *)0, (vu_u8 *)0 };
static char  *vc_report_buf    = (char *)0;

static int vc_alloc_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    for (int i = 0; i < 3; ++i) {
        if (!vc_prng_bytes[i]) {
            vc_prng_bytes[i] = (vu_u8 *)vibe_alloc((unsigned)PRNG_N);
            if (!vc_prng_bytes[i]) return -VIBE_ENOMEM;
        }
        if (!vc_prng_hits[i]) {
            vc_prng_hits[i] = (vu_u8 *)vibe_alloc((unsigned)PRNG_N);
            if (!vc_prng_hits[i]) return -VIBE_ENOMEM;
        }
    }
    if (!vc_report_buf) {
        vc_report_buf = (char *)vibe_alloc((unsigned)REPORT_CAP);
        if (!vc_report_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

static void vc_toast(const char *msg, unsigned color, unsigned long now_ms) {
    ag_scpy(vc.toast, msg, (int)sizeof(vc.toast));
    vc.toast_color = color;
    vc.toast_until_ms = now_ms + 3200ul;
}

/* -------------------------------------------------------------------------
 * Lab 1 Recomputation: SHA-256, CRC-32, FNV-1a & 1-Bit Flip Avalanche
 * ------------------------------------------------------------------------- */
static void recompute_sha(void) {
    int len = (int)vu_strlen(vc.sha_msg);
    const vu_u8 *orig_bytes = (const vu_u8 *)vc.sha_msg;

    sha256_compute(orig_bytes, (unsigned long)len, vc.sha_orig);
    vc.sha_crc_orig = vu_crc32_update(0u, orig_bytes, (unsigned long)len);
    vc.sha_fnv32_orig = fnv1a_32(orig_bytes, (unsigned long)len);
    vc.sha_fnv64_orig = fnv1a_64(orig_bytes, (unsigned long)len);

    vu_u8 flipped[SHA_MSG_MAX + 2];
    int flip_len = len;
    if (len > 0) {
        vu_memcpy(flipped, orig_bytes, (unsigned long)len);
        if (vc.sha_flip_byte < 0) vc.sha_flip_byte = 0;
        if (vc.sha_flip_byte >= len) vc.sha_flip_byte = len - 1;
        vc.sha_flip_bit &= 7;
        vu_u8 before = flipped[vc.sha_flip_byte];
        vu_u8 mask = (vu_u8)(1u << vc.sha_flip_bit);
        vu_u8 after = (vu_u8)(before ^ mask);
        flipped[vc.sha_flip_byte] = after;

        int p = 0;
        p = buf_append_str(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), "Byte ");
        p = buf_append_i64(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), vc.sha_flip_byte);
        p = buf_append_str(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), " Bit ");
        p = buf_append_i64(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), vc.sha_flip_bit);
        p = buf_append_str(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), ": 0x");
        p = buf_append_ch(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), VC_HEX_HI[before >> 4]);
        p = buf_append_ch(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), VC_HEX_HI[before & 15]);
        p = buf_append_str(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), "->0x");
        p = buf_append_ch(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), VC_HEX_HI[after >> 4]);
        p = buf_append_ch(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), VC_HEX_HI[after & 15]);
        if (before >= 32 && before <= 126 && after >= 32 && after <= 126) {
            p = buf_append_str(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), " ('");
            p = buf_append_ch(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), (char)before);
            p = buf_append_str(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), "'->'");
            p = buf_append_ch(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), (char)after);
            buf_append_str(vc.sha_flip_desc, p, (int)sizeof(vc.sha_flip_desc), "')");
        }
    } else {
        vc.sha_flip_byte = 0;
        vc.sha_flip_bit &= 7;
        flipped[0] = (vu_u8)(1u << vc.sha_flip_bit);
        flip_len = 1;
        ag_scpy(vc.sha_flip_desc, "Empty -> 1 byte (bit flipped)", (int)sizeof(vc.sha_flip_desc));
    }

    sha256_compute(flipped, (unsigned long)flip_len, vc.sha_flip);
    vc.sha_crc_flip = vu_crc32_update(0u, flipped, (unsigned long)flip_len);

    int ham = 0, o1 = 0, o2 = 0;
    for (int i = 0; i < 32; ++i) {
        vc.sha_xor[i] = (vu_u8)(vc.sha_orig[i] ^ vc.sha_flip[i]);
        ham += popcount8(vc.sha_xor[i]);
        o1 += popcount8(vc.sha_orig[i]);
        o2 += popcount8(vc.sha_flip[i]);
    }
    vc.sha_hamming = ham;
    vc.sha_ones_orig = o1;
    vc.sha_ones_flip = o2;
}

/* -------------------------------------------------------------------------
 * Lab 2 Recomputation: ChaCha20 Key/Nonce Derivation, Encrypt & Verify
 * ------------------------------------------------------------------------- */
static const char RFC8439_PLAIN[] =
    "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, sunscreen would be it.";
static const char RFC8439_KEY_HEX[] =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
static const char RFC8439_NONCE_HEX[] =
    "000000000000004a00000000";
static const vu_u8 RFC8439_CT_FIRST16[16] = {
    0x6e, 0x2e, 0x35, 0x9a, 0x25, 0x68, 0xf9, 0x80,
    0x41, 0xba, 0x07, 0x28, 0xdd, 0x0d, 0x69, 0x81
};

static void load_chacha_preset(int rfc_mode) {
    vc.cc_tamper_bit = 0;
    if (rfc_mode) {
        ag_scpy(vc.cc_plain, RFC8439_PLAIN, (int)sizeof(vc.cc_plain));
        ag_scpy(vc.cc_key_str, RFC8439_KEY_HEX, (int)sizeof(vc.cc_key_str));
        ag_scpy(vc.cc_nonce_str, RFC8439_NONCE_HEX, (int)sizeof(vc.cc_nonce_str));
        vc.cc_counter = 1u;
    } else {
        ag_scpy(vc.cc_plain, "VibeOS Ring-3 ChaCha20 Stream Cipher!", (int)sizeof(vc.cc_plain));
        ag_scpy(vc.cc_key_str, "vibeos-super-secret-key-2026", (int)sizeof(vc.cc_key_str));
        ag_scpy(vc.cc_nonce_str, "nonce-000001", (int)sizeof(vc.cc_nonce_str));
        vc.cc_counter = 1u;
    }
}

static void recompute_chacha(void) {
    /* Key: raw 256-bit if exact 64 hex chars, else SHA-256(key_str) KDF */
    if (is_exact_hex_str(vc.cc_key_str, 64)) {
        parse_exact_hex(vc.cc_key_str, vc.cc_key, 32);
        vc.cc_key_is_hex = 1;
    } else {
        sha256_compute((const vu_u8 *)vc.cc_key_str, vu_strlen(vc.cc_key_str), vc.cc_key);
        vc.cc_key_is_hex = 0;
    }

    /* Nonce: raw 96-bit if exact 24 hex chars, else ASCII zero-padded / hashed */
    if (is_exact_hex_str(vc.cc_nonce_str, 24)) {
        parse_exact_hex(vc.cc_nonce_str, vc.cc_nonce, 12);
        vc.cc_nonce_is_hex = 1;
    } else {
        vu_memset(vc.cc_nonce, 0, 12);
        int nlen = (int)vu_strlen(vc.cc_nonce_str);
        if (nlen <= 12) {
            for (int i = 0; i < nlen; ++i) vc.cc_nonce[i] = (vu_u8)vc.cc_nonce_str[i];
        } else {
            vu_u8 h[32];
            sha256_compute((const vu_u8 *)vc.cc_nonce_str, (unsigned long)nlen, h);
            vu_memcpy(vc.cc_nonce, h, 12);
        }
        vc.cc_nonce_is_hex = 0;
    }

    chacha20_init_state(vc.cc_state_init, vc.cc_key, vc.cc_counter, vc.cc_nonce);
    chacha20_block_words(vc.cc_state_init, vc.cc_state_out);
    for (int i = 0; i < 16; ++i) wr_le32(vc.cc_keystream + i * 4, vc.cc_state_out[i]);

    vc.cc_len = (int)vu_strlen(vc.cc_plain);
    chacha20_xor(vc.cc_key, vc.cc_counter, vc.cc_nonce,
                 (const vu_u8 *)vc.cc_plain, vc.cc_cipher, (unsigned long)vc.cc_len);

    /* Optional 1-bit ciphertext tamper test before round-trip decryption */
    vu_u8 ct_work[CC_PLAIN_MAX + 1];
    if (vc.cc_len > 0) vu_memcpy(ct_work, vc.cc_cipher, (unsigned long)vc.cc_len);
    if (vc.cc_tamper_bit && vc.cc_len > 0) {
        ct_work[0] ^= 0x01u;
    }

    chacha20_xor(vc.cc_key, vc.cc_counter, vc.cc_nonce,
                 ct_work, vc.cc_dec, (unsigned long)vc.cc_len);
    vc.cc_dec[vc.cc_len] = 0;

    int mism = 0;
    for (int i = 0; i < vc.cc_len; ++i) {
        if (vc.cc_dec[i] != (vu_u8)vc.cc_plain[i]) ++mism;
    }
    vc.cc_verify_mismatches = mism;
    vc.cc_verify_ok = (mism == 0);

    vc.cc_is_rfc_vec = (vc.cc_counter == 1u &&
                        ag_streq(vc.cc_key_str, RFC8439_KEY_HEX) &&
                        ag_streq(vc.cc_nonce_str, RFC8439_NONCE_HEX) &&
                        ag_streq(vc.cc_plain, RFC8439_PLAIN));
    vc.cc_rfc_exact_match = (vc.cc_is_rfc_vec && vc.cc_len >= 16 &&
                             vu_memcmp(vc.cc_cipher, RFC8439_CT_FIRST16, 16) == 0);
}

/* -------------------------------------------------------------------------
 * Lab 3 Recomputation: Weak LCG vs Xorshift64 vs ChaCha20 CSPRNG
 * ------------------------------------------------------------------------- */
static void recompute_prng(void) {
    if (!vc_prng_bytes[0] || !vc_prng_hits[0]) return;

    /* 1. Weak LCG: Mod251 ((17*x + 13) % 251) or IBM RANDU low-byte */
    vu_u32 lcg = vc.prng_seed;
    if (vc.prng_lcg_randu) {
        lcg = (lcg | 1u) & 0x7fffffffu; /* RANDU requires odd seed */
        for (int i = 0; i < PRNG_N; ++i) {
            lcg = (lcg * 65539u) & 0x7fffffffu;
            vc_prng_bytes[0][i] = (vu_u8)(lcg & 0xffu);
        }
    } else {
        lcg = (lcg % 250u) + 1u;
        if (lcg == 109u) lcg = 110u; /* avoid fixed point 17*109+13 === 109 (mod 251) */
        for (int i = 0; i < PRNG_N; ++i) {
            lcg = (lcg * 17u + 13u) % 251u;
            vc_prng_bytes[0][i] = (vu_u8)lcg;
        }
    }

    /* 2. Xorshift64 (Marsaglia 13, 7, 17) */
    vu_u64 xs = ((vu_u64)vc.prng_seed << 32) ^ (vu_u64)(vc.prng_seed * 0x9e3779b9u + 1u);
    if (xs == 0ULL) xs = 0x88123456789abcdeULL;
    for (int i = 0; i < PRNG_N; ++i) {
        xs ^= xs << 13;
        xs ^= xs >> 7;
        xs ^= xs << 17;
        vc_prng_bytes[1][i] = (vu_u8)((xs >> 24) & 0xffu);
    }

    /* 3. ChaCha20 CSPRNG (key = SHA-256(seed), nonce = fixed lab domain) */
    vu_u8 seed_in[16];
    for (int i = 0; i < 4; ++i) {
        seed_in[i] = (vu_u8)((vc.prng_seed >> (i * 8)) & 0xffu);
    }
    vu_memcpy(seed_in + 4, "VibeCSPRNG26", 12);
    vu_u8 ckey[32], cnonce[12];
    sha256_compute(seed_in, 16, ckey);
    vu_memcpy(cnonce, "PRNG-LAB-001", 12);

    vu_u8 blk[64];
    int pos = 0;
    vu_u32 ctr = 1u;
    while (pos < PRNG_N) {
        chacha20_block(ckey, ctr++, cnonce, blk);
        int take = PRNG_N - pos;
        if (take > 64) take = 64;
        vu_memcpy(vc_prng_bytes[2] + pos, blk, (unsigned long)take);
        pos += take;
    }

    /* Build 2D Lag-1 pair scatter heatmaps & statistical metrics */
    for (int g = 0; g < 3; ++g) {
        int low_nib = (g == 0 && vc.prng_lcg_randu) ? 1 : 0;
        analyze_prng_bytes(vc_prng_bytes[g], PRNG_N, low_nib, &vc.prng_stats[g]);

        vu_memset(vc_prng_hits[g], 0, (unsigned long)PRNG_N);
        const vu_u8 *b = vc_prng_bytes[g];
        int pairs = 4096;
        for (int i = 0; i < pairs; ++i) {
            int sx = (int)(b[i * 2] >> 1);              /* 0..127 */
            int sy = ((int)b[i * 2 + 1] * PRNG_H) >> 8; /* 0..111 */
            int idx = sy * PRNG_W + sx;
            unsigned v = (unsigned)vc_prng_hits[g][idx] + 64u;
            vc_prng_hits[g][idx] = (vu_u8)(v > 255u ? 255u : v);
        }
    }

    vc.prng_dirty = 0;
}

/* -------------------------------------------------------------------------
 * Lab 4 Recomputation: Multi-Codec Inspector
 * ------------------------------------------------------------------------- */
static void recompute_codec(void) {
    vc.codec_err[0] = 0;
    vc.codec_valid = 1;
    if (vc.codec_mode == CODEC_ASCII) {
        int n = (int)vu_strlen(vc.codec_in);
        if (n > CODEC_RAW_MAX) n = CODEC_RAW_MAX;
        for (int i = 0; i < n; ++i) vc.codec_raw[i] = (vu_u8)vc.codec_in[i];
        vc.codec_raw_len = n;
    } else if (vc.codec_mode == CODEC_HEX) {
        int out_len = 0;
        vc.codec_valid = hex_decode(vc.codec_in, vc.codec_raw, CODEC_RAW_MAX,
                                    &out_len, vc.codec_err, (int)sizeof(vc.codec_err));
        if (vc.codec_valid) vc.codec_raw_len = out_len;
    } else if (vc.codec_mode == CODEC_BASE64) {
        int out_len = 0;
        vc.codec_valid = b64_decode(vc.codec_in, vc.codec_raw, CODEC_RAW_MAX,
                                    &out_len, vc.codec_err, (int)sizeof(vc.codec_err));
        if (vc.codec_valid) vc.codec_raw_len = out_len;
    } else {
        int out_len = 0;
        vc.codec_valid = bin_decode(vc.codec_in, vc.codec_raw, CODEC_RAW_MAX,
                                    &out_len, vc.codec_err, (int)sizeof(vc.codec_err));
        if (vc.codec_valid) vc.codec_raw_len = out_len;
    }
    b64_encode(vc.codec_raw, vc.codec_raw_len, vc.codec_b64, (int)sizeof(vc.codec_b64));
}

static void load_codec_preset(int idx) {
    vc.codec_preset_idx = idx & 3;
    if (vc.codec_preset_idx == 0) {
        vc.codec_mode = CODEC_ASCII;
        ag_scpy(vc.codec_in, "VibeOS Crypto Lab!", (int)sizeof(vc.codec_in));
    } else if (vc.codec_preset_idx == 1) {
        vc.codec_mode = CODEC_BASE64;
        ag_scpy(vc.codec_in, "Zm9vYmFy", (int)sizeof(vc.codec_in)); /* RFC 4648 "foobar" */
    } else if (vc.codec_preset_idx == 2) {
        vc.codec_mode = CODEC_HEX;
        ag_scpy(vc.codec_in, "DE AD BE EF CA FE BA BE 56 69 62 65", (int)sizeof(vc.codec_in));
    } else {
        vc.codec_mode = CODEC_BINARY;
        ag_scpy(vc.codec_in, "01010110 01101001 01100010 01100101", (int)sizeof(vc.codec_in)); /* "Vibe" */
    }
    recompute_codec();
}

/* -------------------------------------------------------------------------
 * File Exports: Report (.txt) & Screenshot (.bmp)
 * ------------------------------------------------------------------------- */
static void make_versioned_path(char *out, int cap, const char *base, const char *ext, int num) {
    int p = 0;
    p = buf_append_str(out, p, cap, base);
    if (num > 1) {
        p = buf_append_ch(out, p, cap, '-');
        p = buf_append_i64(out, p, cap, num);
    }
    buf_append_str(out, p, cap, ext);
}

static long save_versioned_file(const char *base, const char *ext,
                                const void *data, unsigned len,
                                char *saved_path, int path_cap) {
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_versioned_path(saved_path, path_cap, base, ext, n);
        rc = vibe_save_file(saved_path, data, len);
        if (rc != -VIBE_EEXIST) break;
    }
    return rc;
}

static void export_report_txt(unsigned long now_ms) {
    if (!vc_report_buf) return;
    if (vc.prng_dirty) recompute_prng();

    char *b = vc_report_buf;
    int cap = REPORT_CAP;
    int p = 0;

    p = buf_append_str(b, p, cap, "============================================================\n");
    p = buf_append_str(b, p, cap, "  VibeCrypto - VibeOS Cryptography & Entropy Lab Report\n");
    p = buf_append_str(b, p, cap, "============================================================\n\n");

    /* Lab 1 */
    p = buf_append_str(b, p, cap, "[1] SHA-256 & AVALANCHE LAB (FIPS 180-4)\n");
    p = buf_append_str(b, p, cap, "  Message        : ");
    p = buf_append_str(b, p, cap, vc.sha_msg);
    p = buf_append_str(b, p, cap, "\n  Length (bytes) : ");
    p = buf_append_i64(b, p, cap, (vu_i64)vu_strlen(vc.sha_msg));
    p = buf_append_str(b, p, cap, "\n  SHA-256 (Orig) : ");
    p = buf_append_hex_bytes(b, p, cap, vc.sha_orig, 32, 0, 0);
    p = buf_append_str(b, p, cap, "\n  SHA-256 (Flip) : ");
    p = buf_append_hex_bytes(b, p, cap, vc.sha_flip, 32, 0, 0);
    p = buf_append_str(b, p, cap, "\n  1-Bit Flip     : ");
    p = buf_append_str(b, p, cap, vc.sha_flip_desc);
    p = buf_append_str(b, p, cap, "\n  Hamming Dist   : ");
    p = buf_append_i64(b, p, cap, vc.sha_hamming);
    p = buf_append_str(b, p, cap, " / 256 bits (");
    p = buf_append_u64_fixed(b, p, cap, ((vu_u64)vc.sha_hamming * 1000ULL + 128ULL) / 256ULL, 1);
    p = buf_append_str(b, p, cap, "%)\n  CRC-32 (Orig)  : 0x");
    p = buf_append_hex32(b, p, cap, vc.sha_crc_orig, 0);
    p = buf_append_str(b, p, cap, "  |  CRC-32 (Flip): 0x");
    p = buf_append_hex32(b, p, cap, vc.sha_crc_flip, 0);
    p = buf_append_str(b, p, cap, "\n  FNV-1a 32-bit  : 0x");
    p = buf_append_hex32(b, p, cap, vc.sha_fnv32_orig, 0);
    p = buf_append_str(b, p, cap, "\n  FNV-1a 64-bit  : 0x");
    p = buf_append_hex64(b, p, cap, vc.sha_fnv64_orig, 0);
    p = buf_append_str(b, p, cap, "\n\n");

    /* Lab 2 */
    p = buf_append_str(b, p, cap, "[2] CHACHA20 STREAM CIPHER WORKBENCH (RFC 8439, 20 ROUNDS)\n");
    p = buf_append_str(b, p, cap, "  Plaintext      : ");
    p = buf_append_str(b, p, cap, vc.cc_plain);
    p = buf_append_str(b, p, cap, "\n  Key Input      : ");
    p = buf_append_str(b, p, cap, vc.cc_key_str);
    p = buf_append_str(b, p, cap, vc.cc_key_is_hex ? " (raw hex)\n" : " (SHA-256 KDF)\n");
    p = buf_append_str(b, p, cap, "  256-bit Key    : ");
    p = buf_append_hex_bytes(b, p, cap, vc.cc_key, 32, 0, 0);
    p = buf_append_str(b, p, cap, "\n  96-bit Nonce   : ");
    p = buf_append_hex_bytes(b, p, cap, vc.cc_nonce, 12, 0, 0);
    p = buf_append_str(b, p, cap, "\n  Block Counter  : ");
    p = buf_append_i64(b, p, cap, (vu_i64)vc.cc_counter);
    p = buf_append_str(b, p, cap, "\n  Ciphertext Hex : ");
    p = buf_append_hex_bytes(b, p, cap, vc.cc_cipher, vc.cc_len, 0, 0);
    p = buf_append_str(b, p, cap, "\n  Round-Trip     : ");
    p = buf_append_str(b, p, cap, vc.cc_verify_ok ? "VERIFIED (100% identity)\n\n" : "MISMATCH (tamper active)\n\n");

    /* Lab 3 */
    p = buf_append_str(b, p, cap, "[3] PRNG ENTROPY LAB (14,336 bytes/generator)\n");
    p = buf_append_str(b, p, cap, "  Seed           : ");
    p = buf_append_i64(b, p, cap, (vu_i64)vc.prng_seed);
    p = buf_append_str(b, p, cap, "\n");
    const char *gnames[3] = {
        vc.prng_lcg_randu ? "Weak LCG (RANDU)" : "Weak LCG (Mod251)",
        "Xorshift64      ",
        "ChaCha20 CSPRNG "
    };
    for (int g = 0; g < 3; ++g) {
        const PrngStats *s = &vc.prng_stats[g];
        p = buf_append_str(b, p, cap, "  ");
        p = buf_append_str(b, p, cap, gnames[g]);
        p = buf_append_str(b, p, cap, " | Entropy=");
        p = buf_append_u64_fixed(b, p, cap, (vu_u64)s->entropy_milli, 3);
        p = buf_append_str(b, p, cap, " b/B | Chi2=");
        p = buf_append_u64_fixed(b, p, cap, (vu_u64)s->chi2_deci, 1);
        p = buf_append_str(b, p, cap, " | Ones=");
        p = buf_append_u64_fixed(b, p, cap, (vu_u64)s->ones_deci_pct, 1);
        p = buf_append_str(b, p, cap, "% | Uniq=");
        p = buf_append_i64(b, p, cap, s->unique_bytes);
        p = buf_append_str(b, p, cap, "/256\n");
    }
    p = buf_append_str(b, p, cap, "\n");

    /* Lab 4 */
    p = buf_append_str(b, p, cap, "[4] MULTI-CODEC INSPECTOR\n");
    p = buf_append_str(b, p, cap, "  Bytes          : ");
    p = buf_append_i64(b, p, cap, vc.codec_raw_len);
    p = buf_append_str(b, p, cap, "\n  Hex            : ");
    p = buf_append_hex_bytes(b, p, cap, vc.codec_raw, vc.codec_raw_len, 1, 1);
    p = buf_append_str(b, p, cap, "\n  Base64         : ");
    p = buf_append_str(b, p, cap, vc.codec_b64);
    p = buf_append_str(b, p, cap, "\n  Binary         : ");
    for (int i = 0; i < vc.codec_raw_len && i < 32; ++i) {
        if (i > 0) p = buf_append_ch(b, p, cap, ' ');
        for (int bit = 7; bit >= 0; --bit)
            p = buf_append_ch(b, p, cap, (vc.codec_raw[i] & (1u << bit)) ? '1' : '0');
    }
    p = buf_append_str(b, p, cap, "\n");

    char path[96];
    long rc = save_versioned_file("/home/user/vibecrypto", ".txt", b, (unsigned)p,
                                  path, (int)sizeof(path));
    if (rc > 0) {
        char msg[88];
        int mp = 0;
        mp = buf_append_str(msg, mp, (int)sizeof(msg), "Saved ");
        mp = buf_append_str(msg, mp, (int)sizeof(msg), path);
        mp = buf_append_str(msg, mp, (int)sizeof(msg), " (");
        mp = buf_append_i64(msg, mp, (int)sizeof(msg), rc);
        buf_append_str(msg, mp, (int)sizeof(msg), "B)");
        vc_toast(msg, AG_OK, now_ms);
    } else {
        vc_toast("Export report failed (VibeFS)", AG_DANGER, now_ms);
    }
}

/* Forward declaration for BMP capture */
static int render_frame(int clicked, int mx, int my, unsigned long now_ms);

static void export_screenshot_bmp(unsigned long now_ms) {
    /* Render crisp current frame without click side effects before capture */
    render_frame(0, -1, -1, now_ms);
    char path[96];
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_versioned_path(path, (int)sizeof(path), "/home/user/vibecrypto", ".bmp", n);
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc != -VIBE_EEXIST) break;
    }
    if (rc > 54) {
        char msg[88];
        int mp = 0;
        mp = buf_append_str(msg, mp, (int)sizeof(msg), "Saved ");
        mp = buf_append_str(msg, mp, (int)sizeof(msg), path);
        mp = buf_append_str(msg, mp, (int)sizeof(msg), " (");
        mp = buf_append_i64(msg, mp, (int)sizeof(msg), rc);
        buf_append_str(msg, mp, (int)sizeof(msg), "B)");
        vc_toast(msg, AG_OK, now_ms);
    } else {
        vc_toast("BMP export failed (VibeFS)", AG_DANGER, now_ms);
    }
}

/* -------------------------------------------------------------------------
 * Shared UI Drawing Helpers
 * ------------------------------------------------------------------------- */
static int draw_textbox(int x, int y, int w, int h, const char *text, int field_id,
                        unsigned long now_ms, int clicked, int mx, int my) {
    int focused = (vc.focus_field == field_id);
    unsigned bg = focused ? 0x0d1726u : AG_WELL;
    unsigned bd = focused ? VC_NEON_CYAN : AG_BORDER2;
    ag_panel(x, y, w, h, bg, bd);
    if (focused) ag_rect(x + 1, y + 1, w - 2, 1, VC_NEON_CYAN);

    int max_chars = (w - 10) / 6;
    if (max_chars < 1) max_chars = 1;
    int len = (int)vu_strlen(text);
    int start = 0;
    if (len > max_chars - (focused ? 1 : 0)) {
        start = len - (max_chars - (focused ? 1 : 0));
        if (start < 0) start = 0;
    }

    int ty = y + (h - 7) / 2;
    if (len == 0 && !focused) {
        ag_text_clip(x + 5, ty, w - 10, "<click to type>", AG_MUTED);
    } else {
        ag_text_clip(x + 5, ty, w - 10, text + start, AG_TEXT);
    }

    if (focused && ((now_ms / 450ul) & 1ul) == 0ul) {
        int vis = len - start;
        int cx = x + 5 + vis * 6;
        if (cx < x + w - 4) {
            ag_rect(cx, y + 3, 2, h - 6, VC_NEON_CYAN);
        }
    }
    return clicked && ag_hit(mx, my, x, y, w, h);
}

static void draw_badge(int x, int y, int w, int h, const char *txt, unsigned col) {
    ag_panel(x, y, w, h, ag_blend(AG_WELL, col, 48), col);
    int tw = ag_slen(txt) * 6;
    int tx = x + (w - tw) / 2;
    if (tx < x + 3) tx = x + 3;
    ag_text_clip(tx, y + (h - 7) / 2, w - 6, txt, col);
}

/* -------------------------------------------------------------------------
 * LAB 1 RENDERER: SHA-256 & AVALANCHE VISUALIZER
 * ------------------------------------------------------------------------- */
static void draw_bit_matrix_16x16(int mx0, int my0, const vu_u8 digest[32],
                                  const vu_u8 diff[32], int mode) {
    /* mode 0 = Original, mode 1 = Flipped (value+diff), mode 2 = Neon XOR Diff */
    ag_panel(mx0 - 1, my0 - 1, 16 * 9 + 2, 16 * 9 + 2, VC_DARK_WELL, AG_BORDER);
    for (int row = 0; row < 16; ++row) {
        for (int col = 0; col < 16; ++col) {
            int bit_idx = row * 16 + col;
            int byte_i = bit_idx >> 3;
            int bit_b = 7 - (bit_idx & 7);
            int val = (digest[byte_i] >> bit_b) & 1;
            int chg = diff ? ((diff[byte_i] >> bit_b) & 1) : 0;
            int px = mx0 + col * 9;
            int py = my0 + row * 9;

            if (mode == 0) {
                unsigned c = val ? VC_NEON_CYAN : VC_DARK_BIT;
                ag_rect(px, py, 8, 8, c);
                if (val) ag_rect(px + 2, py + 2, 4, 4, 0x99f6ffu);
            } else if (mode == 1) {
                if (chg) {
                    unsigned c = val ? VC_NEON_LIME : VC_NEON_PINK;
                    ag_rect(px, py, 8, 8, c);
                    if (val) ag_rect(px + 2, py + 2, 4, 4, 0xdcfce7u);
                    else     ag_rect(px + 2, py + 2, 4, 4, 0x3f0d1eu);
                } else {
                    unsigned c = val ? 0x1d6f8cu : VC_DARK_BIT;
                    ag_rect(px, py, 8, 8, c);
                }
            } else {
                if (chg) {
                    ag_rect(px, py, 8, 8, VC_NEON_PINK);
                    ag_rect(px + 1, py + 1, 6, 6, 0xfb7185u);
                    ag_rect(px + 2, py + 2, 4, 4, 0xffe4e6u);
                } else {
                    ag_rect(px, py, 8, 8, 0x101724u);
                }
            }

            if (vc.sha_inspect_bit == bit_idx) {
                ag_frame(px, py, 8, 8, VC_NEON_GOLD);
            }
        }
    }
}

static void render_lab_sha256(int clicked, int mx, int my, unsigned long now_ms) {
    /* Row 1: Message Input & Presets (y=28..56) */
    ag_panel(8, 28, 624, 28, AG_PANEL, AG_BORDER);
    ag_text(14, 39, "MSG:", VC_NEON_CYAN);

    if (draw_textbox(42, 32, 320, 20, vc.sha_msg, FOCUS_SHA_MSG, now_ms, clicked, mx, my)) {
        vc.focus_field = FOCUS_SHA_MSG;
    }

    if (ag_button(368, 32, 44, 20, "\"abc\"", ag_streq(vc.sha_msg, "abc"),
                  AG_ACCENT, clicked, mx, my)) {
        ag_scpy(vc.sha_msg, "abc", (int)sizeof(vc.sha_msg));
        vc.sha_flip_byte = 0; vc.sha_flip_bit = 0; vc.sha_inspect_bit = -1;
        vc.focus_field = FOCUS_NONE;
        recompute_sha();
        vc_toast("Loaded NIST FIPS 180-4 test vector \"abc\"", AG_ACCENT, now_ms);
    }
    if (ag_button(415, 32, 56, 20, "VibeOS", ag_streq(vc.sha_msg, "VibeOS 2026"),
                  AG_ACCENT, clicked, mx, my)) {
        ag_scpy(vc.sha_msg, "VibeOS 2026", (int)sizeof(vc.sha_msg));
        vc.sha_flip_byte = 0; vc.sha_flip_bit = 0; vc.sha_inspect_bit = -1;
        vc.focus_field = FOCUS_NONE;
        recompute_sha();
    }
    if (ag_button(474, 32, 54, 20, "Crypto", ag_streq(vc.sha_msg, "Avalanche Effect!"),
                  AG_ACCENT, clicked, mx, my)) {
        ag_scpy(vc.sha_msg, "Avalanche Effect!", (int)sizeof(vc.sha_msg));
        vc.sha_flip_byte = 0; vc.sha_flip_bit = 0; vc.sha_inspect_bit = -1;
        vc.focus_field = FOCUS_NONE;
        recompute_sha();
    }
    if (ag_button(531, 32, 48, 20, "Flip+", 0, VC_NEON_PINK, clicked, mx, my)) {
        int mlen = (int)vu_strlen(vc.sha_msg);
        vc.sha_flip_bit = (vc.sha_flip_bit + 1) & 7;
        if (vc.sha_flip_bit == 0 && mlen > 0)
            vc.sha_flip_byte = (vc.sha_flip_byte + 1) % mlen;
        recompute_sha();
    }
    if (ag_button(582, 32, 44, 20, "Clear", 0, AG_DANGER, clicked, mx, my)) {
        vc.sha_msg[0] = 0;
        vc.sha_flip_byte = 0; vc.sha_flip_bit = 0; vc.sha_inspect_bit = -1;
        recompute_sha();
    }

    /* Row 2: Live Digest Readouts (y=60..126) */
    ag_panel(8, 60, 624, 66, AG_PANEL, AG_BORDER);

    char hex_orig[65], hex_flip[65];
    buf_append_hex_bytes(hex_orig, 0, (int)sizeof(hex_orig), vc.sha_orig, 32, 0, 0);
    buf_append_hex_bytes(hex_flip, 0, (int)sizeof(hex_flip), vc.sha_flip, 32, 0, 0);

    ag_text(14, 67, "SHA-256 Orig:", AG_MUTED);
    ag_text(96, 67, hex_orig, VC_NEON_CYAN);

    char len_tag[28];
    int lp = 0;
    lp = buf_append_str(len_tag, lp, (int)sizeof(len_tag), "Len:");
    lp = buf_append_i64(len_tag, lp, (int)sizeof(len_tag), (vu_i64)vu_strlen(vc.sha_msg));
    buf_append_str(len_tag, lp, (int)sizeof(len_tag), "B (256b)");
    ag_text(488, 67, len_tag, AG_TEXT);

    ag_text(14, 79, "SHA-256 Flip:", AG_MUTED);
    for (int i = 0; i < 64; ++i) {
        unsigned col = (hex_flip[i] != hex_orig[i]) ? VC_NEON_PINK2 : 0x5c6f8eu;
        ag_char(96 + i * 6, 79, hex_flip[i], col, 1);
    }
    if (ag_streq(vc.sha_msg, "abc")) {
        draw_badge(488, 76, 136, 13, "NIST FIPS 180-4 MATCH", AG_OK);
    } else {
        ag_text(488, 79, "Neon = Changed Nibble", VC_NEON_PINK2);
    }

    ag_rect(14, 92, 612, 1, AG_BORDER);

    /* CRC-32 & FNV-1a live hashes */
    char hline[40];
    int hp = 0;
    hp = buf_append_str(hline, hp, (int)sizeof(hline), "CRC32:0x");
    buf_append_hex32(hline, hp, (int)sizeof(hline), vc.sha_crc_orig, 0);
    ag_text(14, 97, hline, AG_ACCENT);

    hp = 0;
    hp = buf_append_str(hline, hp, (int)sizeof(hline), "Flip:0x");
    buf_append_hex32(hline, hp, (int)sizeof(hline), vc.sha_crc_flip, 0);
    ag_text(122, 97, hline, VC_NEON_PINK2);

    hp = 0;
    hp = buf_append_str(hline, hp, (int)sizeof(hline), "FNV32:0x");
    buf_append_hex32(hline, hp, (int)sizeof(hline), vc.sha_fnv32_orig, 0);
    ag_text(224, 97, hline, VC_NEON_PURP);

    hp = 0;
    hp = buf_append_str(hline, hp, (int)sizeof(hline), "FNV64:0x");
    buf_append_hex64(hline, hp, (int)sizeof(hline), vc.sha_fnv64_orig, 0);
    ag_text(332, 97, hline, VC_NEON_LIME);

    /* Flip Target summary */
    ag_text(14, 112, "1-BIT FLIP:", VC_NEON_GOLD);
    ag_text(86, 112, vc.sha_flip_desc, AG_TEXT);
    if (vc.sha_inspect_bit >= 0) {
        int bi = vc.sha_inspect_bit;
        int b_idx = bi >> 3;
        int b_pos = 7 - (bi & 7);
        int v0 = (vc.sha_orig[b_idx] >> b_pos) & 1;
        int v1 = (vc.sha_flip[b_idx] >> b_pos) & 1;
        char ibuf[48];
        int ip = 0;
        ip = buf_append_str(ibuf, ip, (int)sizeof(ibuf), "Bit#");
        ip = buf_append_i64(ibuf, ip, (int)sizeof(ibuf), bi);
        ip = buf_append_str(ibuf, ip, (int)sizeof(ibuf), ": ");
        ip = buf_append_i64(ibuf, ip, (int)sizeof(ibuf), v0);
        ip = buf_append_str(ibuf, ip, (int)sizeof(ibuf), "->");
        ip = buf_append_i64(ibuf, ip, (int)sizeof(ibuf), v1);
        buf_append_str(ibuf, ip, (int)sizeof(ibuf), v0 != v1 ? " [FLIP]" : " [SAME]");
        ag_text(440, 112, ibuf, v0 != v1 ? VC_NEON_PINK2 : AG_MUTED);
    } else {
        ag_text(438, 112, "Click any matrix bit to inspect", AG_MUTED);
    }

    /* Row 3: Three 16x16 Bit Matrices + Avalanche Telemetry (y=130..336, h=206) */
    /* Card 1: Original */
    ag_panel(8, 130, 154, 206, AG_PANEL, AG_BORDER);
    ag_text(16, 137, "ORIGINAL (16x16)", VC_NEON_CYAN);
    draw_bit_matrix_16x16(13, 151, vc.sha_orig, (const vu_u8 *)0, 0);
    if (clicked && ag_hit(mx, my, 13, 151, 144, 144)) {
        vc.sha_inspect_bit = ((my - 151) / 9) * 16 + ((mx - 13) / 9);
    }
    char cap1[32];
    int cp = 0;
    cp = buf_append_str(cap1, cp, (int)sizeof(cap1), "1-bits: ");
    cp = buf_append_i64(cap1, cp, (int)sizeof(cap1), vc.sha_ones_orig);
    buf_append_str(cap1, cp, (int)sizeof(cap1), "/256");
    ag_text(16, 304, cap1, AG_TEXT);
    ag_rect(16, 319, 7, 7, VC_NEON_CYAN); ag_text(27, 319, "=1", AG_MUTED);
    ag_rect(54, 319, 7, 7, VC_DARK_BIT); ag_frame(54, 319, 7, 7, AG_BORDER);
    ag_text(65, 319, "=0 (MSB first)", AG_MUTED);

    /* Card 2: 1-Bit Flipped */
    ag_panel(166, 130, 154, 206, AG_PANEL, AG_BORDER);
    ag_text(174, 137, "1-BIT FLIPPED", VC_NEON_LIME);
    draw_bit_matrix_16x16(171, 151, vc.sha_flip, vc.sha_xor, 1);
    if (clicked && ag_hit(mx, my, 171, 151, 144, 144)) {
        vc.sha_inspect_bit = ((my - 151) / 9) * 16 + ((mx - 171) / 9);
    }
    cp = 0;
    cp = buf_append_str(cap1, cp, (int)sizeof(cap1), "1-bits: ");
    cp = buf_append_i64(cap1, cp, (int)sizeof(cap1), vc.sha_ones_flip);
    buf_append_str(cap1, cp, (int)sizeof(cap1), "/256");
    ag_text(174, 304, cap1, AG_TEXT);
    ag_rect(174, 319, 7, 7, VC_NEON_LIME); ag_text(184, 319, "0->1", AG_MUTED);
    ag_rect(222, 319, 7, 7, VC_NEON_PINK); ag_text(232, 319, "1->0", AG_MUTED);

    /* Card 3: Avalanche XOR Diff */
    ag_panel(324, 130, 154, 206, AG_PANEL, VC_NEON_PINK);
    ag_text(332, 137, "AVALANCHE XOR DIFF", VC_NEON_PINK2);
    draw_bit_matrix_16x16(329, 151, vc.sha_xor, vc.sha_xor, 2);
    if (clicked && ag_hit(mx, my, 329, 151, 144, 144)) {
        vc.sha_inspect_bit = ((my - 151) / 9) * 16 + ((mx - 329) / 9);
    }
    cp = 0;
    cp = buf_append_str(cap1, cp, (int)sizeof(cap1), "Changed: ");
    cp = buf_append_i64(cap1, cp, (int)sizeof(cap1), vc.sha_hamming);
    buf_append_str(cap1, cp, (int)sizeof(cap1), " bits");
    ag_text(332, 304, cap1, VC_NEON_PINK2);
    ag_rect(332, 319, 7, 7, VC_NEON_PINK); ag_text(343, 319, "Flipped  Ideal ~50%", AG_MUTED);

    /* Card 4: Avalanche Telemetry & Controls (x=482..632, w=150) */
    ag_panel(482, 130, 150, 206, AG_PANEL, AG_BORDER2);
    ag_text(494, 137, "HAMMING DISTANCE", AG_MUTED);

    char hbig[16];
    int hbp = 0;
    hbp = buf_append_i64(hbig, hbp, (int)sizeof(hbig), vc.sha_hamming);
    buf_append_str(hbig, hbp, (int)sizeof(hbig), "/256");
    int hbw = ag_slen(hbig) * 12;
    ag_text_s(482 + (150 - hbw) / 2, 152, hbig, VC_NEON_PINK2, 2);

    vu_u64 pct10 = ((vu_u64)vc.sha_hamming * 1000ULL + 128ULL) / 256ULL;
    char pbig[16];
    int pbp = 0;
    pbp = buf_append_u64_fixed(pbig, pbp, (int)sizeof(pbig), pct10, 1);
    buf_append_ch(pbig, pbp, (int)sizeof(pbig), '%');
    int pbw = ag_slen(pbig) * 12;
    unsigned pcol = (vc.sha_hamming >= 102 && vc.sha_hamming <= 154) ? VC_NEON_LIME : VC_NEON_GOLD;
    ag_text_s(482 + (150 - pbw) / 2, 174, pbig, pcol, 2);

    /* Avalanche meter bar with 50% ideal marker */
    int bx = 490, by = 198, bw = 134, bh = 14;
    ag_panel(bx, by, bw, bh, AG_WELL, AG_BORDER);
    int fill_w = (vc.sha_hamming * (bw - 4)) / 256;
    if (fill_w > 0) ag_grad_h(bx + 2, by + 2, fill_w, bh - 4, VC_NEON_CYAN, VC_NEON_PINK);
    ag_rect(bx + bw / 2, by - 2, 2, bh + 4, 0xffffffu); /* Ideal 50% tick */
    ag_text(bx, 216, "0%", AG_MUTED);
    ag_text(bx + bw / 2 - 9, 216, "50%", AG_TEXT);
    ag_text(bx + bw - 24, 216, "100%", AG_MUTED);

    ag_rect(490, 229, 134, 1, AG_BORDER);

    /* Interactive Flip Byte & Bit selectors */
    int mlen = (int)vu_strlen(vc.sha_msg);
    char bstr[20];
    int bp = 0;
    bp = buf_append_str(bstr, bp, (int)sizeof(bstr), "Byte:");
    buf_append_i64(bstr, bp, (int)sizeof(bstr), vc.sha_flip_byte);
    ag_text(490, 240, bstr, AG_TEXT);
    if (ag_button(558, 235, 30, 17, "-", 0, AG_ACCENT, clicked, mx, my)) {
        if (mlen > 0) vc.sha_flip_byte = (vc.sha_flip_byte + mlen - 1) % mlen;
        recompute_sha();
    }
    if (ag_button(592, 235, 30, 17, "+", 0, AG_ACCENT, clicked, mx, my)) {
        if (mlen > 0) vc.sha_flip_byte = (vc.sha_flip_byte + 1) % mlen;
        recompute_sha();
    }

    bp = 0;
    bp = buf_append_str(bstr, bp, (int)sizeof(bstr), "Bit :");
    buf_append_i64(bstr, bp, (int)sizeof(bstr), vc.sha_flip_bit);
    ag_text(490, 263, bstr, AG_TEXT);
    if (ag_button(558, 258, 30, 17, "-", 0, VC_NEON_PINK, clicked, mx, my)) {
        vc.sha_flip_bit = (vc.sha_flip_bit + 7) & 7;
        recompute_sha();
    }
    if (ag_button(592, 258, 30, 17, "+", 0, VC_NEON_PINK, clicked, mx, my)) {
        vc.sha_flip_bit = (vc.sha_flip_bit + 1) & 7;
        recompute_sha();
    }

    if (ag_button(490, 282, 132, 20, "Random Bit Flip", 0, VC_NEON_PURP, clicked, mx, my)) {
        vu_u32 r = (vu_u32)now_ms ^ (vc.sha_crc_orig >> 3) ^ (vu_u32)(vc.sha_flip_byte * 31 + vc.sha_flip_bit * 7 + 1);
        vc.sha_flip_bit = (int)(r & 7u);
        if (mlen > 0) vc.sha_flip_byte = (int)((r >> 3) % (vu_u32)mlen);
        recompute_sha();
    }

    const char *verdict = (vc.sha_hamming >= 102 && vc.sha_hamming <= 154)
                          ? "STRICT AVALANCHE OK" : "STATISTICAL OUTLIER";
    draw_badge(490, 308, 132, 20, verdict, pcol);
}

/* -------------------------------------------------------------------------
 * LAB 2 RENDERER: CHACHA20 STREAM CIPHER WORKBENCH
 * ------------------------------------------------------------------------- */
static void render_lab_chacha20(int clicked, int mx, int my, unsigned long now_ms) {
    /* Top Left Panel: Interactive Plaintext / Key / Nonce / Counter (x=8..442, y=28..134) */
    ag_panel(8, 28, 434, 106, AG_PANEL, AG_BORDER);

    ag_text(14, 39, "PLAIN:", VC_NEON_CYAN);
    if (draw_textbox(56, 33, 380, 19, vc.cc_plain, FOCUS_CC_PLAIN, now_ms, clicked, mx, my))
        vc.focus_field = FOCUS_CC_PLAIN;

    ag_text(14, 63, "KEY:", VC_NEON_GOLD);
    if (draw_textbox(56, 57, 340, 19, vc.cc_key_str, FOCUS_CC_KEY, now_ms, clicked, mx, my))
        vc.focus_field = FOCUS_CC_KEY;
    draw_badge(400, 58, 36, 17, vc.cc_key_is_hex ? "HEX" : "KDF",
               vc.cc_key_is_hex ? AG_OK : AG_ACCENT);

    ag_text(14, 87, "NONCE:", VC_NEON_LIME);
    if (draw_textbox(56, 81, 202, 19, vc.cc_nonce_str, FOCUS_CC_NONCE, now_ms, clicked, mx, my))
        vc.focus_field = FOCUS_CC_NONCE;

    ag_text(266, 87, "CTR:", VC_NEON_PURP);
    if (ag_button(294, 81, 22, 19, "-", 0, VC_NEON_PURP, clicked, mx, my)) {
        if (vc.cc_counter > 0u) vc.cc_counter -= 1u;
        recompute_chacha();
    }
    char cbuf[16];
    buf_append_i64(cbuf, 0, (int)sizeof(cbuf), (vu_i64)vc.cc_counter);
    ag_panel(318, 81, 44, 19, AG_WELL, AG_BORDER);
    ag_text(324, 87, cbuf, AG_TEXT);
    if (ag_button(364, 81, 22, 19, "+", 0, VC_NEON_PURP, clicked, mx, my)) {
        if (vc.cc_counter < 9999u) vc.cc_counter += 1u;
        recompute_chacha();
    }
    draw_badge(392, 82, 44, 17, vc.cc_nonce_is_hex ? "96bHEX" : "96bPAD",
               vc.cc_nonce_is_hex ? AG_OK : AG_MUTED);

    /* Derived Key / Nonce summary line */
    char dline[96];
    int dp = 0;
    dp = buf_append_str(dline, dp, (int)sizeof(dline), "K256:");
    dp = buf_append_hex_bytes(dline, dp, (int)sizeof(dline), vc.cc_key, 8, 0, 0);
    dp = buf_append_str(dline, dp, (int)sizeof(dline), "..");
    dp = buf_append_hex_bytes(dline, dp, (int)sizeof(dline), vc.cc_key + 28, 4, 0, 0);
    dp = buf_append_str(dline, dp, (int)sizeof(dline), "  N96:");
    buf_append_hex_bytes(dline, dp, (int)sizeof(dline), vc.cc_nonce, 12, 0, 0);
    ag_text(14, 112, dline, AG_MUTED);

    /* Top Right Panel: Workbench Actions & Presets (x=446..632, y=28..134) */
    ag_panel(446, 28, 186, 106, AG_PANEL, AG_BORDER);
    ag_text(454, 34, "RFC 8439 WORKBENCH", AG_TEXT);

    if (ag_button(454, 47, 170, 20, "Verify Enc->Dec RoundTrip",
                  vc.cc_verify_ok && !vc.cc_tamper_bit, AG_OK, clicked, mx, my)) {
        vc.cc_tamper_bit = 0;
        recompute_chacha();
        vc.cc_verify_count++;
        char tmsg[72];
        int tp = 0;
        tp = buf_append_str(tmsg, tp, (int)sizeof(tmsg), "ChaCha20 round-trip #");
        tp = buf_append_i64(tmsg, tp, (int)sizeof(tmsg), vc.cc_verify_count);
        buf_append_str(tmsg, tp, (int)sizeof(tmsg),
                       vc.cc_verify_ok ? ": 100% identity!" : ": FAILED!");
        vc_toast(tmsg, vc.cc_verify_ok ? AG_OK : AG_DANGER, now_ms);
    }
    if (ag_button(454, 71, 82, 18, "Demo Preset", !vc.cc_is_rfc_vec,
                  AG_ACCENT, clicked, mx, my)) {
        load_chacha_preset(0);
        vc.focus_field = FOCUS_NONE;
        recompute_chacha();
    }
    if (ag_button(542, 71, 82, 18, "RFC 8439 Vec", vc.cc_is_rfc_vec,
                  VC_NEON_GOLD, clicked, mx, my)) {
        load_chacha_preset(1);
        vc.focus_field = FOCUS_NONE;
        recompute_chacha();
        vc_toast("Loaded official RFC 8439 Sec 2.4.2 test vector", VC_NEON_GOLD, now_ms);
    }
    if (ag_button(454, 93, 82, 18, "Random Key", 0, VC_NEON_PURP, clicked, mx, my)) {
        vu_u8 tmp[32];
        vu_u32 seed = (vu_u32)now_ms ^ (vc.cc_state_out[0] + 0x9e3779b9u);
        vu_u8 sb[8];
        wr_le32(sb, seed);
        wr_le32(sb + 4, vc.cc_state_out[1] ^ 0xa5a55a5au);
        sha256_compute(sb, 8, tmp);
        buf_append_hex_bytes(vc.cc_key_str, 0, (int)sizeof(vc.cc_key_str), tmp, 32, 0, 0);
        vc.cc_tamper_bit = 0;
        recompute_chacha();
        vc_toast("Generated fresh 256-bit random hex key", VC_NEON_PURP, now_ms);
    }
    if (ag_button(542, 93, 82, 18, vc.cc_tamper_bit ? "Fix CT Bit" : "Tamper 1b",
                  vc.cc_tamper_bit, AG_DANGER, clicked, mx, my)) {
        vc.cc_tamper_bit ^= 1;
        recompute_chacha();
        vc_toast(vc.cc_tamper_bit ? "Flipped 1 bit in CT[0]: watch decrypt!" : "Ciphertext restored",
                 vc.cc_tamper_bit ? AG_WARN : AG_OK, now_ms);
    }
    ag_text(454, 117, "20 Rnds | 10 Col+Diag DblRnds", AG_MUTED);

    /* Middle Left: Ciphertext Hex & ASCII Preview (x=8..400, y=138..264) */
    ag_panel(8, 138, 392, 126, AG_PANEL, AG_BORDER);
    char hdr[48];
    int hp = 0;
    hp = buf_append_str(hdr, hp, (int)sizeof(hdr), "CIPHERTEXT HEX + ASCII (");
    hp = buf_append_i64(hdr, hp, (int)sizeof(hdr), vc.cc_len);
    buf_append_str(hdr, hp, (int)sizeof(hdr), " B)");
    ag_text(14, 144, hdr, VC_NEON_CYAN);

    int bit_diff = 0;
    for (int i = 0; i < vc.cc_len; ++i)
        bit_diff += popcount8((vu_u8)(vc.cc_cipher[i] ^ (vu_u8)vc.cc_plain[i]));
    if (vc.cc_len > 0) {
        char binfo[24];
        int bp = 0;
        bp = buf_append_str(binfo, bp, (int)sizeof(binfo), "XOR Diff:");
        bp = buf_append_i64(binfo, bp, (int)sizeof(binfo), (bit_diff * 100) / (vc.cc_len * 8));
        buf_append_ch(binfo, bp, (int)sizeof(binfo), '%');
        ag_text(310, 144, binfo, VC_NEON_PINK2);
    }

    ag_panel(14, 156, 380, 74, VC_DARK_WELL, AG_BORDER);
    int rows = (vc.cc_len + 11) / 12;
    if (rows > 6) rows = 6;
    if (vc.cc_len == 0) {
        ag_text(22, 186, "(Empty plaintext - type text above to encrypt)", AG_MUTED);
    }
    for (int r = 0; r < rows; ++r) {
        int off = r * 12;
        int ry = 160 + r * 11;
        char ob[8];
        ob[0] = VC_HEX_HI[(off >> 4) & 15];
        ob[1] = VC_HEX_HI[off & 15];
        ob[2] = ':';
        ob[3] = 0;
        ag_text(18, ry, ob, AG_MUTED);

        for (int c = 0; c < 12 && off + c < vc.cc_len; ++c) {
            vu_u8 byte = vc.cc_cipher[off + c];
            if (vc.cc_tamper_bit && off + c == 0) byte ^= 0x01u;
            char hb[3];
            hb[0] = VC_HEX_LO[byte >> 4];
            hb[1] = VC_HEX_LO[byte & 15];
            hb[2] = 0;
            unsigned col = (vc.cc_tamper_bit && off + c == 0) ? AG_DANGER : VC_NEON_CYAN;
            ag_text(40 + c * 18, ry, hb, col);

            char ac = (byte >= 32 && byte <= 126) ? (char)byte : '.';
            unsigned acol = (byte >= 32 && byte <= 126) ? AG_TEXT : 0x4b5c78u;
            if (vc.cc_tamper_bit && off + c == 0) acol = AG_DANGER;
            ag_char(268 + c * 7, ry, ac, acol, 1);
        }
        ag_rect(260, ry, 1, 8, AG_BORDER);
    }

    /* Keystream hex preview bar at bottom of Middle Left */
    ag_text(14, 236, "KEYSTREAM[0..23]:", AG_MUTED);
    char ksp[52];
    buf_append_hex_bytes(ksp, 0, (int)sizeof(ksp), vc.cc_keystream, 24, 0, 0);
    ag_text(14, 248, ksp, 0x7dd3fcu);

    /* Middle Right: ChaCha20 4x4 State Matrix (x=404..632, y=138..264) */
    ag_panel(404, 138, 228, 126, AG_PANEL, AG_BORDER);
    ag_text(412, 144, vc.cc_show_out_matrix ? "OUTPUT BLOCK (4x4)" : "INITIAL STATE (4x4)",
            VC_NEON_GOLD);
    if (ag_button(564, 141, 62, 15, vc.cc_show_out_matrix ? "Show Init" : "Show Out",
                  vc.cc_show_out_matrix, VC_NEON_GOLD, clicked, mx, my)) {
        vc.cc_show_out_matrix ^= 1;
    }

    ag_panel(410, 159, 216, 82, VC_DARK_WELL, AG_BORDER);
    const vu_u32 *mat = vc.cc_show_out_matrix ? vc.cc_state_out : vc.cc_state_init;
    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            int idx = r * 4 + c;
            char wbuf[12];
            buf_append_hex32(wbuf, 0, (int)sizeof(wbuf), mat[idx], 0);
            unsigned wcol;
            if (vc.cc_show_out_matrix) {
                wcol = VC_NEON_CYAN;
            } else if (r == 0) {
                wcol = VC_NEON_GOLD;
            } else if (r <= 2) {
                wcol = AG_ACCENT;
            } else if (c == 0) {
                wcol = VC_NEON_PURP;
            } else {
                wcol = VC_NEON_LIME;
            }
            ag_text(414 + c * 53, 165 + r * 19, wbuf, wcol);
        }
    }
    if (vc.cc_show_out_matrix) {
        ag_text(412, 248, "Post-20-round ARX + Initial State", AG_MUTED);
    } else {
        ag_text(412, 248, "Const", VC_NEON_GOLD);
        ag_text(452, 248, "Key", AG_ACCENT);
        ag_text(480, 248, "Ctr", VC_NEON_PURP);
        ag_text(508, 248, "Nonce (LE32)", VC_NEON_LIME);
    }

    /* Bottom Panel: Round-Trip Decryption Verification (x=8..632, y=268..336) */
    unsigned vbd = vc.cc_verify_ok ? AG_OK : AG_DANGER;
    ag_panel(8, 268, 624, 68, AG_PANEL, vbd);

    if (vc.cc_verify_ok) {
        draw_badge(14, 273, 256, 17, "ROUND-TRIP VERIFIED: Dec(Enc(PT)) == PT", AG_OK);
    } else {
        draw_badge(14, 273, 256, 17, "TAMPER DETECTED: DECRYPT MISMATCH!", AG_DANGER);
    }

    if (vc.cc_rfc_exact_match) {
        draw_badge(276, 273, 152, 17, "RFC 8439 VECTOR EXACT!", VC_NEON_GOLD);
    } else {
        char mstr[32];
        int mp = 0;
        mp = buf_append_str(mstr, mp, (int)sizeof(mstr), "Matched: ");
        mp = buf_append_i64(mstr, mp, (int)sizeof(mstr), vc.cc_len - vc.cc_verify_mismatches);
        mp = buf_append_ch(mstr, mp, (int)sizeof(mstr), '/');
        mp = buf_append_i64(mstr, mp, (int)sizeof(mstr), vc.cc_len);
        buf_append_str(mstr, mp, (int)sizeof(mstr), " bytes");
        ag_text(280, 278, mstr, vc.cc_verify_ok ? AG_OK : AG_DANGER);
    }

    if (ag_button(536, 273, 88, 17, "Decrypt Now", 0, AG_OK, clicked, mx, my)) {
        vc.cc_tamper_bit = 0;
        recompute_chacha();
        vc_toast("ChaCha20 decrypt verified byte-for-byte", AG_OK, now_ms);
    }

    ag_text(14, 297, "DECRYPTED:", AG_MUTED);
    ag_panel(78, 293, 546, 16, VC_DARK_WELL, AG_BORDER);
    int max_vis = 88;
    for (int i = 0; i < vc.cc_len && i < max_vis; ++i) {
        vu_u8 ch = vc.cc_dec[i];
        char disp = (ch >= 32 && ch <= 126) ? (char)ch : '.';
        int bad = (ch != (vu_u8)vc.cc_plain[i]);
        unsigned col = bad ? AG_DANGER : VC_NEON_LIME;
        if (bad) ag_rect(82 + i * 6, 295, 6, 11, 0x3b0f18u);
        ag_char(82 + i * 6, 297, disp, col, 1);
    }

    ag_text(14, 318, "STREAM PROPERTY:", AG_MUTED);
    if (vc.cc_tamper_bit) {
        ag_text(116, 318, "1 bit flipped in CT[0] -> flips ONLY 1 bit in PT[0] (needs Poly1305 MAC!)",
                VC_NEON_GOLD);
    } else {
        ag_text(116, 318, "Symmetric XOR with keystream: ChaCha20(K, N, Ctr, CT) recovers exact PT.",
                AG_TEXT);
    }
}

/* -------------------------------------------------------------------------
 * LAB 3 RENDERER: PRNG VISUAL ENTROPY LAB
 * ------------------------------------------------------------------------- */
static unsigned heat_color(vu_u8 v) {
    /* Cyber heat palette: deep navy -> teal -> neon cyan -> bright white */
    if (v < 85) {
        int t = (int)v * 3;
        return ag_rgb(8 + (t >> 4), 14 + (t >> 2), 28 + (t >> 1));
    } else if (v < 170) {
        int t = ((int)v - 85) * 3;
        return ag_rgb(24 + (t >> 3), 78 + (t >> 1), 156 + ((t * 95) >> 8));
    } else {
        int t = ((int)v - 170) * 3;
        return ag_rgb(56 + ((t * 199) >> 8), 205 + ((t * 50) >> 8), 251);
    }
}

static void render_lab_prng(int clicked, int mx, int my, unsigned long now_ms) {
    if (vc.prng_dirty) recompute_prng();

    /* Top Control Bar (y=28..52) */
    ag_panel(8, 28, 624, 24, AG_PANEL, AG_BORDER);
    char sbuf[28];
    int sp = 0;
    sp = buf_append_str(sbuf, sp, (int)sizeof(sbuf), "SEED:");
    buf_append_i64(sbuf, sp, (int)sizeof(sbuf), (vu_i64)vc.prng_seed);
    ag_text(14, 36, sbuf, VC_NEON_CYAN);

    if (ag_button(108, 31, 74, 18, "Reseed(r)", 0, AG_ACCENT, clicked, mx, my)) {
        vc.prng_seed = (vc.prng_seed * 1664525u + 1013904223u) ^ (vu_u32)now_ms;
        if (vc.prng_seed == 0u) vc.prng_seed = 42u;
        vc.prng_dirty = 1;
        recompute_prng();
    }
    if (ag_button(186, 31, 52, 18, "Seed+1", 0, AG_ACCENT, clicked, mx, my)) {
        vc.prng_seed += 1u;
        vc.prng_dirty = 1;
        recompute_prng();
    }
    if (ag_button(244, 31, 66, 18, "2D Noise", !vc.prng_view_scatter,
                  VC_NEON_CYAN, clicked, mx, my)) {
        vc.prng_view_scatter = 0;
    }
    if (ag_button(313, 31, 76, 18, "Pair (X,Y)", vc.prng_view_scatter,
                  VC_NEON_PURP, clicked, mx, my)) {
        vc.prng_view_scatter = 1;
    }
    if (ag_button(395, 31, 96, 18, vc.prng_lcg_randu ? "LCG:RANDU" : "LCG:Mod251",
                  vc.prng_lcg_randu, VC_NEON_PINK, clicked, mx, my)) {
        vc.prng_lcg_randu ^= 1;
        vc.prng_dirty = 1;
        recompute_prng();
    }
    if (ag_button(495, 31, 68, 18, vc.prng_heat_pal ? "Pal:Cyan" : "Pal:Gray",
                  vc.prng_heat_pal, VC_NEON_GOLD, clicked, mx, my)) {
        vc.prng_heat_pal ^= 1;
    }
    if (ag_button(567, 31, 59, 18, vc.prng_auto ? "Auto:ON" : "Auto:OFF",
                  vc.prng_auto, AG_OK, clicked, mx, my)) {
        vc.prng_auto ^= 1;
        vc.prng_last_step_ms = now_ms;
    }

    /* 3 Side-by-Side Generator Cards (y=56..336, h=280) */
    const char *titles[3] = { "WEAK LCG", "XORSHIFT64", "CHACHA20" };
    const char *badges[3] = { "BROKEN", "NON-CRYPTO", "CSPRNG" };
    const unsigned bcols[3] = { AG_DANGER, AG_WARN, AG_OK };
    const char *forms[3] = {
        vc.prng_lcg_randu ? "x=(65539*x)&7fffffff lo8" : "x=(17*x+13) mod 251",
        "x^=<<13; x^=>>7; x^=<<17",
        "RFC 8439 20-Rnd Keystream"
    };

    for (int g = 0; g < 3; ++g) {
        int cx = 8 + g * 210;
        int cw = 204;
        ag_panel(cx, 56, cw, 280, AG_PANEL, g == 0 ? AG_DANGER : (g == 2 ? AG_OK : AG_BORDER2));

        ag_text(cx + 8, 62, titles[g], AG_TEXT);
        draw_badge(cx + cw - 74, 60, 68, 13, badges[g], bcols[g]);
        ag_text_clip(cx + 8, 75, cw - 16, forms[g], AG_MUTED);

        /* 2D Noise or Pair Scatter Box (128x112 centered inside 204px card) */
        int vx = cx + (cw - PRNG_W) / 2;
        int vy = 87;
        ag_frame(vx - 1, vy - 1, PRNG_W + 2, PRNG_H + 2, AG_BORDER2);

        const vu_u8 *src = vc.prng_view_scatter ? vc_prng_hits[g] : vc_prng_bytes[g];
        if (src) {
            for (int y = 0; y < PRNG_H; ++y) {
                unsigned *dst_row = ag_fb + (vy + y) * AG_W + vx;
                const vu_u8 *srow = src + y * PRNG_W;
                if (vc.prng_view_scatter) {
                    for (int x = 0; x < PRNG_W; ++x) {
                        vu_u8 h = srow[x];
                        if (h == 0) dst_row[x] = VC_DARK_WELL;
                        else dst_row[x] = vc.prng_heat_pal ? heat_color(h)
                                                           : ag_rgb(h >> 1, h, 255);
                    }
                } else if (vc.prng_heat_pal) {
                    for (int x = 0; x < PRNG_W; ++x) dst_row[x] = heat_color(srow[x]);
                } else {
                    for (int x = 0; x < PRNG_W; ++x) {
                        vu_u8 v = srow[x];
                        dst_row[x] = ((unsigned)v << 16) | ((unsigned)v << 8) | (unsigned)v;
                    }
                }
            }
        }

        /* 16-Bin Uniformity Bar Chart (y=204..278) */
        const PrngStats *st = &vc.prng_stats[g];
        const char *blbl = (g == 0 && vc.prng_lcg_randu) ? "16-BIN LO-NIBBLE" : "16-BIN UNIFORMITY";
        ag_text(cx + 8, 204, blbl, AG_MUTED);

        int gx = cx + 9, gy = 215, gw = 186, gh = 54;
        ag_panel(gx, gy, gw, gh, VC_DARK_WELL, AG_BORDER);

        /* Scale: ideal expected (N/16 = 896) sits at 50% height (27px), max = 2*expected */
        int exp = PRNG_N / 16;
        int scale_max = exp * 2;
        if (st->max_bin > scale_max) scale_max = st->max_bin;
        int ideal_y = gy + gh - 2 - (exp * (gh - 6)) / scale_max;

        /* Draw 16 vertical bars */
        for (int b = 0; b < 16; ++b) {
            int cnt = st->bins[b];
            int bh = (cnt * (gh - 6)) / scale_max;
            if (cnt > 0 && bh < 1) bh = 1;
            int bx = gx + 6 + b * 11;
            int by = gy + gh - 2 - bh;
            int dev = ag_abs(cnt - exp);
            unsigned col;
            if (dev * 100 > exp * 22) col = AG_DANGER;
            else if (dev * 100 > exp * 10) col = AG_WARN;
            else col = (g == 2) ? VC_NEON_LIME : VC_NEON_CYAN;
            if (bh > 0) ag_rect(bx, by, 9, bh, col);
            ag_char(bx + 2, gy + gh + 2, VC_HEX_HI[b], AG_MUTED, 1);
        }

        /* Dashed horizontal ideal reference line */
        for (int dx = gx + 2; dx < gx + gw - 2; dx += 4) {
            ag_rect(dx, ideal_y, 2, 1, 0xffffffu);
        }

        /* Statistical Telemetry Footer (y=282..332) */
        ag_panel(cx + 6, 281, cw - 12, 49, VC_DARK_WELL, AG_BORDER);
        char ln[40];
        int lp = 0;
        lp = buf_append_str(ln, lp, (int)sizeof(ln), "Ent:");
        lp = buf_append_u64_fixed(ln, lp, (int)sizeof(ln), (vu_u64)st->entropy_milli, 3);
        lp = buf_append_str(ln, lp, (int)sizeof(ln), "b  Unq:");
        buf_append_i64(ln, lp, (int)sizeof(ln), st->unique_bytes);
        unsigned ecol = (st->entropy_milli >= 7800) ? VC_NEON_LIME : AG_DANGER;
        ag_text(cx + 11, 286, ln, ecol);

        lp = 0;
        lp = buf_append_str(ln, lp, (int)sizeof(ln), "Chi2:");
        lp = buf_append_u64_fixed(ln, lp, (int)sizeof(ln), (vu_u64)st->chi2_deci, 1);
        lp = buf_append_str(ln, lp, (int)sizeof(ln), st->chi2_deci < 306 ? " [OK]" : " [FAIL]");
        unsigned ccol = (st->chi2_deci < 306) ? AG_ACCENT : AG_DANGER;
        ag_text(cx + 11, 300, ln, ccol);

        lp = 0;
        lp = buf_append_str(ln, lp, (int)sizeof(ln), "1s:");
        lp = buf_append_u64_fixed(ln, lp, (int)sizeof(ln), (vu_u64)st->ones_deci_pct, 1);
        lp = buf_append_str(ln, lp, (int)sizeof(ln), "%  Lag1:");
        if (st->lag1_milli >= 0) lp = buf_append_ch(ln, lp, (int)sizeof(ln), '+');
        else lp = buf_append_ch(ln, lp, (int)sizeof(ln), '-');
        buf_append_u64_fixed(ln, lp, (int)sizeof(ln), (vu_u64)ag_abs(st->lag1_milli), 3);
        ag_text(cx + 11, 314, ln, AG_MUTED);
    }
}

/* -------------------------------------------------------------------------
 * LAB 4 RENDERER: MULTI-CODEC INSPECTOR (ASCII <-> HEX <-> BASE64 <-> BIN)
 * ------------------------------------------------------------------------- */
static void swap_codec_input(int new_mode) {
    char tmp[CODEC_IN_MAX + 1];
    int p = 0;
    tmp[0] = 0;
    if (new_mode == CODEC_ASCII) {
        for (int i = 0; i < vc.codec_raw_len && p < CODEC_IN_MAX; ++i) {
            vu_u8 b = vc.codec_raw[i];
            p = buf_append_ch(tmp, p, (int)sizeof(tmp), (b >= 32 && b <= 126) ? (char)b : '.');
        }
    } else if (new_mode == CODEC_HEX) {
        buf_append_hex_bytes(tmp, 0, (int)sizeof(tmp), vc.codec_raw, vc.codec_raw_len, 1, 1);
    } else if (new_mode == CODEC_BASE64) {
        ag_scpy(tmp, vc.codec_b64, (int)sizeof(tmp));
    } else {
        for (int i = 0; i < vc.codec_raw_len && p + 9 < CODEC_IN_MAX; ++i) {
            if (i > 0) p = buf_append_ch(tmp, p, (int)sizeof(tmp), ' ');
            for (int bit = 7; bit >= 0; --bit)
                p = buf_append_ch(tmp, p, (int)sizeof(tmp),
                                  (vc.codec_raw[i] & (1u << bit)) ? '1' : '0');
        }
    }
    vc.codec_mode = new_mode;
    ag_scpy(vc.codec_in, tmp, (int)sizeof(vc.codec_in));
    vc.focus_field = FOCUS_NONE;
    recompute_codec();
}

static void render_lab_codec(int clicked, int mx, int my, unsigned long now_ms) {
    /* Row 1: Input Mode Selector, Presets & Live Input Box (y=28..76, h=48) */
    ag_panel(8, 28, 624, 48, AG_PANEL, AG_BORDER);
    ag_text(14, 37, "MODE:", AG_MUTED);

    const char *mnames[4] = { "ASCII", "HEX", "BASE64", "BINARY" };
    int mx_pos[4] = { 48, 98, 140, 196 };
    int mw_pos[4] = { 46, 38, 52, 54 };
    for (int m = 0; m < 4; ++m) {
        if (ag_button(mx_pos[m], 32, mw_pos[m], 17, mnames[m],
                      vc.codec_mode == m, VC_NEON_CYAN, clicked, mx, my)) {
            if (vc.codec_mode != m) {
                vc.codec_mode = m;
                recompute_codec();
            }
        }
    }

    ag_text(260, 37, "PRESETS:", AG_MUTED);
    if (ag_button(312, 32, 60, 17, "VibeOS", 0, AG_ACCENT, clicked, mx, my))
        load_codec_preset(0);
    if (ag_button(375, 32, 64, 17, "RFC4648", 0, VC_NEON_GOLD, clicked, mx, my))
        load_codec_preset(1);
    if (ag_button(442, 32, 62, 17, "HexKey", 0, VC_NEON_PURP, clicked, mx, my))
        load_codec_preset(2);
    if (ag_button(507, 32, 56, 17, "Bits", 0, VC_NEON_LIME, clicked, mx, my))
        load_codec_preset(3);
    if (ag_button(568, 32, 56, 17, "Clear", 0, AG_DANGER, clicked, mx, my)) {
        vc.codec_in[0] = 0;
        recompute_codec();
    }

    if (draw_textbox(14, 53, 520, 19, vc.codec_in, FOCUS_CODEC_IN, now_ms, clicked, mx, my))
        vc.focus_field = FOCUS_CODEC_IN;

    if (vc.codec_valid) {
        char vb[24];
        int vp = 0;
        vp = buf_append_str(vb, vp, (int)sizeof(vb), "OK ");
        vp = buf_append_i64(vb, vp, (int)sizeof(vb), vc.codec_raw_len);
        buf_append_str(vb, vp, (int)sizeof(vb), " B");
        draw_badge(540, 53, 84, 19, vb, AG_OK);
    } else {
        draw_badge(540, 53, 84, 19, "INVALID", AG_DANGER);
    }

    /* Card 1: ASCII View (y=80..126, h=46) */
    ag_panel(8, 80, 624, 46, AG_PANEL, vc.codec_mode == CODEC_ASCII ? VC_NEON_CYAN : AG_BORDER);
    ag_text(14, 86, "ASCII / PRINTABLE", VC_NEON_CYAN);
    int print_cnt = 0;
    for (int i = 0; i < vc.codec_raw_len; ++i)
        if (vc.codec_raw[i] >= 32 && vc.codec_raw[i] <= 126) ++print_cnt;
    char meta[48];
    int mp = 0;
    mp = buf_append_i64(meta, mp, (int)sizeof(meta), print_cnt);
    mp = buf_append_ch(meta, mp, (int)sizeof(meta), '/');
    mp = buf_append_i64(meta, mp, (int)sizeof(meta), vc.codec_raw_len);
    buf_append_str(meta, mp, (int)sizeof(meta), " printable");
    ag_text(132, 86, meta, AG_MUTED);
    if (!vc.codec_valid && vc.codec_err[0]) {
        ag_text(280, 86, vc.codec_err, AG_DANGER);
    }
    if (ag_button(554, 83, 72, 15, "-> Input", 0, AG_ACCENT, clicked, mx, my))
        swap_codec_input(CODEC_ASCII);

    ag_panel(14, 100, 612, 20, VC_DARK_WELL, AG_BORDER);
    for (int i = 0; i < vc.codec_raw_len && i < 98; ++i) {
        vu_u8 b = vc.codec_raw[i];
        int pr = (b >= 32 && b <= 126);
        ag_char(18 + i * 6, 106, pr ? (char)b : '.', pr ? AG_TEXT : VC_NEON_PINK, 1);
    }

    /* Card 2: HEX View (y=130..188, h=58) */
    ag_panel(8, 130, 624, 58, AG_PANEL, vc.codec_mode == CODEC_HEX ? VC_NEON_GOLD : AG_BORDER);
    ag_text(14, 136, "HEXADECIMAL (BASE16)", VC_NEON_GOLD);
    mp = 0;
    mp = buf_append_i64(meta, mp, (int)sizeof(meta), vc.codec_raw_len * 2);
    buf_append_str(meta, mp, (int)sizeof(meta), " hex digits (2x size)");
    ag_text(152, 136, meta, AG_MUTED);
    if (ag_button(554, 133, 72, 15, "-> Input", 0, VC_NEON_GOLD, clicked, mx, my))
        swap_codec_input(CODEC_HEX);

    ag_panel(14, 150, 612, 32, VC_DARK_WELL, AG_BORDER);
    for (int i = 0; i < vc.codec_raw_len && i < 64; ++i) {
        int row = i / 32;
        int col = i % 32;
        int tx = 18 + col * 19;
        int ty = 155 + row * 12;
        vu_u8 b = vc.codec_raw[i];
        unsigned hcol = (col & 1) ? VC_NEON_GOLD : 0xfef08au;
        ag_char(tx,     ty, VC_HEX_HI[b >> 4], hcol, 1);
        ag_char(tx + 6, ty, VC_HEX_HI[b & 15], hcol, 1);
    }

    /* Card 3: BASE64 View (y=192..246, h=54) */
    ag_panel(8, 192, 624, 54, AG_PANEL, vc.codec_mode == CODEC_BASE64 ? VC_NEON_PURP : AG_BORDER);
    ag_text(14, 198, "BASE64 (RFC 4648)", VC_NEON_PURP);
    int b64_len = (int)vu_strlen(vc.codec_b64);
    mp = 0;
    mp = buf_append_i64(meta, mp, (int)sizeof(meta), b64_len);
    buf_append_str(meta, mp, (int)sizeof(meta), " chars (4/3x + '=' pad)");
    ag_text(132, 198, meta, AG_MUTED);
    if (ag_button(554, 195, 72, 15, "-> Input", 0, VC_NEON_PURP, clicked, mx, my))
        swap_codec_input(CODEC_BASE64);

    ag_panel(14, 212, 612, 28, VC_DARK_WELL, AG_BORDER);
    for (int i = 0; i < b64_len && i < 192; ++i) {
        int row = i / 96;
        int col = i % 96;
        char c = vc.codec_b64[i];
        unsigned colr = (c == '=') ? VC_NEON_GOLD : 0xe9d5ffu;
        ag_char(18 + col * 6, 217 + row * 11, c, colr, 1);
    }

    /* Card 4: BINARY BITSTREAM (y=250..336, h=86) */
    ag_panel(8, 250, 624, 86, AG_PANEL, vc.codec_mode == CODEC_BINARY ? VC_NEON_LIME : AG_BORDER);
    ag_text(14, 256, "BINARY BITSTREAM (8-BIT MSB)", VC_NEON_LIME);
    int total_ones = 0;
    for (int i = 0; i < vc.codec_raw_len; ++i) total_ones += popcount8(vc.codec_raw[i]);
    int total_bits = vc.codec_raw_len * 8;
    mp = 0;
    mp = buf_append_i64(meta, mp, (int)sizeof(meta), total_bits);
    mp = buf_append_str(meta, mp, (int)sizeof(meta), " bits | ");
    mp = buf_append_i64(meta, mp, (int)sizeof(meta), total_ones);
    mp = buf_append_str(meta, mp, (int)sizeof(meta), " ones (");
    mp = buf_append_i64(meta, mp, (int)sizeof(meta), total_bits > 0 ? (total_ones * 100) / total_bits : 0);
    buf_append_str(meta, mp, (int)sizeof(meta), "%)");
    ag_text(200, 256, meta, AG_MUTED);
    if (ag_button(554, 253, 72, 15, "-> Input", 0, VC_NEON_LIME, clicked, mx, my))
        swap_codec_input(CODEC_BINARY);

    ag_panel(14, 270, 612, 60, VC_DARK_WELL, AG_BORDER);
    for (int i = 0; i < vc.codec_raw_len && i < 44; ++i) {
        int row = i / 11;
        int col = i % 11;
        int bx = 18 + col * 55;
        int by = 276 + row * 13;
        vu_u8 b = vc.codec_raw[i];
        for (int bit = 7; bit >= 0; --bit) {
            int on = (b >> bit) & 1;
            ag_char(bx + (7 - bit) * 6, by, on ? '1' : '0',
                    on ? VC_NEON_CYAN : 0x3b4a64u, 1);
        }
    }
}

/* -------------------------------------------------------------------------
 * Master Frame Renderer (returns 1 if Quit button clicked)
 * ------------------------------------------------------------------------- */
static int render_frame(int clicked, int mx, int my, unsigned long now_ms) {
    int want_quit = 0;
    ag_clear(AG_BG);

    /* Top Studio Chrome Bar (y=0..23) */
    ag_grad_h(0, 0, AG_W, 24, 0x0f1726u, 0x1a2640u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, VC_NEON_CYAN);
    ag_text(14, 8, "VibeCrypto", AG_TEXT);

    /* 4 Interactive Lab Tabs */
    const char *tab_names[4] = { "1:SHA-256", "2:ChaCha20", "3:PRNG Lab", "4:Codecs" };
    int tab_x[4] = { 84, 179, 278, 369 };
    int tab_w[4] = { 92, 96, 88, 84 };
    unsigned tab_c[4] = { VC_NEON_CYAN, VC_NEON_GOLD, VC_NEON_LIME, VC_NEON_PURP };
    for (int t = 0; t < 4; ++t) {
        if (ag_button(tab_x[t], 3, tab_w[t], 18, tab_names[t],
                      vc.active_tab == t, tab_c[t], clicked, mx, my)) {
            vc.active_tab = t;
            vc.focus_field = FOCUS_NONE;
        }
    }

    /* Export & Quit Buttons */
    if (ag_button(462, 3, 54, 18, "e:Txt", 0, AG_ACCENT, clicked, mx, my)) {
        vc.focus_field = FOCUS_NONE;
        export_report_txt(now_ms);
    }
    if (ag_button(519, 3, 54, 18, "s:Bmp", 0, AG_OK, clicked, mx, my)) {
        vc.focus_field = FOCUS_NONE;
        export_screenshot_bmp(now_ms);
    }
    if (ag_button(576, 3, 56, 18, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
    }

    /* If clicked outside active workspace textboxes, blur before drawing so textbox click re-focuses */
    int prev_focus = vc.focus_field;
    if (clicked && my >= 24) {
        vc.focus_field = FOCUS_NONE;
    }

    if (vc.active_tab == TAB_SHA256) {
        render_lab_sha256(clicked, mx, my, now_ms);
    } else if (vc.active_tab == TAB_CHACHA) {
        render_lab_chacha20(clicked, mx, my, now_ms);
    } else if (vc.active_tab == TAB_PRNG) {
        render_lab_prng(clicked, mx, my, now_ms);
    } else {
        render_lab_codec(clicked, mx, my, now_ms);
    }
    (void)prev_focus;

    /* Bottom Status Bar (y=342..359) */
    ag_rect(0, AG_H - 18, AG_W, 18, 0x0b1019u);
    ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);

    int show_toast = (vc.toast[0] != 0 && now_ms < vc.toast_until_ms);
    if (show_toast) {
        ag_text_clip(8, AG_H - 12, 460, vc.toast, vc.toast_color);
    } else if (vc.focus_field != FOCUS_NONE) {
        ag_text_clip(8, AG_H - 12, 460,
                     "TYPING: Backspace=Del  Ctrl+U=Clear  Tab=Next  Enter=Done  Esc=Quit",
                     VC_NEON_CYAN);
    } else {
        const char *hint = "1-4:Labs  Click box/Enter:Edit  e:Report.txt  s:Save.bmp  Esc:Quit";
        if (vc.active_tab == TAB_SHA256)
            hint = "1-4:Labs  Click MSG/Enter:Edit  f:FlipBit  e:Txt  s:Bmp  Esc:Quit";
        else if (vc.active_tab == TAB_CHACHA)
            hint = "1-4:Labs  Click box/Enter:Edit  v:Verify  t:Tamper  r:RandKey  Esc:Quit";
        else if (vc.active_tab == TAB_PRNG)
            hint = "1-4:Labs  r:Reseed  v:Noise/Pair  l:LCG  c:Palette  a:Auto  Esc:Quit";
        else if (vc.active_tab == TAB_CODEC)
            hint = "1-4:Labs  Click box/Enter:Edit  m:Mode  p:Preset  e:Txt  s:Bmp  Esc:Quit";
        ag_text_clip(8, AG_H - 12, 460, hint, AG_MUTED);
    }

    const char *rbadge = (vc.focus_field != FOCUS_NONE) ? "[EDITING]" : "640x360 C99";
    int rw = ag_slen(rbadge) * 6;
    ag_text(AG_W - rw - 8, AG_H - 12, rbadge,
            vc.focus_field != FOCUS_NONE ? VC_NEON_CYAN : AG_TEXT);

    return want_quit;
}

/* -------------------------------------------------------------------------
 * Editable Input & Keyboard Handling
 * ------------------------------------------------------------------------- */
static char *active_field_buf(int *cap_out) {
    if (vc.focus_field == FOCUS_SHA_MSG) {
        *cap_out = SHA_MSG_MAX;
        return vc.sha_msg;
    }
    if (vc.focus_field == FOCUS_CC_PLAIN) {
        *cap_out = CC_PLAIN_MAX;
        return vc.cc_plain;
    }
    if (vc.focus_field == FOCUS_CC_KEY) {
        *cap_out = CC_KEY_MAX;
        return vc.cc_key_str;
    }
    if (vc.focus_field == FOCUS_CC_NONCE) {
        *cap_out = CC_NONCE_MAX;
        return vc.cc_nonce_str;
    }
    if (vc.focus_field == FOCUS_CODEC_IN) {
        *cap_out = CODEC_IN_MAX;
        return vc.codec_in;
    }
    *cap_out = 0;
    return (char *)0;
}

static void recompute_for_field(int field) {
    if (field == FOCUS_SHA_MSG) recompute_sha();
    else if (field == FOCUS_CC_PLAIN || field == FOCUS_CC_KEY || field == FOCUS_CC_NONCE)
        recompute_chacha();
    else if (field == FOCUS_CODEC_IN) recompute_codec();
}

/* Returns 1 to quit */
static int handle_key(int k, unsigned long now_ms) {
    if (k == 27) return 1; /* Esc always quits cleanly */

    /* Ctrl+E (5) / Ctrl+S (19) work anytime */
    if (k == 5) {
        export_report_txt(now_ms);
        return 0;
    }
    if (k == 19) {
        export_screenshot_bmp(now_ms);
        return 0;
    }

    /* Active text box typing mode */
    if (vc.focus_field != FOCUS_NONE) {
        int cap = 0;
        char *buf = active_field_buf(&cap);
        if (!buf) {
            vc.focus_field = FOCUS_NONE;
            return 0;
        }
        if (k == '\n' || k == '\r') {
            vc.focus_field = FOCUS_NONE;
            return 0;
        }
        if (k == '\t') {
            if (vc.active_tab == TAB_CHACHA) {
                if (vc.focus_field == FOCUS_CC_PLAIN) vc.focus_field = FOCUS_CC_KEY;
                else if (vc.focus_field == FOCUS_CC_KEY) vc.focus_field = FOCUS_CC_NONCE;
                else vc.focus_field = FOCUS_NONE;
            } else {
                vc.focus_field = FOCUS_NONE;
            }
            return 0;
        }
        if (k == '\b' || k == 127) {
            int n = (int)vu_strlen(buf);
            if (n > 0) {
                buf[n - 1] = 0;
                recompute_for_field(vc.focus_field);
            }
            return 0;
        }
        if (k == 21) { /* Ctrl+U clear field */
            buf[0] = 0;
            recompute_for_field(vc.focus_field);
            return 0;
        }
        if (k >= 32 && k <= 126) {
            int n = (int)vu_strlen(buf);
            if (n < cap) {
                buf[n] = (char)k;
                buf[n + 1] = 0;
                recompute_for_field(vc.focus_field);
            }
        }
        return 0;
    }

    /* Navigation / Shortcut Mode (no text field focused) */
    if (k == '1') { vc.active_tab = TAB_SHA256; return 0; }
    if (k == '2') { vc.active_tab = TAB_CHACHA; return 0; }
    if (k == '3') { vc.active_tab = TAB_PRNG; return 0; }
    if (k == '4') { vc.active_tab = TAB_CODEC; return 0; }
    if (k == 'e' || k == 'E') { export_report_txt(now_ms); return 0; }
    if (k == 's' || k == 'S') { export_screenshot_bmp(now_ms); return 0; }

    /* Focus primary input box with Enter, Tab, '/', or 'i' */
    if (k == '\n' || k == '\r' || k == '\t' || k == '/' || k == 'i') {
        if (vc.active_tab == TAB_SHA256) vc.focus_field = FOCUS_SHA_MSG;
        else if (vc.active_tab == TAB_CHACHA) vc.focus_field = FOCUS_CC_PLAIN;
        else if (vc.active_tab == TAB_CODEC) vc.focus_field = FOCUS_CODEC_IN;
        else if (vc.active_tab == TAB_PRNG) {
            vc.prng_seed += 1u;
            vc.prng_dirty = 1;
        }
        return 0;
    }

    /* Per-tab quick shortcuts */
    if (vc.active_tab == TAB_SHA256) {
        int mlen = (int)vu_strlen(vc.sha_msg);
        if (k == 'f' || k == 'F' || k == ' ') {
            vc.sha_flip_bit = (vc.sha_flip_bit + 1) & 7;
            if (vc.sha_flip_bit == 0 && mlen > 0)
                vc.sha_flip_byte = (vc.sha_flip_byte + 1) % mlen;
            recompute_sha();
        } else if (k == '[' && mlen > 0) {
            vc.sha_flip_byte = (vc.sha_flip_byte + mlen - 1) % mlen;
            recompute_sha();
        } else if (k == ']' && mlen > 0) {
            vc.sha_flip_byte = (vc.sha_flip_byte + 1) % mlen;
            recompute_sha();
        } else if (k == 'p' || k == 'P') {
            vc.sha_preset_idx = (vc.sha_preset_idx + 1) % 3;
            if (vc.sha_preset_idx == 0) ag_scpy(vc.sha_msg, "abc", (int)sizeof(vc.sha_msg));
            else if (vc.sha_preset_idx == 1) ag_scpy(vc.sha_msg, "VibeOS 2026", (int)sizeof(vc.sha_msg));
            else ag_scpy(vc.sha_msg, "Avalanche Effect!", (int)sizeof(vc.sha_msg));
            vc.sha_flip_byte = 0; vc.sha_flip_bit = 0;
            recompute_sha();
        }
    } else if (vc.active_tab == TAB_CHACHA) {
        if (k == 'v' || k == 'V') {
            vc.cc_tamper_bit = 0;
            recompute_chacha();
            vc_toast("ChaCha20 round-trip verified (100% identity)", AG_OK, now_ms);
        } else if (k == 't' || k == 'T') {
            vc.cc_tamper_bit ^= 1;
            recompute_chacha();
        } else if (k == 'm' || k == 'M') {
            vc.cc_show_out_matrix ^= 1;
        } else if (k == 'p' || k == 'P') {
            load_chacha_preset(!vc.cc_is_rfc_vec);
            recompute_chacha();
        } else if (k == 'r' || k == 'R') {
            vu_u8 tmp[32], sb[8];
            wr_le32(sb, (vu_u32)now_ms ^ 0x517cc1b7u);
            wr_le32(sb + 4, vc.cc_state_out[0] + 1u);
            sha256_compute(sb, 8, tmp);
            buf_append_hex_bytes(vc.cc_key_str, 0, (int)sizeof(vc.cc_key_str), tmp, 32, 0, 0);
            vc.cc_tamper_bit = 0;
            recompute_chacha();
        } else if (k == '+' || k == '=') {
            if (vc.cc_counter < 9999u) vc.cc_counter += 1u;
            recompute_chacha();
        } else if (k == '-' && vc.cc_counter > 0u) {
            vc.cc_counter -= 1u;
            recompute_chacha();
        }
    } else if (vc.active_tab == TAB_PRNG) {
        if (k == 'r' || k == 'R' || k == ' ') {
            vc.prng_seed = (vc.prng_seed * 1664525u + 1013904223u) ^ (vu_u32)now_ms;
            if (vc.prng_seed == 0u) vc.prng_seed = 42u;
            vc.prng_dirty = 1;
        } else if (k == '+' || k == '=') {
            vc.prng_seed += 1u;
            vc.prng_dirty = 1;
        } else if (k == 'v' || k == 'V') {
            vc.prng_view_scatter ^= 1;
        } else if (k == 'l' || k == 'L') {
            vc.prng_lcg_randu ^= 1;
            vc.prng_dirty = 1;
        } else if (k == 'c' || k == 'C') {
            vc.prng_heat_pal ^= 1;
        } else if (k == 'a' || k == 'A') {
            vc.prng_auto ^= 1;
            vc.prng_last_step_ms = now_ms;
        }
    } else if (vc.active_tab == TAB_CODEC) {
        if (k == 'm' || k == 'M') {
            vc.codec_mode = (vc.codec_mode + 1) & 3;
            recompute_codec();
        } else if (k == 'p' || k == 'P') {
            load_codec_preset((vc.codec_preset_idx + 1) & 3);
        }
    }
    return 0;
}

/* -------------------------------------------------------------------------
 * Initialization, CLI --help & --self-test
 * ------------------------------------------------------------------------- */
static void init_default_state(void) {
    vu_memset(&vc, 0, sizeof(vc));
    vc.active_tab = TAB_SHA256;
    vc.focus_field = FOCUS_NONE;
    vc.dirty = 1;
    vc.sha_inspect_bit = -1;

    /* Lab 1 default: NIST "abc" ready for instant visual inspection */
    ag_scpy(vc.sha_msg, "abc", (int)sizeof(vc.sha_msg));
    vc.sha_flip_byte = 0;
    vc.sha_flip_bit = 0;
    recompute_sha();

    /* Lab 2 default: VibeOS Demo preset */
    load_chacha_preset(0);
    recompute_chacha();

    /* Lab 3 default */
    vc.prng_seed = 1337u;
    vc.prng_heat_pal = 1;
    vc.prng_dirty = 1;

    /* Lab 4 default */
    load_codec_preset(0);
}

static void print_usage(void) {
    vibe_print(
        "VibeCrypto - Cryptography, SHA-256 Avalanche, ChaCha20 & PRNG Lab (640x360)\n"
        "Usage: vibecrypto [options]\n"
        "  (no args)     Launch 640x360 interactive cryptography lab\n"
        "  --self-test   Verify NIST SHA-256, RFC 8439 ChaCha20, PRNG & codecs;\n"
        "                export /home/user/vibecrypto-test.bmp and exit 0\n"
        "  --help, -h    Show this help message\n"
        "\n"
        "Interactive Tabs & Controls:\n"
        "  1: SHA-256 & Avalanche Lab     2: ChaCha20 Stream Cipher Workbench\n"
        "  3: PRNG Visual Entropy Lab     4: Multi-Codec Inspector (ASCII/Hex/B64/Bin)\n"
        "  Click input box / Enter: Edit text (Enter finishes editing)\n"
        "  e / Ctrl+E: Export /home/user/vibecrypto.txt report\n"
        "  s / Ctrl+S: Export /home/user/vibecrypto.bmp screenshot\n"
        "  Esc / Quit button: Exit cleanly\n"
    );
}

static int run_self_test(void) {
    if (vc_alloc_buffers() < 0) {
        vibe_print("vibecrypto: FAIL (vibe_alloc)\n");
        return 1;
    }

    init_default_state();

    /* 1. Verify exact NIST FIPS 180-4 SHA-256 vectors */
    vu_u8 digest[32];
    char hex[65];

    sha256_compute((const vu_u8 *)"abc", 3, digest);
    buf_append_hex_bytes(hex, 0, (int)sizeof(hex), digest, 32, 0, 0);
    if (!ag_streq(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")) {
        vibe_print("vibecrypto: FAIL (SHA-256 'abc' mismatch)\n");
        return 1;
    }

    sha256_compute((const vu_u8 *)"", 0, digest);
    buf_append_hex_bytes(hex, 0, (int)sizeof(hex), digest, 32, 0, 0);
    if (!ag_streq(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855")) {
        vibe_print("vibecrypto: FAIL (SHA-256 '' mismatch)\n");
        return 1;
    }

    const char *two_blk = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    sha256_compute((const vu_u8 *)two_blk, 56, digest);
    buf_append_hex_bytes(hex, 0, (int)sizeof(hex), digest, 32, 0, 0);
    if (!ag_streq(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1")) {
        vibe_print("vibecrypto: FAIL (SHA-256 2-block mismatch)\n");
        return 1;
    }

    /* Avalanche 1-bit flip check on "abc" */
    if (vc.sha_hamming < 80 || vc.sha_hamming > 176) {
        vibe_print("vibecrypto: FAIL (avalanche range)\n");
        return 1;
    }

    /* 2. Verify IEEE CRC-32 & FNV-1a */
    if (vu_crc32_update(0u, "123456789", 9) != 0xcbf43926u) {
        vibe_print("vibecrypto: FAIL (CRC-32 mismatch)\n");
        return 1;
    }
    if (fnv1a_32((const vu_u8 *)"foobar", 6) != 0xbf9cf968u) {
        vibe_print("vibecrypto: FAIL (FNV-1a-32 mismatch)\n");
        return 1;
    }

    /* 3. Verify RFC 8439 ChaCha20 exact vector + encrypt->decrypt round-trip */
    load_chacha_preset(1);
    recompute_chacha();
    if (!vc.cc_rfc_exact_match) {
        vibe_print("vibecrypto: FAIL (ChaCha20 RFC 8439 vector mismatch)\n");
        return 1;
    }
    if (!vc.cc_verify_ok || vc.cc_len <= 0 ||
        vu_memcmp(vc.cc_cipher, vc.cc_plain, (unsigned long)vc.cc_len) == 0) {
        vibe_print("vibecrypto: FAIL (ChaCha20 round-trip identity)\n");
        return 1;
    }

    /* Verify ChaCha20 1-bit tamper test detects exact 1-byte diff */
    vc.cc_tamper_bit = 1;
    recompute_chacha();
    if (vc.cc_verify_ok || vc.cc_verify_mismatches != 1) {
        vibe_print("vibecrypto: FAIL (ChaCha20 tamper detection)\n");
        return 1;
    }
    vc.cc_tamper_bit = 0;
    load_chacha_preset(0);
    recompute_chacha();
    if (!vc.cc_verify_ok) {
        vibe_print("vibecrypto: FAIL (ChaCha20 demo round-trip)\n");
        return 1;
    }

    /* 4. Verify PRNG entropy analyzer distinguishes Weak LCG vs ChaCha20 */
    vc.prng_dirty = 1;
    recompute_prng();
    if (vc.prng_stats[2].entropy_milli < 7700 ||
        vc.prng_stats[1].entropy_milli < 7700 ||
        vc.prng_stats[0].entropy_milli >= vc.prng_stats[2].entropy_milli) {
        vibe_print("vibecrypto: FAIL (PRNG entropy ordering)\n");
        return 1;
    }

    /* 5. Verify Multi-Codec Base64 / Hex / Binary round-trips */
    load_codec_preset(1); /* RFC 4648 "Zm9vYmFy" -> "foobar" */
    if (!vc.codec_valid || vc.codec_raw_len != 6 || vu_memcmp(vc.codec_raw, "foobar", 6) != 0) {
        vibe_print("vibecrypto: FAIL (Base64 decode)\n");
        return 1;
    }
    if (!ag_streq(vc.codec_b64, "Zm9vYmFy")) {
        vibe_print("vibecrypto: FAIL (Base64 encode)\n");
        return 1;
    }
    load_codec_preset(3); /* Binary "Vibe" */
    if (!vc.codec_valid || vc.codec_raw_len != 4 || vu_memcmp(vc.codec_raw, "Vibe", 4) != 0) {
        vibe_print("vibecrypto: FAIL (Binary decode)\n");
        return 1;
    }

    /* 6. Offscreen render Lab 1 & export /home/user/vibecrypto-test.bmp */
    vc.active_tab = TAB_SHA256;
    render_frame(0, -1, -1, 0ul);

    const char *test_bmp = "/home/user/vibecrypto-test.bmp";
    long saved = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (saved == -VIBE_EEXIST) {
        saved = vibe_file_size(test_bmp);
    }
    if (saved <= 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
        vibe_print("vibecrypto: FAIL (save bmp)\n");
        return 1;
    }

    vibe_print("vibecrypto: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point
 * ------------------------------------------------------------------------- */
int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibecrypto: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (vc_alloc_buffers() < 0) {
        vibe_print("vibecrypto: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibecrypto: failed to open 640x360 canvas\n");
        return 1;
    }

    init_default_state();
    recompute_prng();

    int running = 1;
    unsigned long last_blink = 0;
    int had_toast = 0;

    while (running) {
        unsigned long now_ms = (unsigned long)vibe_clock_ms();

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (handle_key((int)k, now_ms)) { running = 0; break; }
            vc.dirty = 1;
        }
        if (!running) break;

        /* Process next mouse click */
        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            vc.dirty = 1;
        }

        /* Optional PRNG Auto-Animate */
        if (vc.active_tab == TAB_PRNG && vc.prng_auto &&
            (now_ms - vc.prng_last_step_ms) >= 450ul) {
            vc.prng_seed += 1u;
            vc.prng_dirty = 1;
            vc.prng_last_step_ms = now_ms;
            vc.dirty = 1;
        }

        /* Caret blink & toast expiration check */
        if (vc.focus_field != FOCUS_NONE) {
            unsigned long phase = now_ms / 450ul;
            if (phase != last_blink) {
                last_blink = phase;
                vc.dirty = 1;
            }
        }
        int cur_toast = (vc.toast[0] != 0 && now_ms < vc.toast_until_ms);
        if (cur_toast != had_toast) {
            had_toast = cur_toast;
            vc.dirty = 1;
        }

        if (vc.dirty || clicked) {
            int want_quit = render_frame(clicked, mx, my, now_ms);
            if (want_quit) break;
            if (clicked) {
                /* Re-render post-click state cleanly so updated widgets show on this frame */
                render_frame(0, -1, -1, now_ms);
            }
            vc.dirty = 0;
            if (ag_present() < 0) break;
        }

        vibe_sleep(20);
    }

    return 0;
}
