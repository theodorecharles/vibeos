/* Local credentials live outside every VibeFS volume. The drive is neither
 * encrypted nor authenticated against a party with raw disk access. */
#include "../third_party/bearssl/inc/bearssl_hmac.h"

#define ACCOUNT_FIRST_LBA 3584u
#define ACCOUNT_SECTORS 128u
#define ACCOUNT_LIMIT 3
#define ACCOUNT_NAME_MAX 20
#define ACCOUNT_PASSWORD_MIN 8
#define ACCOUNT_PASSWORD_MAX 64
#define ACCOUNT_ROUNDS 600000u

static void account_wipe(void *ptr, u32 size)
{
    volatile u8 *p = ptr;
    while (size--) *p++ = 0;
}

/* PBKDF2-HMAC-SHA256, one 32-byte output block. The HMAC key schedule
 * depends on the password only, so it is shared by all the iterations. */
static void account_derive(const char *password, u32 len, const u8 salt[32],
    u32 rounds, u8 digest[32])
{
    const u8 block[] = { 0, 0, 0, 1 };
    br_hmac_key_context key;
    br_hmac_context mac;
    u8 u[32];
    br_hmac_key_init(&key, &br_sha256_vtable, password, len);
    br_hmac_init(&mac, &key, sizeof(u));
    br_hmac_update(&mac, salt, 32);
    br_hmac_update(&mac, block, sizeof(block));
    br_hmac_out(&mac, u);
    memcpy(digest, u, sizeof(u));
    for (u32 n = 1; n < rounds; ++n) {
        br_hmac_init(&mac, &key, sizeof(u));
        br_hmac_update(&mac, u, sizeof(u));
        br_hmac_out(&mac, u);
        for (u32 i = 0; i < sizeof(u); ++i) digest[i] ^= u[i];
    }
    account_wipe(&key, sizeof(key));
    account_wipe(&mac, sizeof(mac));
    account_wipe(u, sizeof(u));
}

/* Append-only journal. Each account has a credential sector and a commit
 * marker at opposite ends of the reservation. The index is also its home
 * volume selector. Never reuse a slot, even if its contents are invalid. */
struct AccountRecord {
    u8 magic[8];
    u32 sequence, rounds;
    u8 previous[32];
    char name[24];
    u8 salt[32], verifier[32];
    u8 reserved[344];
    u8 checksum[32];
};
_Static_assert(sizeof(struct AccountRecord) == 512, "account sector size");
_Static_assert(offsetof(struct AccountRecord, checksum) == 480, "account checksum");
static const u8 account_magic[8] = { 'V', 'I', 'B', 'E', 'A', 'C', 'C', 1 };
static struct AccountRecord account_records[ACCOUNT_LIMIT];
static int account_total = -1;
static int account_signed_in = -1, account_locked_user = -1;
static u32 account_failed_at[ACCOUNT_LIMIT];
static u8 account_failures[ACCOUNT_LIMIT];

static int account_count(void) { return account_total; }
static int account_current(void) { return account_signed_in; }
static const char *account_name(int index)
{
    return index >= 0 && index < account_total ? account_records[index].name : "";
}

static void account_lock(void)
{
    if (account_signed_in >= 0) account_locked_user = account_signed_in;
    account_signed_in = -1;
}

static int account_zero(const void *data, u32 len)
{
    const u8 *p = data;
    while (len--) if (*p++) return 0;
    return 1;
}

static int account_valid_name(const char *name)
{
    if (!name || !name[0]) return 0;
    for (int i = 0; i <= ACCOUNT_NAME_MAX; ++i) {
        char c = name[i];
        if (!c) return 1;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) continue;
        if (!i || (c != '-' && c != '.' && c != '_')) return 0;
    }
    return 0;
}

static int account_password_length(const char *password)
{
    if (!password) return 0;
    for (int i = 0; i <= ACCOUNT_PASSWORD_MAX; ++i) {
        u8 c = password[i];
        if (!c) return i;
        if (c < 32 || c > 126) return 0;
    }
    return 0;
}

static u8 rtc_read(u8 reg);

