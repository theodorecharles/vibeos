#include "vibe.h"

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    /* The kernel must regain control without a cooperative system call. */
    for (;;) __asm__ volatile ("pause");
}
