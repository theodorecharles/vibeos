/* Native Git version control system for VibeOS (/bin/git).
 *
 * Freestanding x86-64 ELF64 implementation featuring:
 *  - Authentic RFC 3174 / FIPS 180-4 SHA-1 object hashing matching standard Git
 *    blobs ("blob <len>\0<data>"), trees, and commits bit-for-bit.
 *  - VibeFS-safe single-file binary pack format ("VGIT0001" + IEEE CRC-32)
 *    with automatic monotonic revision slots (/home/user/.vgit, .vgit.1 .. .31,
 *    or /home/user/<name>.vgit* via -C <name>).
 *  - Subcommands: init, hash-object, add, status, commit, log, diff, show,
 *    branch, checkout, tag, ls-files, help, --version, --self-test.
 */
#include "vibe_util.h"

/* -------------------------------------------------------------------------
 * Constants & Limits
 * ------------------------------------------------------------------------- */

#define VGIT_MAGIC_LEN        8u
#define VGIT_HDR_SIZE         24u
#define VGIT_MAX_REVS         32u
#define VGIT_FS_NAME_MAX      27u

#define MAX_BLOBS             128u
#define BLOB_POOL_CAP         65536u
#define MAX_COMMITS           64u
#define MAX_TOTAL_CFILES      512u
#define MAX_INDEX             64u
#define MAX_BRANCHES          32u
#define MAX_TAGS              32u

#define PATH_LEN_MAX          128u
#define NAME_LEN_MAX          48u
#define MSG_LEN_MAX           256u

#define DIFF_CONTEXT          3u
#define DIFF_MAX_LINES        2048u
#define DIFF_MAX_OPS          4096u
#define DIFF_DP_CELLS         65536u
#define DIFF_RESYNC_WINDOW    32u

#define DEFAULT_AUTHOR        "VibeOS User <user@vibeos>"
#define GIT_VERSION_STR       "git version 2.45.0 (VibeOS native x86-64)\n"

static const char VGIT_MAGIC[VGIT_MAGIC_LEN] = {
    'V', 'G', 'I', 'T', '0', '0', '0', '1'
};

/* -------------------------------------------------------------------------
 * Output Buffering & Capture (supports both live fd output & --self-test)
 * ------------------------------------------------------------------------- */

typedef struct {
    char          buf[4096];
    unsigned int  len;
    unsigned int  fd;
    char         *cap_buf;
    unsigned int  cap_size;
    unsigned int  cap_len;
} OutBuf;

static OutBuf g_out;

static void out_init(unsigned int fd) {
    g_out.len = 0u;
    g_out.fd = fd;
    g_out.cap_buf = (char *)0;
    g_out.cap_size = 0u;
    g_out.cap_len = 0u;
}

static void out_flush(void) {
    if (g_out.cap_buf) {
        g_out.len = 0u;
        return;
    }
    unsigned int off = 0u;
    while (off < g_out.len) {
        unsigned int chunk = g_out.len - off;
        if (chunk > VIBE_IO_MAX) chunk = VIBE_IO_MAX;
        long wrote = vibe_write(g_out.fd, g_out.buf + off, chunk);
        if (wrote <= 0) break;
        off += (unsigned int)wrote;
    }
    g_out.len = 0u;
}

static void out_capture_begin(char *dst, unsigned int cap) {
    out_flush();
    g_out.cap_buf = dst;
    g_out.cap_size = cap;
    g_out.cap_len = 0u;
    if (cap > 0u) dst[0] = '\0';
}

static unsigned int out_capture_end(void) {
    unsigned int n = g_out.cap_len;
    if (g_out.cap_buf && g_out.cap_size > 0u) {
        if (n >= g_out.cap_size) n = g_out.cap_size - 1u;
        g_out.cap_buf[n] = '\0';
    }
    g_out.cap_buf = (char *)0;
    g_out.cap_size = 0u;
    g_out.cap_len = 0u;
    return n;
}

static void out_write(const char *s, unsigned long n) {
    if (g_out.cap_buf) {
        for (unsigned long i = 0; i < n; ++i) {
            if (g_out.cap_len + 1u < g_out.cap_size) {
                g_out.cap_buf[g_out.cap_len++] = s[i];
            }
        }
        return;
    }
    unsigned long off = 0u;
    while (off < n) {
        if (g_out.len >= sizeof(g_out.buf)) out_flush();
        unsigned long avail = (unsigned long)sizeof(g_out.buf) - g_out.len;
        unsigned long take = n - off;
        if (take > avail) take = avail;
        vu_memcpy(g_out.buf + g_out.len, s + off, take);
        g_out.len += (unsigned int)take;
        off += take;
    }
}

static void out_putc(char c) {
    out_write(&c, 1u);
}

static void out_puts(const char *s) {
    out_write(s, vu_strlen(s));
}

static void out_put_u32(vu_u32 v) {
    char tmp[16];
    unsigned int n = 0u;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u);
    while (n > 0u) out_putc(tmp[--n]);
}

static void out_put_u32_padded(vu_u32 v, unsigned int width) {
    char tmp[16];
    unsigned int n = 0u;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u);
    for (unsigned int i = n; i < width; ++i) out_putc(' ');
    while (n > 0u) out_putc(tmp[--n]);
}

static void err_puts(const char *s) {
    unsigned long n = vu_strlen(s);
    unsigned long off = 0u;
    while (off < n) {
        unsigned int chunk = (n - off > VIBE_IO_MAX) ? VIBE_IO_MAX : (unsigned int)(n - off);
        vibe_write(2u, s + off, chunk);
        off += chunk;
    }
}

static const char *vibe_err_str(long err) {
    long code = err < 0 ? -err : err;
    switch (code) {
    case VIBE_ENOENT:       return "no such file";
    case VIBE_EIO:          return "I/O error";
    case VIBE_EBADF:        return "bad descriptor";
    case VIBE_ENOMEM:       return "out of memory";
    case VIBE_EACCES:       return "permission denied (must be under /home/user)";
    case VIBE_EFAULT:       return "invalid address";
    case VIBE_EEXIST:       return "file already exists";
    case VIBE_EISDIR:       return "is a directory";
    case VIBE_EINVAL:       return "invalid argument";
    case VIBE_ENOSPC:       return "no space left";
    case VIBE_ENAMETOOLONG: return "name too long";
    case VIBE_ENOSYS:       return "unsupported syscall";
    default:                return "I/O error";
    }
}

/* -------------------------------------------------------------------------
 * Little-Endian Serialization & String Utilities
 * ------------------------------------------------------------------------- */

static void put_u16(vu_u8 *p, vu_u16 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
}

static void put_u32(vu_u8 *p, vu_u32 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
    p[2] = (vu_u8)((v >> 16) & 0xffu);
    p[3] = (vu_u8)((v >> 24) & 0xffu);
}

static vu_u16 get_u16(const vu_u8 *p) {
    return (vu_u16)((vu_u16)p[0] | ((vu_u16)p[1] << 8));
}

static vu_u32 get_u32(const vu_u8 *p) {
    return (vu_u32)p[0]
         | ((vu_u32)p[1] << 8)
         | ((vu_u32)p[2] << 16)
         | ((vu_u32)p[3] << 24);
}

static unsigned int str_copy(char *dst, unsigned int cap, const char *src) {
    if (cap == 0u) return 0u;
    unsigned int i = 0u;
    while (src && src[i] && i + 1u < cap) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
    return i;
}

static unsigned int str_append(char *dst, unsigned int cap, const char *src) {
    unsigned int len = (unsigned int)vu_strlen(dst);
    unsigned int i = 0u;
    while (src && src[i] && len + 1u < cap) {
        dst[len++] = src[i++];
    }
    if (cap > 0u) dst[len] = '\0';
    return len;
}

static unsigned int str_append_u32(char *dst, unsigned int cap, vu_u32 v) {
    char tmp[16];
    unsigned int n = 0u;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u);
    unsigned int len = (unsigned int)vu_strlen(dst);
    while (n > 0u && len + 1u < cap) {
        dst[len++] = tmp[--n];
    }
    if (cap > 0u) dst[len] = '\0';
    return len;
}

static int str_ends_with(const char *s, const char *suffix) {
    unsigned long sl = vu_strlen(s);
    unsigned long fl = vu_strlen(suffix);
    if (fl > sl) return 0;
    return vu_memcmp(s + (sl - fl), suffix, fl) == 0;
}

static int str_contains(const char *haystack, const char *needle) {
    unsigned long hl = vu_strlen(haystack);
    unsigned long nl = vu_strlen(needle);
    if (nl == 0u) return 1;
    if (nl > hl) return 0;
    for (unsigned long i = 0; i <= hl - nl; ++i) {
        if (vu_memcmp(haystack + i, needle, nl) == 0) return 1;
    }
    return 0;
}

static const char *path_basename(const char *path) {
    const char *base = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    return base;
}

static const char *strip_leading_slash(const char *p) {
    while (*p == '/') ++p;
    return p;
}

static int parse_u32_decimal(const char *s, vu_u32 *out) {
    if (!s || !*s) return 0;
    vu_u32 val = 0u;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        vu_u32 d = (vu_u32)(*s - '0');
        if (val > (0xffffffffu - d) / 10u) return 0;
        val = val * 10u + d;
        ++s;
    }
    *out = val;
    return 1;
}

/* -------------------------------------------------------------------------
 * Authentic RFC 3174 / FIPS 180-4 SHA-1 & Git Object Hashing
 * ------------------------------------------------------------------------- */

typedef struct {
    vu_u32 state[5];
    vu_u64 total_bytes;
    vu_u8  block[64];
    vu_u32 block_len;
} Sha1Ctx;

static inline vu_u32 rotl32(vu_u32 x, unsigned int n) {
    return (x << n) | (x >> (32u - n));
}

static void sha1_init(Sha1Ctx *ctx) {
    ctx->state[0] = 0x67452301u;
    ctx->state[1] = 0xefcdab89u;
    ctx->state[2] = 0x98badcfeu;
    ctx->state[3] = 0x10325476u;
    ctx->state[4] = 0xc3d2e1f0u;
    ctx->total_bytes = 0u;
    ctx->block_len = 0u;
}

static void sha1_transform(Sha1Ctx *ctx, const vu_u8 block[64]) {
    vu_u32 w[80];
    for (unsigned int i = 0u; i < 16u; ++i) {
        w[i] = ((vu_u32)block[i * 4u + 0u] << 24)
             | ((vu_u32)block[i * 4u + 1u] << 16)
             | ((vu_u32)block[i * 4u + 2u] << 8)
             | ((vu_u32)block[i * 4u + 3u]);
    }
    for (unsigned int i = 16u; i < 80u; ++i) {
        w[i] = rotl32(w[i - 3u] ^ w[i - 8u] ^ w[i - 14u] ^ w[i - 16u], 1u);
    }

    vu_u32 a = ctx->state[0];
    vu_u32 b = ctx->state[1];
    vu_u32 c = ctx->state[2];
    vu_u32 d = ctx->state[3];
    vu_u32 e = ctx->state[4];

    for (unsigned int i = 0u; i < 80u; ++i) {
        vu_u32 f, k;
        if (i < 20u) {
            f = (b & c) | ((~b) & d);
            k = 0x5a827999u;
        } else if (i < 40u) {
            f = b ^ c ^ d;
            k = 0x6ed9eba1u;
        } else if (i < 60u) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8f1bbcdcu;
        } else {
            f = b ^ c ^ d;
            k = 0xca62c1d6u;
        }
        vu_u32 temp = rotl32(a, 5u) + f + e + k + w[i];
        e = d;
        d = c;
        c = rotl32(b, 30u);
        b = a;
        a = temp;
    }

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
}

static void sha1_update(Sha1Ctx *ctx, const void *data, unsigned long len) {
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
        sha1_transform(ctx, ctx->block);
        p += take;
        len -= take;
        ctx->block_len = 0u;
    }

    while (len >= 64u) {
        sha1_transform(ctx, p);
        p += 64u;
        len -= 64u;
    }

    if (len > 0u) {
        vu_memcpy(ctx->block, p, len);
        ctx->block_len = (vu_u32)len;
    }
}

static void sha1_final(Sha1Ctx *ctx, vu_u8 digest[20]) {
    vu_u64 bit_len = ctx->total_bytes << 3;
    vu_u32 idx = ctx->block_len;

    ctx->block[idx++] = 0x80u;
    if (idx > 56u) {
        while (idx < 64u) ctx->block[idx++] = 0u;
        sha1_transform(ctx, ctx->block);
        idx = 0u;
    }
    while (idx < 56u) ctx->block[idx++] = 0u;

    for (unsigned int i = 0u; i < 8u; ++i) {
        ctx->block[56u + i] = (vu_u8)(bit_len >> (56u - i * 8u));
    }
    sha1_transform(ctx, ctx->block);

    for (unsigned int i = 0u; i < 5u; ++i) {
        vu_u32 v = ctx->state[i];
        digest[i * 4u + 0u] = (vu_u8)(v >> 24);
        digest[i * 4u + 1u] = (vu_u8)(v >> 16);
        digest[i * 4u + 2u] = (vu_u8)(v >> 8);
        digest[i * 4u + 3u] = (vu_u8)(v);
    }
    ctx->block_len = 0u;
}

static void sha1_to_hex(const vu_u8 sha1[20], char out[41]) {
    static const char hex[] = "0123456789abcdef";
    for (unsigned int i = 0u; i < 20u; ++i) {
        out[i * 2u]      = hex[sha1[i] >> 4];
        out[i * 2u + 1u] = hex[sha1[i] & 0x0fu];
    }
    out[40] = '\0';
}

static void sha1_to_short7(const vu_u8 sha1[20], char out[8]) {
    char full[41];
    sha1_to_hex(sha1, full);
    vu_memcpy(out, full, 7u);
    out[7] = '\0';
}

static int sha1_eq(const vu_u8 a[20], const vu_u8 b[20]) {
    return vu_memcmp(a, b, 20u) == 0;
}

static int sha1_prefix_match(const vu_u8 sha1[20], const char *prefix, unsigned long plen) {
    if (plen < 4u || plen > 40u) return 0;
    char hex[41];
    sha1_to_hex(sha1, hex);
    for (unsigned long i = 0u; i < plen; ++i) {
        char c = vu_tolower(prefix[i]);
        if (c != hex[i]) return 0;
    }
    return 1;
}

static int is_hex_string(const char *s, unsigned long len) {
    if (len == 0u) return 0;
    for (unsigned long i = 0u; i < len; ++i) {
        char c = s[i];
        int ok = (c >= '0' && c <= '9')
              || (c >= 'a' && c <= 'f')
              || (c >= 'A' && c <= 'F');
        if (!ok) return 0;
    }
    return 1;
}

