/* Freestanding cryptographic & integrity hashing utility for VibeOS (/bin/hash).
 * Algorithms:
 *   - SHA-256 (FIPS 180-4), streaming in 64 KiB chunks via vibe_pread_file
 *   - CRC-32 (IEEE 802.3) via vu_crc32_update
 *   - FNV-1a 64-bit (offset 0xcbf29ce484222325, prime 0x100000001b3)
 */
#include "vibe_util.h"

enum {
    ALG_SHA256 = 1u << 0,
    ALG_CRC32  = 1u << 1,
    ALG_FNV64  = 1u << 2,
    ALG_ALL    = ALG_SHA256 | ALG_CRC32 | ALG_FNV64
};

#define FNV1A_64_OFFSET_BASIS 0xcbf29ce484222325ULL
#define FNV1A_64_PRIME        0x100000001b3ULL

/* 64 KiB streaming I/O buffer kept in BSS to keep stack usage tiny. */
static vu_u8 io_buf[VIBE_IO_MAX];

/* -------------------------------------------------------------------------
 * Output & formatting helpers
 * ------------------------------------------------------------------------- */

static void write_str(unsigned fd, const char *s) {
    unsigned long n = vu_strlen(s);
    unsigned long off = 0;
    while (off < n) {
        unsigned chunk = (n - off > VIBE_IO_MAX) ? VIBE_IO_MAX : (unsigned)(n - off);
        vibe_write(fd, s + off, chunk);
        off += chunk;
    }
}

static void format_hex_bytes(const vu_u8 *bytes, unsigned long len, char *out) {
    static const char hex[] = "0123456789abcdef";
    for (unsigned long i = 0; i < len; ++i) {
        out[i * 2]     = hex[bytes[i] >> 4];
        out[i * 2 + 1] = hex[bytes[i] & 0x0fu];
    }
    out[len * 2] = '\0';
}

static void format_hex_u32(vu_u32 val, char out[9]) {
    static const char hex[] = "0123456789abcdef";
    for (int i = 7; i >= 0; --i) {
        out[i] = hex[val & 0x0fu];
        val >>= 4;
    }
    out[8] = '\0';
}

static void format_hex_u64(vu_u64 val, char out[17]) {
    static const char hex[] = "0123456789abcdef";
    for (int i = 15; i >= 0; --i) {
        out[i] = hex[val & 0x0fu];
        val >>= 4;
    }
    out[16] = '\0';
}

static const char *errno_message(long err) {
    switch (-err) {
    case VIBE_ENOENT:       return "no such file";
    case VIBE_EISDIR:       return "is a directory";
    case VIBE_EACCES:       return "permission denied";
    case VIBE_EIO:          return "I/O error";
    case VIBE_ENAMETOOLONG: return "path too long";
    case VIBE_EINVAL:       return "invalid argument";
    default:                return "cannot read";
    }
}

static void print_file_error(const char *path, long err) {
    write_str(2, "hash: ");
    write_str(2, path);
    write_str(2, ": ");
    write_str(2, errno_message(err));
    write_str(2, "\n");
}

static void print_usage(unsigned fd) {
    write_str(fd,
        "usage: run hash [--sha256 | --crc32 | --fnv64 | --all] FILE [FILE ...]\n"
        "       run hash [--sha256 | --crc32 | --fnv64 | --all] -s STRING\n"
        "       run hash --self-test\n");
}

/* -------------------------------------------------------------------------
 * SHA-256 (FIPS 180-4)
 * ------------------------------------------------------------------------- */

typedef struct {
    vu_u32 state[8];
    vu_u64 total_bytes;
    vu_u8  block[64];
    vu_u32 block_len;
} sha256_ctx;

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

