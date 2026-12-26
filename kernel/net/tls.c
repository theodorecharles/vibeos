#include "tls.h"
#include "anchors.h"
#include "runtime.h"

br_ssl_client_context tls_client;
static br_x509_minimal_context validator;
static unsigned char record_buffers[BR_SSL_BUFSIZE_BIDI];

static unsigned char cmos(unsigned char reg)
{
    unsigned char value;
    __asm__ volatile ("outb %0,$0x70" : : "a"(reg));
    __asm__ volatile ("inb $0x71,%0" : "=a"(value));
    return value;
}
static int decimal(unsigned char value, int binary)
{
    if (binary) return value;
    return (value >> 4) * 10 + (value & 15);
}
static int rtc_time(uint32_t *days, uint32_t *seconds)
{
    const unsigned char regs[] = {0, 2, 4, 7, 8, 9, 0x32, 0x0b};
    unsigned char a[sizeof(regs)], b[sizeof(regs)];
    int stable = 0;
    for (int tries = 0; tries < 100 && !stable; tries++) {
        if (cmos(0x0a) & 128) continue;
        for (unsigned i = 0; i < sizeof(regs); i++) a[i] = cmos(regs[i]);
        if (cmos(0x0a) & 128) continue;
        for (unsigned i = 0; i < sizeof(regs); i++) b[i] = cmos(regs[i]);
        stable = !memcmp(a, b, sizeof(a)) && !(cmos(0x0a) & 128);
    }
    if (!stable) return 0;
    int binary = a[7] & 4;
    int second = decimal(a[0], binary), minute = decimal(a[1], binary);
    int hour = decimal(a[2] & 127, binary), day = decimal(a[3], binary), month = decimal(a[4], binary);
    int century = decimal(a[6], binary);
    if (!century || a[6] == 255) century = 20; /* Some BIOSes omit the century register. */
    int year = century * 100 + decimal(a[5], binary);
    int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    const unsigned char month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (!(a[7] & 2)) hour = hour % 12 + ((a[2] & 128) ? 12 : 0);
    if (year < 2000 || year > 2199 || month < 1 || month > 12 || day < 1 ||
        day > month_days[month - 1] + (month == 2 && leap) || hour > 23 || minute > 59 || second > 59) return 0;
    *days = year * 365 + (year + 3) / 4 - (year + 99) / 100 + (year + 399) / 400 + day - 1;
    for (int m = 1; m < month; m++) *days += month_days[m - 1] + (m == 2 && leap);
    *seconds = (unsigned)((hour * 60 + minute) * 60 + second);
    return 1;
}
static int entropy(unsigned words[8])
{
    unsigned eax = 1, ebx, ecx, edx;
    __asm__ volatile ("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    if (!(ecx & (1u << 30))) return 0;
    for (int i = 0; i < 8; i++) {
        unsigned char valid;
        int tries = 10;
        do { __asm__ volatile ("rdrand %0; setc %1" : "=r"(words[i]), "=qm"(valid) : : "cc"); }
        while (!valid && --tries);
        if (!valid) return 0;
    }
    return 1;
}
const char *tls_start(const char *hostname)
{
    static const uint16_t suites[] = {
        BR_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256, BR_TLS_ECDHE_RSA_WITH_CHACHA20_POLY1305_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, BR_TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256,
        BR_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, BR_TLS_ECDHE_RSA_WITH_AES_256_GCM_SHA384
    };
    const br_hash_class *hashes[] = {&br_sha256_vtable, &br_sha384_vtable, &br_sha512_vtable};
    uint32_t days, seconds;
    unsigned seed[8];
    if (!rtc_time(&days, &seconds)) return "Invalid VM date/time; check the hardware clock";
    if (!entropy(seed)) return "HTTPS needs secure randomness; enable CPU RDRAND";
    br_ssl_client_zero(&tls_client);
    br_ssl_engine_context *eng = &tls_client.eng;
    br_ssl_engine_set_versions(eng, BR_TLS12, BR_TLS12);
    br_ssl_engine_set_suites(eng, suites, sizeof(suites) / sizeof(suites[0]));
    br_x509_minimal_init(&validator, &br_sha256_vtable, TAs, TAs_NUM);
    br_ssl_engine_set_default_rsavrfy(eng);
    br_ssl_engine_set_default_ecdsa(eng);
    br_x509_minimal_set_rsa(&validator, br_ssl_engine_get_rsavrfy(eng));
    br_x509_minimal_set_ecdsa(&validator, br_ssl_engine_get_ec(eng), br_ssl_engine_get_ecdsa(eng));
    for (int i = 0; i < 3; i++) {
        br_ssl_engine_set_hash(eng, br_sha256_ID + i, hashes[i]);
        br_x509_minimal_set_hash(&validator, br_sha256_ID + i, hashes[i]);
    }
    br_x509_minimal_set_time(&validator, days, seconds);
    br_ssl_engine_set_x509(eng, &validator.vtable);
    br_ssl_engine_set_prf_sha256(eng, br_tls12_sha256_prf);
    br_ssl_engine_set_prf_sha384(eng, br_tls12_sha384_prf);
    br_ssl_engine_set_default_aes_gcm(eng);
    br_ssl_engine_set_default_chapol(eng);
    br_ssl_engine_add_flags(eng, BR_OPT_NO_RENEGOTIATION);
    br_ssl_engine_set_buffer(eng, record_buffers, sizeof(record_buffers), 1);
    br_ssl_engine_inject_entropy(eng, seed, sizeof(seed));
    memset(seed, 0, sizeof(seed));
    if (!br_ssl_client_reset(&tls_client, hostname, 0)) return "TLS initialization failed";
    return NULL;
}
const char *tls_error(void)
{
    switch (br_ssl_engine_last_error(&tls_client.eng)) {
    case BR_ERR_X509_NOT_TRUSTED: return "Certificate is not trusted; HTTPS stopped";
    case BR_ERR_X509_EXPIRED: return "Certificate outside its validity dates; check VM UTC time";
    case BR_ERR_X509_BAD_SERVER_NAME: return "Certificate does not match this host";
    case BR_ERR_X509_BAD_SIGNATURE: return "Invalid certificate signature";
    case BR_ERR_UNSUPPORTED_VERSION: return "Server does not support this TLS 1.2 client";
    default: return "TLS handshake or record validation failed";
    }
}