/* Feed standard Git object header "<type> <len>\0" into SHA-1 context. */
static void git_sha1_begin_object(Sha1Ctx *ctx, const char *type, vu_u64 payload_len) {
    char hdr[64];
    unsigned int pos = 0u;
    unsigned long tlen = vu_strlen(type);
    for (unsigned long i = 0u; i < tlen && pos + 2u < sizeof(hdr); ++i) {
        hdr[pos++] = type[i];
    }
    hdr[pos++] = ' ';
    char digits[24];
    unsigned int nd = 0u;
    vu_u64 v = payload_len;
    do {
        digits[nd++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v != 0u);
    while (nd > 0u && pos + 1u < sizeof(hdr)) {
        hdr[pos++] = digits[--nd];
    }
    hdr[pos++] = '\0';
    sha1_init(ctx);
    sha1_update(ctx, hdr, pos);
}

static void git_hash_object_buf(const char *type, const void *data, unsigned long len, vu_u8 out[20]) {
    Sha1Ctx ctx;
    git_sha1_begin_object(&ctx, type, (vu_u64)len);
    if (len > 0u) sha1_update(&ctx, data, len);
    sha1_final(&ctx, out);
}

/* -------------------------------------------------------------------------
 * Repository Data Model & Static Buffers
 * ------------------------------------------------------------------------- */

typedef struct {
    vu_u8  sha1[20];
    vu_u32 offset;
    vu_u32 size;
} BlobEntry;

typedef struct {
    char  path[PATH_LEN_MAX];
    vu_u8 sha1[20];
} FileRef;

typedef struct {
    vu_u8  sha1[20];
    vu_u8  tree_sha1[20];
    vu_u8  has_parent;
    vu_u8  parent[20];
    vu_u32 timestamp_ms;
    char   author[NAME_LEN_MAX];
    char   msg[MSG_LEN_MAX];
    vu_u16 first_file;
    vu_u16 file_count;
} Commit;

typedef struct {
    char  name[NAME_LEN_MAX];
    vu_u8 has_commit;
    vu_u8 commit[20];
} Branch;

typedef struct {
    char  name[NAME_LEN_MAX];
    vu_u8 commit[20];
} Tag;

typedef struct {
    vu_u32    revision;
    vu_u8     head_detached;
    char      head_branch[NAME_LEN_MAX];
    vu_u8     head_commit[20];

    vu_u16    num_blobs;
    vu_u32    blob_pool_used;
    BlobEntry blobs[MAX_BLOBS];
    vu_u8     blob_pool[BLOB_POOL_CAP];

    vu_u16    num_commits;
    vu_u16    num_cfiles;
    Commit    commits[MAX_COMMITS];
    FileRef   cfiles[MAX_TOTAL_CFILES];

    vu_u16    num_branches;
    Branch    branches[MAX_BRANCHES];

    vu_u16    num_tags;
    Tag       tags[MAX_TAGS];

    vu_u16    num_index;
    FileRef   index[MAX_INDEX];
} Repo;

static Repo  g_repo;
static vu_u8 g_io_buf[VIBE_IO_MAX];
static vu_u8 g_pack_buf[VIBE_IO_MAX];

static void repo_clear(Repo *r) {
    vu_memset(r, 0, sizeof(*r));
}

static void repo_init_empty(Repo *r) {
    repo_clear(r);
    r->revision = 0u;
    r->head_detached = 0u;
    str_copy(r->head_branch, sizeof(r->head_branch), "main");
    r->num_branches = 1u;
    str_copy(r->branches[0].name, sizeof(r->branches[0].name), "main");
    r->branches[0].has_commit = 0u;
}

static int repo_find_blob(const Repo *r, const vu_u8 sha1[20]) {
    for (unsigned int i = 0u; i < r->num_blobs; ++i) {
        if (sha1_eq(r->blobs[i].sha1, sha1)) return (int)i;
    }
    return -1;
}

static int repo_put_blob(Repo *r, const vu_u8 *data, vu_u32 len, vu_u8 sha1_out[20]) {
    vu_u8 h[20];
    git_hash_object_buf("blob", data, len, h);
    if (sha1_out) vu_memcpy(sha1_out, h, 20u);

    int existing = repo_find_blob(r, h);
    if (existing >= 0) return existing;

    if (r->num_blobs >= MAX_BLOBS) return -1;
    if (len > BLOB_POOL_CAP || r->blob_pool_used > BLOB_POOL_CAP - len) return -1;

    unsigned int idx = r->num_blobs++;
    vu_memcpy(r->blobs[idx].sha1, h, 20u);
    r->blobs[idx].offset = r->blob_pool_used;
    r->blobs[idx].size = len;
    if (len > 0u) {
        vu_memcpy(r->blob_pool + r->blob_pool_used, data, len);
        r->blob_pool_used += len;
    }
    return (int)idx;
}

static int repo_find_commit(const Repo *r, const vu_u8 sha1[20]) {
    for (unsigned int i = 0u; i < r->num_commits; ++i) {
        if (sha1_eq(r->commits[i].sha1, sha1)) return (int)i;
    }
    return -1;
}

static int repo_find_branch(const Repo *r, const char *name) {
    for (unsigned int i = 0u; i < r->num_branches; ++i) {
        if (vu_strcmp(r->branches[i].name, name) == 0) return (int)i;
    }
    return -1;
}

static int repo_find_tag(const Repo *r, const char *name) {
    for (unsigned int i = 0u; i < r->num_tags; ++i) {
        if (vu_strcmp(r->tags[i].name, name) == 0) return (int)i;
    }
    return -1;
}

/* Returns commit index of HEAD, or -1 if HEAD points to an unborn branch. */
static int repo_head_commit_idx(const Repo *r) {
    if (r->head_detached) {
        return repo_find_commit(r, r->head_commit);
    }
    int bi = repo_find_branch(r, r->head_branch);
    if (bi < 0 || !r->branches[bi].has_commit) return -1;
    return repo_find_commit(r, r->branches[bi].commit);
}

static int repo_index_find(const Repo *r, const char *path) {
    for (unsigned int i = 0u; i < r->num_index; ++i) {
        if (vu_strcmp(r->index[i].path, path) == 0) return (int)i;
    }
    return -1;
}

static int repo_index_set(Repo *r, const char *path, const vu_u8 sha1[20]) {
    int existing = repo_index_find(r, path);
    if (existing >= 0) {
        vu_memcpy(r->index[existing].sha1, sha1, 20u);
        return 1;
    }
    if (r->num_index >= MAX_INDEX) return 0;
    if (vu_strlen(path) == 0u || vu_strlen(path) >= PATH_LEN_MAX) return 0;

    /* Insert in sorted lexicographical order by path. */
    unsigned int pos = 0u;
    while (pos < r->num_index && vu_strcmp(r->index[pos].path, path) < 0) {
        ++pos;
    }
    for (unsigned int i = r->num_index; i > pos; --i) {
        vu_memcpy(&r->index[i], &r->index[i - 1u], sizeof(FileRef));
    }
    str_copy(r->index[pos].path, sizeof(r->index[pos].path), path);
    vu_memcpy(r->index[pos].sha1, sha1, 20u);
    r->num_index++;
    return 1;
}

static void repo_sync_index_to_commit(Repo *r, int commit_idx) {
    r->num_index = 0u;
    if (commit_idx < 0 || (unsigned int)commit_idx >= r->num_commits) return;
    const Commit *c = &r->commits[commit_idx];
    for (unsigned int i = 0u; i < c->file_count && i < MAX_INDEX; ++i) {
        unsigned int fi = (unsigned int)c->first_file + i;
        if (fi >= r->num_cfiles) break;
        vu_memcpy(&r->index[r->num_index], &r->cfiles[fi], sizeof(FileRef));
        r->num_index++;
    }
}

static int commit_find_file(const Repo *r, const Commit *c, const char *path) {
    for (unsigned int i = 0u; i < c->file_count; ++i) {
        unsigned int fi = (unsigned int)c->first_file + i;
        if (fi >= r->num_cfiles) break;
        if (vu_strcmp(r->cfiles[fi].path, path) == 0) return (int)fi;
    }
    return -1;
}

/* Compute authentic Git tree object SHA-1 over sorted FileRef entries:
 * payload = concat("100644 <path>\0<20-byte-sha1>"). */
static void compute_tree_sha1(const FileRef *files, unsigned int count, vu_u8 out[20]) {
    vu_u64 payload_len = 0u;
    for (unsigned int i = 0u; i < count; ++i) {
        /* "100644 " (7) + path + NUL (1) + sha1 (20) */
        payload_len += 7u + (vu_u64)vu_strlen(files[i].path) + 1u + 20u;
    }
    Sha1Ctx ctx;
    git_sha1_begin_object(&ctx, "tree", payload_len);
    for (unsigned int i = 0u; i < count; ++i) {
        unsigned long plen = vu_strlen(files[i].path);
        sha1_update(&ctx, "100644 ", 7u);
        sha1_update(&ctx, files[i].path, plen + 1u);
        sha1_update(&ctx, files[i].sha1, 20u);
    }
    sha1_final(&ctx, out);
}

/* Check whether index differs from given commit (or is non-empty when commit_idx < 0). */
static int repo_has_staged_changes(const Repo *r, int head_idx) {
    if (head_idx < 0) return r->num_index > 0u;
    const Commit *c = &r->commits[head_idx];
    if (c->file_count != r->num_index) return 1;
    for (unsigned int i = 0u; i < r->num_index; ++i) {
        unsigned int fi = (unsigned int)c->first_file + i;
        if (fi >= r->num_cfiles) return 1;
        if (vu_strcmp(r->index[i].path, r->cfiles[fi].path) != 0) return 1;
        if (!sha1_eq(r->index[i].sha1, r->cfiles[fi].sha1)) return 1;
    }
    return 0;
}

static int valid_ref_name(const char *name) {
    unsigned long len = vu_strlen(name);
    if (len == 0u || len >= NAME_LEN_MAX) return 0;
    if (vu_strcmp(name, "HEAD") == 0) return 0;
    if (name[0] == '-' || name[0] == '.' || name[len - 1u] == '.') return 0;
    for (unsigned long i = 0u; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        if (c <= 32u || c >= 127u) return 0;
        if (c == '~' || c == '^' || c == ':' || c == '?' || c == '*' || c == '[' || c == '\\') return 0;
        if (i + 1u < len && name[i] == '.' && name[i + 1u] == '.') return 0;
    }
    return 1;
}

/* Create commit object from current index & HEAD, updating active branch/HEAD.
 * Returns commit index >= 0 on success, or negative error indicator:
 *   -1 = capacity exceeded, -2 = nothing to commit. */
static int repo_create_commit(Repo *r, const char *author, const char *msg, int allow_empty) {
    int head_idx = repo_head_commit_idx(r);
    if (!allow_empty && !repo_has_staged_changes(r, head_idx)) {
        return -2;
    }
    if (r->num_commits >= MAX_COMMITS) return -1;
    if ((unsigned int)r->num_cfiles + (unsigned int)r->num_index > MAX_TOTAL_CFILES) return -1;

    vu_u8 tree_sha1[20];
    compute_tree_sha1(r->index, r->num_index, tree_sha1);

    char tree_hex[41];
    sha1_to_hex(tree_sha1, tree_hex);

    /* Build authentic Git commit payload:
     *   tree <sha1>\n
     *   [parent <sha1>\n]
     *   author <name>\n
     *   \n
     *   <msg>\n
     */
    char payload[512];
    payload[0] = '\0';
    str_append(payload, sizeof(payload), "tree ");
    str_append(payload, sizeof(payload), tree_hex);
    str_append(payload, sizeof(payload), "\n");
    if (head_idx >= 0) {
        char parent_hex[41];
        sha1_to_hex(r->commits[head_idx].sha1, parent_hex);
        str_append(payload, sizeof(payload), "parent ");
        str_append(payload, sizeof(payload), parent_hex);
        str_append(payload, sizeof(payload), "\n");
    }
    str_append(payload, sizeof(payload), "author ");
    str_append(payload, sizeof(payload), author);
    str_append(payload, sizeof(payload), "\n\n");
    str_append(payload, sizeof(payload), msg);
    unsigned long plen = vu_strlen(payload);
    if (plen == 0u || payload[plen - 1u] != '\n') {
        str_append(payload, sizeof(payload), "\n");
        plen = vu_strlen(payload);
    }

    vu_u8 commit_sha1[20];
    git_hash_object_buf("commit", payload, plen, commit_sha1);

    unsigned int cidx = r->num_commits++;
    Commit *c = &r->commits[cidx];
    vu_memset(c, 0, sizeof(*c));
    vu_memcpy(c->sha1, commit_sha1, 20u);
    vu_memcpy(c->tree_sha1, tree_sha1, 20u);
    if (head_idx >= 0) {
        c->has_parent = 1u;
        vu_memcpy(c->parent, r->commits[head_idx].sha1, 20u);
    } else {
        c->has_parent = 0u;
    }
    long clk = vibe_clock_ms();
    c->timestamp_ms = clk > 0 ? (vu_u32)clk : 0u;
    str_copy(c->author, sizeof(c->author), author);
    str_copy(c->msg, sizeof(c->msg), msg);
    c->first_file = r->num_cfiles;
    c->file_count = r->num_index;
    for (unsigned int i = 0u; i < r->num_index; ++i) {
        vu_memcpy(&r->cfiles[r->num_cfiles++], &r->index[i], sizeof(FileRef));
    }

    /* Advance HEAD / active branch ref. */
    if (r->head_detached) {
        vu_memcpy(r->head_commit, commit_sha1, 20u);
    } else {
        int bi = repo_find_branch(r, r->head_branch);
        if (bi < 0 && r->num_branches < MAX_BRANCHES) {
            bi = (int)r->num_branches++;
            str_copy(r->branches[bi].name, sizeof(r->branches[bi].name), r->head_branch);
        }
        if (bi >= 0) {
            r->branches[bi].has_commit = 1u;
            vu_memcpy(r->branches[bi].commit, commit_sha1, 20u);
        }
    }
    return (int)cidx;
}

/* Resolve revision specifiers:
 *   HEAD, <branch>, <tag>, <sha1-prefix>=4..40, plus suffixes ^ and ~N.
 * Returns commit index >= 0, -1 not found, -2 ambiguous hash prefix. */
static int repo_resolve_rev(const Repo *r, const char *spec) {
    if (!spec || !*spec) return -1;

    /* Split base ref and optional trailing ^ / ~N parent-walk operators. */
    char base[64];
    unsigned int blen = 0u;
    const char *p = spec;
    while (*p && *p != '^' && *p != '~' && blen + 1u < sizeof(base)) {
        base[blen++] = *p++;
    }
    base[blen] = '\0';
    if (blen == 0u) return -1;

    int cidx = -1;
    if (vu_strcmp(base, "HEAD") == 0) {
        cidx = repo_head_commit_idx(r);
    } else {
        int bi = repo_find_branch(r, base);
        if (bi >= 0 && r->branches[bi].has_commit) {
            cidx = repo_find_commit(r, r->branches[bi].commit);
        }
        if (cidx < 0) {
            int ti = repo_find_tag(r, base);
            if (ti >= 0) {
                cidx = repo_find_commit(r, r->tags[ti].commit);
            }
        }
        if (cidx < 0 && blen >= 4u && blen <= 40u && is_hex_string(base, blen)) {
            int match = -1;
            int count = 0;
            for (unsigned int i = 0u; i < r->num_commits; ++i) {
                if (sha1_prefix_match(r->commits[i].sha1, base, blen)) {
                    match = (int)i;
                    ++count;
                }
            }
            if (count == 1) cidx = match;
            else if (count > 1) return -2;
        }
    }

    if (cidx < 0) return -1;

    /* Apply ^ and ~N parent traversals. */
    while (*p) {
        vu_u32 steps = 0u;
        if (*p == '^') {
            ++p;
            steps = 1u;
        } else if (*p == '~') {
            ++p;
            if (*p >= '0' && *p <= '9') {
                while (*p >= '0' && *p <= '9') {
                    steps = steps * 10u + (vu_u32)(*p - '0');
                    ++p;
                }
            } else {
                steps = 1u;
            }
        } else {
            return -1;
        }
        for (vu_u32 s = 0u; s < steps; ++s) {
            const Commit *c = &r->commits[cidx];
            if (!c->has_parent) return -1;
            cidx = repo_find_commit(r, c->parent);
            if (cidx < 0) return -1;
        }
    }

    return cidx;
}

/* -------------------------------------------------------------------------
 * Binary Pack Serialization ("VGIT0001" + IEEE CRC-32) & Revision Storage
 * ------------------------------------------------------------------------- */

typedef struct {
    vu_u8       *buf;
    unsigned int cap;
    unsigned int pos;
    int          err;
} PackWriter;

static void pw_init(PackWriter *w, vu_u8 *buf, unsigned int cap) {
    w->buf = buf;
    w->cap = cap;
    w->pos = 0u;
    w->err = 0;
}

static void pw_bytes(PackWriter *w, const void *src, unsigned int n) {
    if (w->err || n > w->cap - w->pos) {
        w->err = 1;
        return;
    }
    if (n > 0u) vu_memcpy(w->buf + w->pos, src, n);
    w->pos += n;
}

static void pw_u8(PackWriter *w, vu_u8 v) {
    pw_bytes(w, &v, 1u);
}

static void pw_u16(PackWriter *w, vu_u16 v) {
    vu_u8 tmp[2];
    put_u16(tmp, v);
    pw_bytes(w, tmp, 2u);
}

static void pw_u32(PackWriter *w, vu_u32 v) {
    vu_u8 tmp[4];
    put_u32(tmp, v);
    pw_bytes(w, tmp, 4u);
}

static void pw_str8(PackWriter *w, const char *s) {
    unsigned long n = vu_strlen(s);
    if (n > 255u) { w->err = 1; return; }
    pw_u8(w, (vu_u8)n);
    pw_bytes(w, s, (unsigned int)n);
}

static void pw_str16(PackWriter *w, const char *s) {
    unsigned long n = vu_strlen(s);
    if (n > 65535u) { w->err = 1; return; }
    pw_u16(w, (vu_u16)n);
    pw_bytes(w, s, (unsigned int)n);
}

typedef struct {
    const vu_u8 *buf;
    unsigned int len;
    unsigned int pos;
    int          err;
} PackReader;

static void pr_init(PackReader *pr, const vu_u8 *buf, unsigned int len) {
    pr->buf = buf;
    pr->len = len;
    pr->pos = 0u;
    pr->err = 0;
}

static void pr_bytes(PackReader *pr, void *dst, unsigned int n) {
    if (pr->err || n > pr->len - pr->pos) {
        pr->err = 1;
        return;
    }
    if (n > 0u) vu_memcpy(dst, pr->buf + pr->pos, n);
    pr->pos += n;
}

static vu_u8 pr_u8(PackReader *pr) {
    vu_u8 v = 0u;
    pr_bytes(pr, &v, 1u);
    return v;
}

static vu_u16 pr_u16(PackReader *pr) {
    vu_u8 tmp[2] = {0u, 0u};
    pr_bytes(pr, tmp, 2u);
    return get_u16(tmp);
}

static vu_u32 pr_u32(PackReader *pr) {
    vu_u8 tmp[4] = {0u, 0u, 0u, 0u};
    pr_bytes(pr, tmp, 4u);
    return get_u32(tmp);
}

static void pr_str8(PackReader *pr, char *dst, unsigned int cap) {
    vu_u8 n = pr_u8(pr);
    if (pr->err || (unsigned int)n >= cap) {
        pr->err = 1;
        return;
    }
    pr_bytes(pr, dst, n);
    dst[n] = '\0';
}

static void pr_str16(PackReader *pr, char *dst, unsigned int cap) {
    vu_u16 n = pr_u16(pr);
    if (pr->err || (unsigned int)n >= cap) {
        pr->err = 1;
        return;
    }
    pr_bytes(pr, dst, n);
    dst[n] = '\0';
}

static int repo_pack_serialize(const Repo *r, vu_u8 *out_buf, unsigned int cap, unsigned int *out_len) {
    if (cap < VGIT_HDR_SIZE) return 0;

    PackWriter w;
    pw_init(&w, out_buf + VGIT_HDR_SIZE, cap - VGIT_HDR_SIZE);

    /* HEAD state */
    pw_u8(&w, r->head_detached ? 1u : 0u);
    if (r->head_detached) {
        pw_u8(&w, 20u);
        pw_bytes(&w, r->head_commit, 20u);
    } else {
        pw_str8(&w, r->head_branch);
    }

    /* Table counts */
    pw_u16(&w, r->num_blobs);
    pw_u16(&w, r->num_commits);
    pw_u16(&w, r->num_branches);
    pw_u16(&w, r->num_tags);
    pw_u16(&w, r->num_index);

    /* Blobs */
    for (unsigned int i = 0u; i < r->num_blobs; ++i) {
        const BlobEntry *b = &r->blobs[i];
        pw_bytes(&w, b->sha1, 20u);
        pw_u32(&w, b->size);
        pw_bytes(&w, r->blob_pool + b->offset, b->size);
    }

    /* Commits */
    for (unsigned int i = 0u; i < r->num_commits; ++i) {
        const Commit *c = &r->commits[i];
        pw_bytes(&w, c->sha1, 20u);
        pw_bytes(&w, c->tree_sha1, 20u);
        pw_u8(&w, c->has_parent ? 1u : 0u);
        pw_bytes(&w, c->parent, 20u);
        pw_u32(&w, c->timestamp_ms);
        pw_str8(&w, c->author);
        pw_str16(&w, c->msg);
        pw_u16(&w, c->file_count);
        for (unsigned int j = 0u; j < c->file_count; ++j) {
            const FileRef *f = &r->cfiles[(unsigned int)c->first_file + j];
            pw_str8(&w, f->path);
            pw_bytes(&w, f->sha1, 20u);
        }
    }

    /* Branches */
    for (unsigned int i = 0u; i < r->num_branches; ++i) {
        const Branch *b = &r->branches[i];
        pw_str8(&w, b->name);
        pw_u8(&w, b->has_commit ? 1u : 0u);
        pw_bytes(&w, b->commit, 20u);
    }

    /* Tags */
    for (unsigned int i = 0u; i < r->num_tags; ++i) {
        const Tag *t = &r->tags[i];
        pw_str8(&w, t->name);
        pw_bytes(&w, t->commit, 20u);
    }

    /* Index */
    for (unsigned int i = 0u; i < r->num_index; ++i) {
        const FileRef *f = &r->index[i];
        pw_str8(&w, f->path);
        pw_bytes(&w, f->sha1, 20u);
    }

    if (w.err) return 0;

    vu_u32 payload_len = (vu_u32)w.pos;
    vu_u32 crc = vu_crc32_update(0u, out_buf + VGIT_HDR_SIZE, payload_len);

    vu_memcpy(out_buf, VGIT_MAGIC, VGIT_MAGIC_LEN);
    put_u32(out_buf + 8u, 0u);
    put_u32(out_buf + 12u, payload_len);
    put_u32(out_buf + 16u, crc);
    put_u32(out_buf + 20u, r->revision);

    *out_len = VGIT_HDR_SIZE + payload_len;
    return 1;
}

static int repo_pack_deserialize(Repo *r, const vu_u8 *buf, unsigned int total_len) {
    if (total_len < VGIT_HDR_SIZE) return 0;
    if (vu_memcmp(buf, VGIT_MAGIC, VGIT_MAGIC_LEN) != 0) return 0;

    vu_u32 flags = get_u32(buf + 8u);
    vu_u32 payload_len = get_u32(buf + 12u);
    vu_u32 stored_crc = get_u32(buf + 16u);
    vu_u32 revision = get_u32(buf + 20u);

    if (flags != 0u) return 0;
    if (payload_len > total_len - VGIT_HDR_SIZE) return 0;
    if (VGIT_HDR_SIZE + payload_len != total_len) return 0;

    vu_u32 actual_crc = vu_crc32_update(0u, buf + VGIT_HDR_SIZE, payload_len);
    if (actual_crc != stored_crc) return 0;

    repo_clear(r);
    r->revision = revision;

    PackReader pr;
    pr_init(&pr, buf + VGIT_HDR_SIZE, payload_len);

    r->head_detached = pr_u8(&pr) ? 1u : 0u;
    if (r->head_detached) {
        vu_u8 hlen = pr_u8(&pr);
        if (hlen != 20u) return 0;
        pr_bytes(&pr, r->head_commit, 20u);
    } else {
        pr_str8(&pr, r->head_branch, sizeof(r->head_branch));
    }

    vu_u16 num_blobs    = pr_u16(&pr);
    vu_u16 num_commits  = pr_u16(&pr);
    vu_u16 num_branches = pr_u16(&pr);
    vu_u16 num_tags     = pr_u16(&pr);
    vu_u16 num_index    = pr_u16(&pr);

    if (pr.err || num_blobs > MAX_BLOBS || num_commits > MAX_COMMITS ||
        num_branches > MAX_BRANCHES || num_tags > MAX_TAGS || num_index > MAX_INDEX) {
        return 0;
    }

    /* Blobs */
    r->num_blobs = num_blobs;
    for (unsigned int i = 0u; i < num_blobs; ++i) {
        BlobEntry *b = &r->blobs[i];
        pr_bytes(&pr, b->sha1, 20u);
        b->size = pr_u32(&pr);
        if (pr.err || b->size > BLOB_POOL_CAP || r->blob_pool_used > BLOB_POOL_CAP - b->size) {
            return 0;
        }
        b->offset = r->blob_pool_used;
        pr_bytes(&pr, r->blob_pool + b->offset, b->size);
        r->blob_pool_used += b->size;
        if (pr.err) return 0;
    }

    /* Commits */
    r->num_commits = num_commits;
    for (unsigned int i = 0u; i < num_commits; ++i) {
        Commit *c = &r->commits[i];
        pr_bytes(&pr, c->sha1, 20u);
        pr_bytes(&pr, c->tree_sha1, 20u);
        c->has_parent = pr_u8(&pr) ? 1u : 0u;
        pr_bytes(&pr, c->parent, 20u);
        c->timestamp_ms = pr_u32(&pr);
        pr_str8(&pr, c->author, sizeof(c->author));
        pr_str16(&pr, c->msg, sizeof(c->msg));
        c->file_count = pr_u16(&pr);
        if (pr.err || (unsigned int)r->num_cfiles + (unsigned int)c->file_count > MAX_TOTAL_CFILES) {
            return 0;
        }
        c->first_file = r->num_cfiles;
        for (unsigned int j = 0u; j < c->file_count; ++j) {
            FileRef *f = &r->cfiles[r->num_cfiles++];
            pr_str8(&pr, f->path, sizeof(f->path));
            pr_bytes(&pr, f->sha1, 20u);
            if (pr.err) return 0;
        }
    }

    /* Branches */
    r->num_branches = num_branches;
    for (unsigned int i = 0u; i < num_branches; ++i) {
        Branch *b = &r->branches[i];
        pr_str8(&pr, b->name, sizeof(b->name));
        b->has_commit = pr_u8(&pr) ? 1u : 0u;
        pr_bytes(&pr, b->commit, 20u);
        if (pr.err) return 0;
    }

    /* Tags */
    r->num_tags = num_tags;
    for (unsigned int i = 0u; i < num_tags; ++i) {
        Tag *t = &r->tags[i];
        pr_str8(&pr, t->name, sizeof(t->name));
        pr_bytes(&pr, t->commit, 20u);
        if (pr.err) return 0;
    }

    /* Index */
    r->num_index = num_index;
    for (unsigned int i = 0u; i < num_index; ++i) {
        FileRef *f = &r->index[i];
        pr_str8(&pr, f->path, sizeof(f->path));
        pr_bytes(&pr, f->sha1, 20u);
        if (pr.err) return 0;
    }

    return (!pr.err && pr.pos == pr.len) ? 1 : 0;
}

/* Build canonical repository base path under /home/user/:
 *   NULL / "" -> "/home/user/.vgit"
 *   "demo"    -> "/home/user/demo.vgit"
 *   "/home/user/demo" -> "/home/user/demo.vgit"
 */
static int make_repo_base_path(const char *repo_name, char out[VIBE_PATH_MAX]) {
    if (!repo_name || !*repo_name) {
        str_copy(out, VIBE_PATH_MAX, "/home/user/.vgit");
        return 1;
    }
    out[0] = '\0';
    if (repo_name[0] == '/') {
        str_copy(out, VIBE_PATH_MAX, repo_name);
    } else {
        str_copy(out, VIBE_PATH_MAX, "/home/user/");
        str_append(out, VIBE_PATH_MAX, repo_name);
    }
    if (!str_ends_with(out, ".vgit")) {
        str_append(out, VIBE_PATH_MAX, ".vgit");
    }
    unsigned long base_len = vu_strlen(path_basename(out));
    if (base_len == 0u || base_len > VGIT_FS_NAME_MAX) {
        return 0;
    }
    return 1;
}

static void make_rev_path(const char *base, unsigned int rev, char out[VIBE_PATH_MAX]) {
    str_copy(out, VIBE_PATH_MAX, base);
    if (rev > 0u) {
        str_append(out, VIBE_PATH_MAX, ".");
        str_append_u32(out, VIBE_PATH_MAX, rev);
    }
}

/* Scan revision slots 0..31 and return highest existing rev (-1 if none). */
static int repo_find_highest_existing_rev(const char *base) {
    char path[VIBE_PATH_MAX];
    int highest = -1;
    for (unsigned int rev = 0u; rev < VGIT_MAX_REVS; ++rev) {
        make_rev_path(base, rev, path);
        if (vu_strlen(path_basename(path)) > VGIT_FS_NAME_MAX) break;
        long sz = vibe_file_size(path);
        if (sz >= 0) highest = (int)rev;
    }
    return highest;
}

/* Load the highest existing valid revision of the repository.
 * Returns loaded rev index >= 0 on success, or -1 if no valid repo exists. */
static int repo_load_latest(const char *base, Repo *r, char loaded_path[VIBE_PATH_MAX]) {
    char path[VIBE_PATH_MAX];
    for (int rev = (int)VGIT_MAX_REVS - 1; rev >= 0; --rev) {
        make_rev_path(base, (unsigned int)rev, path);
        if (vu_strlen(path_basename(path)) > VGIT_FS_NAME_MAX) continue;
        long sz = vibe_file_size(path);
        if (sz < (long)VGIT_HDR_SIZE || sz > (long)VIBE_IO_MAX) continue;
        long got = vibe_read_file(path, g_pack_buf, (unsigned int)sz);
        if (got != sz) continue;
        if (repo_pack_deserialize(r, g_pack_buf, (unsigned int)got)) {
            if (loaded_path) str_copy(loaded_path, VIBE_PATH_MAX, path);
            return rev;
        }
    }
    return -1;
}

/* Save repository to the next unused monotonic revision slot.
 * Returns saved rev index >= 0 on success, or negative VIBE_E* on failure. */
static long repo_save_next(const char *base, Repo *r, char saved_path[VIBE_PATH_MAX]) {
    r->revision++;
    unsigned int pack_len = 0u;
    if (!repo_pack_serialize(r, g_pack_buf, sizeof(g_pack_buf), &pack_len)) {
        r->revision--;
        return -VIBE_ENOSPC;
    }

    int highest = repo_find_highest_existing_rev(base);
    unsigned int next_rev = (highest < 0) ? 0u : (unsigned int)(highest + 1);
    char path[VIBE_PATH_MAX];

    while (next_rev < VGIT_MAX_REVS) {
        make_rev_path(base, next_rev, path);
        if (vu_strlen(path_basename(path)) > VGIT_FS_NAME_MAX) {
            r->revision--;
            return -VIBE_ENAMETOOLONG;
        }
        long saved = vibe_save_file(path, g_pack_buf, pack_len);
        if (saved == (long)pack_len) {
            if (saved_path) str_copy(saved_path, VIBE_PATH_MAX, path);
            return (long)next_rev;
        }
        if (saved == -VIBE_EEXIST) {
            ++next_rev;
            continue;
        }
        r->revision--;
        return saved < 0 ? saved : -VIBE_EIO;
    }

    r->revision--;
    return -VIBE_ENOSPC;
}

/* -------------------------------------------------------------------------
 * File Resolution & Reading Helpers
 * ------------------------------------------------------------------------- */

/* Resolve a user-supplied path to a readable VibeFS/AppFS path.
 * Tries exact path first, then /home/user/<path> if relative. */
static int resolve_readable_path(const char *input, char out[VIBE_PATH_MAX], long *size_out) {
    if (!input || !*input) return 0;
    long sz = vibe_file_size(input);
    if (sz >= 0) {
        str_copy(out, VIBE_PATH_MAX, input);
        if (size_out) *size_out = sz;
        return 1;
    }
    if (input[0] != '/') {
        const char *rel = input;
        if (rel[0] == '.' && rel[1] == '/') rel += 2;
        out[0] = '\0';
        str_copy(out, VIBE_PATH_MAX, "/home/user/");
        str_append(out, VIBE_PATH_MAX, rel);
        sz = vibe_file_size(out);
        if (sz >= 0) {
            if (size_out) *size_out = sz;
            return 1;
        }
    }
    if (size_out) *size_out = sz;
    return 0;
}

/* Strip leading "./" when storing tracked repository path. */
static void normalize_tracked_path(const char *input, char out[PATH_LEN_MAX]) {
    const char *p = input;
    while (p[0] == '.' && p[1] == '/') p += 2;
    str_copy(out, PATH_LEN_MAX, p);
}

/* Stream-hash any VibeFS/AppFS file (handles files > 64 KiB via vibe_pread_file). */
static int git_hash_file(const char *type, const char *path, vu_u8 out[20], vu_u64 *size_out) {
    long sz = vibe_file_size(path);
    if (sz < 0) return (int)sz;
    vu_u64 total = (vu_u64)sz;
    Sha1Ctx ctx;
    git_sha1_begin_object(&ctx, type, total);

    vu_u64 off = 0u;
    while (off < total) {
        vu_u64 rem = total - off;
        unsigned int want = (rem > (vu_u64)sizeof(g_io_buf)) ? (unsigned int)sizeof(g_io_buf) : (unsigned int)rem;
        long got = vibe_pread_file(path, g_io_buf, want, (unsigned int)off);
        if (got <= 0) return got < 0 ? (int)got : -VIBE_EIO;
        sha1_update(&ctx, g_io_buf, (unsigned long)got);
        off += (vu_u64)got;
    }
    sha1_final(&ctx, out);
    if (size_out) *size_out = total;
    return 0;
}

/* -------------------------------------------------------------------------
 * Unified Diff Engine (Common Prefix/Suffix Trim + Exact LCS DP / Resync)
 * ------------------------------------------------------------------------- */

typedef struct {
    const char *ptr;
    vu_u32      len;     /* bytes excluding trailing '\n' */
    vu_u32      hash;
    vu_u8       has_nl;
} DiffLine;

typedef struct {
    char   kind;         /* ' ', '-', '+' */
    vu_u32 old_line;     /* 1-based line number in old, or 0 */
    vu_u32 new_line;     /* 1-based line number in new, or 0 */
} DiffOp;

static DiffLine *g_diff_la = (DiffLine *)0;
static DiffLine *g_diff_lb = (DiffLine *)0;
static DiffOp   *g_diff_ops = (DiffOp *)0;
static vu_u16   *g_diff_dp = (vu_u16 *)0;

static int diff_ensure_scratch(void) {
    if (!g_diff_la) {
        g_diff_la = (DiffLine *)vibe_alloc(DIFF_MAX_LINES * (unsigned int)sizeof(DiffLine));
    }
    if (!g_diff_lb) {
        g_diff_lb = (DiffLine *)vibe_alloc(DIFF_MAX_LINES * (unsigned int)sizeof(DiffLine));
    }
    if (!g_diff_ops) {
        g_diff_ops = (DiffOp *)vibe_alloc(DIFF_MAX_OPS * (unsigned int)sizeof(DiffOp));
    }
    if (!g_diff_dp) {
        g_diff_dp = (vu_u16 *)vibe_alloc(DIFF_DP_CELLS * (unsigned int)sizeof(vu_u16));
    }
    return (g_diff_la && g_diff_lb && g_diff_ops && g_diff_dp) ? 1 : 0;
}

static vu_u32 fnv1a_32(const char *s, vu_u32 n) {
    vu_u32 h = 2166136261u;
    for (vu_u32 i = 0u; i < n; ++i) {
        h ^= (vu_u8)s[i];
        h *= 16777619u;
    }
    return h;
}

static unsigned int split_lines(const vu_u8 *data, vu_u32 size, DiffLine *out, unsigned int max_lines) {
    unsigned int count = 0u;
    vu_u32 pos = 0u;
    while (pos < size && count < max_lines) {
        vu_u32 start = pos;
        while (pos < size && data[pos] != '\n') ++pos;
        vu_u32 line_len = pos - start;
        vu_u8 has_nl = 0u;
        if (pos < size && data[pos] == '\n') {
            has_nl = 1u;
            ++pos;
        }
        out[count].ptr = (const char *)(data + start);
        out[count].len = line_len;
        out[count].has_nl = has_nl;
        out[count].hash = fnv1a_32(out[count].ptr, line_len) ^ (vu_u32)has_nl;
        ++count;
    }
    return count;
}

static int diff_line_eq(const DiffLine *a, const DiffLine *b) {
    if (a->hash != b->hash || a->len != b->len || a->has_nl != b->has_nl) return 0;
    return vu_memcmp(a->ptr, b->ptr, a->len) == 0;
}

static void emit_diff_op(unsigned int *nop, char kind, vu_u32 old_ln, vu_u32 new_ln) {
    if (*nop >= DIFF_MAX_OPS) return;
    g_diff_ops[*nop].kind = kind;
    g_diff_ops[*nop].old_line = old_ln;
    g_diff_ops[*nop].new_line = new_ln;
    (*nop)++;
}

static void print_diff_line(char prefix, const DiffLine *ln) {
    out_putc(prefix);
    if (ln->len > 0u) out_write(ln->ptr, ln->len);
    out_putc('\n');
    if (!ln->has_nl) {
        out_puts("\\ No newline at end of file\n");
    }
}

/* Emit unified diff between two buffers (returns 1 if files differ, 0 if identical). */
static int diff_buffers(const char *path,
                        const vu_u8 *old_data, vu_u32 old_size, int old_exists,
                        const vu_u8 *new_data, vu_u32 new_size, int new_exists) {
    if (old_exists && new_exists && old_size == new_size &&
        (old_size == 0u || vu_memcmp(old_data, new_data, old_size) == 0)) {
        return 0;
    }
    if (!diff_ensure_scratch()) {
        err_puts("git: out of memory during diff\n");
        return 1;
    }

    unsigned int na = old_exists ? split_lines(old_data, old_size, g_diff_la, DIFF_MAX_LINES) : 0u;
    unsigned int nb = new_exists ? split_lines(new_data, new_size, g_diff_lb, DIFF_MAX_LINES) : 0u;

    const char *disp = strip_leading_slash(path);
    out_puts("diff --git a/");
    out_puts(disp);
    out_puts(" b/");
    out_puts(disp);
    out_putc('\n');

    if (!old_exists) {
        out_puts("--- /dev/null\n");
    } else {
        out_puts("--- a/");
        out_puts(disp);
        out_putc('\n');
    }
    if (!new_exists) {
        out_puts("+++ /dev/null\n");
    } else {
        out_puts("+++ b/");
        out_puts(disp);
        out_putc('\n');
    }

    /* Trim common prefix & suffix. */
    unsigned int pre = 0u;
    while (pre < na && pre < nb && diff_line_eq(&g_diff_la[pre], &g_diff_lb[pre])) {
        ++pre;
    }
    unsigned int suf = 0u;
    while (suf < (na - pre) && suf < (nb - pre) &&
           diff_line_eq(&g_diff_la[na - 1u - suf], &g_diff_lb[nb - 1u - suf])) {
        ++suf;
    }

    unsigned int mid_a = na - pre - suf;
    unsigned int mid_b = nb - pre - suf;
    unsigned int nop = 0u;

    for (unsigned int i = 0u; i < pre; ++i) {
        emit_diff_op(&nop, ' ', i + 1u, i + 1u);
    }

    if (mid_a == 0u) {
        for (unsigned int j = 0u; j < mid_b; ++j) {
            emit_diff_op(&nop, '+', pre, pre + j + 1u);
        }
    } else if (mid_b == 0u) {
        for (unsigned int i = 0u; i < mid_a; ++i) {
            emit_diff_op(&nop, '-', pre + i + 1u, pre);
        }
    } else if ((unsigned long)(mid_a + 1u) * (unsigned long)(mid_b + 1u) <= (unsigned long)DIFF_DP_CELLS) {
        /* Exact LCS dynamic programming table on trimmed changed window. */
        unsigned int cols = mid_b + 1u;
        for (unsigned int j = 0u; j <= mid_b; ++j) {
            g_diff_dp[mid_a * cols + j] = 0u;
        }
        for (unsigned int i = mid_a; i > 0u; --i) {
            unsigned int ri = i - 1u;
            g_diff_dp[ri * cols + mid_b] = 0u;
            for (unsigned int j = mid_b; j > 0u; --j) {
                unsigned int cj = j - 1u;
                if (diff_line_eq(&g_diff_la[pre + ri], &g_diff_lb[pre + cj])) {
                    g_diff_dp[ri * cols + cj] = (vu_u16)(g_diff_dp[(ri + 1u) * cols + (cj + 1u)] + 1u);
                } else {
                    vu_u16 down  = g_diff_dp[(ri + 1u) * cols + cj];
                    vu_u16 right = g_diff_dp[ri * cols + (cj + 1u)];
                    g_diff_dp[ri * cols + cj] = (down >= right) ? down : right;
                }
            }
        }
        unsigned int i = 0u, j = 0u;
        while (i < mid_a || j < mid_b) {
            if (i < mid_a && j < mid_b && diff_line_eq(&g_diff_la[pre + i], &g_diff_lb[pre + j])) {
                emit_diff_op(&nop, ' ', pre + i + 1u, pre + j + 1u);
                ++i;
                ++j;
            } else if (i < mid_a && (j == mid_b || g_diff_dp[(i + 1u) * cols + j] >= g_diff_dp[i * cols + (j + 1u)])) {
                emit_diff_op(&nop, '-', pre + i + 1u, pre + j);
                ++i;
            } else {
                emit_diff_op(&nop, '+', pre + i, pre + j + 1u);
                ++j;
            }
        }
    } else {
        /* Bounded lookahead resync fallback for huge divergent windows. */
        unsigned int i = 0u, j = 0u;
        while (i < mid_a && j < mid_b) {
            if (diff_line_eq(&g_diff_la[pre + i], &g_diff_lb[pre + j])) {
                emit_diff_op(&nop, ' ', pre + i + 1u, pre + j + 1u);
                ++i;
                ++j;
                continue;
            }
            unsigned int best_di = DIFF_RESYNC_WINDOW + 1u;
            unsigned int best_dj = DIFF_RESYNC_WINDOW + 1u;
            unsigned int best_sum = 2u * DIFF_RESYNC_WINDOW + 2u;
            for (unsigned int di = 0u; di <= DIFF_RESYNC_WINDOW && i + di < mid_a; ++di) {
                for (unsigned int dj = 0u; dj <= DIFF_RESYNC_WINDOW && j + dj < mid_b; ++dj) {
                    if (di + dj >= best_sum) break;
                    if (diff_line_eq(&g_diff_la[pre + i + di], &g_diff_lb[pre + j + dj])) {
                        best_di = di;
                        best_dj = dj;
                        best_sum = di + dj;
                        break;
                    }
                }
            }
            if (best_sum <= 2u * DIFF_RESYNC_WINDOW) {
                for (unsigned int k = 0u; k < best_di; ++k) {
                    emit_diff_op(&nop, '-', pre + i + 1u, pre + j);
                    ++i;
                }
                for (unsigned int k = 0u; k < best_dj; ++k) {
                    emit_diff_op(&nop, '+', pre + i, pre + j + 1u);
                    ++j;
                }
            } else {
                emit_diff_op(&nop, '-', pre + i + 1u, pre + j);
                ++i;
                emit_diff_op(&nop, '+', pre + i, pre + j + 1u);
                ++j;
            }
        }
        while (i < mid_a) {
            emit_diff_op(&nop, '-', pre + i + 1u, pre + j);
            ++i;
        }
        while (j < mid_b) {
            emit_diff_op(&nop, '+', pre + i, pre + j + 1u);
            ++j;
        }
    }

    for (unsigned int k = 0u; k < suf; ++k) {
        emit_diff_op(&nop, ' ', na - suf + k + 1u, nb - suf + k + 1u);
    }

    /* Group ops into unified diff hunks with DIFF_CONTEXT lines of context. */
    unsigned int idx = 0u;
    while (idx < nop) {
        while (idx < nop && g_diff_ops[idx].kind == ' ') ++idx;
        if (idx >= nop) break;

        unsigned int h_start = (idx > DIFF_CONTEXT) ? (idx - DIFF_CONTEXT) : 0u;
        unsigned int last_chg = idx;
        unsigned int scan = idx + 1u;
        while (scan < nop) {
            if (g_diff_ops[scan].kind != ' ') {
                last_chg = scan;
            } else if (scan - last_chg > 2u * DIFF_CONTEXT) {
                break;
            }
            ++scan;
        }
        unsigned int h_end = last_chg + 1u + DIFF_CONTEXT;
        if (h_end > nop) h_end = nop;

        vu_u32 old_cnt = 0u, new_cnt = 0u;
        vu_u32 old_start = 0u, new_start = 0u;
        int have_old = 0, have_new = 0;

        for (unsigned int k = h_start; k < h_end; ++k) {
            char kd = g_diff_ops[k].kind;
            if (kd == ' ' || kd == '-') {
                if (!have_old) { old_start = g_diff_ops[k].old_line; have_old = 1; }
                ++old_cnt;
            }
            if (kd == ' ' || kd == '+') {
                if (!have_new) { new_start = g_diff_ops[k].new_line; have_new = 1; }
                ++new_cnt;
            }
        }
        if (!have_old) old_start = g_diff_ops[h_start].old_line;
        if (!have_new) new_start = g_diff_ops[h_start].new_line;

        out_puts("@@ -");
        out_put_u32(old_start);
        out_putc(',');
        out_put_u32(old_cnt);
        out_puts(" +");
        out_put_u32(new_start);
        out_putc(',');
        out_put_u32(new_cnt);
        out_puts(" @@\n");

        for (unsigned int k = h_start; k < h_end; ++k) {
            char kd = g_diff_ops[k].kind;
            if (kd == ' ') {
                print_diff_line(' ', &g_diff_la[g_diff_ops[k].old_line - 1u]);
            } else if (kd == '-') {
                print_diff_line('-', &g_diff_la[g_diff_ops[k].old_line - 1u]);
            } else {
                print_diff_line('+', &g_diff_lb[g_diff_ops[k].new_line - 1u]);
            }
        }

        idx = h_end;
    }

    return 1;
}

static void diff_file_ref_lists(const Repo *r,
                                const FileRef *old_list, unsigned int old_cnt,
                                const FileRef *new_list, unsigned int new_cnt,
                                const char *filter_path) {
    unsigned int i = 0u, j = 0u;
    while (i < old_cnt || j < new_cnt) {
        int cmp;
        if (i < old_cnt && j < new_cnt) {
            cmp = vu_strcmp(old_list[i].path, new_list[j].path);
        } else if (i < old_cnt) {
            cmp = -1;
        } else {
            cmp = 1;
        }

        if (cmp < 0) {
            /* Deleted in new */
            const char *p = old_list[i].path;
            if (!filter_path || vu_strcmp(filter_path, p) == 0) {
                int bi = repo_find_blob(r, old_list[i].sha1);
                if (bi >= 0) {
                    const BlobEntry *b = &r->blobs[bi];
                    diff_buffers(p, r->blob_pool + b->offset, b->size, 1, (const vu_u8 *)0, 0u, 0);
                }
            }
            ++i;
        } else if (cmp > 0) {
            /* Added in new */
            const char *p = new_list[j].path;
            if (!filter_path || vu_strcmp(filter_path, p) == 0) {
                int bi = repo_find_blob(r, new_list[j].sha1);
                if (bi >= 0) {
                    const BlobEntry *b = &r->blobs[bi];
                    diff_buffers(p, (const vu_u8 *)0, 0u, 0, r->blob_pool + b->offset, b->size, 1);
                }
            }
            ++j;
        } else {
            /* Present in both */
            const char *p = old_list[i].path;
            if ((!filter_path || vu_strcmp(filter_path, p) == 0) &&
                !sha1_eq(old_list[i].sha1, new_list[j].sha1)) {
                int ba = repo_find_blob(r, old_list[i].sha1);
                int bb = repo_find_blob(r, new_list[j].sha1);
                if (ba >= 0 && bb >= 0) {
                    const BlobEntry *ea = &r->blobs[ba];
                    const BlobEntry *eb = &r->blobs[bb];
                    diff_buffers(p, r->blob_pool + ea->offset, ea->size, 1,
                                    r->blob_pool + eb->offset, eb->size, 1);
                }
            }
            ++i;
            ++j;
        }
    }
}

/* -------------------------------------------------------------------------
 * Decoration & Commit Printing Helpers (used by log, show, --self-test)
 * ------------------------------------------------------------------------- */

static void print_commit_decorations(const Repo *r, const vu_u8 sha1[20]) {
    int first = 1;
    int head_idx = repo_head_commit_idx(r);
    int is_head = (head_idx >= 0 && sha1_eq(r->commits[head_idx].sha1, sha1));

    if (is_head && r->head_detached) {
        out_puts(" (HEAD");
        first = 0;
    }

    /* Active branch first (HEAD -> <branch>), then remaining branches. */
    if (is_head && !r->head_detached) {
        out_puts(" (HEAD -> ");
        out_puts(r->head_branch);
        first = 0;
    }
    for (unsigned int i = 0u; i < r->num_branches; ++i) {
        if (!r->branches[i].has_commit) continue;
        if (!sha1_eq(r->branches[i].commit, sha1)) continue;
        if (is_head && !r->head_detached && vu_strcmp(r->branches[i].name, r->head_branch) == 0) {
            continue;
        }
        out_puts(first ? " (" : ", ");
        out_puts(r->branches[i].name);
        first = 0;
    }
    for (unsigned int i = 0u; i < r->num_tags; ++i) {
        if (!sha1_eq(r->tags[i].commit, sha1)) continue;
        out_puts(first ? " (" : ", ");
        out_puts("tag: ");
        out_puts(r->tags[i].name);
        first = 0;
    }
    if (!first) out_putc(')');
}

static void print_first_line(const char *s) {
    unsigned long n = 0u;
    while (s[n] && s[n] != '\n' && s[n] != '\r') ++n;
    out_write(s, n);
}

static void print_commit_show(const Repo *r, int cidx) {
    const Commit *c = &r->commits[cidx];
    char full_hex[41];
    sha1_to_hex(c->sha1, full_hex);

    out_puts("commit ");
    out_puts(full_hex);
    print_commit_decorations(r, c->sha1);
    out_puts("\nAuthor: ");
    out_puts(c->author);
    out_puts("\n\n    ");
    out_puts(c->msg);
    out_puts("\n\n");

    const FileRef *parent_files = (const FileRef *)0;
    unsigned int parent_cnt = 0u;
    if (c->has_parent) {
        int pidx = repo_find_commit(r, c->parent);
        if (pidx >= 0) {
            parent_files = &r->cfiles[r->commits[pidx].first_file];
            parent_cnt = r->commits[pidx].file_count;
        }
    }
    const FileRef *cur_files = &r->cfiles[c->first_file];
    unsigned int cur_cnt = c->file_count;

    /* Summary of changed files (A / M / D). */
    unsigned int i = 0u, j = 0u;
    unsigned int changes = 0u;
    while (i < parent_cnt || j < cur_cnt) {
        int cmp;
        if (i < parent_cnt && j < cur_cnt) cmp = vu_strcmp(parent_files[i].path, cur_files[j].path);
        else if (i < parent_cnt) cmp = -1;
        else cmp = 1;

        if (cmp < 0) {
            out_puts(" D ");
            out_puts(parent_files[i].path);
            out_putc('\n');
            ++changes;
            ++i;
        } else if (cmp > 0) {
            out_puts(" A ");
            out_puts(cur_files[j].path);
            out_putc('\n');
            ++changes;
            ++j;
        } else {
            if (!sha1_eq(parent_files[i].sha1, cur_files[j].sha1)) {
                out_puts(" M ");
                out_puts(cur_files[j].path);
                out_putc('\n');
                ++changes;
            }
            ++i;
            ++j;
        }
    }
    if (changes > 0u) out_putc('\n');

    diff_file_ref_lists(r, parent_files, parent_cnt, cur_files, cur_cnt, (const char *)0);
}

/* -------------------------------------------------------------------------
 * Subcommands
 * ------------------------------------------------------------------------- */

static void print_usage(void) {
    out_puts(
        "usage: git [-C <name>] <command> [<args>]\n"
        "\n"
        "Native VibeOS Git version control (VGIT0001 + SHA-1 + CRC-32).\n"
        "\n"
        "commands:\n"
        "  init [name]                    Initialize a new repository\n"
        "  hash-object [-t type] <file>   Compute standard Git SHA-1 object hash\n"
        "  add <file> [<file>...]         Stage file contents into index\n"
        "  status                         Show branch, staged, and working-tree changes\n"
        "  commit -m <msg>                Record staged snapshot as a SHA-1 commit\n"
        "  log [-n N] [--oneline] [rev]   Show commit history\n"
        "  diff [--staged] [file|rA rB]   Show line-by-line unified diff\n"
        "  show [rev]                     Show commit metadata, changed files, and diff\n"
        "  branch [<name> | -d <name>]    List, create, or delete branches\n"
        "  checkout <branch|rev> [file]   Switch branch/commit or restore tracked file\n"
        "  tag [<name> [rev] | -d <name>] List, create, or delete tags\n"
        "  ls-files                       List tracked files with short SHA-1 & size\n"
        "  help | --help                  Show this usage summary\n"
        "  --version                      Print version information\n"
        "  --self-test                    Run built-in end-to-end verification suite\n"
    );
}

static int require_repo(const char *base) {
    if (repo_load_latest(base, &g_repo, (char *)0) < 0) {
        err_puts("fatal: not a git repository (run 'git init' first)\n");
        return 0;
    }
    return 1;
}

static int cmd_init(const char *opt_c, int argc, char **argv) {
    const char *name = opt_c;
    if (argc >= 1 && (!name || !*name)) {
        name = argv[0];
    }
    char base[VIBE_PATH_MAX];
    if (!make_repo_base_path(name, base)) {
        err_puts("fatal: repository name too long for VibeFS (max 27-char filename)\n");
        return 1;
    }

    char loaded_path[VIBE_PATH_MAX];
    if (repo_load_latest(base, &g_repo, loaded_path) >= 0) {
        out_puts("Reinitialized existing Git repository in ");
        out_puts(loaded_path);
        out_putc('\n');
        return 0;
    }

    repo_init_empty(&g_repo);
    char saved_path[VIBE_PATH_MAX];
    long res = repo_save_next(base, &g_repo, saved_path);
    if (res < 0) {
        err_puts("fatal: cannot initialize repository: ");
        err_puts(vibe_err_str(res));
        err_puts("\n");
        return 1;
    }

    out_puts("Initialized empty Git repository in ");
    out_puts(saved_path);
    out_putc('\n');
    return 0;
}

static int cmd_hash_object(const char *base, int argc, char **argv) {
    const char *obj_type = "blob";
    int write_obj = 0;
    int first_file = 0;

    while (first_file < argc && argv[first_file][0] == '-') {
        if (vu_strcmp(argv[first_file], "-w") == 0) {
            write_obj = 1;
            ++first_file;
        } else if (vu_strcmp(argv[first_file], "-t") == 0) {
            if (first_file + 1 >= argc) {
                err_puts("fatal: -t requires an object type (blob, tree, commit)\n");
                return 2;
            }
            obj_type = argv[first_file + 1];
            first_file += 2;
        } else if (vu_strcmp(argv[first_file], "--") == 0) {
            ++first_file;
            break;
        } else {
            err_puts("fatal: unknown option for hash-object: ");
            err_puts(argv[first_file]);
            err_puts("\n");
            return 2;
        }
    }

    if (first_file >= argc) {
        err_puts("usage: git hash-object [-w] [-t <type>] <file> [<file>...]\n");
        return 2;
    }

    int repo_loaded = 0;
    if (write_obj) {
        if (!require_repo(base)) return 1;
        repo_loaded = 1;
    }

    int status = 0;
    for (int i = first_file; i < argc; ++i) {
        char resolved[VIBE_PATH_MAX];
        long fsz = 0;
        if (!resolve_readable_path(argv[i], resolved, &fsz)) {
            err_puts("fatal: cannot open '");
            err_puts(argv[i]);
            err_puts("': ");
            err_puts(vibe_err_str(fsz));
            err_puts("\n");
            status = 1;
            continue;
        }
        vu_u8 digest[20];
        vu_u64 hashed_sz = 0u;
        int rc = git_hash_file(obj_type, resolved, digest, &hashed_sz);
        if (rc < 0) {
            err_puts("fatal: cannot hash '");
            err_puts(argv[i]);
            err_puts("': ");
            err_puts(vibe_err_str(rc));
            err_puts("\n");
            status = 1;
            continue;
        }
        if (write_obj && repo_loaded && vu_strcmp(obj_type, "blob") == 0) {
            if (hashed_sz <= VIBE_IO_MAX) {
                long got = vibe_read_file(resolved, g_io_buf, (unsigned int)hashed_sz);
                if (got == (long)hashed_sz) {
                    repo_put_blob(&g_repo, g_io_buf, (vu_u32)got, (vu_u8 *)0);
                }
            }
        }
        char hex[41];
        sha1_to_hex(digest, hex);
        out_puts(hex);
        out_putc('\n');
    }

    if (write_obj && repo_loaded && status == 0) {
        long res = repo_save_next(base, &g_repo, (char *)0);
        if (res < 0) {
            err_puts("fatal: cannot save repository: ");
            err_puts(vibe_err_str(res));
            err_puts("\n");
            return 1;
        }
    }
    return status;
}

static int cmd_add(const char *base, int argc, char **argv) {
    if (argc < 1) {
        err_puts("usage: git add <file> [<file>...]\n");
        return 2;
    }
    if (!require_repo(base)) return 1;

    for (int i = 0; i < argc; ++i) {
        char resolved[VIBE_PATH_MAX];
        long fsz = 0;
        if (!resolve_readable_path(argv[i], resolved, &fsz)) {
            err_puts("fatal: pathspec '");
            err_puts(argv[i]);
            err_puts("' did not match any files (");
            err_puts(vibe_err_str(fsz));
            err_puts(")\n");
            return 1;
        }
        if (fsz > (long)VIBE_IO_MAX) {
            err_puts("fatal: file '");
            err_puts(argv[i]);
            err_puts("' exceeds 65536-byte VibeFS pack limit\n");
            return 1;
        }
        long got = (fsz > 0) ? vibe_read_file(resolved, g_io_buf, (unsigned int)fsz) : 0;
        if (got != fsz) {
            err_puts("fatal: failed to read '");
            err_puts(argv[i]);
            err_puts("': ");
            err_puts(vibe_err_str(got < 0 ? got : -VIBE_EIO));
            err_puts("\n");
            return 1;
        }

        vu_u8 blob_sha1[20];
        if (repo_put_blob(&g_repo, g_io_buf, (vu_u32)got, blob_sha1) < 0) {
            err_puts("fatal: repository object store full\n");
            return 1;
        }
        char tracked[PATH_LEN_MAX];
        normalize_tracked_path(argv[i], tracked);
        if (!repo_index_set(&g_repo, tracked, blob_sha1)) {
            err_puts("fatal: index full or path too long: ");
            err_puts(argv[i]);
            err_puts("\n");
            return 1;
        }
    }

    long saved = repo_save_next(base, &g_repo, (char *)0);
    if (saved < 0) {
        err_puts("fatal: cannot save repository: ");
        err_puts(vibe_err_str(saved));
        err_puts("\n");
        return 1;
    }
    return 0;
}

static int cmd_status(const char *base) {
    if (!require_repo(base)) return 1;

    int head_idx = repo_head_commit_idx(&g_repo);
    if (g_repo.head_detached) {
        char s7[8];
        sha1_to_short7(g_repo.head_commit, s7);
        out_puts("HEAD detached at ");
        out_puts(s7);
        out_putc('\n');
    } else {
        out_puts("On branch ");
        out_puts(g_repo.head_branch);
        out_putc('\n');
    }

    if (head_idx < 0) {
        out_puts("\nNo commits yet\n");
    }

    /* 1. Staged changes: Index vs HEAD */
    const FileRef *head_files = (head_idx >= 0) ? &g_repo.cfiles[g_repo.commits[head_idx].first_file] : (const FileRef *)0;
    unsigned int head_cnt = (head_idx >= 0) ? g_repo.commits[head_idx].file_count : 0u;

    int staged_hdr = 0;
    unsigned int i = 0u, j = 0u;
    while (i < head_cnt || j < g_repo.num_index) {
        int cmp;
        if (i < head_cnt && j < g_repo.num_index) cmp = vu_strcmp(head_files[i].path, g_repo.index[j].path);
        else if (i < head_cnt) cmp = -1;
        else cmp = 1;

        if (cmp < 0) {
            if (!staged_hdr) { out_puts("\nChanges to be committed:\n"); staged_hdr = 1; }
            out_puts("        deleted:    ");
            out_puts(head_files[i].path);
            out_putc('\n');
            ++i;
        } else if (cmp > 0) {
            if (!staged_hdr) { out_puts("\nChanges to be committed:\n"); staged_hdr = 1; }
            out_puts("        new file:   ");
            out_puts(g_repo.index[j].path);
            out_putc('\n');
            ++j;
        } else {
            if (!sha1_eq(head_files[i].sha1, g_repo.index[j].sha1)) {
                if (!staged_hdr) { out_puts("\nChanges to be committed:\n"); staged_hdr = 1; }
                out_puts("        modified:   ");
                out_puts(g_repo.index[j].path);
                out_putc('\n');
            }
            ++i;
            ++j;
        }
    }

    /* 2. Working-tree changes: Disk vs Index */
    int wt_hdr = 0;
    for (unsigned int k = 0u; k < g_repo.num_index; ++k) {
        char resolved[VIBE_PATH_MAX];
        long fsz = 0;
        if (!resolve_readable_path(g_repo.index[k].path, resolved, &fsz)) {
            if (!wt_hdr) { out_puts("\nChanges not staged for commit:\n"); wt_hdr = 1; }
            out_puts("        deleted:    ");
            out_puts(g_repo.index[k].path);
            out_putc('\n');
            continue;
        }
        vu_u8 disk_sha1[20];
        if (git_hash_file("blob", resolved, disk_sha1, (vu_u64 *)0) == 0) {
            if (!sha1_eq(disk_sha1, g_repo.index[k].sha1)) {
                if (!wt_hdr) { out_puts("\nChanges not staged for commit:\n"); wt_hdr = 1; }
                out_puts("        modified:   ");
                out_puts(g_repo.index[k].path);
                out_putc('\n');
            }
        }
    }

    if (!staged_hdr && !wt_hdr) {
        if (head_idx >= 0) {
            out_puts("nothing to commit, working tree clean\n");
        } else {
            out_puts("nothing to commit (use \"git add <file>...\" to stage)\n");
        }
    }
    return 0;
}

static int cmd_commit(const char *base, int argc, char **argv) {
    const char *msg = (const char *)0;
    const char *author = DEFAULT_AUTHOR;
    int stage_all = 0;
    int allow_empty = 0;

    for (int i = 0; i < argc; ++i) {
        if (vu_strcmp(argv[i], "-m") == 0) {
            if (i + 1 >= argc) {
                err_puts("fatal: -m requires a commit message\n");
                return 2;
            }
            msg = argv[++i];
        } else if (argv[i][0] == '-' && argv[i][1] == 'm' && argv[i][2] != '\0') {
            msg = argv[i] + 2;
        } else if (vu_strcmp(argv[i], "-a") == 0) {
            stage_all = 1;
        } else if (vu_strcmp(argv[i], "--allow-empty") == 0) {
            allow_empty = 1;
        } else if (vu_strcmp(argv[i], "--author") == 0) {
            if (i + 1 >= argc) {
                err_puts("fatal: --author requires a name\n");
                return 2;
            }
            author = argv[++i];
        } else {
            err_puts("fatal: unknown option for commit: ");
            err_puts(argv[i]);
            err_puts("\n");
            return 2;
        }
    }

    if (!msg || !*msg) {
        err_puts("usage: git commit -m <message>\n");
        return 2;
    }
    if (!require_repo(base)) return 1;

    /* Optional -a: refresh modified tracked files from working tree. */
    if (stage_all) {
        for (unsigned int k = 0u; k < g_repo.num_index; ++k) {
            char resolved[VIBE_PATH_MAX];
            long fsz = 0;
            if (!resolve_readable_path(g_repo.index[k].path, resolved, &fsz)) continue;
            if (fsz < 0 || fsz > (long)VIBE_IO_MAX) continue;
            long got = (fsz > 0) ? vibe_read_file(resolved, g_io_buf, (unsigned int)fsz) : 0;
            if (got == fsz) {
                vu_u8 h[20];
                if (repo_put_blob(&g_repo, g_io_buf, (vu_u32)got, h) >= 0) {
                    vu_memcpy(g_repo.index[k].sha1, h, 20u);
                }
            }
        }
    }

    int cidx = repo_create_commit(&g_repo, author, msg, allow_empty);
    if (cidx == -2) {
        out_puts("nothing to commit, working tree clean\n");
        return 1;
    }
    if (cidx < 0) {
        err_puts("fatal: repository commit limit reached\n");
        return 1;
    }

    long saved = repo_save_next(base, &g_repo, (char *)0);
    if (saved < 0) {
        err_puts("fatal: cannot save repository: ");
        err_puts(vibe_err_str(saved));
        err_puts("\n");
        return 1;
    }

    char s7[8];
    sha1_to_short7(g_repo.commits[cidx].sha1, s7);
    out_putc('[');
    out_puts(g_repo.head_detached ? "detached HEAD" : g_repo.head_branch);
    out_putc(' ');
    out_puts(s7);
    out_puts("] ");
    print_first_line(msg);
    out_putc('\n');
    return 0;
}

static int cmd_log(const char *base, int argc, char **argv) {
    vu_u32 max_count = MAX_COMMITS;
    int oneline = 0;
    const char *start_rev = "HEAD";

    for (int i = 0; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--oneline") == 0) {
            oneline = 1;
        } else if (vu_strcmp(argv[i], "-n") == 0) {
            if (i + 1 >= argc || !parse_u32_decimal(argv[i + 1], &max_count)) {
                err_puts("fatal: -n requires a positive integer\n");
                return 2;
            }
            ++i;
        } else if (argv[i][0] == '-' && argv[i][1] == 'n' && argv[i][2] != '\0') {
            if (!parse_u32_decimal(argv[i] + 2, &max_count)) {
                err_puts("fatal: invalid -n count\n");
                return 2;
            }
        } else if (argv[i][0] == '-' && argv[i][1] >= '0' && argv[i][1] <= '9') {
            if (!parse_u32_decimal(argv[i] + 1, &max_count)) {
                err_puts("fatal: invalid commit count\n");
                return 2;
            }
        } else if (argv[i][0] == '-') {
            err_puts("fatal: unknown option for log: ");
            err_puts(argv[i]);
            err_puts("\n");
            return 2;
        } else {
            start_rev = argv[i];
        }
    }

    if (!require_repo(base)) return 1;

    int cidx = repo_resolve_rev(&g_repo, start_rev);
    if (cidx < 0) {
        if (vu_strcmp(start_rev, "HEAD") == 0) {
            err_puts("fatal: your current branch '");
            err_puts(g_repo.head_branch);
            err_puts("' does not have any commits yet\n");
        } else {
            err_puts("fatal: bad revision '");
            err_puts(start_rev);
            err_puts("'\n");
        }
        return 1;
    }

    vu_u32 shown = 0u;
    while (cidx >= 0 && shown < max_count && shown < MAX_COMMITS) {
        const Commit *c = &g_repo.commits[cidx];
        if (oneline) {
            char s7[8];
            sha1_to_short7(c->sha1, s7);
            out_puts(s7);
            print_commit_decorations(&g_repo, c->sha1);
            out_putc(' ');
            print_first_line(c->msg);
            out_putc('\n');
        } else {
            char full[41];
            sha1_to_hex(c->sha1, full);
            out_puts("commit ");
            out_puts(full);
            print_commit_decorations(&g_repo, c->sha1);
            out_puts("\nAuthor: ");
            out_puts(c->author);
            out_puts("\n\n    ");
            out_puts(c->msg);
            out_puts("\n\n");
        }
        ++shown;
        if (!c->has_parent) break;
        cidx = repo_find_commit(&g_repo, c->parent);
    }
    return 0;
}

