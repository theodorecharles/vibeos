/* Mock the IDE transport, clock and RTC. Use the production account code,
 * iteration count and vendored BearSSL, without touching a VM's disk. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

typedef uint8_t u8;
typedef uint32_t u32;
static u8 disk[128][512];
static u32 ticks, read_error, writes, commits;
static u32 write_error, tear_write, lose_readback;

static int ata_read_sector(u32 lba, void *dest)
{
    assert(lba >= 3584 && lba < 3712);
    if (read_error == lba) return 0;
    memcpy(dest, disk[lba - 3584], 512);
    return 1;
}

static int ata_write_sector(u32 lba, const void *src)
{
    assert((lba >= 3584 && lba < 3587) || (lba >= 3709 && lba < 3712));
    u8 *sector = disk[lba - 3584];
    for (int i = 0; i < 512; i++) assert(!sector[i]);
    if (lba >= 3709) ++commits;
    else ++writes;
    if (write_error == lba) return 0;
    memcpy(sector, src, tear_write == lba ? 250 : 512);
    if (lose_readback == lba) read_error = lba;
    return 1;
}

static u32 platform_ticks_ms(void) { return ticks; }
static u8 rtc_read(u8 reg) { return reg; }
static int str_eq_ci(const char *a, const char *b) { return !strcasecmp(a, b); }

#include "../kernel/accounts.inc"

static const char secret[] = "Demo Password";
static const char long_secret[] = "1234567890123456789012345678901234567890123456789012345678901234";

static void check_derive(void)
{
    u8 salt[32], digest[32];
    for (int i = 0; i < 32; ++i) salt[i] = i;
    account_derive(long_secret, strlen(long_secret), salt, ACCOUNT_ROUNDS, digest);
    const u8 expected[] = { EXPECTED_DIGEST };
    assert(!memcmp(expected, digest, sizeof(digest)));
    account_wipe(digest, sizeof(digest));
    assert(account_zero(digest, sizeof(digest)));
}

static void check_create(void)
{
    assert(accounts_init() && account_count() == 0 && account_current() == -1);
    assert(!account_name(-1)[0] && !account_name(0)[0]);
    assert(account_sign_in(0, secret));
    const char *invalid[] = {NULL, "", "_", ".name", "-bob", "a/b", "a b", "a\n", "123456789012345678901"};
    for (u32 i = 0; i < sizeof(invalid)/sizeof(*invalid); ++i)
        assert(account_create(invalid[i], secret));
    assert(account_create("Ada", NULL));
    assert(account_create("Ada", "1234567"));
    assert(account_create("Ada", "1234567\t"));
    assert(account_create("Ada", "12345678901234567890123456789012345678901234567890123456789012345"));
    assert(!writes);
    assert(!account_create("Ada", secret));
    assert(account_count() == 1 && account_current() == 0);
    assert(account_create("aDA", secret));
    assert(!account_create("B._-1234567890123456", secret));
    assert(account_count() == 2 && account_current() == 0);
    assert(strcmp(account_name(0), "Ada") == 0);
    assert(strcmp(account_name(1), "B._-1234567890123456") == 0);
    assert(!account_name(2)[0]);
    assert(memcmp(account_records[0].salt, account_records[1].salt, 32));
    assert(memcmp(account_records[0].verifier, account_records[1].verifier, 32));
    for (u32 i = 0; i < 2; ++i)
        for (u32 j = 0; j + sizeof(secret) - 1 <= 512; ++j)
            assert(memcmp(disk[i] + j, secret, sizeof(secret) - 1));
    assert(account_sign_in(1, secret)); /* cannot switch live */
    account_lock();
    assert(account_current() == -1 && account_sign_in(1, secret));
    assert(account_create("Charlie", long_secret));
    assert(writes == 2);
}

