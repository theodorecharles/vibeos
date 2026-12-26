#ifndef VIBE_UTIL_H
#define VIBE_UTIL_H

#include "vibe.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned char vu_u8;
typedef unsigned short vu_u16;
typedef unsigned int vu_u32;
typedef unsigned long long vu_u64;
typedef long long vu_i64;

static inline unsigned long vu_strlen(const char *s) {
    unsigned long n = 0;
    while (s && s[n]) ++n;
    return n;
}

static inline int vu_strcmp(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return (unsigned char)*a - (unsigned char)*b;
}

static inline int vu_strncmp(const char *a, const char *b, unsigned long n) {
    for (unsigned long i = 0; i < n; ++i) {
        if (a[i] != b[i] || !a[i]) return (unsigned char)a[i] - (unsigned char)b[i];
    }
    return 0;
}

static inline char vu_tolower(char c) {
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static inline char vu_toupper(char c) {
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

static inline int vu_stricmp(const char *a, const char *b) {
    while (*a && vu_tolower(*a) == vu_tolower(*b)) { ++a; ++b; }
    return (unsigned char)vu_tolower(*a) - (unsigned char)vu_tolower(*b);
}

static inline void vu_memcpy(void *dst, const void *src, unsigned long n) {
    vu_u8 *d = (vu_u8 *)dst;
    const vu_u8 *s = (const vu_u8 *)src;
    for (unsigned long i = 0; i < n; ++i) d[i] = s[i];
}

static inline void vu_memset(void *dst, int val, unsigned long n) {
    vu_u8 *d = (vu_u8 *)dst;
    for (unsigned long i = 0; i < n; ++i) d[i] = (vu_u8)val;
}

static inline int vu_memcmp(const void *a, const void *b, unsigned long n) {
    const vu_u8 *x = (const vu_u8 *)a, *y = (const vu_u8 *)b;
    for (unsigned long i = 0; i < n; ++i)
        if (x[i] != y[i]) return (int)x[i] - (int)y[i];
    return 0;
}

static inline void vu_putc(char c) {
    vibe_write(1, &c, 1);
}

static inline void vu_print_n(const char *s, unsigned long n) {
    unsigned long off = 0;
    while (off < n) {
        unsigned chunk = (n - off > VIBE_IO_MAX) ? VIBE_IO_MAX : (unsigned)(n - off);
        vibe_write(1, s + off, chunk);
        off += chunk;
    }
}

static inline void vu_print_i64(vu_i64 v) {
    if (v < 0) {
        vu_putc('-');
        vibe_print_uint((unsigned long)(-(vu_u64)v));
    } else {
        vibe_print_uint((unsigned long)v);
    }
}

static inline void vu_print_hex(vu_u64 v, int width) {
    static const char hex[] = "0123456789abcdef";
    char buf[16];
    int n = 0;
    do {
        buf[n++] = hex[v & 15u];
        v >>= 4;
    } while (v && n < 16);
    while (n < width && n < 16) buf[n++] = '0';
    for (int i = n - 1; i >= 0; --i) vu_putc(buf[i]);
}

static inline int vu_parse_i64(const char *s, vu_i64 *out) {
    if (!s || !*s) return 0;
    int neg = 0;
    if (*s == '-') { neg = 1; ++s; }
    else if (*s == '+') ++s;
    if (!*s) return 0;
    vu_u64 base = 10;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { base = 16; s += 2; }
    else if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) { base = 2; s += 2; }
    if (!*s) return 0;
    vu_u64 val = 0;
    while (*s) {
        int d = -1;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = 10 + (*s - 'a');
        else if (*s >= 'A' && *s <= 'F') d = 10 + (*s - 'A');
        if (d < 0 || (vu_u64)d >= base) return 0;
        val = val * base + (vu_u64)d;
        ++s;
    }
    *out = neg ? -(vu_i64)val : (vu_i64)val;
    return 1;
}

static inline vu_u32 vu_crc32_update(vu_u32 prev, const void *data, unsigned long len) {
    static const vu_u32 table[16] = {
        0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
        0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
        0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
        0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu
    };
    const vu_u8 *p = (const vu_u8 *)data;
    vu_u32 crc = ~prev;
    while (len--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ table[crc & 15u];
        crc = (crc >> 4) ^ table[crc & 15u];
    }
    return ~crc;
}

/* Stream an entire VibeFS or AppFS file into vibe_alloc'd memory (+1 NUL). */
static inline char *vu_read_all(const char *path, unsigned long *size_out) {
    long sz = vibe_file_size(path);
    if (sz < 0) return (char *)0;
    if (sz > 16 * 1024 * 1024) return (char *)0;
    unsigned alloc_sz = (unsigned)sz + 1u;
    char *buf = (char *)vibe_alloc(alloc_sz);
    if (!buf) return (char *)0;
    unsigned off = 0;
    while (off < (unsigned)sz) {
        unsigned want = (unsigned)sz - off;
        if (want > VIBE_IO_MAX) want = VIBE_IO_MAX;
        long got = vibe_pread_file(path, buf + off, want, off);
        if (got <= 0) return (char *)0;
        off += (unsigned)got;
    }
    buf[sz] = 0;
    if (size_out) *size_out = (unsigned long)sz;
    return buf;
}

#ifdef __cplusplus
}
#endif
#endif