static int cmd_diff(const char *base, int argc, char **argv) {
    if (!require_repo(base)) return 1;

    int staged = 0;
    const char *args[4];
    int nargs = 0;

    for (int i = 0; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--staged") == 0 || vu_strcmp(argv[i], "--cached") == 0) {
            staged = 1;
        } else if (vu_strcmp(argv[i], "--") == 0) {
            continue;
        } else if (argv[i][0] == '-') {
            err_puts("fatal: unknown option for diff: ");
            err_puts(argv[i]);
            err_puts("\n");
            return 2;
        } else if (nargs < 4) {
            args[nargs++] = argv[i];
        }
    }

    /* Mode 1: git diff --staged [<file>] -> HEAD vs Index */
    if (staged) {
        int head_idx = repo_head_commit_idx(&g_repo);
        const FileRef *head_files = (head_idx >= 0) ? &g_repo.cfiles[g_repo.commits[head_idx].first_file] : (const FileRef *)0;
        unsigned int head_cnt = (head_idx >= 0) ? g_repo.commits[head_idx].file_count : 0u;
        const char *filter = (nargs >= 1) ? args[0] : (const char *)0;
        diff_file_ref_lists(&g_repo, head_files, head_cnt, g_repo.index, g_repo.num_index, filter);
        return 0;
    }

    /* Mode 2: git diff <revA> <revB> [<file>] -> Commit A vs Commit B */
    if (nargs >= 2) {
        int ca = repo_resolve_rev(&g_repo, args[0]);
        int cb = repo_resolve_rev(&g_repo, args[1]);
        if (ca < 0 || cb < 0) {
            err_puts("fatal: bad revision '");
            err_puts(ca < 0 ? args[0] : args[1]);
            err_puts("'\n");
            return 1;
        }
        const Commit *a = &g_repo.commits[ca];
        const Commit *b = &g_repo.commits[cb];
        const char *filter = (nargs >= 3) ? args[2] : (const char *)0;
        diff_file_ref_lists(&g_repo, &g_repo.cfiles[a->first_file], a->file_count,
                                     &g_repo.cfiles[b->first_file], b->file_count, filter);
        return 0;
    }

    /* Mode 3: git diff [<file>] -> Index vs Working Tree (or single <rev> vs Index) */
    const char *filter_file = (const char *)0;
    if (nargs == 1) {
        char norm[PATH_LEN_MAX];
        normalize_tracked_path(args[0], norm);
        if (repo_index_find(&g_repo, norm) >= 0) {
            filter_file = args[0];
        } else {
            int rev_idx = repo_resolve_rev(&g_repo, args[0]);
            if (rev_idx >= 0) {
                const Commit *c = &g_repo.commits[rev_idx];
                diff_file_ref_lists(&g_repo, &g_repo.cfiles[c->first_file], c->file_count,
                                             g_repo.index, g_repo.num_index, (const char *)0);
                return 0;
            }
            filter_file = args[0];
        }
    }

    char norm_filter[PATH_LEN_MAX];
    if (filter_file) normalize_tracked_path(filter_file, norm_filter);

    for (unsigned int k = 0u; k < g_repo.num_index; ++k) {
        if (filter_file && vu_strcmp(g_repo.index[k].path, norm_filter) != 0) continue;
        int bi = repo_find_blob(&g_repo, g_repo.index[k].sha1);
        if (bi < 0) continue;
        const BlobEntry *b = &g_repo.blobs[bi];

        char resolved[VIBE_PATH_MAX];
        long fsz = 0;
        if (!resolve_readable_path(g_repo.index[k].path, resolved, &fsz)) {
            diff_buffers(g_repo.index[k].path,
                         g_repo.blob_pool + b->offset, b->size, 1,
                         (const vu_u8 *)0, 0u, 0);
            continue;
        }
        if (fsz > (long)VIBE_IO_MAX) continue;
        long got = (fsz > 0) ? vibe_read_file(resolved, g_io_buf, (unsigned int)fsz) : 0;
        if (got != fsz) continue;

        diff_buffers(g_repo.index[k].path,
                     g_repo.blob_pool + b->offset, b->size, 1,
                     g_io_buf, (vu_u32)got, 1);
    }
    return 0;
}