/* Public, per-account salts only. Some guests do not expose RDRAND. Mix
 * timing variation across RTC reads and the creation context for uniqueness
 * there. This fallback must never be used to generate secret keys or tokens. */
static void account_salt(struct AccountRecord *record)
{
    br_sha256_context hash;
    br_sha256_init(&hash);
    br_sha256_update(&hash, record, offsetof(struct AccountRecord, salt));
    u32 a = 1, b, c, d;
    __asm__ volatile ("cpuid" : "+a"(a), "=b"(b), "=c"(c), "=d"(d));
    int words = 0;
    if (c & (1u << 30)) {
        for (; words < 8; ++words) {
            u32 word;
            int ok;
            for (int n = 0; n < 10; ++n) {
                __asm__ volatile ("rdrand %0" : "=r"(word), "=@ccc"(ok));
                if (ok) break;
            }
            if (!ok) break;
            br_sha256_update(&hash, &word, sizeof(word));
        }
    }
    const u8 regs[] = { 0, 2, 4, 7, 8, 9 };
    for (int n = 0; n < (words == 8 ? 6 : 96); ++n) {
        u32 sample[4];
        sample[0] = rtc_read(regs[n % sizeof(regs)]);
        sample[1] = platform_ticks_ms();
        __asm__ volatile ("rdtsc" : "=a"(sample[2]), "=d"(sample[3]));
        br_sha256_update(&hash, sample, sizeof(sample));
    }
    br_sha256_out(&hash, record->salt);
    account_wipe(&hash, sizeof(hash));
}

static void account_checksum(const struct AccountRecord *record, u8 checksum[32])
{
    br_sha256_context hash;
    br_sha256_init(&hash);
    br_sha256_update(&hash, record, offsetof(struct AccountRecord, checksum));
    br_sha256_out(&hash, checksum);
    account_wipe(&hash, sizeof(hash));
}

static int account_record_valid(const struct AccountRecord *r, u32 index)
{
    if (memcmp(r->magic, account_magic, sizeof(account_magic)) ||
        r->sequence != index + 1 || r->rounds != ACCOUNT_ROUNDS ||
        !account_valid_name(r->name) || !account_zero(r->reserved, sizeof(r->reserved)) ||
        account_zero(r->salt, sizeof(r->salt)) || account_zero(r->verifier, sizeof(r->verifier)))
        return 0;
    u32 len = strlen(r->name);
    if (!account_zero(r->name + len, sizeof(r->name) - len)) return 0;
    if (index == 0) {
        if (!account_zero(r->previous, sizeof(r->previous))) return 0;
    } else if (memcmp(r->previous, account_records[index - 1].checksum, sizeof(r->previous))) {
        return 0;
    }
    for (u32 i = 0; i < index; ++i)
        if (str_eq_ci(account_records[i].name, r->name) ||
            !memcmp(account_records[i].salt, r->salt, sizeof(r->salt))) return 0;
    u8 checksum[32];
    account_checksum(r, checksum);
    return !memcmp(checksum, r->checksum, sizeof(checksum));
}

/* A missing credential sector, even if it was entirely zeroed, must not
 * make an occupied home volume available to a newly created account. */
static void account_marker(struct AccountRecord *marker, const struct AccountRecord *record)
{
    memset(marker, 0, sizeof(*marker));
    memcpy(marker->magic, "VIBECMT\1", sizeof(marker->magic));
    marker->sequence = record->sequence;
    memcpy(marker->checksum, record->checksum, sizeof(marker->checksum));
}

/* Scan the entire reservation. Only an all-zero extent allows first setup.
 * Before appending, check the medium still matches the boot-time journal. */
static int account_scan(int loading)
{
    struct AccountRecord sector;
    int count = 0;
    for (u32 i = 0; i < ACCOUNT_SECTORS; ++i) {
        if (!ata_read_sector(ACCOUNT_FIRST_LBA + i, &sector)) return -1;
        u32 marker_index = ACCOUNT_SECTORS - 1 - i;
        if (marker_index < (u32)count) {
            struct AccountRecord expected;
            account_marker(&expected, &account_records[marker_index]);
            if (memcmp(&sector, &expected, sizeof(sector))) return -1;
            continue;
        }
        if (account_zero(&sector, sizeof(sector))) continue;
        if (i >= ACCOUNT_LIMIT || i != (u32)count || !account_record_valid(&sector, i)) return -1;
        if (loading) account_records[i] = sector;
        else if (memcmp(&sector, &account_records[i], sizeof(sector))) return -1;
        ++count;
    }
    return count;
}

