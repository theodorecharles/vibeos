#include "vibe.h"

int main(int argc, char **argv) {
    if (argc == 2 && argv[1][0] == 'x') {
        /* The stack must be writable but not executable. */
        volatile unsigned char code = 0xc3; /* ret */
        __asm__ volatile ("call *%0" : : "r"(&code) : "memory");
        return 1;
    }
    if (argc == 2 && argv[1][0] == 'w') {
        /* The code segment must be executable but not writable. */
        *(volatile unsigned char *)main = 0;
        return 1;
    }
    /* Attempt a ring-3 read of the supervisor-only kernel load address. */
    return *(volatile unsigned *)0x100000;
}