static int cmd_show(const char *base, int argc, char **argv) {
    if (!require_repo(base)) return 1;
    const char *rev = (argc >= 1) ? argv[0] : "HEAD";
    int cidx = repo_resolve_rev(&g_repo, rev);
    if (cidx < 0) {
        err_puts("fatal: bad object '");
        err_puts(rev);
        err_puts("'\n");
        return 1;
    }
    print_commit_show(&g_repo, cidx);
    return 0;
}

static int cmd_branch(const char *base, int argc, char **argv) {
    if (!require_repo(base)) return 1;

    /* List branches */
    if (argc == 0 || (argc == 1 && (vu_strcmp(argv[0], "-l") == 0 || vu_strcmp(argv[0], "--list") == 0))) {
        if (g_repo.head_detached) {
            char s7[8];
            sha1_to_short7(g_repo.head_commit, s7);
            out_puts("* (HEAD detached at ");
            out_puts(s7);
            out_puts(")\n");
        }
        for (unsigned int i = 0u; i < g_repo.num_branches; ++i) {
            int active = (!g_repo.head_detached && vu_strcmp(g_repo.branches[i].name, g_repo.head_branch) == 0);
            out_puts(active ? "* " : "  ");
            out_puts(g_repo.branches[i].name);
            out_putc('\n');
        }
        return 0;
    }

    /* Delete branch */
    if (vu_strcmp(argv[0], "-d") == 0 || vu_strcmp(argv[0], "-D") == 0) {
        if (argc < 2) {
            err_puts("usage: git branch -d <name>\n");
            return 2;
        }
        const char *name = argv[1];
        if (!g_repo.head_detached && vu_strcmp(name, g_repo.head_branch) == 0) {
            err_puts("error: Cannot delete branch '");
            err_puts(name);
            err_puts("' currently checked out\n");
            return 1;
        }
        int bi = repo_find_branch(&g_repo, name);
        if (bi < 0) {
            err_puts("error: branch '");
            err_puts(name);
            err_puts("' not found\n");
            return 1;
        }
        char s7[8];
        if (g_repo.branches[bi].has_commit) sha1_to_short7(g_repo.branches[bi].commit, s7);
        else str_copy(s7, sizeof(s7), "0000000");

        for (unsigned int i = (unsigned int)bi + 1u; i < g_repo.num_branches; ++i) {
            vu_memcpy(&g_repo.branches[i - 1u], &g_repo.branches[i], sizeof(Branch));
        }
        g_repo.num_branches--;

        long saved = repo_save_next(base, &g_repo, (char *)0);
        if (saved < 0) {
            err_puts("fatal: cannot save repository: ");
            err_puts(vibe_err_str(saved));
            err_puts("\n");
            return 1;
        }
        out_puts("Deleted branch ");
        out_puts(name);
        out_puts(" (was ");
        out_puts(s7);
        out_puts(").\n");
        return 0;
    }

    /* Create branch */
    const char *name = argv[0];
    const char *start_rev = (argc >= 2) ? argv[1] : "HEAD";
    if (!valid_ref_name(name)) {
        err_puts("fatal: '");
        err_puts(name);
        err_puts("' is not a valid branch name\n");
        return 1;
    }
    if (repo_find_branch(&g_repo, name) >= 0) {
        err_puts("fatal: a branch named '");
        err_puts(name);
        err_puts("' already exists\n");
        return 1;
    }
    int cidx = repo_resolve_rev(&g_repo, start_rev);
    if (cidx < 0) {
        err_puts("fatal: not a valid object name: '");
        err_puts(start_rev);
        err_puts("'\n");
        return 1;
    }
    if (g_repo.num_branches >= MAX_BRANCHES) {
        err_puts("fatal: branch limit reached\n");
        return 1;
    }

    Branch *nb = &g_repo.branches[g_repo.num_branches++];
    str_copy(nb->name, sizeof(nb->name), name);
    nb->has_commit = 1u;
    vu_memcpy(nb->commit, g_repo.commits[cidx].sha1, 20u);

    long saved = repo_save_next(base, &g_repo, (char *)0);
    if (saved < 0) {
        err_puts("fatal: cannot save repository: ");
        err_puts(vibe_err_str(saved));
        err_puts("\n");
        return 1;
    }
    return 0;
}