static int accounts_init(void)
{
    account_signed_in = account_locked_user = -1;
    account_wipe(account_records, sizeof(account_records));
    account_wipe(account_failures, sizeof(account_failures));
    account_total = account_scan(1);
    if (account_total < 0) account_wipe(account_records, sizeof(account_records));
    return account_total >= 0;
}

static int account_append(u32 lba, const struct AccountRecord *record)
{
    struct AccountRecord sector;
    return ata_read_sector(lba, &sector) && account_zero(&sector, sizeof(sector)) &&
        ata_write_sector(lba, record) && ata_read_sector(lba, &sector) &&
        !memcmp(&sector, record, sizeof(sector));
}

static const char *account_create(const char *name, const char *password)
{
    if (account_total < 0) return "Account storage unavailable";
    if (account_total && account_signed_in != 0) return "Administrator sign-in required";
    if (account_total >= ACCOUNT_LIMIT) return "All three account slots are in use";
    if (!account_valid_name(name)) return "Check the account name";
    for (int i = 0; i < account_total; ++i)
        if (str_eq_ci(account_records[i].name, name)) return "That name is already in use";
    int len = account_password_length(password);
    if (len < ACCOUNT_PASSWORD_MIN) return "Use 8 to 64 printable characters";

    struct AccountRecord record = {0}, marker;
    int i = account_total;
    memcpy(record.magic, account_magic, sizeof(account_magic));
    record.sequence = i + 1;
    record.rounds = ACCOUNT_ROUNDS;
    if (i) memcpy(record.previous, account_records[i - 1].checksum, sizeof(record.previous));
    memcpy(record.name, name, strlen(name));
    account_salt(&record);
    account_derive(password, len, record.salt, record.rounds, record.verifier);
    account_checksum(&record, record.checksum);
    account_marker(&marker, &record);

    /* Flush and verify each sector before publishing the account. A power
     * failure leaving either sector incomplete locks setup on the next boot. */
    if (!account_record_valid(&record, i) || account_scan(0) != i ||
        !account_append(ACCOUNT_FIRST_LBA + i, &record) ||
        !account_append(ACCOUNT_FIRST_LBA + ACCOUNT_SECTORS - 1 - i, &marker)) {
        account_total = -1;
        return "Storage error. Please restart.";
    }
    account_records[i] = record;
    ++account_total;
    if (!i) account_signed_in = 0;
    return NULL;
}

static const char *account_sign_in(int index, const char *password)
{
    if (index < 0 || index >= account_total) return "Account unavailable";
    if (account_signed_in >= 0) return "Already signed in";
    if (account_locked_user >= 0 && index != account_locked_user)
        return "Restart to switch accounts";
    /* Per-account in-memory delay doubles from 1 s to 32 s. Unsigned
     * subtraction also handles the millisecond clock wrapping. */
    u32 misses = account_failures[index];
    if (misses && platform_ticks_ms() - account_failed_at[index] < (1000u << (misses - 1)))
        return "Please wait before trying again";

    const struct AccountRecord *r = &account_records[index];
    int len = account_password_length(password);
    int match = 0;
    if (len >= ACCOUNT_PASSWORD_MIN) {
        u8 digest[32];
        account_derive(password, len, r->salt, r->rounds, digest);
        volatile u32 different = 0;
        for (u32 i = 0; i < sizeof(digest); ++i) different |= digest[i] ^ r->verifier[i];
        match = different == 0;
        account_wipe(digest, sizeof(digest));
    }
    if (!match) {
        account_failed_at[index] = platform_ticks_ms();
        if (misses < 6) ++account_failures[index];
        return "Incorrect password";
    }
    account_failures[index] = 0;
    account_locked_user = -1;
    account_signed_in = index;
    return NULL;
}