static void check_login(void)
{
    assert(accounts_init() && account_count() == 2 && account_current() == -1);
    assert(account_create("Charlie", long_secret));
    assert(account_sign_in(-1, secret) && account_sign_in(2, secret));
    ticks = UINT32_MAX - 200;
    assert(account_sign_in(0, "Demo password"));
    assert(account_current() == -1);
    ticks += 999;
    assert(account_sign_in(0, secret));
    ticks++;
    assert(!account_sign_in(0, secret)); /* clock wrap */
    assert(account_current() == 0 && !account_failures[0]);
    account_lock();
    for (int i = 0; i < 8; ++i) {
        assert(account_sign_in(0, "x"));
        ticks += (1000u << (i < 5 ? i : 5)) - 1;
        assert(account_sign_in(0, secret));
        assert(account_current() == -1);
        ticks++;
    }
    assert(accounts_init() && !account_sign_in(1, secret));
    assert(account_create("Charlie", long_secret) && writes == 2); /* non-admin */
    assert(accounts_init() && !account_sign_in(0, secret));
    assert(!account_create("Charlie", long_secret) && writes == 3);
    assert(account_create("Dave", secret) && writes == 3);
    assert(accounts_init() && !account_sign_in(2, long_secret));
    assert(account_current() == 2 && account_count() == 3);
}

static void check_corruption(void)
{
    for (int slot = 0; slot < 6; ++slot) {
        int i = slot < 3 ? slot : 127 - (slot - 3);
        u8 backup[512];
        memcpy(backup, disk[i], 512);
        for (int j = 0; j < 512; ++j) {
            disk[i][j] ^= 0x80;
            assert(!accounts_init() && account_count() == -1 && account_current() == -1);
            assert(account_sign_in(0, secret) && account_create("New", secret));
            disk[i][j] ^= 0x80;
        }
        memset(disk[i], 0, 512);
        assert(!accounts_init()); /* journal hole or missing marker */
        memcpy(disk[i], backup, 512);
    }
    assert(accounts_init());
    struct AccountRecord last = account_records[2];
    last.previous[7] ^= 0x80;
    account_checksum(&last, last.checksum);
    assert(!account_record_valid(&last, 2));
    last = account_records[2];
    last.sequence = 2;
    account_checksum(&last, last.checksum);
    assert(!account_record_valid(&last, 2));
    last = account_records[2];
    memset(last.name, 'a', sizeof(last.name));
    account_checksum(&last, last.checksum);
    assert(!account_record_valid(&last, 2));
    assert(writes == 3 && commits == 3);
}

static void check_storage_faults(void)
{
    memset(disk, 0, sizeof(disk));
    read_error = 3711;
    assert(!accounts_init() && account_count() == -1);
    read_error = 0;
    disk[127][50] = 9;
    assert(!accounts_init() && account_create("New", secret));
    assert(writes == 3 && disk[127][50] == 9);
    disk[127][50] = 0;
    assert(accounts_init());
    disk[0][200] = 7; /* changed after mount */
    assert(account_create("New", secret) && writes == 3 && disk[0][200] == 7);
    disk[0][200] = 0;
    assert(accounts_init());
    write_error = 3584;
    assert(account_create("New", secret) && account_count() == -1 && account_current() == -1);
    write_error = 0;
    assert(accounts_init() && account_count() == 0);
    for (int i = 0; i < 3; ++i) {
        tear_write = i == 0 ? 3584 : i == 1 ? 3711 : 0;
        write_error = i == 2 ? 3711 : 0;
        assert(account_create("New", secret) && account_count() == -1 && account_current() == -1);
        assert(!accounts_init()); /* no partial write becomes first setup */
        memset(disk, 0, sizeof(disk));
        assert(accounts_init());
    }
    write_error = 0;
    lose_readback = 3711;
    assert(account_create("New", secret) && account_count() == -1 && account_current() == -1);
    lose_readback = 0;
    read_error = 0;
    assert(accounts_init() && account_count() == 1 && account_current() == -1);
    assert(!account_sign_in(0, secret)); /* commit succeeded before read error */
}

int main(void)
{
    check_derive();
    check_create();
    check_login();
    check_corruption();
    check_storage_faults();
    puts("PASS account provisioning, PBKDF2, login, backoff, journal and IDE faults");
    return 0;
}
