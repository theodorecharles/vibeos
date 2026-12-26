#ifndef VIBEOS_X64_SYSCALL_H
#define VIBEOS_X64_SYSCALL_H

#include "abi.h"
#include "enter.h"

/* Synchronous services. The process is stopped while its memory is in use.
 * File callbacks get a kernel copy of the path and a checked user buffer.
 * Return a byte count or a negative VIBE_* error. */
struct X64Services {
    void (*putc)(char);
    unsigned (*clock_ms)(void);
    long long (*read_file)(unsigned op, const char *path, unsigned char *dst,
                           unsigned capacity, unsigned offset);
    int (*save_file)(const char *path, const unsigned char *src, unsigned len);
    /* Drawing and UI labels use a temporary kernel copy. Other ops get null. */
    int (*canvas)(unsigned op, unsigned a, unsigned b, unsigned c, const char *text);
    /* Multi-track audio & per-app mixer. PCM push passes a checked kernel pointer. */
    int (*audio)(unsigned op, unsigned a, unsigned b, unsigned c, const void *ptr);
};

/* Reset the selected process heap at each successful elf64_load. */
void x64_heap_init(unsigned first_free_page);

/* Return 1 to exit with the status in trap->rax, or 0 to resume. */
int x64_dispatch(struct X64Context *trap, const struct X64Services *services);

#endif