/* Restore a blob to VibeFS under /home/user/:
 * Uses primary path if absent, else /home/user/<stem>.restored (and .r1..r9 if needed),
 * strictly honoring VibeFS's 27-char basename limit and create-only semantics. */
static int restore_blob_to_disk(const char *tracked_path, const vu_u8 *data, vu_u32 size,
                                char saved_out[VIBE_PATH_MAX]) {
    char primary[VIBE_PATH_MAX];
    const char *bname = path_basename(tracked_path);
    if (vu_strncmp(tracked_path, "/home/user/", 11u) == 0 &&
        vu_strlen(bname) > 0u && vu_strlen(bname) <= VGIT_FS_NAME_MAX) {
        str_copy(primary, sizeof(primary), tracked_path);
    } else {
        char clean_base[VGIT_FS_NAME_MAX + 1u];
        str_copy(clean_base, sizeof(clean_base), bname);
        str_copy(primary, sizeof(primary), "/home/user/");
        str_append(primary, sizeof(primary), clean_base);
    }

    if (vibe_file_size(primary) < 0) {
        long w = vibe_save_file(primary, data, size);
        if (w == (long)size) {
            str_copy(saved_out, VIBE_PATH_MAX, primary);
            return 0;
        }
        if (w != -VIBE_EEXIST) return (int)(w < 0 ? w : -VIBE_EIO);
    }

    /* Target exists: build /home/user/<base>.restored (fitting in 27 chars). */
    const char *base_only = path_basename(primary);
    char cand[VIBE_PATH_MAX];
    unsigned int stem_max = VGIT_FS_NAME_MAX - 9u; /* len(".restored") == 9 */
    char stem[VGIT_FS_NAME_MAX + 1u];
    unsigned int slen = 0u;
    while (base_only[slen] && slen < stem_max) {
        stem[slen] = base_only[slen];
        ++slen;
    }
    stem[slen] = '\0';

    str_copy(cand, sizeof(cand), "/home/user/");
    str_append(cand, sizeof(cand), stem);
    str_append(cand, sizeof(cand), ".restored");

    long w = vibe_save_file(cand, data, size);
    if (w == (long)size) {
        str_copy(saved_out, VIBE_PATH_MAX, cand);
        return 0;
    }
    if (w != -VIBE_EEXIST) return (int)(w < 0 ? w : -VIBE_EIO);

    /* Fallback numbered slots .r1 .. .r9 if .restored also exists. */
    for (unsigned int n = 1u; n <= 9u; ++n) {
        unsigned int sm = VGIT_FS_NAME_MAX - 3u;
        slen = 0u;
        while (base_only[slen] && slen < sm) {
            stem[slen] = base_only[slen];
            ++slen;
        }
        stem[slen] = '\0';
        str_copy(cand, sizeof(cand), "/home/user/");
        str_append(cand, sizeof(cand), stem);
        str_append(cand, sizeof(cand), ".r");
        str_append_u32(cand, sizeof(cand), n);
        w = vibe_save_file(cand, data, size);
        if (w == (long)size) {
            str_copy(saved_out, VIBE_PATH_MAX, cand);
            return 0;
        }
        if (w != -VIBE_EEXIST) return (int)(w < 0 ? w : -VIBE_EIO);
    }
    return -VIBE_EEXIST;
}

