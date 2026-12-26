#include "vibe.h"

/* With no arguments this self-test leaves storage untouched. Optionally supply
 * a fresh path under /home/user to check create-only writes and readback. */
#define CHECK(expr) do { if (!(expr)) { \
    vibe_print("probe: failed " #expr "\n"); return 1; \
} } while (0)

static volatile unsigned char bss[4097];

static int simd_context_preserved(long number, long argument) {
    unsigned long expected = 0x12345678abcdef01ul;
    unsigned long observed;
    __asm__ volatile ("movq %2, %%xmm15\n\t"
                      "int $0x80\n\t"
                      "movq %%xmm15, %1"
                      : "+a"(number), "=r"(observed) : "r"(expected), "D"(argument)
                      : "xmm15", "cc", "memory");
    return number >= 0 && observed == expected;
}

/* Keep sentinels in each writable region and a high SSE2 register live while
 * another address space uses the same virtual addresses. The heartbeat is
 * emitted only after validating every sentinel and the sleep duration. */
static int watch(volatile unsigned char *mem) {
    volatile unsigned long stack = 0xfedcba9876543210ul;
    CHECK(vibe_sleep(VIBE_SLEEP_MAX_MS + 1) == -VIBE_EINVAL);
    CHECK(vibe_sleep(0) == 0);
    unsigned start = vibe_clock_ms();
    unsigned last = start;
    for (;;) {
        unsigned before = vibe_clock_ms();
        CHECK(simd_context_preserved(VIBE_SLEEP, 40));
        unsigned now = vibe_clock_ms();
        CHECK(now - before >= 40);
        CHECK(stack == 0xfedcba9876543210ul && bss[4096] == 7);
        for (unsigned i = 0; i < 8193; ++i) CHECK(mem[i] == (unsigned char)i);
        if (now - last >= 250) {
            vibe_print("probe: private memory and SSE2 intact\n");
            last = now;
        }
        if (now - start >= 8000) return 0;
    }
}

int main(int argc, char **argv) {
    CHECK(argc >= 1 && argv[0] && !argv[argc]);
    CHECK(!bss[0] && !bss[4096]);
    bss[4096] = 7;
    CHECK(vibe_clock_ms() >= 0);
    CHECK(simd_context_preserved(VIBE_CLOCK_MS, 0));
    CHECK(vibe_call(-1, 0, 0, 0) == -VIBE_ENOSYS);
    CHECK(vibe_write(1, (const void *)0x100000, 1) == -VIBE_EFAULT);
    CHECK(vibe_write(1, (const void *)0x108200000ul, 1) == -VIBE_EFAULT);
    CHECK(vibe_read_file(argv[0], (void *)main, 8) == -VIBE_EFAULT);
    unsigned char *mem = vibe_alloc(8193);
    CHECK(mem && !((unsigned long)mem & 4095));
    for (unsigned i = 0; i < 8193; ++i) {
        CHECK(!mem[i]);
        mem[i] = (unsigned char)i;
    }
    CHECK(mem[8191] == 255 && bss[4096] == 7);
    if (argc == 2 && argv[1][0] == '-' && argv[1][1] == 'w' && !argv[1][2])
        return watch(mem);
    if (argc == 2 && argv[1][0] == '-' && argv[1][1] == 'o' && !argv[1][2]) {
        /* This single write spans multiple terminal flushes. */
        for (unsigned i = 0; i < 9 * 32; ++i)
            mem[i] = i % 32 == 31 ? '\n' : 'A' + i / 32;
        CHECK(vibe_write(1, mem, 9 * 32) == 9 * 32);
    } else if (argc == 2) {
        const char *path = argv[1];
        CHECK(vibe_save_file(path, mem, 8193) == 8193);
        CHECK(vibe_save_file(path, mem, 1) == -VIBE_EEXIST);
        CHECK(vibe_file_size(path) == 8193);
        CHECK(vibe_read_file(path, mem, 8192) == -VIBE_ENOSPC);
        for (unsigned i = 0; i < 8193; ++i) mem[i] = 0;
        CHECK(vibe_read_file(path, mem, 8193) == 8193);
        for (unsigned i = 0; i < 8193; ++i) CHECK(mem[i] == (unsigned char)i);
        CHECK(vibe_pread_file(path, mem, 1024, 8191) == 2);
        CHECK(mem[0] == 255 && !mem[1]);
        CHECK(vibe_pread_file(path, mem, 1024, 8193) == 0);
        vibe_print("probe: file round trip passed\n");
    }
    vibe_print("probe: stack, memory and syscalls passed\n");
    return 0;
}