static inline vu_u32 rotr32(vu_u32 x, unsigned n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_init(sha256_ctx *ctx) {
    ctx->state[0] = 0x6a09e667u;
    ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u;
    ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu;
    ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu;
    ctx->state[7] = 0x5be0cd19u;
    ctx->total_bytes = 0;
    ctx->block_len = 0;
}

static void sha256_transform(sha256_ctx *ctx, const vu_u8 block[64]) {
    vu_u32 w[64];
    for (int i = 0; i < 16; ++i) {
        w[i] = ((vu_u32)block[i * 4 + 0] << 24) |
               ((vu_u32)block[i * 4 + 1] << 16) |
               ((vu_u32)block[i * 4 + 2] << 8)  |
               ((vu_u32)block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; ++i) {
        vu_u32 s0 = rotr32(w[i - 15], 7u) ^ rotr32(w[i - 15], 18u) ^ (w[i - 15] >> 3);
        vu_u32 s1 = rotr32(w[i - 2], 17u) ^ rotr32(w[i - 2], 19u)  ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    vu_u32 a = ctx->state[0];
    vu_u32 b = ctx->state[1];
    vu_u32 c = ctx->state[2];
    vu_u32 d = ctx->state[3];
    vu_u32 e = ctx->state[4];
    vu_u32 f = ctx->state[5];
    vu_u32 g = ctx->state[6];
    vu_u32 h = ctx->state[7];

    for (int i = 0; i < 64; ++i) {
        vu_u32 S1 = rotr32(e, 6u) ^ rotr32(e, 11u) ^ rotr32(e, 25u);
        vu_u32 ch = (e & f) ^ ((~e) & g);
        vu_u32 t1 = h + S1 + ch + sha256_k[i] + w[i];
        vu_u32 S0 = rotr32(a, 2u) ^ rotr32(a, 13u) ^ rotr32(a, 22u);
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

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

static void sha256_update(sha256_ctx *ctx, const void *data, unsigned long len) {
    const vu_u8 *p = (const vu_u8 *)data;
    ctx->total_bytes += (vu_u64)len;

    if (ctx->block_len > 0u) {
        unsigned long take = 64u - ctx->block_len;
        if (len < take) {
            vu_memcpy(ctx->block + ctx->block_len, p, len);
            ctx->block_len += (vu_u32)len;
            return;
        }
        vu_memcpy(ctx->block + ctx->block_len, p, take);
        sha256_transform(ctx, ctx->block);
        p += take;
        len -= take;
        ctx->block_len = 0u;
    }

    while (len >= 64u) {
        sha256_transform(ctx, p);
        p += 64u;
        len -= 64u;
    }

    if (len > 0u) {
        vu_memcpy(ctx->block, p, len);
        ctx->block_len = (vu_u32)len;
    }
}

static void sha256_final(sha256_ctx *ctx, vu_u8 digest[32]) {
    vu_u64 bit_len = ctx->total_bytes << 3;
    vu_u32 idx = ctx->block_len;

    ctx->block[idx++] = 0x80u;
    if (idx > 56u) {
        while (idx < 64u) ctx->block[idx++] = 0u;
        sha256_transform(ctx, ctx->block);
        idx = 0u;
    }
    while (idx < 56u) ctx->block[idx++] = 0u;

    for (int i = 0; i < 8; ++i) {
        ctx->block[56 + i] = (vu_u8)(bit_len >> (56 - i * 8));
    }
    sha256_transform(ctx, ctx->block);

    for (int i = 0; i < 8; ++i) {
        vu_u32 v = ctx->state[i];
        digest[i * 4 + 0] = (vu_u8)(v >> 24);
        digest[i * 4 + 1] = (vu_u8)(v >> 16);
        digest[i * 4 + 2] = (vu_u8)(v >> 8);
        digest[i * 4 + 3] = (vu_u8)(v);
    }

    ctx->block_len = 0u;
}

/* -------------------------------------------------------------------------
 * FNV-1a 64-bit
 * ------------------------------------------------------------------------- */

static vu_u64 fnv1a64_update(vu_u64 h, const void *data, unsigned long len) {
    const vu_u8 *p = (const vu_u8 *)data;
    for (unsigned long i = 0; i < len; ++i) {
        h ^= (vu_u64)p[i];
        h *= FNV1A_64_PRIME;
    }
    return h;
}

/* -------------------------------------------------------------------------
 * Unified streaming multi-hash context
 * ------------------------------------------------------------------------- */

typedef struct {
    unsigned   mask;
    sha256_ctx sha;
    vu_u32     crc;
    vu_u64     fnv;
    vu_u64     bytes;
} hash_ctx;

static void hash_init(hash_ctx *ctx, unsigned mask) {
    ctx->mask = mask;
    ctx->bytes = 0;
    if (mask & ALG_SHA256) sha256_init(&ctx->sha);
    ctx->crc = 0u;
    ctx->fnv = FNV1A_64_OFFSET_BASIS;
}

static void hash_update(hash_ctx *ctx, const void *data, unsigned long len) {
    ctx->bytes += (vu_u64)len;
    if (ctx->mask & ALG_SHA256) sha256_update(&ctx->sha, data, len);
    if (ctx->mask & ALG_CRC32)  ctx->crc = vu_crc32_update(ctx->crc, data, len);
    if (ctx->mask & ALG_FNV64)  ctx->fnv = fnv1a64_update(ctx->fnv, data, len);
}

static void hash_print(hash_ctx *ctx, const char *label, int is_string) {
    if (ctx->mask == ALG_ALL) {
        if (is_string) {
            vu_putc('"');
            write_str(1, label);
            vibe_print("\" (");
        } else {
            write_str(1, label);
            vibe_print(" (");
        }
        vibe_print_uint((unsigned long)ctx->bytes);
        vibe_print(" bytes):\n");

        vu_u8 digest[32];
        char hex64[65];
        sha256_final(&ctx->sha, digest);
        format_hex_bytes(digest, 32u, hex64);
        vibe_print("  sha256: ");
        vibe_write(1, hex64, 64u);
        vu_putc('\n');

        char hex8[9];
        format_hex_u32(ctx->crc, hex8);
        vibe_print("  crc32:  ");
        vibe_write(1, hex8, 8u);
        vu_putc('\n');

        char hex16[17];
        format_hex_u64(ctx->fnv, hex16);
        vibe_print("  fnv64:  ");
        vibe_write(1, hex16, 16u);
        vu_putc('\n');
        return;
    }

    if (ctx->mask & ALG_SHA256) {
        vu_u8 digest[32];
        char hex64[65];
        sha256_final(&ctx->sha, digest);
        format_hex_bytes(digest, 32u, hex64);
        vibe_write(1, hex64, 64u);
    } else if (ctx->mask & ALG_CRC32) {
        char hex8[9];
        format_hex_u32(ctx->crc, hex8);
        vibe_write(1, hex8, 8u);
    } else if (ctx->mask & ALG_FNV64) {
        char hex16[17];
        format_hex_u64(ctx->fnv, hex16);
        vibe_write(1, hex16, 16u);
    }

    vibe_print("  ");
    if (is_string) {
        vu_putc('"');
        write_str(1, label);
        vu_putc('"');
    } else {
        write_str(1, label);
    }
    vu_putc('\n');
}

static void hash_string(const char *s, unsigned alg_mask) {
    hash_ctx ctx;
    hash_init(&ctx, alg_mask);
    hash_update(&ctx, s, vu_strlen(s));
    hash_print(&ctx, s, 1);
}

static int hash_file(const char *path, unsigned alg_mask) {
    long size = vibe_file_size(path);
    if (size < 0) {
        print_file_error(path, size);
        return 0;
    }
    if ((vu_u64)size > 0xffffffffULL) {
        print_file_error(path, -VIBE_EINVAL);
        return 0;
    }

    hash_ctx ctx;
    hash_init(&ctx, alg_mask);

    vu_u64 total = (vu_u64)size;
    vu_u64 off = 0;
    while (off < total) {
        vu_u64 rem = total - off;
        unsigned want = (rem > (vu_u64)sizeof(io_buf)) ? (unsigned)sizeof(io_buf) : (unsigned)rem;
        long got = vibe_pread_file(path, io_buf, want, (unsigned)off);
        if (got <= 0) {
            print_file_error(path, got < 0 ? got : -VIBE_EIO);
            return 0;
        }
        hash_update(&ctx, io_buf, (unsigned long)got);
        off += (vu_u64)got;
    }

    hash_print(&ctx, path, 0);
    return 1;
}

/* -------------------------------------------------------------------------
 * Self-test against official NIST & standard integrity test vectors
 * ------------------------------------------------------------------------- */

static int check_vector(const char *name, const char *got, const char *expected) {
    if (vu_strcmp(got, expected) == 0) {
        vibe_print("[PASS] ");
        write_str(1, name);
        vibe_print(" -> ");
        write_str(1, got);
        vu_putc('\n');
        return 1;
    }
    vibe_print("[FAIL] ");
    write_str(1, name);
    vibe_print("\n  expected: ");
    write_str(1, expected);
    vibe_print("\n  got:      ");
    write_str(1, got);
    vu_putc('\n');
    return 0;
}

static int run_self_test(void) {
    int passed = 0;
    int total = 0;
    sha256_ctx sha;
    vu_u8 digest[32];
    char hex64[65];
    char hex8[9];
    char hex16[17];

    /* 1. NIST FIPS 180-4 SHA-256("") */
    ++total;
    sha256_init(&sha);
    sha256_final(&sha, digest);
    format_hex_bytes(digest, 32u, hex64);
    passed += check_vector("SHA-256 \"\"", hex64,
        "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

    /* 2. NIST FIPS 180-4 SHA-256("abc") */
    ++total;
    sha256_init(&sha);
    sha256_update(&sha, "abc", 3u);
    sha256_final(&sha, digest);
    format_hex_bytes(digest, 32u, hex64);
    passed += check_vector("SHA-256 \"abc\"", hex64,
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    /* 3. NIST FIPS 180-4 SHA-256 56-byte multi-block boundary vector */
    static const char nist_56[] =
        "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    ++total;
    sha256_init(&sha);
    sha256_update(&sha, nist_56, 56u);
    sha256_final(&sha, digest);
    format_hex_bytes(digest, 32u, hex64);
    passed += check_vector("SHA-256 56-byte NIST vector", hex64,
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    /* 4. Streaming SHA-256 across irregular chunk sizes (1 + 7 + 13 + 35 = 56) */
    ++total;
    sha256_init(&sha);
    sha256_update(&sha, nist_56 + 0, 1u);
    sha256_update(&sha, nist_56 + 1, 7u);
    sha256_update(&sha, nist_56 + 8, 13u);
    sha256_update(&sha, nist_56 + 21, 35u);
    sha256_final(&sha, digest);
    format_hex_bytes(digest, 32u, hex64);
    passed += check_vector("SHA-256 streaming chunks", hex64,
        "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");

    /* 5. IEEE 802.3 CRC-32("123456789") standard check value */
    ++total;
    vu_u32 crc = vu_crc32_update(0u, "123456789", 9u);
    format_hex_u32(crc, hex8);
    passed += check_vector("CRC-32 \"123456789\"", hex8, "cbf43926");

    /* 6. IEEE 802.3 CRC-32("") */
    ++total;
    crc = vu_crc32_update(0u, "", 0u);
    format_hex_u32(crc, hex8);
    passed += check_vector("CRC-32 \"\"", hex8, "00000000");

    /* 7. Streaming CRC-32("1234" + "56789") */
    ++total;
    crc = vu_crc32_update(0u, "1234", 4u);
    crc = vu_crc32_update(crc, "56789", 5u);
    format_hex_u32(crc, hex8);
    passed += check_vector("CRC-32 streaming chunks", hex8, "cbf43926");

    /* 8. FNV-1a 64-bit("") */
    ++total;
    vu_u64 fnv = fnv1a64_update(FNV1A_64_OFFSET_BASIS, "", 0u);
    format_hex_u64(fnv, hex16);
    passed += check_vector("FNV-1a 64 \"\"", hex16, "cbf29ce484222325");

    /* 9. FNV-1a 64-bit("foobar") */
    ++total;
    fnv = fnv1a64_update(FNV1A_64_OFFSET_BASIS, "foobar", 6u);
    format_hex_u64(fnv, hex16);
    passed += check_vector("FNV-1a 64 \"foobar\"", hex16, "85944171f73967e8");

    if (passed == total) {
        vibe_print("hash: self-test passed (");
        vibe_print_uint((unsigned long)passed);
        vibe_print("/");
        vibe_print_uint((unsigned long)total);
        vibe_print(")\n");
        return 0;
    }

    vibe_print("hash: self-test FAILED (");
    vibe_print_uint((unsigned long)passed);
    vibe_print("/");
    vibe_print_uint((unsigned long)total);
    vibe_print(" passed)\n");
    return 1;
}

/* -------------------------------------------------------------------------
 * Entry point
 * ------------------------------------------------------------------------- */

int main(int argc, char **argv) {
    unsigned alg_mask = ALG_SHA256;
    int self_test = 0;
    int end_opts = 0;
    int input_count = 0;

    /* Pass 1: parse options and validate CLI arguments. */
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!end_opts && arg[0] == '-' && arg[1] != '\0') {
            if (vu_strcmp(arg, "--") == 0) {
                end_opts = 1;
            } else if (vu_strcmp(arg, "--sha256") == 0) {
                alg_mask = ALG_SHA256;
            } else if (vu_strcmp(arg, "--crc32") == 0) {
                alg_mask = ALG_CRC32;
            } else if (vu_strcmp(arg, "--fnv64") == 0) {
                alg_mask = ALG_FNV64;
            } else if (vu_strcmp(arg, "--all") == 0) {
                alg_mask = ALG_ALL;
            } else if (vu_strcmp(arg, "--self-test") == 0) {
                self_test = 1;
            } else if (vu_strcmp(arg, "-h") == 0 || vu_strcmp(arg, "--help") == 0) {
                print_usage(1);
                return 0;
            } else if (vu_strcmp(arg, "-s") == 0) {
                if (i + 1 >= argc) {
                    write_str(2, "hash: -s requires a string argument\n");
                    print_usage(2);
                    return 2;
                }
                ++i;
                ++input_count;
            } else {
                write_str(2, "hash: unknown option: ");
                write_str(2, arg);
                write_str(2, "\n");
                print_usage(2);
                return 2;
            }
        } else {
            ++input_count;
        }
    }

    if (self_test) {
        return run_self_test();
    }

    if (input_count == 0) {
        print_usage(2);
        return 2;
    }

    /* Pass 2: hash every -s STRING and FILE operand in order. */
    int status = 0;
    end_opts = 0;
    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!end_opts && arg[0] == '-' && arg[1] != '\0') {
            if (vu_strcmp(arg, "--") == 0) {
                end_opts = 1;
            } else if (vu_strcmp(arg, "-s") == 0) {
                ++i;
                hash_string(argv[i], alg_mask);
            }
            continue;
        }
        if (!hash_file(arg, alg_mask)) {
            status = 1;
        }
    }

    return status;
}
