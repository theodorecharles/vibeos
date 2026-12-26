/* Runs the exact freestanding runtime as a 32-bit Linux process: no host libc. */
#include "platform.h"
#include "runtime.h"

static unsigned char storage[(3 + 16 * 512) * 512];
static unsigned char wad[1024];
static unsigned reads, writes;
static int syscall3(int number, int a, int b, int c)
{
    int result;
    __asm__ volatile("int $0x80" : "=a"(result) : "a"(number), "b"(a), "c"(b), "d"(c) : "memory");
    return result;
}
static void finish(int code) __attribute__((noreturn));
static void finish(int code)
{
    syscall3(1, code, 0, 0);
    for (;;)
        ;
}
void doom_runtime_escape(int code)
{
    finish(code ? code : 1);
}
void doom_platform_log(const char *message)
{
    syscall3(4, 1, (int)message, strlen(message));
}
void doom_platform_pump(void)
{
}
unsigned doom_platform_ticks_ms(void)
{
    return 0;
}
int doom_platform_read_sector(unsigned lba, void *out)
{
    reads++;
    if (lba == DOOM_WAD_HEADER_LBA)
    {
        unsigned *h = out;
        memset(out, 0, 512);
        memcpy(out, "VIBEWAD1", 8);
        h[2] = 1024;
        h[3] = DOOM_WAD_DATA_LBA;
        strcpy((char *)out + 16, "doom1.wad");
        return 1;
    }
    if (lba >= DOOM_WAD_DATA_LBA && lba < DOOM_WAD_DATA_LBA + 2)
    {
        memcpy(out, wad + (lba - DOOM_WAD_DATA_LBA) * 512, 512);
        return 1;
    }
    if (lba >= DOOM_SAVE_LBA && lba < DOOM_SAVE_LBA + sizeof(storage) / 512)
    {
        memcpy(out, storage + (lba - DOOM_SAVE_LBA) * 512, 512);
        return 1;
    }
    return 0;
}
int doom_platform_read_sectors(unsigned lba, unsigned count, void *out)
{
    for (unsigned i = 0; i < count; i++)
        if (!doom_platform_read_sector(lba + i, (unsigned char *)out + i * 512)) return 0;
    return 1;
}
int doom_platform_write_sector(unsigned lba, const void *in)
{
    writes++;
    if (lba < DOOM_SAVE_LBA || lba >= DOOM_SAVE_LBA + sizeof(storage) / 512)
        return 0;
    memcpy(storage + (lba - DOOM_SAVE_LBA) * 512, in, 512);
    return 1;
}
static void check(int condition, const char *description)
{
    if (!condition)
    {
        doom_platform_log("FAIL: ");
        doom_platform_log(description);
        doom_platform_log("\n");
        finish(1);
    }
}
extern long long __divdi3(long long, long long);
void _start(void)
{
    unsigned mapping[6] = {DOOM_HEAP_START, DOOM_HEAP_SIZE, 3, 0x32, (unsigned)-1, 0};
    void *a, *b, *c;
    unsigned baseline, i, before_reads;
    FILE *f;
    char data[900], text[128];
    int parsed;
    check((unsigned)syscall3(90, (int)mapping, 0, 0) == DOOM_HEAP_START, "reserve DOOM heap");
    for (i = 0; i < sizeof(wad); i++)
        wad[i] = (unsigned char)i;
    memcpy(wad, "IWAD", 4);
    /* Fixture written as on-disk metadata, loaded through real stdio. */
    memcpy(storage, "VIBESAV1", 8);
    ((unsigned *)(storage + 512))[0] = 1;
    ((unsigned *)(storage + 512))[1] = 7;
    strcpy((char *)storage + 520, "fixture.dsg");
    memcpy(storage + 1536, "fixture", 7);
    doom_runtime_init();
    check(doom_runtime_has_wad(), "recognize installed IWAD");
    baseline = doom_heap_used();
    a = malloc(17);
    b = malloc(2048);
    c = malloc(32);
    check(a && b && c && !((unsigned)a & 15), "allocation and alignment");
    memset(a, 0x5a, 17);
    a = realloc(a, 4096);
    check(a && ((unsigned char *)a)[16] == 0x5a, "realloc preserves contents");
    free(a);
    free(b);
    free(c);
    check(doom_heap_used() == baseline, "free restores allocation accounting");
    a = malloc(DOOM_HEAP_SIZE - 64);
    check(a != NULL, "adjacent free blocks coalesce");
    free(a);
    check(calloc(UINT_MAX, 16) == NULL, "calloc multiplication overflow");
    a = calloc(100, 4);
    check(a && ((unsigned *)a)[99] == 0, "calloc zeroes memory");
    free(a);
    f = fopen("doom1.wad", "rb");
    check(f != NULL, "open IWAD");
    check(fseek(f, 510, SEEK_SET) == 0 && fread(data, 1, 5, f) == 5, "cross-sector read");
    check((unsigned char)data[0] == 254 && (unsigned char)data[2] == 0, "sector data retained");
    before_reads = reads;
    check(fread(data, 1, 1, f) == 1 && reads == before_reads, "IWAD sector cache");
    check(fseek(f, -2, SEEK_END) == 0 && fread(data, 1, 5, f) == 2 && feof(f), "EOF and SEEK_END");
    check(fseek(f, -1, SEEK_SET) == -1, "reject negative seek");
    fclose(f);
    f = fopen("savegames/fixture.dsg", "rb");
    check(f && fread(data, 1, 7, f) == 7 && !memcmp(data, "fixture", 7),
          "load serialized save fixture");
    fclose(f);
    for (i = 0; i < sizeof(data); i++)
        data[i] = (char)(i * 7);
    f = fopen("savegames/temp.dsg", "wb");
    check(f != NULL, "create save");
    check(fwrite(data, 3, 300, f) == 300 && fclose(f) == 0, "flush save to disk");
    check(!memcmp(storage + 1536 + 512 * 512, data, 900), "serialized save payload");
    check(((unsigned *)(storage + 512 + 64))[1] == 900, "serialized file length");
    check(rename("temp.dsg", "doomsav0.dsg") == 0, "commit temporary save rename");
    f = fopen("doomsav0.dsg", "rb");
    check(f && ftell(f) == 0, "reopen save");
    check(fseek(f, 899, SEEK_SET) == 0 && fgetc(f) == (unsigned char)data[899],
          "save content round trip");
    fclose(f);
    check(remove("doomsav0.dsg") == 0 && fopen("doomsav0.dsg", "rb") == NULL, "remove saved file");
    check(snprintf(text, sizeof(text), "%s %04x %d %u", "doom", 42, -123, 4294967295u) == 25 &&
              !strcmp(text, "doom 002a -123 4294967295"),
          "printf integers");
    check(snprintf(text, 5, "abcdef") == 6 && !strcmp(text, "abcd"), "snprintf truncation length");
    check(sscanf("0x12ab", "0x%x", &parsed) == 1 && parsed == 0x12ab, "scanf hex");
    check(__divdi3(-9223372036854775807LL, 1234567) == -7470936803636LL,
          "signed 64-bit compiler division");
    check(__divdi3(0x123456789LL, 37) == 132073468LL, "native DIV fast path");
    check(__divdi3(-2147483648LL, -1) == 2147483648LL, "64-bit division sign");
    check(writes > 0, "storage writes exercised");
    doom_platform_log("DOOM runtime tests passed: allocator, IWAD cache, persistent saves, "
                      "formatting, division\n");
    finish(0);
}
