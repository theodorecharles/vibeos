#ifndef VIBEOS_X64_ELF_H
#define VIBEOS_X64_ELF_H

#include "enter.h"

/* Grow the heap up to (but excluding) the guard page below the stack. */
#define ELF64_STACK_BASE (X64_END - 0x100000u)
#define ELF64_HEAP_END (ELF64_STACK_BASE - X64_PAGE)
#define ELF64_MAX_ARGS 32u
#define ELF64_ARG_BYTES 4096u

struct elf64_image {
    unsigned entry, stack, brk;
    const char *error;
};

/* Load a static x86-64 ET_EXEC into the selected process arena. The caller
 * verifies CPU and E820 support first, stops the previous task, and supplies
 * stable kernel buffers outside the arena (argv[0] is the program name).
 * On success returns 1 with x64_ctx ready to enter. On failure returns 0
 * with image->error set. Never enter the context after a failed load. */
int elf64_load(struct elf64_image *image, const void *data, unsigned length,
               unsigned argc, const char *const argv[]);

#endif