static int cmd_checkout(const char *base, int argc, char **argv) {
    if (argc < 1) {
        err_puts("usage: git checkout [-b] <branch|rev> [<file>]\n");
        return 2;
    }
    if (!require_repo(base)) return 1;

    /* Bonus: git checkout -b <new-branch> [<start-rev>] */
    if (vu_strcmp(argv[0], "-b") == 0) {
        if (argc < 2) {
            err_puts("usage: git checkout -b <new-branch> [<start-rev>]\n");
            return 2;
        }
        const char *bname = argv[1];
        const char *start = (argc >= 3) ? argv[2] : "HEAD";
        if (!valid_ref_name(bname)) {
            err_puts("fatal: '");
            err_puts(bname);
            err_puts("' is not a valid branch name\n");
            return 1;
        }
        if (repo_find_branch(&g_repo, bname) >= 0) {
            err_puts("fatal: a branch named '");
            err_puts(bname);
            err_puts("' already exists\n");
            return 1;
        }
        int cidx = repo_resolve_rev(&g_repo, start);
        if (cidx < 0) {
            err_puts("fatal: not a valid object name: '");
            err_puts(start);
            err_puts("'\n");
            return 1;
        }
        if (g_repo.num_branches >= MAX_BRANCHES) {
            err_puts("fatal: branch limit reached\n");
            return 1;
        }
        Branch *nb = &g_repo.branches[g_repo.num_branches++];
        str_copy(nb->name, sizeof(nb->name), bname);
        nb->has_commit = 1u;
        vu_memcpy(nb->commit, g_repo.commits[cidx].sha1, 20u);
        g_repo.head_detached = 0u;
        str_copy(g_repo.head_branch, sizeof(g_repo.head_branch), bname);
        repo_sync_index_to_commit(&g_repo, cidx);

        long saved = repo_save_next(base, &g_repo, (char *)0);
        if (saved < 0) {
            err_puts("fatal: cannot save repository: ");
            err_puts(vibe_err_str(saved));
            err_puts("\n");
            return 1;
        }
        out_puts("Switched to a new branch '");
        out_puts(bname);
        out_puts("'\n");
        return 0;
    }

    const char *target = argv[0];
    const char *file_arg = (const char *)0;
    if (argc >= 3 && vu_strcmp(argv[1], "--") == 0) {
        file_arg = argv[2];
    } else if (argc >= 2) {
        file_arg = argv[1];
    }

    /* Form B: git checkout <branch|rev> <file> -> restore tracked file content */
    if (file_arg) {
        int cidx = repo_resolve_rev(&g_repo, target);
        if (cidx < 0) {
            err_puts("fatal: bad revision '");
            err_puts(target);
            err_puts("'\n");
            return 1;
        }
        const Commit *c = &g_repo.commits[cidx];
        char norm[PATH_LEN_MAX];
        normalize_tracked_path(file_arg, norm);
        int fi = commit_find_file(&g_repo, c, norm);
        if (fi < 0) {
            /* Also try matching by basename if user omitted /home/user/. */
            for (unsigned int i = 0u; i < c->file_count; ++i) {
                unsigned int idx = (unsigned int)c->first_file + i;
                if (vu_strcmp(path_basename(g_repo.cfiles[idx].path), path_basename(norm)) == 0) {
                    fi = (int)idx;
                    break;
                }
            }
        }
        if (fi < 0) {
            err_puts("error: pathspec '");
            err_puts(file_arg);
            err_puts("' did not match any file in ");
            err_puts(target);
            err_puts("\n");
            return 1;
        }
        int bi = repo_find_blob(&g_repo, g_repo.cfiles[fi].sha1);
        if (bi < 0) {
            err_puts("fatal: missing blob object\n");
            return 1;
        }
        const BlobEntry *b = &g_repo.blobs[bi];
        char restored_path[VIBE_PATH_MAX];
        int rc = restore_blob_to_disk(g_repo.cfiles[fi].path,
                                      g_repo.blob_pool + b->offset, b->size,
                                      restored_path);
        if (rc < 0) {
            err_puts("fatal: cannot restore '");
            err_puts(file_arg);
            err_puts("': ");
            err_puts(vibe_err_str(rc));
            err_puts("\n");
            return 1;
        }
        out_puts("Restored ");
        out_puts(g_repo.cfiles[fi].path);
        out_puts(" -> ");
        out_puts(restored_path);
        out_puts(" (");
        out_put_u32(b->size);
        out_puts(" bytes)\n");
        return 0;
    }

    /* Form A: git checkout <branch|rev> -> switch branch or detach HEAD */
    int bi = repo_find_branch(&g_repo, target);
    if (bi >= 0) {
        g_repo.head_detached = 0u;
        str_copy(g_repo.head_branch, sizeof(g_repo.head_branch), g_repo.branches[bi].name);
        int cidx = g_repo.branches[bi].has_commit ? repo_find_commit(&g_repo, g_repo.branches[bi].commit) : -1;
        repo_sync_index_to_commit(&g_repo, cidx);

        long saved = repo_save_next(base, &g_repo, (char *)0);
        if (saved < 0) {
            err_puts("fatal: cannot save repository: ");
            err_puts(vibe_err_str(saved));
            err_puts("\n");
            return 1;
        }
        out_puts("Switched to branch '");
        out_puts(target);
        out_puts("'\n");
        return 0;
    }

    int cidx = repo_resolve_rev(&g_repo, target);
    if (cidx >= 0) {
        g_repo.head_detached = 1u;
        vu_memcpy(g_repo.head_commit, g_repo.commits[cidx].sha1, 20u);
        repo_sync_index_to_commit(&g_repo, cidx);

        long saved = repo_save_next(base, &g_repo, (char *)0);
        if (saved < 0) {
            err_puts("fatal: cannot save repository: ");
            err_puts(vibe_err_str(saved));
            err_puts("\n");
            return 1;
        }
        char s7[8];
        sha1_to_short7(g_repo.commits[cidx].sha1, s7);
        out_puts("Note: switching to '");
        out_puts(target);
        out_puts("'.\nHEAD is now at ");
        out_puts(s7);
        out_putc(' ');
        print_first_line(g_repo.commits[cidx].msg);
        out_putc('\n');
        return 0;
    }

    err_puts("error: pathspec '");
    err_puts(target);
    err_puts("' did not match any branch or commit\n");
    return 1;
}

static int cmd_tag(const char *base, int argc, char **argv) {
    if (!require_repo(base)) return 1;

    if (argc == 0 || (argc == 1 && vu_strcmp(argv[0], "-l") == 0)) {
        for (unsigned int i = 0u; i < g_repo.num_tags; ++i) {
            out_puts(g_repo.tags[i].name);
            out_putc('\n');
        }
        return 0;
    }

    if (vu_strcmp(argv[0], "-d") == 0) {
        if (argc < 2) {
            err_puts("usage: git tag -d <name>\n");
            return 2;
        }
        int ti = repo_find_tag(&g_repo, argv[1]);
        if (ti < 0) {
            err_puts("error: tag '");
            err_puts(argv[1]);
            err_puts("' not found\n");
            return 1;
        }
        for (unsigned int i = (unsigned int)ti + 1u; i < g_repo.num_tags; ++i) {
            vu_memcpy(&g_repo.tags[i - 1u], &g_repo.tags[i], sizeof(Tag));
        }
        g_repo.num_tags--;
        long saved = repo_save_next(base, &g_repo, (char *)0);
        if (saved < 0) {
            err_puts("fatal: cannot save repository: ");
            err_puts(vibe_err_str(saved));
            err_puts("\n");
            return 1;
        }
        out_puts("Deleted tag '");
        out_puts(argv[1]);
        out_puts("'\n");
        return 0;
    }

    const char *name = argv[0];
    const char *rev = (argc >= 2) ? argv[1] : "HEAD";
    if (!valid_ref_name(name)) {
        err_puts("fatal: '");
        err_puts(name);
        err_puts("' is not a valid tag name\n");
        return 1;
    }
    if (repo_find_tag(&g_repo, name) >= 0) {
        err_puts("fatal: tag '");
        err_puts(name);
        err_puts("' already exists\n");
        return 1;
    }
    int cidx = repo_resolve_rev(&g_repo, rev);
    if (cidx < 0) {
        err_puts("fatal: Failed to resolve '");
        err_puts(rev);
        err_puts("' as a valid commit\n");
        return 1;
    }
    if (g_repo.num_tags >= MAX_TAGS) {
        err_puts("fatal: tag limit reached\n");
        return 1;
    }
    Tag *t = &g_repo.tags[g_repo.num_tags++];
    str_copy(t->name, sizeof(t->name), name);
    vu_memcpy(t->commit, g_repo.commits[cidx].sha1, 20u);

    long saved = repo_save_next(base, &g_repo, (char *)0);
    if (saved < 0) {
        err_puts("fatal: cannot save repository: ");
        err_puts(vibe_err_str(saved));
        err_puts("\n");
        return 1;
    }
    return 0;
}

static int cmd_ls_files(const char *base) {
    if (!require_repo(base)) return 1;

    for (unsigned int i = 0u; i < g_repo.num_index; ++i) {
        char s7[8];
        sha1_to_short7(g_repo.index[i].sha1, s7);
        int bi = repo_find_blob(&g_repo, g_repo.index[i].sha1);
        vu_u32 sz = (bi >= 0) ? g_repo.blobs[bi].size : 0u;
        out_puts("100644 ");
        out_puts(s7);
        out_putc(' ');
        out_put_u32_padded(sz, 7u);
        out_putc(' ');
        out_puts(g_repo.index[i].path);
        out_putc('\n');
    }
    return 0;
}

/* -------------------------------------------------------------------------
 * Self-Test Suite (--self-test)
 * ------------------------------------------------------------------------- */

static int st_fail(const char *msg) {
    out_capture_end();
    err_puts("git: self-test FAILED: ");
    err_puts(msg);
    err_puts("\n");
    return 1;
}

static int st_check_sha1_raw(const char *input, unsigned long len, const char *expected) {
    Sha1Ctx ctx;
    vu_u8 d[20];
    char hex[41];
    sha1_init(&ctx);
    sha1_update(&ctx, input, len);
    sha1_final(&ctx, d);
    sha1_to_hex(d, hex);
    return vu_strcmp(hex, expected) == 0;
}

static int st_check_git_blob(const char *input, unsigned long len, const char *expected) {
    vu_u8 d[20];
    char hex[41];
    git_hash_object_buf("blob", input, len, d);
    sha1_to_hex(d, hex);
    return vu_strcmp(hex, expected) == 0;
}

static int run_self_test(void) {
    /* 1. Verify authentic RFC 3174 SHA-1 raw vectors */
    if (!st_check_sha1_raw("", 0u, "da39a3ee5e6b4b0d3255bfef95601890afd80709"))
        return st_fail("SHA-1 empty vector mismatch");
    if (!st_check_sha1_raw("abc", 3u, "a9993e364706816aba3e25717850c26c9cd0d89d"))
        return st_fail("SHA-1 'abc' vector mismatch");
    if (!st_check_sha1_raw("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56u,
                           "84983e441c3bd26ebaae4aa1f95129e5e54670f1"))
        return st_fail("SHA-1 56-byte NIST multi-block vector mismatch");

    /* 2. Verify exact Git blob SHA-1 vectors (matching `git hash-object --stdin`) */
    static const char hello_v1[] = "Hello, VibeOS\n";
    if (!st_check_git_blob(hello_v1, 14u, "eea8d3a8353e1dbfdde7898604b2c5e62f309c14"))
        return st_fail("Git blob 'Hello, VibeOS\\n' SHA-1 mismatch");
    if (!st_check_git_blob("", 0u, "e69de29bb2d1d6434b8b29ae775ad8c2e48c5391"))
        return st_fail("Git empty blob SHA-1 mismatch");
    if (!st_check_git_blob("abc", 3u, "f2ba8f84ab5c1bce84a7b441cb1959cfc7093b7f"))
        return st_fail("Git 'abc' blob SHA-1 mismatch");

    /* Verify streaming SHA-1 across split chunks */
    {
        Sha1Ctx sctx;
        vu_u8 d[20];
        char hex[41];
        git_sha1_begin_object(&sctx, "blob", 14u);
        sha1_update(&sctx, hello_v1 + 0, 1u);
        sha1_update(&sctx, hello_v1 + 1, 5u);
        sha1_update(&sctx, hello_v1 + 6, 8u);
        sha1_final(&sctx, d);
        sha1_to_hex(d, hex);
        if (vu_strcmp(hex, "eea8d3a8353e1dbfdde7898604b2c5e62f309c14") != 0)
            return st_fail("Streaming SHA-1 mismatch");
    }

    /* 3. End-to-end repo lifecycle:
     *    init -> add -> commit -> persist/reload rev A ->
     *    modify -> diff -> commit -> branch feat -> checkout feat -> commit ->
     *    log -> tag v1.0 -> checkout main -> persist/reload rev B -> show */
    char test_base[VIBE_PATH_MAX];
    make_repo_base_path("git-test", test_base);

    /* init */
    repo_init_empty(&g_repo);
    if (g_repo.num_branches != 1u || vu_strcmp(g_repo.head_branch, "main") != 0)
        return st_fail("init state invalid");

    /* add hello.txt & README.md */
    vu_u8 blob_hello1[20], blob_readme[20];
    static const char readme_txt[] = "VibeOS Native Git\nSecond line\n";
    if (repo_put_blob(&g_repo, (const vu_u8 *)hello_v1, 14u, blob_hello1) < 0)
        return st_fail("put_blob hello_v1 failed");
    if (repo_put_blob(&g_repo, (const vu_u8 *)readme_txt, (vu_u32)vu_strlen(readme_txt), blob_readme) < 0)
        return st_fail("put_blob readme failed");
    {
        char hhex[41];
        sha1_to_hex(blob_hello1, hhex);
        if (vu_strcmp(hhex, "eea8d3a8353e1dbfdde7898604b2c5e62f309c14") != 0)
            return st_fail("staged blob SHA-1 mismatch");
    }
    if (!repo_index_set(&g_repo, "hello.txt", blob_hello1) ||
        !repo_index_set(&g_repo, "README.md", blob_readme))
        return st_fail("index_set failed");

    /* commit #1 on main */
    int c1 = repo_create_commit(&g_repo, DEFAULT_AUTHOR, "Initial commit", 0);
    if (c1 != 0) return st_fail("commit #1 failed");
    vu_u8 c1_sha1[20];
    vu_memcpy(c1_sha1, g_repo.commits[c1].sha1, 20u);

    /* Verify CRC-32 corruption detection in pack format */
    {
        unsigned int plen = 0u;
        if (!repo_pack_serialize(&g_repo, g_pack_buf, sizeof(g_pack_buf), &plen))
            return st_fail("pack serialize failed");
        g_pack_buf[plen - 1u] ^= 0x01u;
        if (repo_pack_deserialize(&g_repo, g_pack_buf, plen))
            return st_fail("CRC-32 failed to reject corrupted pack");
        g_pack_buf[plen - 1u] ^= 0x01u;
        if (!repo_pack_deserialize(&g_repo, g_pack_buf, plen))
            return st_fail("valid pack deserialize failed");
    }

    /* Persist revision #1 to VibeFS (/home/user/git-test.vgit*) and reload */
    long rev1 = repo_save_next(test_base, &g_repo, (char *)0);
    if (rev1 < 0) return st_fail("vibe_save_file rev1 failed");

    repo_clear(&g_repo);
    int loaded1 = repo_load_latest(test_base, &g_repo, (char *)0);
    if (loaded1 != (int)rev1) return st_fail("vibe_read_file rev1 reload mismatch");
    if (g_repo.num_commits != 1u || !sha1_eq(g_repo.commits[0].sha1, c1_sha1))
        return st_fail("reloaded commit #1 mismatch");

    /* modify hello.txt + unified diff check */
    static const char hello_v2[] = "Hello, VibeOS\nNative Git works!\n";
    vu_u8 blob_hello2[20];
    if (repo_put_blob(&g_repo, (const vu_u8 *)hello_v2, (vu_u32)vu_strlen(hello_v2), blob_hello2) < 0)
        return st_fail("put_blob hello_v2 failed");
    if (!repo_index_set(&g_repo, "hello.txt", blob_hello2))
        return st_fail("index update hello.txt failed");

    static char cap[4096];
    out_capture_begin(cap, sizeof(cap));
    diff_file_ref_lists(&g_repo, &g_repo.cfiles[g_repo.commits[0].first_file],
                        g_repo.commits[0].file_count,
                        g_repo.index, g_repo.num_index, (const char *)0);
    out_capture_end();
    if (!str_contains(cap, "--- a/hello.txt") ||
        !str_contains(cap, "+++ b/hello.txt") ||
        !str_contains(cap, "@@ -1,1 +1,2 @@") ||
        !str_contains(cap, "+Native Git works!")) {
        return st_fail("unified diff output verification failed");
    }

    /* commit #2 on main */
    int c2 = repo_create_commit(&g_repo, DEFAULT_AUTHOR, "Update hello.txt", 0);
    if (c2 != 1 || !g_repo.commits[c2].has_parent || !sha1_eq(g_repo.commits[c2].parent, c1_sha1))
        return st_fail("commit #2 parent link invalid");
    vu_u8 c2_sha1[20];
    vu_memcpy(c2_sha1, g_repo.commits[c2].sha1, 20u);

    /* branch feat + checkout feat */
    Branch *bf = &g_repo.branches[g_repo.num_branches++];
    str_copy(bf->name, sizeof(bf->name), "feat");
    bf->has_commit = 1u;
    vu_memcpy(bf->commit, c2_sha1, 20u);
    str_copy(g_repo.head_branch, sizeof(g_repo.head_branch), "feat");
    repo_sync_index_to_commit(&g_repo, c2);

    /* add feat.c + commit #3 on feat */
    static const char feat_src[] = "int main(void) { return 0; }\n";
    vu_u8 blob_feat[20];
    if (repo_put_blob(&g_repo, (const vu_u8 *)feat_src, (vu_u32)vu_strlen(feat_src), blob_feat) < 0)
        return st_fail("put_blob feat.c failed");
    if (!repo_index_set(&g_repo, "feat.c", blob_feat))
        return st_fail("index_set feat.c failed");
    int c3 = repo_create_commit(&g_repo, DEFAULT_AUTHOR, "Add feat.c", 0);
    if (c3 != 2 || !sha1_eq(g_repo.commits[c3].parent, c2_sha1))
        return st_fail("commit #3 on feat failed");
    vu_u8 c3_sha1[20];
    vu_memcpy(c3_sha1, g_repo.commits[c3].sha1, 20u);

    /* Verify log chain walk from feat: c3 -> c2 -> c1 */
    {
        int cur = repo_resolve_rev(&g_repo, "HEAD");
        int depth = 0;
        while (cur >= 0 && depth < 10) {
            if (depth == 0 && !sha1_eq(g_repo.commits[cur].sha1, c3_sha1)) return st_fail("log[0] != c3");
            if (depth == 1 && !sha1_eq(g_repo.commits[cur].sha1, c2_sha1)) return st_fail("log[1] != c2");
            if (depth == 2 && !sha1_eq(g_repo.commits[cur].sha1, c1_sha1)) return st_fail("log[2] != c1");
            ++depth;
            if (!g_repo.commits[cur].has_parent) break;
            cur = repo_find_commit(&g_repo, g_repo.commits[cur].parent);
        }
        if (depth != 3) return st_fail("log parent chain depth != 3");
    }

    /* tag v1.0 at feat (c3) */
    Tag *tv = &g_repo.tags[g_repo.num_tags++];
    str_copy(tv->name, sizeof(tv->name), "v1.0");
    vu_memcpy(tv->commit, c3_sha1, 20u);
    if (repo_resolve_rev(&g_repo, "v1.0") != c3 || repo_resolve_rev(&g_repo, "v1.0~2") != c1)
        return st_fail("tag/parent rev resolution failed");

    /* checkout main */
    str_copy(g_repo.head_branch, sizeof(g_repo.head_branch), "main");
    repo_sync_index_to_commit(&g_repo, repo_resolve_rev(&g_repo, "main"));
    if (repo_head_commit_idx(&g_repo) != c2 || repo_index_find(&g_repo, "feat.c") >= 0)
        return st_fail("checkout main failed to restore index");

    /* Persist revision #2 to next monotonic slot (/home/user/git-test.vgit.<rev>) and reload */
    long rev2 = repo_save_next(test_base, &g_repo, (char *)0);
    if (rev2 < 0 || rev2 <= rev1) return st_fail("monotonic rev2 save failed");

    repo_clear(&g_repo);
    int loaded2 = repo_load_latest(test_base, &g_repo, (char *)0);
    if (loaded2 != (int)rev2) return st_fail("rev2 reload mismatch");
    if (vu_strcmp(g_repo.head_branch, "main") != 0 ||
        repo_resolve_rev(&g_repo, "main") != c2 ||
        repo_resolve_rev(&g_repo, "feat") != c3 ||
        repo_resolve_rev(&g_repo, "v1.0") != c3 ||
        g_repo.num_commits != 3u || g_repo.num_blobs != 4u) {
        return st_fail("persisted rev2 state verification failed");
    }

    /* show v1.0 into capture buffer and verify metadata + diff */
    out_capture_begin(cap, sizeof(cap));
    print_commit_show(&g_repo, repo_resolve_rev(&g_repo, "v1.0"));
    out_capture_end();
    {
        char c3_hex[41];
        sha1_to_hex(c3_sha1, c3_hex);
        if (!str_contains(cap, c3_hex) ||
            !str_contains(cap, "Add feat.c") ||
            !str_contains(cap, " A feat.c") ||
            !str_contains(cap, "+int main(void) { return 0; }")) {
            return st_fail("show v1.0 verification failed");
        }
    }

    out_puts("git: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point
 * ------------------------------------------------------------------------- */

int main(int argc, char **argv) {
    out_init(1u);

    const char *opt_c = (const char *)0;
    int argi = 1;

    while (argi < argc) {
        if (vu_strcmp(argv[argi], "-C") == 0 || vu_strcmp(argv[argi], "--git-dir") == 0) {
            if (argi + 1 >= argc) {
                err_puts("fatal: -C requires a repository name\n");
                return 2;
            }
            opt_c = argv[argi + 1];
            argi += 2;
        } else if (vu_strcmp(argv[argi], "--version") == 0) {
            out_puts(GIT_VERSION_STR);
            out_flush();
            return 0;
        } else if (vu_strcmp(argv[argi], "--help") == 0 || vu_strcmp(argv[argi], "-h") == 0) {
            print_usage();
            out_flush();
            return 0;
        } else if (vu_strcmp(argv[argi], "--self-test") == 0) {
            int rc = run_self_test();
            out_flush();
            return rc;
        } else {
            break;
        }
    }

    if (argi >= argc) {
        print_usage();
        out_flush();
        return 2;
    }

    const char *cmd = argv[argi];
    int sub_argc = argc - (argi + 1);
    char **sub_argv = argv + (argi + 1);

    if (vu_strcmp(cmd, "help") == 0) {
        print_usage();
        out_flush();
        return 0;
    }

    char repo_base[VIBE_PATH_MAX];
    if (!make_repo_base_path(opt_c, repo_base)) {
        err_puts("fatal: repository name too long for VibeFS\n");
        return 1;
    }

    int rc = 0;
    if (vu_strcmp(cmd, "init") == 0) {
        rc = cmd_init(opt_c, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "hash-object") == 0) {
        rc = cmd_hash_object(repo_base, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "add") == 0) {
        rc = cmd_add(repo_base, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "status") == 0) {
        rc = cmd_status(repo_base);
    } else if (vu_strcmp(cmd, "commit") == 0) {
        rc = cmd_commit(repo_base, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "log") == 0) {
        rc = cmd_log(repo_base, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "diff") == 0) {
        rc = cmd_diff(repo_base, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "show") == 0) {
        rc = cmd_show(repo_base, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "branch") == 0) {
        rc = cmd_branch(repo_base, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "checkout") == 0) {
        rc = cmd_checkout(repo_base, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "tag") == 0) {
        rc = cmd_tag(repo_base, sub_argc, sub_argv);
    } else if (vu_strcmp(cmd, "ls-files") == 0) {
        rc = cmd_ls_files(repo_base);
    } else {
        err_puts("git: '");
        err_puts(cmd);
        err_puts("' is not a git command. See 'git --help'.\n");
        rc = 2;
    }

    out_flush();
    return rc;
}
